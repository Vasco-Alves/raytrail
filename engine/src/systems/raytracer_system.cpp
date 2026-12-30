#include "raytrail/systems/raytracer_system.hpp"
#include "raytrail/render/outline.hpp"
#include "raytrail/render/raytracing_math.hpp"

#include <raytrail/core/logger.hpp>
#include <raytrail/core/file_system.hpp>

#include <rlgl.h>
#include <raymath.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <execution>
#include <numeric>
#include <string>
#include <vector>

namespace raytrail::systems {

	namespace {
		// Uniformly samples a direction within the cone of half-angle acos(cos_max)
		// around `dir`, with two random numbers. cos_max == 1 returns `dir` exactly (a
		// hard, point-like sample); smaller cos_max widens the cone, which softens
		// shadows as samples accumulate.
		Vector3 sample_cone(const Vector3& dir, float cos_max, const Vector2& r) {
			float cos_t = 1.0f - r.x * (1.0f - cos_max);
			float sin_t = std::sqrt(std::max(0.0f, 1.0f - cos_t * cos_t));
			const Vector2 around = raytrail::raytracing::on_circle(r.y);
			Vector3 u, v;
			raytrail::raytracing::orthonormal_basis(dir, u, v);
			return Vector3Add(
				Vector3Add(Vector3Scale(u, around.x * sin_t), Vector3Scale(v, around.y * sin_t)),
				Vector3Scale(dir, cos_t));
		}

		// --- Glowing planes ---
		// How light sampling draws a direction toward a plane, by rows parallel to
		// its longer side: raytracer.comp has the same functions, and tells why.
		using raytrail::render::gpu::GPUEmitter;

		// A plane's axes and sizes in the world, from its matrix, which takes the square
		// from -1 to 1 in x and z to two half sides: square to each other or, under a
		// parent that skews them, not. With no area, half_width isn't over 0.
		void set_plane_axes(GPUEmitter& em, const Matrix& m) {
			Vector3 side = { m.m0, m.m1, m.m2 }, other = { m.m8, m.m9, m.m10 };
			if (Vector3LengthSqr(other) > Vector3LengthSqr(side)) std::swap(side, other);
			em.position = { m.m12, m.m13, m.m14 };
			em.half_length = Vector3Length(side);
			em.along = Vector3Scale(side, 1.0f / em.half_length);
			const Vector3 normal = Vector3CrossProduct(em.along, other);
			em.half_width = Vector3Length(normal);
			em.up = Vector3Scale(normal, 1.0f / em.half_width);
			em.across = Vector3CrossProduct(em.up, em.along);
			em.slant = Vector3DotProduct(other, em.along) / em.half_width;
		}

		// The tangent of half the angle between the perpendicular to the plane, `h`
		// long, and the way to the row `y` across from its foot.
		float half_tangent(float y, float h) {
			return y / (h + std::sqrt(h * h + y * y));
		}

		// A vector in the plane's axes: along its longer side, across it, and up.
		Vector3 in_plane_axes(const GPUEmitter& em, const Vector3& v) {
			return { Vector3DotProduct(v, em.along), Vector3DotProduct(v, em.across), Vector3DotProduct(v, em.up) };
		}

		// The row `v` across from the point the plane is seen from, whose centre is at
		// `to` in the plane's axes. spread: from the plane's near side to its far one,
		// in half tangents.
		struct PlaneRow {
			float start, end; // the sines of the latitudes where it starts and ends
			float omega;      // one over the density of the directions toward it
		};
		PlaneRow plane_row(const GPUEmitter& em, const Vector3& to, float v, float spread) {
			const float d2 = to.z * to.z + v * v;
			const float middle = to.x + em.slant * (v - to.y);
			const float a = middle - em.half_length, b = middle + em.half_length;
			const float start = a / std::sqrt(a * a + d2), end = b / std::sqrt(b * b + d2);
			return { start, end, spread * (1.0f + std::abs(to.z) / std::sqrt(d2)) * (end - start) };
		}

		// With multiple importance sampling, a plane that fills nearly all a point
		// sees on its side, as a glowing floor does under what stands on it, is left
		// to the bounces: they find it anyway, and one more shadow ray takes a third
		// more time for a fifth less noise at best (measured). It does from this
		// spread on, 2 being all.
		constexpr float FILLS_VIEW = 1.95f;

		// A direction toward a glowing plane whose centre is at `lvec`: comes in as
		// the centre's, which hard shadows keep, with its distance, and goes out as
		// the drawn one's, with one over its density in omega. False when the plane
		// isn't sampled: from its own plane it's a line, and see FILLS_VIEW.
		bool sample_plane(const GPUEmitter& em, const Vector3& lvec, bool soft, bool mis, const Vector2& r,
			Vector3& dir, float& dist, float& omega) {
			const Vector3 to = in_plane_axes(em, lvec);
			const float h = std::abs(to.z), y0 = to.y - em.half_width, y1 = to.y + em.half_width;
			const float t0 = half_tangent(y0, h), t1 = half_tangent(y1, h);
			if (h < 1e-4f || (mis && t1 - t0 > FILLS_VIEW)) return false;
			float v = to.y;
			if (soft) {
				const float t = Lerp(t0, t1, r.x);
				v = std::clamp(2.0f * t * h / std::max(1.0f - t * t, 1e-12f), y0, y1);
			}
			const PlaneRow row = plane_row(em, to, v, t1 - t0);
			omega = row.omega;
			if (soft) {
				const float s = Lerp(row.start, row.end, r.y);
				const float k = std::sqrt(std::max(1.0f - s * s, 1e-12f)) / std::sqrt(h * h + v * v);
				dir = Vector3Add(Vector3Scale(em.along, s),
					Vector3Scale(Vector3Add(Vector3Scale(em.across, v), Vector3Scale(em.up, to.z)), k));
				dist = 1.0f / k;
			}
			return omega > 0.0f;
		}

		// The density sample_plane draws `dir`, a ray that hits the plane, with.
		float plane_pdf(const GPUEmitter& em, const Vector3& lvec, const Vector3& dir) {
			const Vector3 to = in_plane_axes(em, lvec), d = in_plane_axes(em, dir);
			const float h = std::abs(to.z), y0 = to.y - em.half_width, y1 = to.y + em.half_width;
			const float spread = half_tangent(y1, h) - half_tangent(y0, h);
			if (h < 1e-4f || spread > FILLS_VIEW) return 0.0f;
			return 1.0f / plane_row(em, to, std::clamp(h * d.y / std::abs(d.z), y0, y1), spread).omega;
		}

		// --- Hard shadows of what glows ---
		// One ray, toward its centre, stands for all of an emitter: its light is then by how
		// big it looks itself, the area of its outline as seen from afar, which this gives
		// over pi and times the distance. raytracer.comp has the same function, and tells
		// how it goes.
		float outline(const GPUEmitter& em, const Vector3& lvec) {
			const auto side = [&](const Vector3& area) { return std::max(std::abs(Vector3DotProduct(lvec, area)), em.half_width); };
			const float a = side(em.along), b = side(em.across), c = side(em.up), sum = a + b + c;
			return std::sqrt(Lerp(a * a + b * b + c * c, sum * sum, em.slant));
		}

		// What it needs to know of a ball, a cube or a model that its matrix takes to the
		// world. In its own space, `areas` has those of its outline (as measure_outline
		// gives them), and `half` half its size along each axis.
		void set_outline(GPUEmitter& em, const Matrix& m, const Vector4& areas, const Vector3& half) {
			const Vector3 x = { m.m0, m.m1, m.m2 }, y = { m.m4, m.m5, m.m6 }, z = { m.m8, m.m9, m.m10 };
			em.along = Vector3Scale(Vector3CrossProduct(y, z), areas.x);
			em.across = Vector3Scale(Vector3CrossProduct(z, x), areas.y);
			em.up = Vector3Scale(Vector3CrossProduct(x, y), areas.z);
			em.slant = areas.w;
			// Each side of a box as seen from level with it: they are the same, all three.
			const float volume = std::abs(Vector3DotProduct(x, Vector3CrossProduct(y, z)));
			em.half_width = volume * std::max(areas.w, 0.0f) * std::min({ areas.x * half.x, areas.y * half.y, areas.z * half.z });
		}

		// PCG hash (same as pcg_hash in raytracer.comp). Seeds hash the frame
		// instead of adding frame * constant: with an additive seed, pixel
		// i + constant at sample f replays pixel i's sample f + 1, so pairs of
		// pixels shared all but one of their random sequences.
		uint32_t pcg_mix(uint32_t v) {
			uint32_t state = v * 747796405u + 2891336453u;
			uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
			return (word >> 22u) ^ word;
		}

		// What the seeds of a sample hash: the frame it's taken in (counted since the
		// tracer began, and shifted by the salt); or, for a pixel's numbers to be spread
		// over its samples (Techniques::spread), their first one's. As raytracer.comp does.
		uint32_t seed_frame(uint32_t frame, uint32_t sample, bool spread) {
			return pcg_mix(spread ? frame - sample : frame);
		}

		// The colour a debug view shows for the average of its samples (as
		// store_debug in raytracer.comp): normals as they are, since the colour
		// encodes the direction; the base colour with the image's gamma; counts
		// on the heat scale, `heat_scale` at the top.
		::Color debug_color(DebugView view, const Vector3& avg, float heat_scale) {
			Vector3 c = avg;
			if (view == DebugView::Albedo) {
				c = { std::sqrt(std::clamp(avg.x, 0.0f, 1.0f)), std::sqrt(std::clamp(avg.y, 0.0f, 1.0f)),
					std::sqrt(std::clamp(avg.z, 0.0f, 1.0f)) };
			} else if (view != DebugView::Normals) {
				c = raytrail::raytracing::heat_color(avg.x / std::max(heat_scale, 1e-6f));
			}
			return ::Color{
				static_cast<unsigned char>(std::clamp(c.x, 0.0f, 1.0f) * 255.0f + 0.5f),
				static_cast<unsigned char>(std::clamp(c.y, 0.0f, 1.0f) * 255.0f + 0.5f),
				static_cast<unsigned char>(std::clamp(c.z, 0.0f, 1.0f) * 255.0f + 0.5f),
				255
			};
		}
	}

	RaytracerSystem::RaytracerSystem() {
		m_OutputTexture.id = 0;
	}

	RaytracerSystem::~RaytracerSystem() {
		on_stop();
		// The shader's builds outlive on_stop. (Once the window is closed, they're
		// gone with its context.)
		if (IsWindowReady()) {
			unload_builds();
			m_SampleTimer.unload();
			m_Filter.unload();
		}
	}

	void RaytracerSystem::on_start(int width, int height) {
		m_Width = width;
		m_Height = height;

		m_AccumulationBuffer.resize(width * height, { 0.0f, 0.0f, 0.0f });
		m_AccumulationSquares.resize(width * height, 0.0f);
		m_PixelData.resize(width * height, ::BLANK);

		Image img = GenImageColor(width, height, ::BLANK);
		m_OutputTexture = LoadTextureFromImage(img);
		UnloadImage(img);

		// BVH is built lazily on the first on_update call because the registry may not be fully populated at start time.
		m_FrameCount = 1;
		++m_RestartCount;

		// Force render_realtime_frame to build on its first frame (the BVH/SSBOs
		// may be stale from a previous play/render session).
		m_RealtimeBuilt = false;

		m_HasImage = m_Compiling = false;

		// --- The compute shader's source ---
		// Each build of it is compiled when on_update first needs it (update_build),
		// and stays for the next on_start: leaving Render mode and coming back
		// compiles nothing, unless the file changed. One that failed gets another go.
		std::string source = raytrail::fs::read_text("engine://shaders/raytracer.comp");
		if (source.empty()) raytrail::logger::error("Failed to load raytracer.comp: the path tracer renders on the CPU");
		if (source != m_KernelSource) unload_builds();
		m_KernelSource = std::move(source);
		for (auto& kind : m_Builds)
			for (auto& walk : kind)
				for (Build& b : walk)
					if (b.program.state() == raytrail::render::ComputeProgram::State::Failed) b.program.unload();
		std::string filter = raytrail::fs::read_text("engine://shaders/noise_filter.comp");
		if (filter.empty()) raytrail::logger::error("Failed to load noise_filter.comp: no noise filter");
		m_Filter.set_source(std::move(filter));
		m_FilterFailed = m_ForFilter = false;
		if (gpu_ready()) {
			recreate_accum_texture();
			if (m_SpecularLutTexture == 0) m_SpecularLutTexture = raytrail::raytracing::create_specular_albedo_texture();
		}

		raytrail::logger::info("Raytracer initialized at " + std::to_string(width) + "x" + std::to_string(height));
	}

	void RaytracerSystem::cache_gpu_uniform_locations(unsigned int program, GpuUniformLocs& l) {
		auto loc = [&](const char* name) { return rlGetLocationUniform(program, name); };
		l.cam_pos = loc("cam_pos");
		l.cam_fwd = loc("cam_fwd");
		l.cam_up = loc("cam_up");
		l.cam_right = loc("cam_right");
		l.cam_fov_scale = loc("cam_fov_scale");
		l.frame_count = loc("frame_count");
		l.total_frames = loc("total_frames");
		l.max_bounces = loc("max_bounces");
		l.row_offset = loc("row_offset");
		l.num_point_lights = loc("num_point_lights");
		l.num_dir_lights = loc("num_dir_lights");
		l.num_emitters = loc("num_emitters");
		l.ambient_strength = loc("ambient_strength");
		l.sky_horizon = loc("sky_horizon");
		l.sky_zenith = loc("sky_zenith");
		l.sky_intensity = loc("sky_intensity");
		l.env_map = loc("env_map");
		l.env_turn = loc("env_turn");
		l.env_average = loc("env_average");
		l.env_sampling = loc("env_sampling");
		l.env_size = loc("env_size");
		l.env_sampled = loc("env_sampled");
		l.exposure = loc("exposure");
		l.aperture = loc("aperture");
		l.focus_distance = loc("focus_distance");
		l.firefly_clamp = loc("firefly_clamp");
		l.soft_shadows = loc("soft_shadows");
		l.enable_reflections = loc("enable_reflections");
		l.enable_refraction = loc("enable_refraction");
		l.enable_indirect = loc("enable_indirect");
		l.specular_albedo_lut = loc("specular_albedo_lut");
		l.first_bounce = loc("first_bounce");
		l.first_weight = loc("first_weight");
		l.last_weight = loc("last_weight");
		l.techniques = loc("techniques");
		l.column_offset = loc("column_offset");
		l.column_end = loc("column_end");
		l.debug_view = loc("debug_view");
		l.debug_scale = loc("debug_scale");
		l.noise_scale = loc("noise_scale");
		l.num_primitives = loc("num_primitives");
		l.first_frame = loc("first_frame");
		l.guide_samples = loc("guide_samples");
		l.guide_enough = loc("guide_enough");
	}

	raytrail::render::ComputeProgram::State RaytracerSystem::update_build(Kernel kind, bool bvh) {
		using State = raytrail::render::ComputeProgram::State;
		const bool map = m_EnvMap && kind != Kernel::CameraRay; // (which meets no sky)
		Build& b = build_of(kind, bvh, map);
		if (b.program.state() == State::None) {
			// The shader's own source with the build's defines after its #version
			// line (#line keeps the compiler's line numbers those of the file).
			std::string defines, name;
			switch (kind) {
			case Kernel::CameraRay: defines = "#define DEBUG_VIEWS\n#define DEBUG_CAMERA_RAY\n"; name = "the camera ray's views"; break;
			case Kernel::Bounces: defines = "#define DEBUG_VIEWS\n"; name = "the Bounces view"; break;
			case Kernel::Noise: defines = "#define NOISE_VIEW\n"; name = "the image and its noise"; break;
			case Kernel::Guides: defines = "#define GUIDES\n"; name = "the noise filter's guides"; break;
			default: name = "the image"; break;
			}
			if (map) { defines += "#define ENV_MAP\n"; name += " under an HDR sky"; }
			if (!bvh && kind != Kernel::Guides) { defines += "#define NO_BVH\n"; name += ", without the BVH"; }
			std::string source = m_KernelSource;
			const size_t eol = source.find('\n');
			source.insert(eol == std::string::npos ? source.size() : eol + 1, defines + "#line 2\n");
			b.program.start(std::move(source), std::move(name));
		}
		if (b.program.state() == State::Compiling) {
			const State now = b.program.update(!compile_in_background);
			if (now == State::Ready) cache_gpu_uniform_locations(b.program.id(), b.loc);
			else if (now == State::Failed && !m_ForFilter) raytrail::logger::warn("The path tracer renders it on the CPU instead");
		}
		return b.program.state();
	}

	void RaytracerSystem::unload_builds() {
		for (auto& kind : m_Builds)
			for (auto& walk : kind)
				for (Build& b : walk) b.program.unload();
	}

	void RaytracerSystem::recreate_accum_texture() {
		if (m_AccumTextureId != 0) {
			rlUnloadTexture(m_AccumTextureId);
			m_AccumTextureId = 0;
		}
		if (!gpu_ready()) return;
		m_AccumTextureId = rlLoadTexture(nullptr, m_Width, m_Height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
	}

	void RaytracerSystem::on_stop() {
		if (m_OutputTexture.id != 0) {
			UnloadTexture(m_OutputTexture);
			m_OutputTexture.id = 0;
		}
		if (m_AccumTextureId != 0) {
			rlUnloadTexture(m_AccumTextureId);
			m_AccumTextureId = 0;
		}
		if (m_SpecularLutTexture != 0) {
			rlUnloadTexture(m_SpecularLutTexture);
			m_SpecularLutTexture = 0;
		}
		if (m_EnvMapTexture != 0) {
			rlUnloadTexture(m_EnvMapTexture);
			m_EnvMapTexture = 0;
		}
		if (m_EnvSamplingTexture != 0) {
			rlUnloadTexture(m_EnvSamplingTexture);
			m_EnvSamplingTexture = 0;
		}
		m_Filter.release();
		m_ForFilter = false;

		// (The shader's builds stay for the next on_start: see there.)
		m_HasImage = m_Compiling = false;

		// Delete SSBOs from VRAM
		if (m_ssboNodes != 0) rlUnloadShaderBuffer(m_ssboNodes);
		if (m_ssboBlasNodes != 0) rlUnloadShaderBuffer(m_ssboBlasNodes);
		if (m_ssboTriangles != 0) rlUnloadShaderBuffer(m_ssboTriangles);
		if (m_ssboMaterials != 0) rlUnloadShaderBuffer(m_ssboMaterials);
		if (m_ssboPrimitives != 0) rlUnloadShaderBuffer(m_ssboPrimitives);
		if (m_ssboPointLights != 0) rlUnloadShaderBuffer(m_ssboPointLights);
		if (m_ssboDirLights != 0) rlUnloadShaderBuffer(m_ssboDirLights);
		if (m_ssboEmitters != 0) rlUnloadShaderBuffer(m_ssboEmitters);

		m_ssboNodes = 0;
		m_ssboBlasNodes = 0;
		m_ssboTriangles = 0;
		m_ssboMaterials = 0;
		m_ssboPrimitives = 0;
		m_ssboPointLights = 0;
		m_ssboDirLights = 0;
		m_ssboEmitters = 0;

		m_capNodes = m_capBlasNodes = m_capTriangles = m_capMaterials = m_capPrimitives = 0;
		m_capPointLights = m_capDirLights = m_capEmitters = 0;
		m_RealtimeBuilt = false;

		// The model geometry left VRAM with its buffers: the next flatten
		// rebuilds and uploads it.
		m_BlasModels.clear();
		m_BlasRoots.clear();
		m_ModelOutlines.clear();
		m_GPUBlasNodes.clear();
		m_GPUTriangles.clear();
		m_BlasDirty = true;

		m_AccumulationBuffer.clear();
		m_AccumulationSquares.clear();
		m_PixelData.clear();
		m_ActiveRegistry = nullptr;
	}

	void RaytracerSystem::resize(int width, int height) {
		if (width < 1)  width = 1;
		if (height < 1) height = 1;

		if (m_OutputTexture.id != 0) {
			UnloadTexture(m_OutputTexture);
			m_OutputTexture.id = 0;
		}

		m_Width = width;
		m_Height = height;
		m_SampleTimer.reset(); // (of another number of pixels)
		m_CpuSampleMs = -1.0f;

		m_AccumulationBuffer.assign(width * height, Vector3{ 0.0f, 0.0f, 0.0f });
		m_AccumulationSquares.assign(width * height, 0.0f);
		m_PixelData.assign(width * height, ::BLANK);

		Image img = GenImageColor(width, height, ::BLANK);
		m_OutputTexture = LoadTextureFromImage(img);
		UnloadImage(img);
		recreate_accum_texture();
		m_Filter.release(); // (made again with the first sample, if it's on)

		m_FrameCount = 1;
		++m_RestartCount;
	}

	bool RaytracerSystem::take_environment(raytrail::Registry& registry) {
		const raytrail::scene::Environment& env = raytrail::scene::environment(registry);
		if (env == m_Environment) return false;
		const bool new_map = env.map != m_Environment.map;
		m_Environment = env;
		if (new_map) {
			// The GPU's copy of the old one goes (made again from the new one the
			// next time the GPU renders). Only a GPU render made one, on this thread.
			if (m_EnvMapTexture != 0) {
				rlUnloadTexture(m_EnvMapTexture);
				m_EnvMapTexture = 0;
			}
			if (m_EnvSamplingTexture != 0) {
				rlUnloadTexture(m_EnvSamplingTexture);
				m_EnvSamplingTexture = 0;
			}
			m_EnvMap = env.map.empty() ? nullptr : raytrail::render::load_environment_map(env.map);
		}
		return true;
	}

	void RaytracerSystem::reset_accumulation(raytrail::Registry* registry) {
		m_FrameCount = 1;
		++m_RestartCount;
		std::fill(m_AccumulationBuffer.begin(), m_AccumulationBuffer.end(),
			Vector3{ 0.0f, 0.0f, 0.0f });
		std::fill(m_AccumulationSquares.begin(), m_AccumulationSquares.end(), 0.0f);

		if (registry) {
			m_BVH.build(*registry);
			flatten_scene(*registry);
			upload_to_gpu();
		}
	}

	void RaytracerSystem::render_realtime_frame(raytrail::Registry& registry, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		// Borrow the progressive-accumulation machinery for an in-frame burst:
		// N samples accumulate, the frame is done, and the next frame starts
		// fresh because the scene has moved.
		const bool saved_accumulate = accumulate;
		const int  saved_target = preview_samples;
		const DebugView saved_view = debug_view;
		const Techniques saved_techniques = techniques;
		const Compare saved_compare = compare;
		const int  samples = std::max(1, play_samples_per_frame);
		accumulate = true;
		preview_samples = samples;
		debug_view = DebugView::Image; // a game shows its image, as it's usually made
		techniques = Techniques{};
		compare = Compare::None;
		m_Burst = true;

		// With a locked pattern the per-pixel seed salt restarts identically
		// every frame (it still varies across the N samples *within* a frame),
		// so the residual noise reads as a fixed dither, not animated static.
		if (lock_noise_pattern) m_TotalFramesRendered = 0;

		// Rebuild the BVH + GPU buffers only when the scene content changed since
		// last frame. A camera-only move (or a paused game) reuses last frame's
		// structures — the camera is uploaded fresh per dispatch, not baked into
		// them — turning the most expensive part of the frame into a no-op.
		const uint64_t hash = scene_content_hash(registry);
		if (!m_RealtimeBuilt || hash != m_LastSceneHash) {
			m_BVH.build(registry);
			flatten_scene(registry);
			upload_to_gpu();
			m_LastSceneHash = hash;
			m_RealtimeBuilt = true;
		}
		// The sky, which the hash doesn't cover: taken every frame (a copy).
		take_environment(registry);

		// Clear the accumulation buffer for a fresh burst (does NOT rebuild the
		// scene — that's the conditional block above).
		reset_accumulation();

		for (int i = 0; i < samples; ++i) {
			on_update(registry, camera, cam_transform);
			if (m_Compiling) break; // no image this frame: the next one asks again
		}

		accumulate = saved_accumulate;
		preview_samples = saved_target;
		debug_view = saved_view;
		techniques = saved_techniques;
		compare = saved_compare;
		m_Burst = false;
	}

	bool RaytracerSystem::focus_on_ray(raytrail::Registry& /*registry*/, const Vector3& origin, const Vector3& dir) {
		if (m_BVH.empty()) return false;

		Vector3 inv = {
			1.0f / (std::abs(dir.x) > 1e-8f ? dir.x : 1e-8f),
			1.0f / (std::abs(dir.y) > 1e-8f ? dir.y : 1e-8f),
			1.0f / (std::abs(dir.z) > 1e-8f ? dir.z : 1e-8f)
		};
		auto hit = m_BVH.traverse(origin, dir, inv, FLT_MAX);
		if (!hit) return false;

		focus_distance = hit->hit_distance;
		reset_accumulation(); // re-accumulate against the new focal plane
		raytrail::logger::info("Focus distance set to " + std::to_string(focus_distance));
		return true;
	}

	raytrail::raytracing::PathRecord RaytracerSystem::inspect_pixel(const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, int x, int y, int width, int height, int sample) {
		raytrail::raytracing::PathRecord record;
		record.x = x;
		record.y = y;
		record.sample = std::max(0, sample);
		if (m_BVH.empty() || width < 1 || height < 1 || x < 0 || y < 0 || x >= width || y >= height) return record;

		raytrail::raytracing::RandomPairs random = pixel_random(x, y, width, record.sample);
		const raytrail::raytracing::Ray ray = generate_camera_ray(x, y, width, height, camera, cam_transform, random);
		record.radiance = trace_ray(ray, 0, random, techniques_at(x, width), 0.0f, Vector3{ 1.0f, 1.0f, 1.0f }, &record);

		record.clamped = clamp_firefly(record.radiance);
		return record;
	}

	raytrail::raytracing::PathRecord RaytracerSystem::inspect_ray(const raytrail::raytracing::Ray& ray, int sample, bool compared) {
		raytrail::raytracing::PathRecord record;
		record.sample = std::max(0, sample);
		const float length = Vector3Length(ray.direction);
		if (m_BVH.empty() || !(length > 0.0f)) return record;

		// Sample k's random numbers, hashed apart from any pixel's (a pixel's
		// seed is its index xor the hash of the frame).
		const Techniques tech = compared ? compared_techniques() : techniques;
		const uint32_t k = static_cast<uint32_t>(record.sample);
		raytrail::raytracing::RandomPairs random{ pcg_mix(seed_frame(k + seed_salt * 1000003u, k, tech.spread) ^ 0x9E3779B9u), k };
		const raytrail::raytracing::Ray unit = { ray.origin, Vector3Scale(ray.direction, 1.0f / length) };
		record.radiance = trace_ray(unit, 0, random, tech, 0.0f, Vector3{ 1.0f, 1.0f, 1.0f }, &record);
		record.clamped = clamp_firefly(record.radiance);
		return record;
	}

	raytrail::raytracing::BvhWalk RaytracerSystem::walk_bvh(const raytrail::raytracing::Ray& ray, float max_t,
		raytrail::raytracing::BvhWalk::Query query) const {
		const float length = Vector3Length(ray.direction);
		if (!(length > 0.0f)) return {};
		return raytrail::raytracing::record_bvh_walk(m_BVH, ray.origin, Vector3Scale(ray.direction, 1.0f / length), max_t, query);
	}

	Vector3 RaytracerSystem::clamp_firefly(const Vector3& sample) const {
		// The firefly clamp, as on_update applies it to every sample.
		if (firefly_clamp <= 0.0f) return sample;
		const float lum = 0.2126f * sample.x + 0.7152f * sample.y + 0.0722f * sample.z;
		return lum > firefly_clamp ? Vector3Scale(sample, firefly_clamp / lum) : sample;
	}

	RaytracerSystem::PixelProbe RaytracerSystem::probe_pixel(const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, int x, int y, int width, int height, int paths) {
		PixelProbe probe;
		if (m_BVH.empty() || width < 1 || height < 1 || x < 0 || y < 0 || x >= width || y >= height) return probe;

		// The first sample's camera ray: what it hits, and what that cost.
		raytrail::raytracing::RandomPairs random = pixel_random(x, y, width, 0);
		const raytrail::raytracing::Ray ray = generate_camera_ray(x, y, width, height, camera, cam_transform, random);
		const Vector3 inv_dir = {
			1.0f / (std::abs(ray.direction.x) > 1e-8f ? ray.direction.x : 1e-8f),
			1.0f / (std::abs(ray.direction.y) > 1e-8f ? ray.direction.y : 1e-8f),
			1.0f / (std::abs(ray.direction.z) > 1e-8f ? ray.direction.z : 1e-8f)
		};
		// (Without the BVH, on its side of a split screen, every shape is tested.)
		const auto hit = techniques_at(x, width).bvh ? m_BVH.traverse(ray.origin, ray.direction, inv_dir, FLT_MAX, probe.cost)
			: m_BVH.traverse_all(ray.origin, ray.direction, FLT_MAX, probe.cost);
		if (hit) {
			probe.hit = true;
			probe.entity = hit->entity;
			probe.distance = hit->hit_distance;
			probe.normal = hit->normal;
			probe.base_color = hit->base_color;
		}

		// The bounces of the first `paths` samples' paths (none asked: no tracing).
		// With the luminance of the light they bring, after the firefly clamp as
		// the image takes it: its mean and its spread (the noise view's).
		probe.paths = std::max(0, paths);
		int bounces = 0;
		double sum = 0.0, squares = 0.0;
		const Techniques tech = techniques_at(x, width);
		for (int k = 0; k < probe.paths; ++k) {
			random = pixel_random(x, y, width, k);
			const raytrail::raytracing::Ray path_ray = generate_camera_ray(x, y, width, height, camera, cam_transform, random);
			int rays = 0;
			const Vector3 light = clamp_firefly(trace_ray(path_ray, 0, random, tech, 0.0f, Vector3{ 1.0f, 1.0f, 1.0f }, nullptr, &rays));
			bounces += std::max(0, rays - 1);
			const double lum = raytrail::raytracing::luminance(light);
			sum += lum;
			squares += lum * lum;
		}
		if (probe.paths > 0) {
			probe.bounces = static_cast<float>(bounces) / static_cast<float>(probe.paths);
			probe.mean = static_cast<float>(sum / probe.paths);
		}
		if (probe.paths > 1)
			probe.sigma = static_cast<float>(std::sqrt(std::max(0.0, (squares - sum * sum / probe.paths) / (probe.paths - 1))));
		return probe;
	}

	Vector3 RaytracerSystem::sample_pixel(const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, int x, int y, int width, int height, int sample) {
		if (m_BVH.empty() || width < 1 || height < 1 || x < 0 || y < 0 || x >= width || y >= height) return {};
		// inspect_pixel's sample: the same random numbers and jitter, so the same path.
		raytrail::raytracing::RandomPairs random = pixel_random(x, y, width, sample);
		const raytrail::raytracing::Ray ray = generate_camera_ray(x, y, width, height, camera, cam_transform, random);
		m_Shown = shown_bounces();
		const Vector3 light = trace_ray(ray, 0, random, techniques_at(x, width));
		m_Shown = all_bounces();
		return clamp_firefly(light);
	}

	raytrail::raytracing::RandomPairs RaytracerSystem::pixel_random(int x, int y, int width, int sample) const {
		// Sample k of an accumulation that starts from scratch is taken in frame k.
		const uint32_t k = static_cast<uint32_t>(std::max(0, sample));
		return { static_cast<uint32_t>(y * width + x) ^ seed_frame(k + seed_salt * 1000003u, k, techniques_at(x, width).spread), k };
	}

	void RaytracerSystem::prepare_cpu_scene(raytrail::Registry& registry) {
		m_BVH.build(registry);
		flatten_scene(registry);
		++m_RestartCount;
	}

	bool RaytracerSystem::export_to_png(const std::string& filepath) {
		// (The noise filter draws there too, whichever of the two traced the samples.)
		if ((current_backend == RenderBackend::GPU || m_ForFilter) && m_OutputTexture.id != 0) {
			m_PixelData.resize(m_Width * m_Height);
			auto* pixels = (::Color*)rlReadTexturePixels(
				m_OutputTexture.id, m_Width, m_Height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
			if (pixels) {
				m_PixelData.assign(pixels, pixels + m_Width * m_Height);
				RL_FREE(pixels);
			}
		}

		Image img = {
			.data = m_PixelData.data(),
			.width = m_Width,
			.height = m_Height,
			.mipmaps = 1,
			.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8
		};
		if (!ExportImage(img, filepath.c_str())) {
			raytrail::logger::error("Could not save the render to: " + filepath);
			return false;
		}
		raytrail::logger::info("Raytrace image saved to: " + filepath);
		return true;
	}

	void RaytracerSystem::on_update(raytrail::Registry& registry, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {

		// Lazy BVH build: handles the case where on_start fired before the scene was populated, so reset_accumulation had no registry to work with.
		if (m_BVH.empty()) {
			m_BVH.build(registry);
			flatten_scene(registry);
			upload_to_gpu();
			++m_RestartCount;
		}

		// Pin the registry as const for this frame — the trace loop is read-only.
		// Using a const pointer enforces that and prevents accidental writes from
		// any future code path inside trace_ray.
		m_ActiveRegistry = &registry;

		// The scene's sky: a change restarts the accumulation, as the samples
		// under the old sky would stay in the image.
		if (take_environment(registry)) reset_accumulation();

		// Restart the accumulation when the camera moves: samples taken from another
		// viewpoint would smear into the image. The BVH is left untouched.
		const Vector3 eye = cam_transform.world_position();
		const Vector3 target = { camera.target.x, camera.target.y, camera.target.z };
		const Vector3 up = { camera.up.x, camera.up.y, camera.up.z };
		if (camera.fov != m_LastFov || !Vector3Equals(eye, m_LastEye) ||
			!Vector3Equals(target, m_LastTarget) || !Vector3Equals(up, m_LastUp)) {
			m_LastEye = eye;
			m_LastTarget = target;
			m_LastUp = up;
			m_LastFov = camera.fov;
			reset_accumulation();
		}

		if (!accumulate) {
			// Real-time noisy mode: reset pixel history every frame.
			// Reuse the existing BVH — no need to rebuild.
			// m_TotalFramesRendered keeps incrementing so the PCG seed and the
			// Halton jitter stay in sync even across accumulation resets.
			reset_accumulation();
		}

		// The noise filter needs more of each sample than the image does: if it's turned on over
		// samples without it, they start over. (Not when it's turned off, which only shows
		// them another way.)
		const bool filtered = filters(debug_view, compare);
		if (filtered && !m_ForFilter && get_sample_count() > 0) reset_accumulation();

		if (accumulate && get_sample_count() >= preview_samples) {
			if (m_ForFilter) {
				add_guides(camera, cam_transform, get_sample_count()); // (fewer were asked for: this many are all)
				draw_filtered(get_sample_count());                     // if it's to show another way now
			}
			m_ActiveRegistry = nullptr;
			return; // We've reached target quality — let the CPU rest.
		}

		// The GPU renders each kind of view, and each side of the image without the
		// BVH, with a build of the shader of its own: while one it needs compiles,
		// there's nothing to render with (compile_in_background). It leaves the view
		// to the CPU when one failed.
		using State = raytrail::render::ComputeProgram::State;
		const DebugView view = debug_view;
		const bool image_light = traces_image(view);
		bool on_gpu = current_backend == RenderBackend::GPU && gpu_ready(), compiling = false;
		// (Both sides' builds first, so that they compile at the same time.)
		const auto update_sides = [&](Kernel kind) {
			const State left = update_build(kind, techniques.bvh);
			const State right = compare_column(m_Width) < m_Width ? update_build(kind, compared_techniques().bvh) : left;
			if (left == State::Failed || right == State::Failed) return State::Failed;
			return left == State::Compiling || right == State::Compiling ? State::Compiling : State::Ready;
		};
		if (m_FrameCount == 1) m_ForFilter = filtered;
		if (m_ForFilter) {
			// For the filter, the image's trace with the squares of its samples, the guides
			// and its own steps. Without any of them, the image goes on without it.
			const State image = on_gpu ? update_sides(Kernel::Noise) : State::Ready;
			const State guides = update_build(Kernel::Guides, true), steps = m_Filter.update(!compile_in_background);
			if (image == State::Failed || guides == State::Failed || steps == State::Failed) {
				raytrail::logger::warn("The path tracer renders without the noise filter");
				m_FilterFailed = true;
				m_ForFilter = false;
			} else {
				compiling = image == State::Compiling || guides == State::Compiling || steps == State::Compiling;
			}
		}
		const Kernel kind = m_ForFilter ? Kernel::Noise : kernel_of(view);
		if (on_gpu && !m_ForFilter) {
			const State image = update_sides(kind);
			on_gpu = image != State::Failed;
			compiling = image == State::Compiling;
		}
		m_Compiling = compiling;
		if (m_Compiling) {
			m_HasImage = false;
			m_ActiveRegistry = nullptr;
			return;
		}
		if (m_FrameCount == 1) {
			// The first sample: the filter's textures, only for as long as they're used.
			if (m_ForFilter) m_Filter.prepare(m_Width, m_Height);
			else m_Filter.release();
			m_Guides = m_ExtraGuides = m_OwnGuides = m_FilteredAt = 0;
			m_ShownAs = {};
		}
		const bool timed = compare == Compare::Triangles;
		m_SampledOnGpu = on_gpu;
		if (on_gpu) {
			if (timed) m_SampleTimer.begin();
			trace_on_gpu(kind, camera, cam_transform, {});
			if (timed) m_SampleTimer.end();
		} else {
			const auto started = std::chrono::steady_clock::now();
			std::vector<int> rows(m_Height);
			std::iota(rows.begin(), rows.end(), 0);
			const float heat_scale = debug_scale();
			// The bounces the image adds (all of them, but in LightByBounce),
			// for this trace only: the inspector's paths keep all their light.
			m_Shown = shown_bounces();
			// The techniques of each side of the image (one, without a comparison).
			const Techniques left = techniques, right = compared_techniques();
			const int right_from = compare_column(m_Width);
			// Which sample of its accumulation this is, and what each side's seeds hash.
			const uint32_t frame = m_TotalFramesRendered + seed_salt * 1000003u, sample = static_cast<uint32_t>(m_FrameCount - 1);
			const uint32_t left_hash = seed_frame(frame, sample, left.spread), right_hash = seed_frame(frame, sample, right.spread);
			if (m_ForFilter) m_CpuSums.resize(m_AccumulationBuffer.size());

			std::for_each(std::execution::par_unseq, rows.begin(), rows.end(), [&](int y) {
				for (int x = 0; x < m_Width; ++x) {
					int index = y * m_Width + x;
					const Techniques& tech = x < right_from ? left : right;
					raytrail::raytracing::RandomPairs random{ static_cast<uint32_t>(index) ^ (x < right_from ? left_hash : right_hash), sample };
					raytrail::raytracing::Ray ray = generate_camera_ray(x, y, m_Width, m_Height, camera, cam_transform, random);

					// Trace and accumulate.
					Vector3 light;
					if (image_light) {
						light = trace_ray(ray, 0, random, tech);

						// Firefly clamp: cap one sample's brightness so rare ultra-bright paths
						// don't leave permanent noise specks (0 disables).
						if (firefly_clamp > 0.0f) {
							float lum = 0.2126f * light.x + 0.7152f * light.y + 0.0722f * light.z;
							if (lum > firefly_clamp) {
								float s = firefly_clamp / lum;
								light.x *= s; light.y *= s; light.z *= s;
							}
						}
					} else {
						light = debug_sample(view, ray, random, tech);
					}

					m_AccumulationBuffer[index].x += light.x;
					m_AccumulationBuffer[index].y += light.y;
					m_AccumulationBuffer[index].z += light.z;
					if (image_light) {
						const float lum = raytrail::raytracing::luminance(light);
						m_AccumulationSquares[index] += lum * lum;
					}
					if (m_ForFilter) {
						// The GPU draws it, filtered or not: below.
						const Vector3& sum = m_AccumulationBuffer[index];
						m_CpuSums[index] = { sum.x, sum.y, sum.z, m_AccumulationSquares[index] };
						continue;
					}

					Vector3 avg = {
						m_AccumulationBuffer[index].x / static_cast<float>(m_FrameCount),
						m_AccumulationBuffer[index].y / static_cast<float>(m_FrameCount),
						m_AccumulationBuffer[index].z / static_cast<float>(m_FrameCount)
					};

					if (!image_light) {
						m_PixelData[index] = debug_color(view, avg, heat_scale);
						continue;
					}
					if (view == DebugView::Noise) {
						// How uncertain the pixel still is, on the heat scale.
						const float error = raytrail::raytracing::relative_error(
							raytrail::raytracing::luminance(m_AccumulationBuffer[index]), m_AccumulationSquares[index], static_cast<int>(m_FrameCount));
						const Vector3 c = raytrail::raytracing::heat_color(error / std::max(noise_max, 1e-6f));
						m_PixelData[index] = ::Color{
							static_cast<unsigned char>(std::clamp(c.x, 0.0f, 1.0f) * 255.0f + 0.5f),
							static_cast<unsigned char>(std::clamp(c.y, 0.0f, 1.0f) * 255.0f + 0.5f),
							static_cast<unsigned char>(std::clamp(c.z, 0.0f, 1.0f) * 255.0f + 0.5f),
							255
						};
						continue;
					}

					// ---- Tonemapping (ACES Filmic) ----
					avg.x *= exposure;
					avg.y *= exposure;
					avg.z *= exposure;

					const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
					avg.x = (avg.x * (a * avg.x + b)) / (avg.x * (c * avg.x + d) + e);
					avg.y = (avg.y * (a * avg.y + b)) / (avg.y * (c * avg.y + d) + e);
					avg.z = (avg.z * (a * avg.z + b)) / (avg.z * (c * avg.z + d) + e);

					// ---- Gamma correction (approx γ 2.2 via sqrt) ----
					avg.x = std::sqrt(std::max(0.0f, avg.x));
					avg.y = std::sqrt(std::max(0.0f, avg.y));
					avg.z = std::sqrt(std::max(0.0f, avg.z));

					// Round to nearest, as the GPU's store to its rgba8 image does.
					m_PixelData[index] = ::Color{
						static_cast<unsigned char>(std::clamp(avg.x, 0.0f, 1.0f) * 255.0f + 0.5f),
						static_cast<unsigned char>(std::clamp(avg.y, 0.0f, 1.0f) * 255.0f + 0.5f),
						static_cast<unsigned char>(std::clamp(avg.z, 0.0f, 1.0f) * 255.0f + 0.5f),
						255
					};
				}
				});
			m_Shown = all_bounces();
			if (timed) {
				const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count();
				m_CpuSampleMs = m_CpuSampleMs < 0.0f ? ms : m_CpuSampleMs + 0.2f * (ms - m_CpuSampleMs);
			}

			// CPU path: upload the pixel buffer to the texture; or the sums, as the GPU's own
			// trace would have left them, for the noise filter.
			if (m_ForFilter) rlUpdateTexture(m_AccumTextureId, 0, 0, m_Width, m_Height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, m_CpuSums.data());
			else UpdateTexture(m_OutputTexture, m_PixelData.data());
		}
		// GPU path writes directly into m_OutputTexture via compute shader — no upload needed.

		if (m_ForFilter) {
			add_guides(camera, cam_transform, m_FrameCount);
			draw_filtered(m_FrameCount);
		}

		m_HasImage = true;

		if (accumulate) m_FrameCount++;
		m_TotalFramesRendered++;

		m_ActiveRegistry = nullptr;
	}

	// ====================================================================
	// THE NOISE FILTER
	// ====================================================================

	bool RaytracerSystem::filter_due(int samples) const {
		// Filtering takes as long as a few samples. So while they come in, only when there
		// are an eighth more than the last time: with fewer it would hardly change.
		if (!accumulate || samples >= preview_samples) return samples != m_FilteredAt;
		return !filter_finished_only && !m_Burst && (m_FilteredAt == 0 || samples >= m_FilteredAt + std::max(1, m_FilteredAt / 8));
	}

	void RaytracerSystem::add_guides(const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform, int samples) {
		constexpr int most = raytrail::render::NoiseFilter::kGuideSamples;
		constexpr int together = 8; // in one go they take a third less than one at a time (measured)
		const int target = accumulate ? std::max(1, preview_samples) : 1, own = samples - m_OwnGuides;
		const bool needed = samples >= target || ((noise_filter || compare == Compare::Filter) && filter_due(samples));
		if (own <= 0 || (own < together && !needed)) return;

		// Those of the image's samples, with their random numbers. They are guides too, as far
		// as these are short.
		const int counted = std::min(own, most - m_Guides);
		m_Guides += counted;

		// A guide costs a fraction of a sample, and a few samples' alone are noisy where glass,
		// an edge or a lens out of focus mix surfaces. So there are more: four for each, up to
		// all that help. If only the finished image is filtered, as many as it lacks, spread
		// over its samples; and a frame of a game, which has no time for them all, twice its own.
		// They are those of the samples that would come after the last one, new to the image.
		int goal = 5 * samples;
		if (filter_finished_only || m_Burst) {
			const int missing = std::max(0, (m_Burst ? std::clamp(2 * target, 4, 16) : most) - target);
			goal = samples + (missing * std::min(samples, target) + target - 1) / target;
		}
		const int extras = std::max(0, std::min(goal, most) - m_Guides);
		if (counted + extras > 0)
			trace_on_gpu(Kernel::Guides, camera, cam_transform, { m_OwnGuides + 1, counted, target + m_ExtraGuides + 1, extras });
		if (own > counted)
			trace_on_gpu(Kernel::Guides, camera, cam_transform, { m_OwnGuides + counted + 1, own - counted, 1, 0, true });
		m_Guides += extras;
		m_ExtraGuides += extras;
		m_OwnGuides = samples;
	}

	void RaytracerSystem::draw_filtered(int samples) {
		if (m_Burst && samples < preview_samples) return; // a game's frame, which nobody sees before its last sample
		// Each side of the split: as the setting says, or the other way beyond it.
		Shown now{ samples, split_column(m_Width), noise_filter, compare == Compare::Filter ? !noise_filter : noise_filter };
		const bool due = (now.left || now.right) && filter_due(samples);
		if (now == m_ShownAs && !due) return;
		m_ShownAs = now;
		const raytrail::render::NoiseFilter::Taken taken{ samples, m_OwnGuides, m_Guides };

		if (due) {
			// The two sides of a comparison of techniques are an image each: the noise of one
			// isn't the other's.
			const int parted = compare_column(m_Width);
			m_Filter.run(m_AccumTextureId, taken, 0, parted);
			m_Filter.run(m_AccumTextureId, taken, parted, m_Width);
			m_FilteredAt = samples;
		}
		const bool have = m_FilteredAt > 0; // (an export's first samples show as they are)
		m_Filter.show(m_AccumTextureId, taken, exposure, m_OutputTexture.id, now.split, now.left && have, now.right && have);
	}

	raytrail::render::NoisyImage RaytracerSystem::noisy_image() const {
		if (!m_ForFilter || get_sample_count() < 1) return {};
		return m_Filter.read(m_AccumTextureId, { get_sample_count(), m_OwnGuides, m_Guides });
	}

	raytrail::raytracing::Ray RaytracerSystem::generate_camera_ray(
		int x, int y, int width, int height,
		const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform,
		raytrail::raytracing::RandomPairs& random) {

		// Halton(base-2) for X, Halton(base-3) for Y, from the sequence's second
		// point on: the first is the degenerate (0, 0) — which would always land
		// exactly at the pixel centre and produce structured aliasing instead of
		// smooth convergence.
		float jitter_x = raytrail::raytracing::halton(random.sample + 1, 2) - 0.5f;
		float jitter_y = raytrail::raytracing::halton(random.sample + 1, 3) - 0.5f;

		float ndc_x = (2.0f * (x + 0.5f + jitter_x) / static_cast<float>(width)) - 1.0f;
		float ndc_y = 1.0f - (2.0f * (y + 0.5f + jitter_y) / static_cast<float>(height));

		float aspect = static_cast<float>(width) / static_cast<float>(height);
		float scale = std::tan((camera.fov * 0.5f) * DEG2RAD);

		float vx = ndc_x * aspect * scale;
		float vy = ndc_y * scale;

		// World-space eye (a child camera's `position` is parent-relative).
		Vector3 eye = cam_transform.world_position();

		Vector3 fwd = Vector3Normalize(Vector3Subtract({ camera.target.x, camera.target.y, camera.target.z }, eye));
		Vector3 up = Vector3Normalize({ camera.up.x, camera.up.y, camera.up.z });
		Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, up));
		Vector3 true_up = Vector3CrossProduct(right, fwd);

		Vector3 dir = Vector3Normalize({
			fwd.x + right.x * vx + true_up.x * vy,
			fwd.y + right.y * vx + true_up.y * vy,
			fwd.z + right.z * vx + true_up.z * vy
			});

		// Pinhole camera unless an aperture is set.
		if (aperture <= 0.0f)
			return { eye, dir };

		// Depth of field: jitter the ray origin over a lens disk and re-aim it at the
		// focal plane, so points off that plane blur. Accumulation averages it into bokeh.
		// The lens sample MUST be per-pixel (random.pair()) — using a per-frame
		// value would render every pixel through the same lens point each frame, making
		// the whole image lurch around between frames instead of blurring smoothly.
		Vector3 focal_point = Vector3Add(eye, Vector3Scale(dir, focus_distance));
		const Vector2 lens = raytrail::raytracing::in_disk(random.pair());
		Vector3 lens_offset = Vector3Add(Vector3Scale(right, lens.x * aperture), Vector3Scale(true_up, lens.y * aperture));
		Vector3 new_origin = Vector3Add(eye, lens_offset);
		return { new_origin, Vector3Normalize(Vector3Subtract(focal_point, new_origin)) };
	}

	Vector3 RaytracerSystem::sky_color(const Vector3& dir) const {
		// Mirrors sample_sky() in raytracer.comp so both backends match.
		if (m_EnvMap) return Vector3Scale(m_EnvMap->radiance(dir, m_Environment.rotation), m_Environment.intensity);
		return raytrail::scene::sky_radiance(m_Environment, dir);
	}

	Vector3 RaytracerSystem::ambient_sky(const Vector3& normal) const {
		// Mirrors ambient_sky() in raytracer.comp.
		if (m_EnvMap) return Vector3Scale(m_EnvMap->average, m_Environment.intensity);
		return sky_color(normal);
	}

	Vector3 RaytracerSystem::shadow_transmittance(const Vector3& origin, const Vector3& dir, float max_t, bool bvh) {
		const Vector3 inv = {
			1.0f / (std::abs(dir.x) > 1e-8f ? dir.x : 1e-8f),
			1.0f / (std::abs(dir.y) > 1e-8f ? dir.y : 1e-8f),
			1.0f / (std::abs(dir.z) > 1e-8f ? dir.z : 1e-8f)
		};

		// Any opaque surface on the way blocks the light, nearest or not, and an
		// any-hit query finds one without sorting the hits. Only a ray that
		// crosses glass, and nothing opaque, needs the walk below.
		bool glass = false;
		if (bvh ? m_BVH.occluded(origin, dir, inv, max_t, glass) : m_BVH.occluded_all(origin, dir, max_t, glass))
			return { 0.0f, 0.0f, 0.0f };
		if (!glass) return { 1.0f, 1.0f, 1.0f };

		Vector3 trans = { 1.0f, 1.0f, 1.0f };
		Vector3 o = origin;
		float remaining = max_t;

		// Walks the ray surface-by-surface: an opaque hit blocks fully (returns 0);
		// each glass interface loses light to Fresnel reflection (grazing rays
		// reflect away → the rim of a glass shadow darkens, even for clear glass);
		// each interior segment absorbs by Beer–Lambert, exp(-σ·d) == pow(color, d),
		// so tinted glass shadows scale with thickness. Mirrors the GPU backend.
		for (int k = 0; k < 8; ++k) {
			auto hit = bvh ? m_BVH.traverse(o, dir, inv, remaining) : m_BVH.traverse_all(o, dir, remaining);
			if (!hit) break; // nothing more in the way → the light is reached

			if (hit->transmission <= 0.0f) return { 0.0f, 0.0f, 0.0f }; // opaque blocker

			// Fresnel loss at the interface (Schlick r0 is symmetric in ior vs 1/ior).
			float cos_i = std::abs(Vector3DotProduct(dir, hit->normal));
			float f = 1.0f - raytrail::raytracing::reflectance(cos_i, hit->ior);
			trans.x *= f; trans.y *= f; trans.z *= f;

			// A back-face hit means the segment just crossed was inside the glass.
			// tint_strength scales the absorption density (0 = always clear).
			if (!hit->front_face) {
				float d = hit->hit_distance * hit->tint_strength;
				trans.x *= std::pow(std::max(hit->base_color.x, 0.001f), d);
				trans.y *= std::pow(std::max(hit->base_color.y, 0.001f), d);
				trans.z *= std::pow(std::max(hit->base_color.z, 0.001f), d);
			}

			if (std::max({ trans.x, trans.y, trans.z }) < 0.01f) return { 0.0f, 0.0f, 0.0f };

			remaining -= (hit->hit_distance + hit->lift);
			if (remaining <= 0.001f) break;
			o = Vector3Add(hit->hit_point, Vector3Scale(dir, hit->lift));
		}
		return trans;
	}

	Vector3 RaytracerSystem::emitter_transmittance(const Vector3& origin, const Vector3& dir, float max_t, int index, float* reached,
		bool bvh) {
		const uint32_t target = m_EmitterEntities[index];
		const Vector3 inv = {
			1.0f / (std::abs(dir.x) > 1e-8f ? dir.x : 1e-8f),
			1.0f / (std::abs(dir.y) > 1e-8f ? dir.y : 1e-8f),
			1.0f / (std::abs(dir.z) > 1e-8f ? dir.z : 1e-8f)
		};

		// Surface by surface to the first one that isn't glass, as
		// shadow_transmittance walks: the emitter, or what hides it. Another
		// emitter in front hides it too, as it would stop a bounce ray.
		Vector3 trans = { 1.0f, 1.0f, 1.0f };
		Vector3 o = origin;
		float travelled = 0.0f;
		for (int k = 0; k < 8; ++k) {
			auto hit = bvh ? m_BVH.traverse(o, dir, inv, max_t - travelled) : m_BVH.traverse_all(o, dir, max_t - travelled);
			if (!hit) {
				if (enable_soft_shadows) break; // it passed the emitter by
				// With hard shadows it's at the centre, which in a ring has nothing
				// around, and all of the emitter counts from there.
				if (reached) *reached = max_t;
				return trans;
			}
			if (hit->entity == target) {
				if (reached) *reached = travelled + hit->hit_distance;
				return trans;
			}
			const bool emissive = hit->emission.x + hit->emission.y + hit->emission.z > 0.0f;
			if (hit->transmission <= 0.0f || emissive) return { 0.0f, 0.0f, 0.0f };

			float cos_i = std::abs(Vector3DotProduct(dir, hit->normal));
			float f = 1.0f - raytrail::raytracing::reflectance(cos_i, hit->ior);
			trans.x *= f; trans.y *= f; trans.z *= f;
			if (!hit->front_face) {
				float d = hit->hit_distance * hit->tint_strength;
				trans.x *= std::pow(std::max(hit->base_color.x, 0.001f), d);
				trans.y *= std::pow(std::max(hit->base_color.y, 0.001f), d);
				trans.z *= std::pow(std::max(hit->base_color.z, 0.001f), d);
			}
			if (std::max({ trans.x, trans.y, trans.z }) < 0.01f) return { 0.0f, 0.0f, 0.0f };

			travelled += hit->hit_distance + hit->lift;
			if (travelled >= max_t) break;
			o = Vector3Add(hit->hit_point, Vector3Scale(dir, hit->lift));
		}
		return { 0.0f, 0.0f, 0.0f };
	}

	float RaytracerSystem::emitter_pdf(int index, const Vector3& from, const Vector3& dir) const {
		const auto& em = m_GPUEmitters[index];
		const Vector3 lvec = Vector3Subtract(em.position, from);
		if (em.half_length > 0.0f) return plane_pdf(em, lvec, dir);
		const float dist = Vector3Length(lvec);
		if (dist < 1e-4f) return 0.0f; // direct_light leaves it out
		const float sin2 = std::min((em.radius * em.radius) / (dist * dist), 0.9999f);
		const float cos_max = std::sqrt(1.0f - sin2);
		if (Vector3DotProduct(dir, lvec) < cos_max * dist) return 0.0f; // outside the cone
		return 1.0f / (2.0f * PI * sin2 / (1.0f + cos_max)); // 1 - cos_max, without the cancellation
	}

	Vector3 RaytracerSystem::direct_light(const raytrail::raytracing::Shading& s, const Vector3& shadow_origin,
		raytrail::raytracing::RandomPairs& random, float p_spec, bool cosine, bool mis, bool bvh, bool sky, std::vector<raytrail::raytracing::ShadowSample>* shadows) {
		using namespace raytrail::raytracing;
		Vector3 direct = { 0.0f, 0.0f, 0.0f };
		// Adds one light sample's contribution (and records it for the inspector).
		const auto add = [&](ShadowSample::Light light, int index, const Vector3& dir, float length, float range,
			const Vector3& vis, const Vector3& radiance, float share = 1.0f) {
			direct.x += radiance.x;
			direct.y += radiance.y;
			direct.z += radiance.z;
			if (shadows) shadows->push_back({ light, index, shadow_origin, dir, length, range, vis, radiance, share });
		};

		// Each light sample is weighted by the BRDF toward the viewer. Point and
		// directional lights, which no bounce ray can hit, are reflected through
		// a specular lobe at least SHARP_ALPHA wide; emitters skip a sharp lobe,
		// whose reflection of them comes from the bounce ray instead. A sample the
		// BRDF doesn't reflect costs no shadow ray.
		const float light_alpha = std::max(s.alpha, SHARP_ALPHA);
		const float emitter_alpha = s.sharp ? 0.0f : s.alpha;

		// The BRDF for the light of a light a ray can also hit (an emitter, the
		// sky's map) arriving from `l`, which its shadow ray drew with density
		// `p_light`. With multiple importance sampling, each lobe keeps the share
		// of this light that the power heuristic gives the shadow ray over the
		// bounce drawing the same direction, which counts the rest when it hits
		// the light (`share`: the part of all this light the shadow ray keeps);
		// without, a sharp lobe leaves it to the bounce.
		const auto hit_light_brdf = [&](const Vector3& l, float p_light, float& share) -> Vector3 {
			share = 1.0f;
			if (!mis) return brdf_eval(s, l, emitter_alpha);
			const Vector3 f_all = brdf_eval(s, l, s.alpha);
			const Vector3 f_diffuse = Vector3Scale(s.diffuse, 1.0f / PI);
			const float w_diffuse = mis_weight(p_light, (1.0f - p_spec) * diffuse_pdf(s, l, cosine));
			const float w_specular = mis_weight(p_light, p_spec * specular_pdf(s, l));
			const Vector3 f = { f_diffuse.x * w_diffuse + (f_all.x - f_diffuse.x) * w_specular,
				f_diffuse.y * w_diffuse + (f_all.y - f_diffuse.y) * w_specular,
				f_diffuse.z * w_diffuse + (f_all.z - f_diffuse.z) * w_specular };
			const float all = luminance(f_all);
			share = all > 0.0f ? luminance(f) / all : 1.0f;
			return f;
		};

		// The lights come from the same flattened lists the GPU reads (world
		// position, linear colour, direction toward the light), built with the
		// BVH, so no shading point walks the registry or converts a colour.
		// Each one draws a pair of random numbers, needed or not, as the GPU does:
		// the next choice's are then always the same ones.

		// ---- Point lights: sample a disk of `radius` for soft shadows; 1/d² falloff ----
		int light_index = -1;
		for (const auto& l : m_GPUPointLights) {
			++light_index;
			const Vector2 r = random.pair();
			const Vector3& lcolor = l.color;
			const Vector3& light_pos = l.position;
			Vector3 to_l = Vector3Subtract(light_pos, shadow_origin);
			float   center_dist = Vector3Length(to_l);
			if (center_dist < 1e-4f) continue;
			Vector3 ldir_c = Vector3Scale(to_l, 1.0f / center_dist);

			// Soft: jitter the sample over the light's disk. Hard: aim at the
			// center (deterministic → noise-free, crisp shadow edge).
			Vector3 sample_pos = light_pos;
			if (enable_soft_shadows) {
				Vector3 u, v;
				orthonormal_basis(ldir_c, u, v);
				const Vector2 at = in_disk(r);
				sample_pos = Vector3Add(light_pos,
					Vector3Add(Vector3Scale(u, at.x * l.radius), Vector3Scale(v, at.y * l.radius)));
			}

			Vector3 lvec = Vector3Subtract(sample_pos, shadow_origin);
			float   ldist = Vector3Length(lvec);
			Vector3 ldir = Vector3Scale(lvec, 1.0f / ldist);
			float   ndotl = std::max(0.0f, Vector3DotProduct(s.n, ldir));
			if (ndotl <= 0.0f) continue;
			const Vector3 f = brdf_eval(s, ldir, light_alpha);
			if (f.x + f.y + f.z <= 0.0f) continue;

			Vector3 vis = shadow_transmittance(shadow_origin, ldir, ldist, bvh);
			float   falloff = 1.0f / std::max(ldist * ldist, 1e-4f);
			// The light's intensity is its irradiance at unit distance times pi:
			// a white Lambert surface facing it at that distance shows it as is.
			float   w = ndotl * l.intensity * falloff * PI;
			add(ShadowSample::Light::Point, light_index, ldir, ldist, ldist, vis,
				{ vis.x * lcolor.x * f.x * w, vis.y * lcolor.y * f.y * w, vis.z * lcolor.z * f.z * w });
		}

		// ---- Directional lights: cone-sample within `angular_radius` for soft shadows ----
		light_index = -1;
		for (const auto& dl : m_GPUDirLights) {
			++light_index;
			const Vector2 r = random.pair();
			const Vector3& lcolor = dl.color;
			Vector3 ldir = enable_soft_shadows ? sample_cone(dl.direction, dl.cos_angular, r) : dl.direction;
			float   ndotl = std::max(0.0f, Vector3DotProduct(s.n, ldir));
			if (ndotl <= 0.0f) continue;
			const Vector3 f = brdf_eval(s, ldir, light_alpha);
			if (f.x + f.y + f.z <= 0.0f) continue;

			Vector3 vis = shadow_transmittance(shadow_origin, ldir, FLT_MAX, bvh);
			const float w = ndotl * dl.intensity * PI;
			add(ShadowSample::Light::Directional, light_index, ldir, FLT_MAX, FLT_MAX, vis,
				{ vis.x * lcolor.x * f.x * w, vis.y * lcolor.y * f.y * w, vis.z * lcolor.z * f.z * w });
		}

		// ---- Emitters: a shadow ray inside the cone each one's bounding sphere fills ----
		// The ray aims at a random direction of that cone (its density is one over
		// the cone's solid angle; with hard shadows, at the centre) and finds the
		// emitter's radiance if it reaches the emitter itself: a cube or a model
		// fills less than its sphere, and the rest of the cone brings no light. A
		// plane's directions are all toward the plane (sample_plane).
		// With multiple importance sampling, each lobe of the BRDF keeps the
		// share of this light that the power heuristic gives the shadow ray over
		// the bounce drawing the same direction, which counts the rest when it
		// hits the emitter; without it, a sharp lobe leaves emitters to the bounce.
		light_index = -1;
		for (const auto& em : m_GPUEmitters) {
			++light_index;
			const Vector2 r = random.pair();
			Vector3 lvec = Vector3Subtract(em.position, shadow_origin);
			float   dist = Vector3Length(lvec);
			if (dist < 1e-4f) continue;
			// Hard: aim at the center (no noise). Soft: aim at a random point, inside the
			// emitter's cone or of the plane, so the penumbra softens as samples accumulate.
			Vector3 ldir = Vector3Scale(lvec, 1.0f / dist);
			float   omega = 0.0f;               // one over the density of that direction
			float   reach = 0.0f, range = 0.0f; // how far the emitter is, at least, and at most
			if (em.half_length > 0.0f) {
				if (!sample_plane(em, lvec, enable_soft_shadows, mis, r, ldir, dist, omega)) continue;
				reach = dist;
				range = enable_soft_shadows ? 1.01f * dist : dist; // but for the rounding, there
			} else {
				// Solid angle subtended by a sphere of radius R seen from `dist`. With hard
				// shadows it's a ball that looks as big as the emitter, and what a surface
				// that faces it gets from it: each direction by its cosine, pi sin2 in all.
				const float r2 = enable_soft_shadows ? em.radius * em.radius : outline(em, lvec) / dist;
				float sin2 = std::min(r2 / (dist * dist), 0.9999f);
				float cos_max = enable_soft_shadows ? std::sqrt(1.0f - sin2) : 1.0f;
				// 1 - cos_max as sin2 / (1 + cos_max): the same, but a small distant
				// emitter keeps its solid angle instead of rounding to none.
				omega = 2.0f * PI * sin2 / (1.0f + cos_max);
				if (enable_soft_shadows) ldir = sample_cone(ldir, cos_max, r);
				// The emitter lies inside its bounding sphere, so it is reached before
				// the sphere's far side if at all. A hard shadow's ray ends at the centre.
				reach = std::max(dist - em.radius, 0.0f);
				range = enable_soft_shadows ? dist + em.radius : dist;
			}
			float   ndotl = std::max(0.0f, Vector3DotProduct(s.n, ldir));
			if (ndotl <= 0.0f) continue;
			float share = 1.0f;
			const Vector3 f = hit_light_brdf(ldir, 1.0f / omega, share);
			if (f.x + f.y + f.z <= 0.0f) continue;

			Vector3 vis = emitter_transmittance(shadow_origin, ldir, range, light_index, &reach, bvh);

			// The radiance over the direction's density: for a cone, times its solid angle.
			float w = ndotl * omega;
			add(ShadowSample::Light::Emitter, light_index, ldir, reach, range, vis,
				{ vis.x * em.emission.x * f.x * w, vis.y * em.emission.y * f.y * w, vis.z * em.emission.z * f.z * w }, share);
		}

		// ---- The sky's map: a shadow ray toward a direction drawn by its light ----
		// Where its light is (a sun) far more often than where it isn't
		// (EnvironmentMap::sample), far away as a directional light: anything
		// opaque on the way hides it, glass tints it. Its light is shared with the
		// bounce that leaves the scene as an emitter's is, by the map's density
		// for that direction. Last, after the emitters, as the GPU takes it (one more
		// of raytracer.comp's emitters: the same random numbers in the same order).
		if (sky) {
			Vector3 ldir{};
			float p_light = 0.0f;
			if (m_EnvMap->sample(random.bits(), m_Environment.rotation, ldir, p_light)) {
				const float ndotl = Vector3DotProduct(s.n, ldir);
				float share = 1.0f;
				const Vector3 f = ndotl > 0.0f ? hit_light_brdf(ldir, p_light, share) : Vector3{};
				if (f.x + f.y + f.z > 0.0f) {
					const Vector3 vis = shadow_transmittance(shadow_origin, ldir, FLT_MAX, bvh);
					const Vector3 sky_light = sky_color(ldir);
					const float w = ndotl / p_light;
					add(ShadowSample::Light::Environment, 0, ldir, FLT_MAX, FLT_MAX, vis,
						{ vis.x * sky_light.x * f.x * w, vis.y * sky_light.y * f.y * w, vis.z * sky_light.z * f.z * w }, share);
				}
			}
		}

		return direct;
	}

	Vector3 RaytracerSystem::debug_sample(DebugView view, const raytrail::raytracing::Ray& ray, raytrail::raytracing::RandomPairs& random,
		const Techniques& tech) {
		using namespace raytrail::raytracing;
		if (view == DebugView::Bounces) {
			int rays = 0;
			trace_ray(ray, 0, random, tech, 0.0f, Vector3{ 1.0f, 1.0f, 1.0f }, nullptr, &rays);
			return { static_cast<float>(std::max(0, rays - 1)), 0.0f, 0.0f };
		}

		// The others look at the camera ray's nearest hit only.
		const Vector3 inv_dir = {
			1.0f / (std::abs(ray.direction.x) > 1e-8f ? ray.direction.x : 1e-8f),
			1.0f / (std::abs(ray.direction.y) > 1e-8f ? ray.direction.y : 1e-8f),
			1.0f / (std::abs(ray.direction.z) > 1e-8f ? ray.direction.z : 1e-8f)
		};
		BvhCost cost;
		const auto hit = tech.bvh ? m_BVH.traverse(ray.origin, ray.direction, inv_dir, FLT_MAX, cost)
			: m_BVH.traverse_all(ray.origin, ray.direction, FLT_MAX, cost);
		if (view == DebugView::BvhCost) return { static_cast<float>(cost.total()), 0.0f, 0.0f };
		if (!hit) return { 0.0f, 0.0f, 0.0f };
		if (view == DebugView::Normals)
			return { hit->normal.x * 0.5f + 0.5f, hit->normal.y * 0.5f + 0.5f, hit->normal.z * 0.5f + 0.5f };
		return hit->base_color;
	}

	Vector3 RaytracerSystem::trace_ray(const raytrail::raytracing::Ray& ray, int depth, raytrail::raytracing::RandomPairs& random,
		const Techniques& tech, float bounce_pdf, Vector3 throughput, raytrail::raytracing::PathRecord* record, int* rays, const Vector3* left_from) {
		using namespace raytrail::raytracing;

		// Hits 0..max_bounces are shaded, as in the GPU loop (bounce <= max_bounces):
		// "Max Bounces = N" means N bounces after the camera ray's hit.
		// Rendering some bounces only (LightByBounce), the path goes no deeper
		// than the last, the light it finds before the first is left out (it
		// is traced all the same: the later bounces start from there), and a
		// bounce fading in or out adds part of its light.
		if (depth > std::min(max_bounces, m_Shown.last)) {
			if (record) record->max_bounces = true;
			return { 0.0f, 0.0f, 0.0f };
		}
		if (rays) ++*rays;
		const float shown = m_Shown.weight(depth); // how much of the light found here the render adds

		// The inspector's vertex for this ray, by index (deeper rays append theirs).
		size_t vi = 0;
		const auto vertex = [&]() -> PathVertex& { return record->vertices[vi]; };
		if (record) {
			vi = record->vertices.size();
			PathVertex v;
			v.ray_origin = ray.origin;
			v.ray_direction = ray.direction;
			v.throughput = throughput;
			record->vertices.push_back(v);
		}

		// Pre-compute 1/dir; guards against exact zeros to avoid inf*0 NaNs.
		Vector3 inv_dir = {
			1.0f / (std::abs(ray.direction.x) > 1e-8f ? ray.direction.x : 1e-8f),
			1.0f / (std::abs(ray.direction.y) > 1e-8f ? ray.direction.y : 1e-8f),
			1.0f / (std::abs(ray.direction.z) > 1e-8f ? ray.direction.z : 1e-8f)
		};

		// ==========================================
		// 1. PRIMARY HIT via BVH
		// ==========================================
		auto hit = tech.bvh ? m_BVH.traverse(ray.origin, ray.direction, inv_dir, FLT_MAX)
			: m_BVH.traverse_all(ray.origin, ray.direction, FLT_MAX);

		if (!hit) {
			// A sky whose map the last surface's light sampling drew a shadow ray
			// from (bounce_pdf as for an emitter): that ray took all of this light
			// (bounce_pdf < 0) or, with multiple importance sampling, a share, and
			// this ray counts the rest, by its density against the map's. The
			// gradient isn't sampled: a ray that finds it counts it all.
			float share = 1.0f;
			if (tech.nee && sky_sampled()) {
				if (bounce_pdf < 0.0f) share = 0.0f;
				else if (bounce_pdf > 0.0f)
					share = mis_weight(bounce_pdf, m_EnvMap->pdf(Vector3Normalize(ray.direction), m_Environment.rotation));
			}
			const Vector3 sky = Vector3Scale(sky_color(ray.direction), share);
			if (record) {
				vertex().hit = PathVertex::Hit::Sky;
				vertex().emitted = sky;
				vertex().counted = share > 0.0f;
				vertex().mis = share;
			}
			return Vector3Scale(sky, shown);
		}

		// Mutable copy: refraction-disabled glass is rewritten to a matte solid.
		HitPayload p = *hit;
		if (!enable_refraction && p.transmission > 0.0f) {
			p.transmission = 0.0f;
			p.roughness = 1.0f;
		}
		const Vector3 shadow_origin = p.leave(ray);
		if (record) {
			PathVertex& v = vertex();
			v.position = p.hit_point;
			v.normal = p.normal;
			v.distance = p.hit_distance;
			v.entity = p.entity;
			v.base_color = p.base_color;
			v.roughness = p.roughness;
			v.metallic = p.metallic;
			v.transmission = p.transmission;
		}

		// ==========================================
		// 2. EMISSION — early out for light sources
		// ==========================================
		// Camera rays and mirror bounces "see" the emitter and show it glowing.
		// After a bounce drawn from the BRDF, the light sampling at that surface
		// aimed a shadow ray at this emitter too, through any glass in between:
		// that ray took all of its light (bounce_pdf < 0), or, with multiple
		// importance sampling, a share; this ray counts the rest, the power
		// heuristic's share for its own density against the shadow ray's, had it
		// been aimed at this point.
		if ((p.emission.x + p.emission.y + p.emission.z) > 0.0f) {
			float share = bounce_pdf < 0.0f ? 0.0f : 1.0f;
			if (bounce_pdf > 0.0f) {
				const auto it = m_EmitterOfEntity.find(p.entity);
				const float p_light = it == m_EmitterOfEntity.end() ? 0.0f
					: emitter_pdf(it->second, left_from ? *left_from : ray.origin,
						Vector3Normalize(left_from ? Vector3Subtract(p.hit_point, *left_from) : ray.direction));
				share = mis_weight(bounce_pdf, p_light);
			}
			const Vector3 e = Vector3Scale(p.emission, share);
			if (record) {
				vertex().hit = PathVertex::Hit::Emitter;
				vertex().emitted = e;
				vertex().counted = share > 0.0f;
				vertex().mis = share;
			}
			return Vector3Scale(e, shown);
		}

		// --- RUSSIAN ROULETTE (Arvo & Kirk 1990, as in PBRT and Mitsuba) ---
		// The path continues with probability equal to the largest channel of its
		// throughput (the weight the light found further along would carry) and
		// the survivors are divided by it, which keeps the estimate unbiased.
		// Paths that can no longer add much light are cut, and the survivors keep
		// a weight of about 1. It starts after the third bounce, as in the GPU
		// loop: cutting earlier saves time but adds more noise than it saves.
		// This vertex's own light counts either way. Not with GI off: the paths
		// left are short mirror and glass chains, and the Lite preset is meant
		// to be noise-free. Nor with the technique off (Techniques).
		// Returns the factor that compensates the survivors, or 0 to stop.
		const auto roulette = [&](const Vector3& next_throughput) {
			if (depth < 3 || !enable_indirect || !tech.roulette) return 1.0f;
			const float p_continue = std::min(1.0f, std::max({ next_throughput.x, next_throughput.y, next_throughput.z }));
			if (p_continue >= 1.0f) return 1.0f;
			return random.pair().x < p_continue ? 1.0f / p_continue : 0.0f;
		};

		// ==========================================
		// 3. GLASS: Fresnel reflection or refraction, no direct light
		// ==========================================
		if (p.transmission > 0.0f) {
			// Beer–Lambert: tint accrues only while traveling INSIDE the glass (a
			// back-face hit means the segment just crossed was interior), so thick
			// tinted glass looks denser than thin. Entry hits add no tint — their
			// energy split is handled by the Fresnel reflect/refract below.
			Vector3 weight = { 1.0f, 1.0f, 1.0f };
			if (!p.front_face) {
				float d = p.hit_distance * p.tint_strength;
				weight.x = std::pow(std::max(p.base_color.x, 0.001f), d);
				weight.y = std::pow(std::max(p.base_color.y, 0.001f), d);
				weight.z = std::pow(std::max(p.base_color.z, 0.001f), d);
			}

			float refraction_ratio = p.front_face ? (1.0f / p.ior) : p.ior;

			Vector3 unit_dir = Vector3Normalize(ray.direction);
			float   cos_theta = std::min(Vector3DotProduct(Vector3Scale(unit_dir, -1.0f), p.normal), 1.0f);
			float   sin_theta = std::sqrt(1.0f - cos_theta * cos_theta);

			bool cannot_refract = refraction_ratio * sin_theta > 1.0f;

			const float chance = cannot_refract ? 1.0f : reflectance(cos_theta, refraction_ratio);
			Vector2 u = random.pair();
			const bool reflected = u.x < chance;
			Vector3 bounce_dir = Vector3Normalize(reflected ? Vector3Reflect(unit_dir, p.normal)
				: refract(unit_dir, p.normal, refraction_ratio));

			if (p.roughness > 0.0f) {
				// Moved to a point drawn evenly on a ball around its end (what is left
				// of the first random number is as random): the unit disk, wrapped
				// around it.
				u.x = std::min(reflected ? u.x / chance : (u.x - chance) / (1.0f - chance), 1.0f);
				const Vector2 d = in_disk(u);
				const float up = 1.0f - u.x, out = 2.0f * std::sqrt(up);
				bounce_dir = Vector3Normalize(Vector3Add(
					bounce_dir, Vector3Scale({ d.x * out, d.y * out, 2.0f * up - 1.0f }, p.roughness)));
			}

			// On the side it goes on by: the surface's own, whatever a model's mixed
			// normal says.
			const float side = Vector3DotProduct(bounce_dir, p.own_normal) < 0.0f ? -p.lift : p.lift;
			const Vector3 bounce_origin = Vector3Add(p.hit_point, Vector3Scale(p.own_normal, side));

			const Vector3 next_throughput = { throughput.x * weight.x, throughput.y * weight.y, throughput.z * weight.z };
			const float survival = roulette(next_throughput);
			if (record) {
				PathVertex& v = vertex();
				v.hit = PathVertex::Hit::Glass;
				v.next = reflected ? PathVertex::Next::Reflect : PathVertex::Next::Refract;
				v.weight = weight;
				v.survival = survival > 0.0f ? 1.0f / survival : 0.0f;
				v.roulette_stop = survival == 0.0f;
			}
			if (survival == 0.0f) return { 0.0f, 0.0f, 0.0f };

			// A shadow ray crosses glass too, so what it took of a light it still
			// took (bounce_pdf); but only this ray finds the light glass reflects.
			Vector3 found = trace_ray({ bounce_origin, bounce_dir }, depth + 1, random, tech, reflected ? 0.0f : bounce_pdf,
				Vector3Scale(next_throughput, survival), record, rays, left_from ? left_from : &ray.origin);
			return { found.x * weight.x * survival, found.y * weight.y * survival, found.z * weight.z * survival };
		}

		// ==========================================
		// 4. OPAQUE: GGX metallic-roughness BRDF
		// ==========================================
		const Shading s = make_shading(p.normal, Vector3Scale(Vector3Normalize(ray.direction), -1.0f),
			p.base_color, p.roughness, p.metallic);

		// Direct light, through the BRDF: a shadow ray toward every light (next
		// event estimation). Without it, the light comes only from what the
		// bounce rays hit. Multiple importance sampling shares an emitter's
		// light between the shadow ray and the bounce: it needs both to sample
		// at random, the shadow ray inside a cone (soft shadows: not at the
		// centre) and the bounce from the BRDF (GI: not the Lite mirror).
		const float p_spec = enable_reflections ? s.p_spec : 0.0f;
		const bool mis = tech.nee && tech.mis && enable_indirect && enable_soft_shadows;
		Vector3 local = tech.nee ? direct_light(s, shadow_origin, random, p_spec, tech.cosine, mis, tech.bvh, sky_sampled(),
			record ? &vertex().shadows : nullptr) : Vector3{ 0.0f, 0.0f, 0.0f };

		// Ambient fill (sky-derived, art-directable) on the diffuse part.
		Vector3 sky_amb = ambient_sky(p.normal);
		const float ambient = m_Environment.ambient;
		local.x += sky_amb.x * ambient * s.diffuse.x;
		local.y += sky_amb.y * ambient * s.diffuse.y;
		local.z += sky_amb.z * ambient * s.diffuse.z;
		if (record) {
			vertex().hit = PathVertex::Hit::Surface;
			vertex().emitted = local;
		}
		local = Vector3Scale(local, shown); // none before the first bounce shown, part of one fading

		// ==========================================
		// 5. BOUNCE (GI + reflections), gated by the feature toggles
		// ==========================================
		// Both on: a direction drawn from the BRDF, the specular lobe through
		// GGX's visible normals or the diffuse one by the cosine. Reflections off:
		// diffuse only. GI off: one mirror reflection, deterministic, so the Lite
		// preset stays noise-free; a blurred reflection can't be traced along one
		// direction, so it fades out with roughness instead. Both off (Flat): no
		// bounce; direct and ambient light still show.
		if (!enable_reflections && !enable_indirect) return local;

		Vector3 bounce_dir, weight;
		bool specular;
		if (!enable_indirect) {
			bounce_dir = Vector3Normalize(Vector3Reflect(ray.direction, p.normal));
			weight = Vector3Scale(s.spec_albedo, 1.0f - std::clamp(p.roughness, 0.0f, 1.0f));
			specular = true;
			if (std::max({ weight.x, weight.y, weight.z }) <= 0.0f) return local;
			if (record) vertex().next = PathVertex::Next::Mirror;
		} else if (!brdf_sample(s, p_spec, random.pair(), bounce_dir, weight, specular, tech.cosine)) {
			if (record) vertex().below_surface = true;
			return local; // drawn below the surface: the path ends
		} else if (record) {
			PathVertex& v = vertex();
			v.next = specular ? PathVertex::Next::Specular : PathVertex::Next::Diffuse;
			v.pdf = brdf_pdf(s, bounce_dir, specular ? 1.0f : 0.0f, tech.cosine);
			v.p_spec = p_spec;
		}

		const Vector3 next_throughput = { throughput.x * weight.x, throughput.y * weight.y, throughput.z * weight.z };
		const float survival = roulette(next_throughput);
		if (record) {
			PathVertex& v = vertex();
			v.weight = weight;
			v.survival = survival > 0.0f ? 1.0f / survival : 0.0f;
			v.roulette_stop = survival == 0.0f;
		}
		if (survival == 0.0f) return local;

		// How an emitter the bounce ray meets counts there (trace_ray's
		// bounce_pdf): with multiple importance sampling, by the density its lobe
		// drew it with; without, in full after a sharp specular bounce, and not
		// at all after any other lobe, whose light sampling already took it.
		// Without light sampling, every emitter a bounce ray meets counts.
		float next_pdf = 0.0f;
		if (mis) {
			next_pdf = std::max(specular ? p_spec * specular_pdf(s, bounce_dir)
				: (1.0f - p_spec) * diffuse_pdf(s, bounce_dir, tech.cosine), FLT_MIN);
		} else if (tech.nee && !(specular && s.sharp)) {
			next_pdf = -1.0f;
		}
		Vector3 found = trace_ray({ shadow_origin, bounce_dir }, depth + 1, random, tech, next_pdf,
			Vector3Scale(next_throughput, survival), record, rays);

		// ==========================================
		// 6. COMBINE
		// ==========================================
		return {
			local.x + found.x * weight.x * survival,
			local.y + found.y * weight.y * survival,
			local.z + found.z * weight.z * survival
		};
	}

	uint64_t RaytracerSystem::scene_content_hash(raytrail::Registry& registry) const {
		// FNV-1a over the raw bytes of every component pool the BVH/flattener read.
		// Hashing whole struct arrays (rather than enumerating fields) is correct by
		// construction: any change to any field — position, material, light, or the
		// SET of entities (the sparse-set reorders on add/remove) — changes the hash.
		// A stale pointer in Transform's `children` vector can only cause a spurious
		// rebuild, never a missed one, so it's safe. Cheap: these are small structs,
		// not the model triangle soup (that lives in the asset cache, keyed by model).
		uint64_t h = 1469598103934665603ull; // FNV offset basis
		auto fold = [&h](const void* data, size_t bytes) {
			const unsigned char* p = static_cast<const unsigned char*>(data);
			for (size_t i = 0; i < bytes; ++i) { h ^= p[i]; h *= 1099511628211ull; }
			};
		// view<T>() iterates the T pool in its native (entity_map) order, so folding
		// each entity id + component struct is equivalent to the old whole-array
		// hash: still sensitive to any field change, the entity set, and reordering.
		auto hash_pool = [&](auto view) {
			size_t n = 0;
			for (auto [e, comp] : view) {
				fold(&e, sizeof(e));
				fold(&comp, sizeof(comp));
				++n;
			}
			fold(&n, sizeof(n));
			};
		using namespace raytrail::components;
		hash_pool(registry.view<TransformComponent>());
		hash_pool(registry.view<Shape3DComponent>());
		hash_pool(registry.view<Model3DComponent>());
		hash_pool(registry.view<MaterialComponent>());
		hash_pool(registry.view<LightComponent>());
		hash_pool(registry.view<DirectionalLightComponent>());
		return h;
	}

	void RaytracerSystem::rebuild_model_geometry(raytrail::Registry& registry) {
		// The models the scene uses, as (handle, BVH address) — the address
		// catches a model that was unloaded and loaded again under the same
		// handle. Sorted, so a top-level rebuild that only reorders the
		// entities doesn't count as a change.
		std::vector<std::pair<uint32_t, const void*>> models;
		for (auto [e, model] : registry.view<raytrail::components::Model3DComponent>()) {
			(void)e;
			const auto* blas = raytrail::assets::internal_get_model_bvh(model.model);
			if (!blas || blas->m_nodes.empty()) continue;
			models.push_back({ model.model.handle, blas });
		}
		// One entry per handle (the asset cache holds one model per handle).
		std::sort(models.begin(), models.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		models.erase(std::unique(models.begin(), models.end()), models.end());
		if (models == m_BlasModels) return;

		// Each model's BVH nodes and triangles, once, with its node and
		// triangle indices shifted to where it lands in the shared arrays.
		m_GPUBlasNodes.clear();
		m_GPUTriangles.clear();
		m_BlasRoots.clear();
		m_ModelOutlines.clear();
		for (const auto& [handle, ptr] : models) {
			const auto* blas = static_cast<const raytrail::raytracing::TriangleBVH*>(ptr);
			const int root = static_cast<int>(m_GPUBlasNodes.size());
			const uint32_t triangle_offset = static_cast<uint32_t>(m_GPUTriangles.size());
			m_BlasRoots[handle] = root;

			for (const auto& b_node : blas->m_nodes) {
				raytrail::render::gpu::GPUNode gb_node;
				gb_node.bounds_min = b_node.bounds.min;
				gb_node.bounds_max = b_node.bounds.max;
				gb_node.count = b_node.triangle_count;
				gb_node.left_child = b_node.is_leaf()
					? b_node.first_triangle + triangle_offset           // into the shared triangle array
					: b_node.left_child + static_cast<uint32_t>(root);  // into the shared node array
				m_GPUBlasNodes.push_back(gb_node);
			}
			for (uint32_t j = 0; j < blas->m_triangle_indices.size(); ++j) {
				const auto& tri = blas->m_triangles[blas->m_triangle_indices[j]];
				raytrail::render::gpu::GPUTriangle g_tri;
				g_tri.v0 = tri.v0; g_tri.v1 = tri.v1; g_tri.v2 = tri.v2;
				g_tri.n0 = tri.n0; g_tri.n1 = tri.n1; g_tri.n2 = tri.n2;
				m_GPUTriangles.push_back(g_tri);
			}
		}
		m_BlasModels = std::move(models);
		m_BlasDirty = true;
	}

	void RaytracerSystem::flatten_scene(raytrail::Registry& registry) {
		// The scene's sky comes with it.
		take_environment(registry);

		m_GPUNodes.clear();
		m_GPUMaterials.clear();
		m_GPUPrimitives.clear();
		m_GPUEmitters.clear();
		m_EmitterEntities.clear();
		m_EmitterOfEntity.clear();

		// Model geometry stays as it is unless the set of models changed.
		rebuild_model_geometry(registry);

		if (m_BVH.m_nodes.empty()) return;

		// ========================================================
		// 1. FLATTEN THE TOP-LEVEL BVH (TLAS)
		// ========================================================
		for (const auto& cpu_node : m_BVH.m_nodes) {
			raytrail::render::gpu::GPUNode gpu_node;
			gpu_node.bounds_min = cpu_node.bounds.min;
			gpu_node.bounds_max = cpu_node.bounds.max;
			gpu_node.count = cpu_node.triangle_count;

			if (cpu_node.is_leaf()) {
				// Point directly to where the primitive will be in m_GPUPrimitives
				gpu_node.left_child = cpu_node.first_triangle_index;
			} else {
				gpu_node.left_child = cpu_node.left_child; // Point to next TLAS node
			}
			m_GPUNodes.push_back(gpu_node);
		}

		// ========================================================
		// 2. FLATTEN PRIMITIVES & MATERIALS (Sorted Order)
		// ========================================================
		for (uint32_t i = 0; i < m_BVH.m_prim_indices.size(); ++i) {
			uint32_t original_prim_idx = m_BVH.m_prim_indices[i];
			const auto& cpu_prim = m_BVH.m_prims[original_prim_idx];
			raytrail::entity::entity_id e = cpu_prim.entity;

			raytrail::render::gpu::GPUPrimitive gpu_prim{};
			gpu_prim.blas_root_index = -1; // Default to no BLAS

			auto* t = registry.try_get_component<raytrail::components::TransformComponent>(e);
			auto* shape = registry.try_get_component<raytrail::components::Shape3DComponent>(e);
			auto* model = registry.try_get_component<raytrail::components::Model3DComponent>(e);
			auto* mat = registry.try_get_component<raytrail::components::MaterialComponent>(e);

			// --- Setup Matrices ---
			if (t) {
				gpu_prim.inverse_model = MatrixInvert(t->model_matrix);
				gpu_prim.normal_matrix = MatrixTranspose(gpu_prim.inverse_model);
			}

			// --- Setup Material ---
			// One each, in the primitive's own place: raytracer.comp finds a hit's
			// primitive by its material.
			raytrail::render::gpu::GPUMaterial gpu_mat{};
			if (mat) {
				gpu_mat.base_color = raytrail::raytracing::to_linear(mat->albedo);
				gpu_mat.roughness = mat->roughness;
				gpu_mat.metallic = mat->metallic;
				gpu_mat.emission = mat->emission_power;
				gpu_mat.transmission = mat->transmission;
				gpu_mat.ior = mat->ior;
				gpu_mat.tint_strength = mat->tint_strength;
			} else {
				raytrail::Color base_col = shape ? shape->color : (model ? model->tint : raytrail::Color::white);
				gpu_mat.base_color = raytrail::raytracing::to_linear(base_col);
				gpu_mat.roughness = 1.0f;
				gpu_mat.metallic = 0.0f;
				gpu_mat.emission = 0.0f;
				gpu_mat.transmission = 0.0f;
				gpu_mat.ior = 1.0f;
				gpu_mat.tint_strength = 1.0f;
			}
			gpu_prim.material_index = static_cast<int>(m_GPUMaterials.size());
			m_GPUMaterials.push_back(gpu_mat);

			// --- Collect emissive area lights (for Next Event Estimation) ---
			// Any object with a non-zero emission becomes a light that shadow rays aim
			// at, so it can illuminate the rest of the scene. (Not a plane with no area,
			// which no ray can hit.)
			if (gpu_mat.emission > 0.0f && t) {
				const bool is_plane = shape && shape->type == raytrail::components::Shape3DComponent::Plane;
				raytrail::render::gpu::GPUEmitter em{};
				const auto& box = cpu_prim.aabb;
				em.position = box.centroid();

				if (shape && shape->type == raytrail::components::Shape3DComponent::Sphere) {
					// Exact radius from the world box (the sphere's own scale would
					// miss a parent's); for an ellipsoid, its largest semi-axis.
					em.radius = 0.5f * std::max({ box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z });
				} else {
					// Cube / Model: bounding-sphere radius = half the AABB diagonal.
					Vector3 d = Vector3Subtract(box.max, box.min);
					em.radius = 0.5f * Vector3Length(d);
				}
				if (is_plane) {
					set_plane_axes(em, t->model_matrix);
				} else if (shape) {
					const bool ball = shape->type == raytrail::components::Shape3DComponent::Sphere;
					const float side = ball ? 1.0f : 4.0f / PI;
					set_outline(em, t->model_matrix, { side, side, side, ball ? 0.0f : 1.0f }, { 1.0f, 1.0f, 1.0f });
				} else if (model && cpu_prim.blas) {
					const auto [measured, first] = m_ModelOutlines.try_emplace(model->model.handle);
					if (first) measured->second = raytrail::raytracing::measure_outline(*cpu_prim.blas);
					const auto& bounds = cpu_prim.blas->local_bounds;
					set_outline(em, t->model_matrix, measured->second, Vector3Scale(Vector3Subtract(bounds.max, bounds.min), 0.5f));
				}

				if (!is_plane || em.half_width > 0.0f) {
					// Le = linear base color * emission power (already in gpu_mat).
					em.emission = {
						gpu_mat.base_color.x * gpu_mat.emission,
						gpu_mat.base_color.y * gpu_mat.emission,
						gpu_mat.base_color.z * gpu_mat.emission
					};
					// Linked both ways: the shadow ray must reach the emitter's own
					// surface, and a bounce ray that hits it finds its cone, or its plane,
					// for the multiple importance sampling weight (floats: exact to 2^24).
					const int index = static_cast<int>(m_GPUEmitters.size());
					em.material = static_cast<float>(gpu_prim.material_index);
					m_GPUMaterials[gpu_prim.material_index].emitter = static_cast<float>(index + 1);
					m_EmitterEntities.push_back(e);
					m_EmitterOfEntity[e] = index;
					m_GPUEmitters.push_back(em);
				}
			}

			// --- Setup Types & Models (BLAS) ---
			if (shape) {
				if (shape->type == raytrail::components::Shape3DComponent::Sphere) gpu_prim.type = 0;
				else if (shape->type == raytrail::components::Shape3DComponent::Plane) gpu_prim.type = 1;
				else if (shape->type == raytrail::components::Shape3DComponent::Cube) gpu_prim.type = 2;
			} else if (model) {
				// A model points at its geometry in the shared model buffers
				// (rebuild_model_geometry); entities using the same model share it.
				gpu_prim.type = 3;
				if (auto it = m_BlasRoots.find(model->model.handle); it != m_BlasRoots.end())
					gpu_prim.blas_root_index = it->second;
			}

			m_GPUPrimitives.push_back(gpu_prim);
		}

		// ========================================================
		// 3. FLATTEN LIGHTS
		// ========================================================
		m_GPUPointLights.clear();
		m_GPUDirLights.clear();

		// A light switched off isn't in the lists: no shadow ray goes its way, and
		// the Path Inspector doesn't list it.
		for (auto [e, l] : registry.view<raytrail::components::LightComponent>()) {
			if (!l.enabled) continue;
			auto* lt = registry.try_get_component<raytrail::components::TransformComponent>(e);
			if (!lt) continue;
			raytrail::render::gpu::GPUPointLight gl{};
			gl.position = lt->world_position(); // a child light follows its parent
			gl.radius = l.radius;
			gl.color = raytrail::raytracing::to_linear(l.color);
			gl.intensity = l.intensity;
			m_GPUPointLights.push_back(gl);
		}

		for (auto [e, dl] : registry.view<raytrail::components::DirectionalLightComponent>()) {
			if (!dl.enabled) continue;
			auto* lt = registry.try_get_component<raytrail::components::TransformComponent>(e);
			if (!lt) continue;
			// The way the entity faces, all its angles in: with only pitch and yaw,
			// a light turned to (180, 44, 180), the same as (0, 136, 0), shone the
			// wrong way.
			const Vector3 fwd = lt->world_forward();
			raytrail::render::gpu::GPUDirLight gd{};
			gd.direction = { -fwd.x, -fwd.y, -fwd.z }; // TOWARD the light
			gd.cos_angular = std::cos(dl.angular_radius * DEG2RAD);
			gd.color = raytrail::raytracing::to_linear(dl.color);
			gd.intensity = dl.intensity;
			m_GPUDirLights.push_back(gd);
		}

		// Flattening runs every frame in RT Play (and on every edit in Render
		// mode) — only log when the scene's shape actually changed, or the
		// console becomes an unreadable loop of identical lines.
		std::string summary = std::to_string(m_GPUNodes.size()) + " + " + std::to_string(m_GPUBlasNodes.size()) + " (model) Nodes, " +
			std::to_string(m_GPUTriangles.size()) + " Triangles, " +
			std::to_string(m_GPUPrimitives.size()) + " Prims, " +
			std::to_string(m_GPUPointLights.size()) + " PointLights, " +
			std::to_string(m_GPUDirLights.size()) + " DirLights, " +
			std::to_string(m_GPUEmitters.size()) + " Emitters.";
		if (summary != m_LastFlattenSummary) {
			m_LastFlattenSummary = summary;
			raytrail::logger::info("GPU Buffers Flattened: " + summary);
		}
	}

	// Uploads `bytes` from `data` into an SSBO, updating it in place when the data
	// fits the current allocation and only reallocating (free + alloc) when it must
	// grow. The shader bounds every read by the uploaded counts / node indices, so
	// stale bytes past the used prefix in an over-sized buffer are never touched.
	static void upload_ssbo(unsigned int& ssbo, unsigned int& cap, const void* data, unsigned int bytes) {
		if (bytes == 0) bytes = 1; // SSBOs must be non-zero sized
		if (ssbo == 0 || bytes > cap) {
			if (ssbo != 0) rlUnloadShaderBuffer(ssbo);
			ssbo = rlLoadShaderBuffer(bytes, data, RL_DYNAMIC_DRAW);
			cap = bytes;
		} else {
			rlUpdateShaderBuffer(ssbo, data, bytes, 0);
		}
	}

	void RaytracerSystem::upload_to_gpu() {
		using namespace raytrail::render::gpu;

		// Empty pools still need a 1-element buffer (a bound SSBO can't be zero
		// sized); the matching count uniform keeps the shader from reading it.
		GPUNode      dn{}; GPUTriangle dt{}; GPUMaterial dm{};
		GPUPrimitive dp{}; GPUPointLight dpl{}; GPUDirLight ddl{}; GPUEmitter de{};

		auto up = [](unsigned int& ssbo, unsigned int& cap, const auto& vec, const void* dummy, unsigned int dummy_size) {
			if (vec.empty()) upload_ssbo(ssbo, cap, dummy, dummy_size);
			else upload_ssbo(ssbo, cap, vec.data(), static_cast<unsigned int>(vec.size() * sizeof(vec[0])));
			};

		up(m_ssboNodes, m_capNodes, m_GPUNodes, &dn, sizeof(dn));
		// Model geometry: only when the set of models changed (or the buffers
		// were freed) — it is most of the data, and it doesn't move.
		if (m_BlasDirty || m_ssboBlasNodes == 0 || m_ssboTriangles == 0) {
			up(m_ssboBlasNodes, m_capBlasNodes, m_GPUBlasNodes, &dn, sizeof(dn));
			up(m_ssboTriangles, m_capTriangles, m_GPUTriangles, &dt, sizeof(dt));
			m_BlasDirty = false;
		}
		up(m_ssboMaterials, m_capMaterials, m_GPUMaterials, &dm, sizeof(dm));
		up(m_ssboPrimitives, m_capPrimitives, m_GPUPrimitives, &dp, sizeof(dp));
		up(m_ssboPointLights, m_capPointLights, m_GPUPointLights, &dpl, sizeof(dpl));
		up(m_ssboDirLights, m_capDirLights, m_GPUDirLights, &ddl, sizeof(ddl));
		up(m_ssboEmitters, m_capEmitters, m_GPUEmitters, &de, sizeof(de));
	}

	void RaytracerSystem::trace_on_gpu(Kernel kind, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform,
		const GuideSamples& guides) {

		// Each side of the image renders with the build of the kernel its view
		// and its techniques need (on_update made sure they exist): the image's
		// (the image, or some of its bounces) or the view's debug build, with
		// the BVH or without it. Uniforms belong to a program, so each build a
		// frame uses gets them all.
		const bool debug = !shows_light(debug_view);

		// The camera (locations cached once at shader load — see
		// cache_gpu_uniform_locations; this runs every frame in RT Play).
		float fov_scale = std::tan((camera.fov * 0.5f) * DEG2RAD);
		Vector3 eye = cam_transform.world_position(); // child cameras: world, not local
		Vector3 fwd = Vector3Normalize(Vector3Subtract({ camera.target.x, camera.target.y, camera.target.z }, eye));
		Vector3 up = Vector3Normalize({ camera.up.x, camera.up.y, camera.up.z });
		Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, up));
		Vector3 true_up = Vector3CrossProduct(right, fwd);
		// Keep the GPU in sync with the CPU / UI setting. Rendering some bounces
		// only, the paths go no deeper than the last one shown, the light found
		// before the first is left out, and a bounce fading in or out adds part
		// of its light.
		const ShownBounces shown = shown_bounces();
		int max_b = shown.last;
		// The shader hashes this into each pixel's seed; the salt shifts the streams. (The
		// guides count from the accumulation's first sample.)
		const uint32_t seed_frame = m_TotalFramesRendered + seed_salt * 1000003u, first_frame = seed_frame - static_cast<uint32_t>(m_FrameCount - 1);
		const int guide_samples[4] = { guides.first, guides.own, guides.first_extra, guides.extras }, guide_enough = guides.enough ? 1 : 0;
		const float noise = std::max(noise_max, 1e-6f);
		const int view = static_cast<int>(debug_view);
		const float scale = debug_scale();
		int num_point = (int)m_GPUPointLights.size();
		int num_dir = (int)m_GPUDirLights.size();
		int num_emit = (int)m_GPUEmitters.size();
		int num_prims = (int)m_GPUPrimitives.size();
		// Feature toggles (int 0/1) — must match the CPU integrator exactly.
		int soft = enable_soft_shadows ? 1 : 0;
		int refl = enable_reflections ? 1 : 0;
		int refr = enable_refraction ? 1 : 0;
		int indir = enable_indirect ? 1 : 0;
		// The specular albedo table, on a texture unit nothing else uses (the
		// rasterizer keeps its shadow map on 10 and its own table on 11), and the
		// sky's map on the next.
		const int lut_unit = 12;
		const int env_unit = 13;
		// The sky's map as the GPU samples it (its builds do), and its importance
		// sampling, made the first time it renders with them; next event
		// estimation samples the map when it has both (and light: sky_sampled).
		const int sampling_unit = 14;
		if (m_EnvMap && m_EnvMapTexture == 0) m_EnvMapTexture = raytrail::render::create_environment_texture(*m_EnvMap);
		if (m_EnvMap && m_EnvSamplingTexture == 0 && m_EnvMap->can_sample())
			m_EnvSamplingTexture = raytrail::render::create_environment_sampling_texture(*m_EnvMap);
		const float env_turn = m_Environment.rotation / 360.0f;
		const Vector3 env_average = m_EnvMap ? m_EnvMap->average : Vector3{};
		const int env_size[2] = { m_EnvMap ? m_EnvMap->width : 1, m_EnvMap ? m_EnvMap->height : 1 };
		const int env_sampled = sky_sampled() && m_EnvSamplingTexture != 0 ? 1 : 0;

		// The scene's buffers (binding numbers must match the shader; GL 4.3
		// guarantees only 8 SSBO bindings, 0-7: the model BVHs take 0), the
		// output texture the kernel writes and the float running sum it
		// tonemaps from, and the table: bound once for every build.
		rlBindShaderBuffer(m_ssboBlasNodes, 0);  // model BVHs
		rlBindShaderBuffer(m_ssboNodes, 1);      // top-level BVH
		rlBindShaderBuffer(m_ssboTriangles, 2);
		rlBindShaderBuffer(m_ssboMaterials, 3);
		rlBindShaderBuffer(m_ssboPrimitives, 4);
		rlBindShaderBuffer(m_ssboPointLights, 5);
		rlBindShaderBuffer(m_ssboDirLights, 6);
		rlBindShaderBuffer(m_ssboEmitters, 7);
		if (kind == Kernel::Guides) {
			m_Filter.bind_guides(); // the sums it adds to, instead of those two
		} else {
			rlBindImageTexture(m_OutputTexture.id, 0, m_OutputTexture.format, false);
			rlBindImageTexture(m_AccumTextureId, 1, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, false);
		}
		rlActiveTextureSlot(lut_unit);
		rlEnableTexture(m_SpecularLutTexture);
		// (Without a map, raylib's white texel: no build that runs then samples it.)
		rlActiveTextureSlot(env_unit);
		rlEnableTexture(m_EnvMapTexture != 0 ? m_EnvMapTexture : rlGetTextureIdDefault());
		rlActiveTextureSlot(sampling_unit);
		rlEnableTexture(m_EnvSamplingTexture != 0 ? m_EnvSamplingTexture : rlGetTextureIdDefault());
		rlActiveTextureSlot(0);

		// A build, enabled with every uniform the frame gives it (one a build
		// doesn't have is at -1, which GL ignores).
		const auto use = [&](const GpuUniformLocs& loc) {
			if (debug) {
				rlSetUniform(loc.debug_view, &view, RL_SHADER_UNIFORM_INT, 1);
				rlSetUniform(loc.debug_scale, &scale, RL_SHADER_UNIFORM_FLOAT, 1);
			}
			// The image's and the Noise build's.
			rlSetUniform(loc.first_bounce, &shown.first, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.first_weight, &shown.first_weight, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.last_weight, &shown.last_weight, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.noise_scale, &noise, RL_SHADER_UNIFORM_FLOAT, 1);
			// The guides'.
			rlSetUniform(loc.first_frame, &first_frame, RL_SHADER_UNIFORM_UINT, 1);
			rlSetUniform(loc.guide_samples, guide_samples, RL_SHADER_UNIFORM_IVEC4, 1);
			rlSetUniform(loc.guide_enough, &guide_enough, RL_SHADER_UNIFORM_INT, 1);

			rlSetUniform(loc.cam_pos, &eye, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.cam_fwd, &fwd, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.cam_up, &true_up, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.cam_right, &right, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.cam_fov_scale, &fov_scale, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.frame_count, &m_FrameCount, RL_SHADER_UNIFORM_UINT, 1);
			rlSetUniform(loc.total_frames, &seed_frame, RL_SHADER_UNIFORM_UINT, 1);
			rlSetUniform(loc.max_bounces, &max_b, RL_SHADER_UNIFORM_INT, 1);

			rlSetUniform(loc.num_point_lights, &num_point, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.num_dir_lights, &num_dir, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.num_emitters, &num_emit, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.num_primitives, &num_prims, RL_SHADER_UNIFORM_INT, 1); // the builds without the BVH

			// The scene's sky (gradient + ambient fill) — match the CPU path.
			rlSetUniform(loc.ambient_strength, &m_Environment.ambient, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.sky_horizon, &m_Environment.horizon, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.sky_zenith, &m_Environment.zenith, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.sky_intensity, &m_Environment.intensity, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.env_map, &env_unit, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.env_turn, &env_turn, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.env_average, &env_average, RL_SHADER_UNIFORM_VEC3, 1);
			rlSetUniform(loc.env_sampling, &sampling_unit, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.env_size, env_size, RL_SHADER_UNIFORM_IVEC2, 1);
			rlSetUniform(loc.env_sampled, &env_sampled, RL_SHADER_UNIFORM_INT, 1);

			// Camera / lens uniforms (tonemap exposure + depth of field).
			rlSetUniform(loc.exposure, &exposure, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.aperture, &aperture, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.focus_distance, &focus_distance, RL_SHADER_UNIFORM_FLOAT, 1);
			rlSetUniform(loc.firefly_clamp, &firefly_clamp, RL_SHADER_UNIFORM_FLOAT, 1);

			rlSetUniform(loc.soft_shadows, &soft, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.enable_reflections, &refl, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.enable_refraction, &refr, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.enable_indirect, &indir, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc.specular_albedo_lut, &lut_unit, RL_SHADER_UNIFORM_INT, 1);
		};

		// DISPATCH — in horizontal row bands, never one giant dispatch.
		// A single full-image dispatch at export resolutions (with high bounce
		// counts) can run longer than the OS GPU watchdog allows (~2s on
		// Windows/TDR); the driver then resets and the GL context dies, which
		// kills the app. Banding keeps each dispatch short and preemptible.
		// The per-dispatch pixel budget shrinks as bounces rise, since the
		// per-pixel cost scales with them. Viewport-sized images still fit in
		// a single dispatch, so the interactive path is unchanged.
		//
		// A split screen (Compare) renders each side in dispatches of its own,
		// over its columns, with its techniques: the kernel reads them as a
		// uniform (see raytracer.comp), and a side without the BVH with that
		// build. Without one, one side: the whole image.
		// (A sample's guide takes no longer than a bounce.)
		const int budget_px = 2'000'000 / std::max(1, kind == Kernel::Guides ? guides.own + guides.extras : max_bounces);
		int band_rows = std::max(1, budget_px / std::max(1, m_Width));
		band_rows = std::max(8, (band_rows / 8) * 8); // align to the 8x8 workgroup

		const int right_from = compare_column(m_Width);
		const struct { int from, to; Techniques tech; } sides[2] = {
			{ 0, right_from, techniques }, { right_from, m_Width, compared_techniques() } };
		unsigned int enabled = 0;
		const GpuUniformLocs* loc = nullptr;
		for (const auto& side : sides) {
			if (side.to <= side.from) continue;
			const Build& build = build_of(kind, side.tech.bvh, m_EnvMap != nullptr);
			if (build.program.id() == 0) continue; // (on_update checked; never, then)
			if (build.program.id() != enabled) {
				enabled = build.program.id();
				rlEnableShader(enabled);
				loc = &build.loc;
				use(*loc);
			}
			const int bits = side.tech.bits();
			rlSetUniform(loc->techniques, &bits, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc->column_offset, &side.from, RL_SHADER_UNIFORM_INT, 1);
			rlSetUniform(loc->column_end, &side.to, RL_SHADER_UNIFORM_INT, 1);
			const unsigned int group_x = (unsigned int)std::ceil((side.to - side.from) / 8.0f);
			for (int y = 0; y < m_Height; y += band_rows) {
				int rows = std::min(band_rows, m_Height - y);
				rlSetUniform(loc->row_offset, &y, RL_SHADER_UNIFORM_INT, 1);
				rlComputeShaderDispatch(group_x, (unsigned int)std::ceil(rows / 8.0f), 1);
			}
		}
		raytrail::render::image_writes_barrier();

		rlDisableShader();
	}

} // namespace raytrail::systems