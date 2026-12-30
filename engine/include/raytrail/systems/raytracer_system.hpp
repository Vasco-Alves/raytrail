#pragma once

#include <raylib.h>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/render/bvh.hpp>
#include <raytrail/render/bvh_walk.hpp>
#include <raytrail/render/compute_program.hpp>
#include <raytrail/render/environment_map.hpp>
#include <raytrail/render/gpu_timer.hpp>
#include <raytrail/render/gpu_types.hpp>
#include <raytrail/render/noise_filter.hpp>
#include <raytrail/render/path_record.hpp>
#include <raytrail/scene/environment.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace raytrail::systems {

	enum class RenderBackend { CPU, GPU };

	// One-click feature bundles. Each is a shortcut for a combination of the
	// four feature toggles below. The key insight: every noise source in a path
	// tracer is a *random* sample, so turning the stochastic features off
	// (soft shadows, indirect/GI) gives a noise-free image AND a faster one.
	//   Full — everything (reference quality, needs accumulation to converge)
	//   Lite — no GI, hard shadows; keeps (deterministic) mirrors + sharp glass.
	//          Noise-free at 1 sample, still has the "ray-traced" look.
	//   Flat — direct light + hard shadows only. Fastest, flattest, zero noise.
	enum class RenderQualityPreset { Full, Lite, Flat };

	// What the Render view shows: the path-traced image, or one of the debug
	// views that show what the tracer works with and how hard it works.
	//   Normals — the direction the surface the camera ray hits faces, as a
	//             colour (x, y, z → red, green, blue; 0.5 is zero)
	//   Albedo  — that surface's base colour, without any light
	//   BvhCost — the camera ray's BVH work: the nodes it enters plus the shapes
	//             and triangles it tests (BvhCost in bvh.hpp), on the heat scale
	//   Bounces — how many rays each path traces after the camera ray, on the
	//             heat scale up to Max Bounces
	// Each accumulates over samples like the image (which smooths its edges)
	// and shows black where the camera ray hits nothing. The values match
	// raytracer.comp's DEBUG_ constants.
	//   LightByBounce — the image, made of the light some bounces bring back
	//             only (see light_bounce); rendered by the image's kernel
	enum class DebugView { Image = 0, Normals = 1, Albedo = 2, BvhCost = 3, Bounces = 4, LightByBounce = 5, Noise = 6 };

	class RaytracerSystem {
	public:
		RaytracerSystem();
		~RaytracerSystem();

		void on_start(int width, int height);
		void on_update(raytrail::Registry& registry, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);
		void on_stop();

		// Renders one real-time game frame: rebuilds the scene structures (things
		// moved since last frame), then accumulates play_samples_per_frame paths
		// per pixel from the given camera. Call once per frame while a game is
		// running; get_texture() holds the finished frame afterwards.
		void render_realtime_frame(raytrail::Registry& registry, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);

		// Recreates the output texture at a new resolution without reloading
		// the compute shader or rebuilding SSBOs. Use this for all resize events.
		void resize(int width, int height);

		Texture2D* get_texture() { return &m_OutputTexture; }
		// It holds a rendered image: not from on_start to the first sample, nor
		// while the sample asked for waits for its shader (compiling).
		bool       has_image() const { return m_HasImage; }
		// The GPU backend can render: it has its shader's source (and OpenGL 4.3,
		// which the window needs). When it can't, or the build of the shader a view
		// needs fails, on_update renders on the CPU whatever current_backend says.
		bool       gpu_ready() const { return !m_KernelSource.empty(); }
		// The GPU renders with one of several builds of its shader (m_Builds), each
		// compiled the first time on_update needs it. The driver keeps what it
		// compiles, but a build it has never seen can take it a second or more. Off,
		// on_update waits for it: a test, a tool. On, it comes back at once without
		// rendering, and compiling() is true until the build is ready: for a host
		// that goes on drawing meanwhile (see ComputeProgram).
		bool       compile_in_background = false;
		bool       compiling() const { return m_Compiling; }
		// The build `view` renders with through the BVH or not, with a sky that
		// has a map or not, is compiled.
		bool       gpu_build_ready(DebugView view, bool bvh, bool map) const { return build_of(kernel_of(view), bvh, map).program.id() != 0; }
		// Returns false (and logs an error) when the file can't be written.
		bool       export_to_png(const std::string& filepath);

		// Sets focus_distance from the nearest scene hit along a ray (click-to-focus).
		// Returns true if something was hit. Requires the BVH (built in render mode).
		bool focus_on_ray(raytrail::Registry& registry, const Vector3& origin, const Vector3& dir);

		// The path inspector: re-traces sample `sample` of pixel (x, y) of a
		// width x height image on the CPU and records every step of its path
		// (where each ray lands, what the surface does with it, each light sample
		// and its shadow ray, what each vertex adds to the pixel). The GPU backend
		// follows the same algorithm with its own random numbers, so this is a
		// path the image is made of, not necessarily one of the exact samples on
		// screen. Uses the scene as last built (reset_accumulation,
		// render_realtime_frame or prepare_cpu_scene); changes nothing.
		raytrail::raytracing::PathRecord inspect_pixel(const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, int x, int y, int width, int height, int sample = 0);

		// The path inspector at a point: re-traces sample `sample` of a path
		// along a fixed ray, recorded as inspect_pixel records it. Every sample
		// follows the ray to the same point and they part at its bounce, so
		// they are a fan of paths leaving the point, and their mean is the
		// Monte Carlo estimate of the light it sends back along the ray.
		// Bounces and the Russian roulette count from the point; the ray's
		// direction needn't be unit length. `compared`: with the techniques of
		// the compared side of the image (see Compare), not the others'. Uses
		// the scene as last built; changes nothing.
		raytrail::raytracing::PathRecord inspect_ray(const raytrail::raytracing::Ray& ray, int sample = 0, bool compared = false);

		// The BVH walk of a ray (bvh_walk.hpp): how the BVH finds what it hits,
		// node by node, recorded as the tracer's own query runs. Nearest: the
		// nearest hit within max_t, as camera and bounce rays look for it (and
		// the shadow rays aimed at emitters, with their range); Any: any opaque
		// hit, as the shadow rays of point and directional lights look. The
		// ray's direction needn't be unit length. Uses the scene as last built;
		// changes nothing.
		raytrail::raytracing::BvhWalk walk_bvh(const raytrail::raytracing::Ray& ray, float max_t,
			raytrail::raytracing::BvhWalk::Query query) const;

		// What the debug views show at pixel (x, y) of a width x height image,
		// in numbers: the editor's readout under the mouse, and the tests. The
		// camera ray of the pixel's first sample (as a fresh accumulation takes
		// it): what it hits and what finding it cost. And the mean bounces of
		// the pixel's first `paths` samples (0: none traced, a single cheap BVH
		// query in all). Traced on the CPU (the GPU counts
		// the same BVH work and follows the same algorithm), from the scene as
		// last built; changes nothing.
		struct PixelProbe {
			bool    hit = false;      // the camera ray hits a surface
			uint32_t entity = 0;      // which one
			float   distance = 0.0f;
			Vector3 normal{};         // its normal, facing the camera (Normals)
			Vector3 base_color{};     // its base colour, linear (Albedo)
			raytrail::raytracing::BvhCost cost{}; // the camera ray's BVH work (BVH Cost)
			float   bounces = 0.0f;   // mean bounces after the camera ray (Bounces)
			float   mean = 0.0f;      // the luminance of the image's light those paths bring, on average (Noise)
			float   sigma = 0.0f;     // and one path's spread around it, its standard deviation
			int     paths = 0;        // over this many paths
		};
		PixelProbe probe_pixel(const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, int x, int y, int width, int height, int paths = 32);

		// Sample `sample` of pixel (x, y) as a fresh accumulation of the image
		// takes it (inspect_pixel's path), of the light the current view adds
		// (with LightByBounce, the bounces it shows), after the firefly clamp.
		// On the CPU, from the scene as last built; changes nothing.
		Vector3 sample_pixel(const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, int x, int y, int width, int height, int sample = 0);

		// Builds what the CPU tracer reads (the BVH, the flattened lights, the
		// environment) without touching the GPU: for tests and tools that trace
		// on the CPU.
		void prepare_cpu_scene(raytrail::Registry& registry);

		// Pass the registry so the BVH can be rebuilt whenever the scene changes.
		// Passing nullptr just resets the frame counter without a rebuild
		// (useful for the non-accumulation real-time noisy mode).
		void reset_accumulation(raytrail::Registry* registry = nullptr);

		// Samples per pixel accumulated so far. m_FrameCount is the 1-based index
		// of the NEXT sample (it drives the Halton jitter and the running average),
		// so it runs one ahead of the samples actually in the image.
		int  get_sample_count() const { return m_FrameCount - 1; }
		int  get_width()  const { return m_Width; }
		int  get_height() const { return m_Height; }
		// How many times the accumulation has started over (reset_accumulation,
		// resize, a scene build). Whatever can change a path restarts it, as
		// the image needs (the editor does after every edit and setting, and
		// on_update when the camera moves), so paths traced from the scene and
		// the settings hold while the count stays the same: the path
		// inspector keeps its paths until it changes.
		uint64_t get_restart_count() const { return m_RestartCount; }

	public:
		// --- Viewport Settings ---
		RenderBackend current_backend = RenderBackend::GPU;
		// On by default: a still view converges progressively, and on_update
		// restarts the accumulation whenever the camera moves. Off = live, noisy preview.
		bool  accumulate = true;
		int   preview_samples = 50;
		float resolution_scale = 0.5f;

		// --- Noise filter (render/noise_filter.hpp) ---
		// Smooths what is left of the noise in the image, once its samples are averaged and
		// before the tone curve: in the Image view and in RT Play. It runs on the GPU,
		// whichever of the two traces, and leaves the samples as they are: off again, the
		// image is as it was. It does need more of each than the image, the square of its
		// light and what it saw on the way (the guides), so an accumulation that began
		// without them starts over, once, when it's turned on. Off, none of it is made or run.
		bool noise_filter = false;
		// Filter only the finished image, with the last of the samples asked for; those before
		// it show as they are. For an export, which nobody watches: filtering an image takes as
		// long as a few samples.
		bool filter_finished_only = false;
		// The GPU can: it has the filter's shaders and, as far as is known, they compile.
		bool can_filter() const { return gpu_ready() && m_Filter.has_source() && !m_FilterFailed; }
		// The image shows filtered, or one side of the split does.
		bool filtering() const { return filters(debug_view, compare); }
		// What the filter works from, read back from the GPU once the image has all its samples
		// (empty: they weren't traced for it). For the tests, which compare it with filter_noise.
		raytrail::render::NoisyImage noisy_image() const;

		// --- Real-time play settings ---
		// Used by render_realtime_frame (the editor's "RT Play" mode and the
		// raytraced game runtime). Noise falls with sqrt(samples); low internal
		// resolutions (small resolution_scale) are what make high counts affordable.
		int play_samples_per_frame = 8;
		// Reuse the same sample seeds every frame: the residual noise freezes into
		// a stable dither pattern instead of animated static — the difference
		// between "retro dithered look" and "broken TV".
		bool lock_noise_pattern = true;

		// Salt for the random streams. Renders with different salts are
		// statistically independent; with the same salt they reuse the same
		// random numbers sample for sample. Measurements need that independence:
		// an image compared against a reference that shares its first samples
		// looks less noisy than it is (render_bench --seed).
		uint32_t seed_salt = 0;

		// --- Lighting/Math Settings ---
		int max_bounces = 3;

		// --- Debug views (see DebugView) ---
		// The view on_update renders; render_realtime_frame always renders the
		// image. Restart the accumulation after changing it.
		DebugView debug_view = DebugView::Image;
		// BVH Cost: the count at the top of the heat scale (costlier rays look
		// the same). At 50, simple shapes (3-10 tests) stay dark and a detailed
		// model (25-60) lights up.
		int bvh_cost_max = 50;
		// Noise: the relative error at the top of the heat scale (0.1: a pixel
		// still 10% or more uncertain looks brightest).
		float noise_max = 0.1f;
		// The value at the top of the heat scale of the current view:
		// bvh_cost_max, or max_bounces for Bounces.
		float debug_scale() const {
			return static_cast<float>(std::max(1, debug_view == DebugView::Bounces ? max_bounces : bvh_cost_max));
		}

		// --- Light by bounce (DebugView::LightByBounce) ---
		// The image made of the light some bounces bring back. Bounce 0 is what
		// the camera ray finds: the lights' direct light on the surface it lands
		// on, or the sky or a light it sees. Bounce k is what the k-th bounce ray
		// finds, as Max Bounces counts them, so the image is the sum of bounces 0
		// to Max Bounces. Shows the bounces up to light_bounce (the image as it
		// builds up), or light_bounce alone (what that bounce adds). Between
		// two whole bounces (an animation going from one to the next) the next
		// one fades in: up to 1.25 is bounces 0 and 1 and a quarter of bounce
		// 2's light, and 1.25 alone three quarters of bounce 1's and a quarter
		// of bounce 2's.
		float light_bounce = 1.0f;
		bool  light_bounce_only = false;
		// The views that show the image's light, tonemapped: the image, and
		// some of its bounces.
		static bool shows_light(DebugView view) { return view == DebugView::Image || view == DebugView::LightByBounce; }
		// The views that trace the image: those, and Noise, which traces it as
		// usual and shows how uncertain each pixel still is (raytracing::
		// relative_error) instead of its light, on the heat scale. (On the GPU,
		// with a build of the kernel of its own: see m_Builds.)
		static bool traces_image(DebugView view) { return shows_light(view) || view == DebugView::Noise; }
		// The views that trace whole paths (all but the camera ray's: Normals,
		// Albedo, BVH Cost), and so meet the sky.
		static bool traces_paths(DebugView view) {
			return view != DebugView::Normals && view != DebugView::Albedo && view != DebugView::BvhCost;
		}

		// The bounces whose light the render adds, and how much of each: all of
		// them, whole (0 to Max Bounces), but in LightByBounce. None before the
		// first, none after the last; the first can be fading out and the last
		// fading in.
		struct ShownBounces {
			int first = 0, last = 0;
			float first_weight = 1.0f, last_weight = 1.0f;
			float weight(int k) const {
				if (k < first || k > last) return 0.0f;
				return k == last ? last_weight : k == first ? first_weight : 1.0f;
			}
		};
		ShownBounces shown_bounces() const {
			const int top = std::max(0, max_bounces);
			if (debug_view != DebugView::LightByBounce) return { 0, top, 1.0f, 1.0f };
			float b = std::clamp(light_bounce, 0.0f, static_cast<float>(top));
			if (std::abs(b - std::round(b)) < 1e-3f) b = std::round(b); // a whole bounce, near enough
			const int k = static_cast<int>(b);
			const float f = b - static_cast<float>(k); // how far into the next bounce
			if (f <= 0.0f) return { light_bounce_only ? k : 0, k, 1.0f, 1.0f };
			return light_bounce_only ? ShownBounces{ k, k + 1, 1.0f - f, f } : ShownBounces{ 0, k + 1, 1.0f, f };
		}

		// --- Feature toggles (shared by both backends and exported games) ---
		// Each off both removes work AND removes a noise source (when stochastic):
		//   soft_shadows off → shadow rays aim at the light center → HARD, noise-free
		//   indirect off     → no bounce drawn from the BRDF (the biggest noise + cost
		//                      source): an opaque surface reflects only along the
		//                      mirror direction, fading out with roughness, and the
		//                      Russian roulette is off
		//   reflections off  → opaque surfaces don't bounce specularly (no mirrors)
		//   refraction off   → glass renders as a solid matte object (no see-through)
		// So "indirect + soft shadows off, reflections + refraction on" (Lite) renders
		// opaque scenes noise-free; glass still picks reflection or refraction at
		// random on each hit, which leaves some noise on it — see RenderQualityPreset.
		bool enable_soft_shadows = true;
		bool enable_indirect = true;
		bool enable_reflections = true;
		bool enable_refraction = true;

		// Sets the four toggles above from a preset (does not touch unrelated
		// settings like aperture; for a fully sharp image keep Aperture at 0).
		void apply_quality_preset(RenderQualityPreset preset) {
			switch (preset) {
			case RenderQualityPreset::Full:
				enable_soft_shadows = enable_indirect = enable_reflections = enable_refraction = true;
				break;
			case RenderQualityPreset::Lite:
				enable_soft_shadows = false; enable_indirect = false;
				enable_reflections = true;   enable_refraction = true;
				break;
			case RenderQualityPreset::Flat:
				enable_soft_shadows = false; enable_indirect = false;
				enable_reflections = false;  enable_refraction = false;
				break;
			}
		}

		// --- Techniques (Raytracer Settings > Techniques: the lab's toggles) ---
		// How the image is estimated, not what it shows: each way converges to
		// the same image, with another noise or speed. But not without next event
		// estimation: no ray can hit point and directional lights, and the bounces
		// bend in glass, where the shadow rays go straight on (a glass ball gathers
		// the light of what glows in a bright spot, or leaves a light shadow).
		//   nee      at each surface, a shadow ray toward every light (next event
		//            estimation). Off, the light comes only from what the bounce
		//            rays happen to hit: emitters and the sky.
		//   cosine   diffuse bounces drawn by the cosine, more of them where the
		//            surface takes more light. Off, uniformly over the hemisphere:
		//            the same mean, more noise.
		//   roulette the Russian roulette stops weak paths at random (with GI on).
		//            Off, every path runs to Max Bounces: slower, hardly less noisy.
		//   mis      multiple importance sampling (with next event estimation, soft
		//            shadows and GI on): an emitter's light is found both by the
		//            shadow ray aimed at it and by a bounce ray that happens to hit
		//            it, and each counts with a share by how likely its way was to
		//            find that direction (the power heuristic): the shadow ray
		//            wins for small emitters and wide lobes, the bounce for large
		//            emitters and sharp lobes. A plane that fills nearly all a
		//            surface sees, as a glowing floor does, is the bounce's alone,
		//            with no shadow ray. Off, each lobe takes emitters one
		//            way only: a lobe sharper than SHARP_ROUGHNESS by the bounce,
		//            the others by the shadow ray, so glossy reflections of large
		//            emitters are noisier.
		//   spread   the random numbers of a pixel's samples, spread evenly over what
		//            each choice can give (Sobol's points, with Owen's scrambling:
		//            low-discrepancy sampling). Off, independent numbers, which bunch
		//            up here and leave gaps there: the same image, noisier, the more
		//            so the more samples there are.
		//   bvh      every ray finds what it hits through the BVH. Off, it tests
		//            every shape in turn (a model still walks its own BVH of
		//            triangles, or the GPU would take seconds a frame): the same
		//            image, as slow as the shapes are many. On the GPU, a build
		//            of the kernel of its own (NO_BVH), so the image's has none
		//            of its code.
		struct Techniques {
			bool nee = true;
			bool cosine = true;
			bool roulette = true;
			bool mis = true;
			bool spread = true;
			bool bvh = true;
			bool operator==(const Techniques&) const = default;
			int bits() const { // as the kernel reads them (the BVH's is its build, not a bit it reads)
				return (nee ? 1 : 0) | (cosine ? 2 : 0) | (roulette ? 4 : 0) | (mis ? 8 : 0) | (bvh ? 16 : 0) | (spread ? 32 : 0);
			}
		};
		Techniques techniques;
		// Split screen: from `compare_split` of the width (0..1) on, the image
		// renders with one technique the other way, to compare the two. Filter shows the
		// same samples there with the noise filter the other way (noise_filter).
		// Triangles is for a host that shows its rasterized view there
		// (render::render_world): the tracer's own image is whole, the same as
		// without a comparison.
		enum class Compare { None, Nee, Cosine, Roulette, Mis, Spread, Bvh, Filter, Triangles };
		Compare compare = Compare::None;
		float compare_split = 0.5f;
		// The techniques of that side: the others', with the compared one the other way.
		Techniques compared_techniques() const { return flipped(techniques, compare); }
		static Techniques flipped(Techniques t, Compare c) {
			if (c == Compare::Nee) t.nee = !t.nee;
			else if (c == Compare::Cosine) t.cosine = !t.cosine;
			else if (c == Compare::Roulette) t.roulette = !t.roulette;
			else if (c == Compare::Mis) t.mis = !t.mis;
			else if (c == Compare::Spread) t.spread = !t.spread;
			else if (c == Compare::Bvh) t.bvh = !t.bvh;
			return t;
		}
		// The first column past the split in a width-wide image (without one, the width).
		int split_column(int width) const {
			if (compare == Compare::None) return width;
			return std::clamp(static_cast<int>(std::lround(compare_split * static_cast<float>(width))), 0, width);
		}
		// The first one that renders with the compared techniques (none: the width).
		int compare_column(int width) const {
			return compare == Compare::Filter || compare == Compare::Triangles ? width : split_column(width);
		}
		// The techniques column x of a width-wide image renders with.
		Techniques techniques_at(int x, int width) const { return x < compare_column(width) ? techniques : compared_techniques(); }
		// The GPU has every build `view` needs with these techniques and this
		// comparison (each side's, through the BVH or not), under the sky as last
		// taken and with the noise filter as it's set: showing it that way compiles
		// nothing.
		bool gpu_builds_ready(DebugView view, const Techniques& tech, Compare cmp) const {
			const bool filtered = filters(view, cmp);
			const auto ready = [&](Kernel kind, bool bvh) { return build_of(kind, bvh, m_EnvMap != nullptr).program.id() != 0; };
			const Kernel kind = filtered ? Kernel::Noise : kernel_of(view);
			return ready(kind, tech.bvh) && (cmp == Compare::None || ready(kind, flipped(tech, cmp).bvh))
				&& (!filtered || (ready(Kernel::Guides, true) && m_Filter.state() == raytrail::render::ComputeProgram::State::Ready));
		}

		// What one sample of the whole image takes, in milliseconds: the GPU's time, or
		// the CPU's when it traces there. It's measured only while Compare is Triangles.
		// Below 0, it hasn't been yet.
		float sample_ms() { return m_SampledOnGpu ? m_SampleTimer.ms() : m_CpuSampleMs; }

		// --- Environment: the scene's sky (scene/environment.hpp) ---
		// Part of the scene, not a setting of the tracer: it renders the one it
		// finds in the registry it's given. Each build of the scene (reset_
		// accumulation with a registry, prepare_cpu_scene) takes it, and so does
		// each on_update and RT Play frame, which restart the accumulation when
		// it changed since the last. The tracer's paths, its inspector's
		// included, use it as last taken.
		const raytrail::scene::Environment& environment() const { return m_Environment; }
		// Its HDR map, read when the environment names one; null for the
		// gradient, and for a map that can't be read (the gradient shows instead).
		const raytrail::render::EnvironmentMap* environment_map() const { return m_EnvMap.get(); }

		// --- Camera / Tonemap (shared by both backends) ---
		float exposure = 0.6f;        // tonemap brightness before the ACES curve
		float aperture = 0.0f;        // lens radius for depth of field; 0 = pinhole (all sharp)
		float focus_distance = 10.0f; // distance to the in-focus plane
		float firefly_clamp = 20.0f;  // cap per-sample brightness to kill noise specks; 0 = off

		// --- Export Settings ---
		// Used only while exporting; the viewport's own resolution, sample
		// target and bounce count are saved and restored around the export.
		int export_width = 1920;
		int export_height = 1080;
		int export_samples = 50;
		int export_bounces = 8;

		uint32_t m_TotalFramesRendered = 0;

	private:
		// `bounce_pdf` says how an emitter this ray hits counts, for the light
		// sampling at the last surface that isn't glass may have counted it
		// already: 0 in full (the camera ray, a mirror's, what glass reflects, no
		// light sampling), below 0 not at all (light sampling took it), above 0
		// with multiple importance sampling, being the density the bounce drew the
		// ray with there. `left_from`: where it left that surface, if it has
		// crossed glass since.
		// `throughput` is the path weight up to this ray (the product of the
		// earlier bounce weights): the Russian roulette decides from it.
		// `tech`: the techniques it's traced with (those of its side of the image).
		// `record`, when given, receives a vertex for every ray (the path inspector);
		// `rays`, when given, counts the rays the path traces (the Bounces view).
		Vector3 trace_ray(const raytrail::raytracing::Ray& ray, int depth, raytrail::raytracing::RandomPairs& random, const Techniques& tech,
			float bounce_pdf = 0.0f, Vector3 throughput = Vector3{ 1.0f, 1.0f, 1.0f },
			raytrail::raytracing::PathRecord* record = nullptr, int* rays = nullptr, const Vector3* left_from = nullptr);
		// The bounces whose light trace_ray adds, and how much of each: it
		// traces no deeper than the last, and leaves out the light found before
		// the first. All of them, whole, but while rendering LightByBounce
		// (set around the image's trace: the inspector's paths keep all theirs).
		static constexpr int kAllBounces = 1 << 30;
		static ShownBounces all_bounces() { return { 0, kAllBounces, 1.0f, 1.0f }; }
		ShownBounces m_Shown{ 0, kAllBounces, 1.0f, 1.0f };

		// One sample after the firefly clamp (the path inspector's records).
		Vector3 clamp_firefly(const Vector3& sample) const;

		// One sample of a debug view for a camera ray, on the CPU: the value the
		// view averages (store_debug in raytracer.comp does the same).
		Vector3 debug_sample(DebugView view, const raytrail::raytracing::Ray& ray, raytrail::raytracing::RandomPairs& random, const Techniques& tech);

		// Visibility along a shadow ray: colored transmittance reaching the light
		// (zero if an opaque surface blocks it; tinted by any glass it crosses).
		// `bvh`: through the BVH, or testing every shape (Techniques::bvh).
		Vector3 shadow_transmittance(const Vector3& origin, const Vector3& dir, float max_t, bool bvh = true);
		// The same toward emitter `index` (of m_GPUEmitters): the ray must reach
		// the emitter itself before max_t. An opaque surface in front blocks it,
		// and a ray that passes it by brings no light: shadow rays aim inside
		// its bounding sphere, which a cube or a model doesn't fill. (A hard
		// shadow's ray may end at its centre.)
		// `reached`, when given, receives how far it went to reach it.
		Vector3 emitter_transmittance(const Vector3& origin, const Vector3& dir, float max_t, int index, float* reached = nullptr,
			bool bvh = true);
		// The density with which a shadow ray from `from` aims along `dir`, a ray
		// that hits emitter `index`, at it: one over the solid angle of the cone its
		// bounding sphere fills, inside that cone; 0 outside it. A plane has its own
		// (plane_pdf), 0 where it's left to the bounce.
		float emitter_pdf(int index, const Vector3& from, const Vector3& dir) const;

		// Light from the point, directional and emissive lights that a surface
		// point reflects toward the viewer (shadows included, through its BRDF).
		// `p_spec` and `cosine`: how the bounce draws its direction there, and
		// `mis` whether the emitters' light is shared with it by multiple
		// importance sampling (see Techniques::mis); `bvh`, whether its shadow
		// rays find what blocks them through the BVH.
		// `sky`: a shadow ray toward the sky's map too (sky_sampled).
		// `shadows`, when given, receives every light sample that got a shadow ray.
		Vector3 direct_light(const raytrail::raytracing::Shading& s, const Vector3& shadow_origin, raytrail::raytracing::RandomPairs& random,
			float p_spec, bool cosine, bool mis, bool bvh, bool sky, std::vector<raytrail::raytracing::ShadowSample>* shadows = nullptr);

		// The scene's sky along `dir` (unit length), as last taken (m_Environment):
		// what escaping rays find. Its map's, when it has one, else the gradient.
		Vector3 sky_color(const Vector3& dir) const;
		// The sky's light the ambient fill adds to a surface facing `normal`,
		// before the fill's own strength: the gradient along the normal, or a
		// map's average over the sphere.
		Vector3 ambient_sky(const Vector3& normal) const;
		// The sky's map is a light next event estimation samples, as it does the
		// emitters: it has light to sample, and Global Illumination is on. (Off,
		// the sky lights surfaces as the gradient always does: through the
		// ambient fill and the mirror's reflection, which counts all it finds.)
		bool sky_sampled() const { return m_EnvMap && m_EnvMap->can_sample() && enable_indirect; }

		raytrail::raytracing::Ray generate_camera_ray(int x, int y, int width, int height, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform, raytrail::raytracing::RandomPairs& random);

		// The random numbers of a pixel's sample k in an accumulation that starts from
		// scratch, as on_update draws them, by the techniques of the pixel's side.
		raytrail::raytracing::RandomPairs pixel_random(int x, int y, int width, int sample) const;

	private:
		int m_Width = 0;
		int m_Height = 0;
		int m_FrameCount = 1;
		uint64_t m_RestartCount = 0; // see get_restart_count

		// The scene's environment as last taken from its registry (see environment()).
		raytrail::scene::Environment m_Environment;
		// Takes the registry's environment; true when it changed. A new map is
		// read (shared with the raster views through load_environment_map).
		bool take_environment(raytrail::Registry& registry);
		// Its map (null: none, or one that can't be read), and the map as the GPU
		// samples it, made the first time the GPU renders with it.
		std::shared_ptr<const raytrail::render::EnvironmentMap> m_EnvMap;
		unsigned int m_EnvMapTexture = 0;
		unsigned int m_EnvSamplingTexture = 0; // its importance sampling, as the GPU reads it

		std::vector<Vector3> m_AccumulationBuffer;
		std::vector<float>   m_AccumulationSquares; // the squares of the samples' luminance, summed (Noise)
		std::vector<::Color> m_PixelData;
		Texture2D            m_OutputTexture;

		// GPU counterpart of m_AccumulationBuffer: an RGBA32F image holding the
		// running sum of the linear samples, which the compute shader tonemaps
		// into m_OutputTexture. Allocated only when the compute program exists.
		unsigned int m_AccumTextureId = 0;
		// The GGX lobe's albedo table, for the compute shader
		// (raytracing::create_specular_albedo_texture).
		unsigned int m_SpecularLutTexture = 0;
		void recreate_accum_texture();

		// BVH — rebuilt on reset_accumulation(registry)
		raytrail::raytracing::BVH m_BVH;

		// Camera seen by the previous on_update. Any change restarts the
		// accumulation (without rebuilding the BVH), so navigating starts over.
		Vector3 m_LastEye{};
		Vector3 m_LastTarget{};
		Vector3 m_LastUp{};
		float   m_LastFov = -1.0f;

		// --- Real-time rebuild skipping (RT Play) ---
		// render_realtime_frame rebuilds the BVH + GPU buffers only when the scene
		// content actually changed since the last build. The hash covers the raw
		// bytes of every component the flattener/BVH read (transforms, shapes,
		// models, materials, lights), so any edit forces a rebuild while a
		// camera-only move (or a paused game) reuses last frame's structures.
		uint64_t m_LastSceneHash = 0;
		bool m_RealtimeBuilt = false; // false until the first build after on_start
		uint64_t scene_content_hash(raytrail::Registry& registry) const;

		// Valid only during on_update — lets trace_ray reach the registry and BVH without passing them through every recursive bounce call.
		raytrail::Registry* m_ActiveRegistry = nullptr;

		// --- The GPU Flattener ---
		void flatten_scene(raytrail::Registry& registry);
		// Rebuilds m_GPUBlasNodes / m_GPUTriangles when the set of models in the
		// scene changed since the last call; otherwise leaves them (and the GPU
		// copies) alone.
		void rebuild_model_geometry(raytrail::Registry& registry);
		void upload_to_gpu();

		// Last logged flatten stats — flattening is per-frame in RT Play, so the
		// stats only get logged when they change.
		std::string m_LastFlattenSummary;

		// Top-level BVH over the scene's entities: rebuilt with every flatten.
		std::vector<raytrail::render::gpu::GPUNode>       m_GPUNodes;

		// Model geometry (every model's BVH nodes and triangles, once per model
		// however many entities use it), kept on the GPU between flattens: it
		// only changes when the set of models in the scene does, so RT Play no
		// longer copies and uploads every triangle each frame something moves.
		std::vector<raytrail::render::gpu::GPUNode>       m_GPUBlasNodes;
		std::vector<raytrail::render::gpu::GPUTriangle>   m_GPUTriangles;
		std::vector<std::pair<uint32_t, const void*>> m_BlasModels; // (handle, BVH address), sorted
		std::unordered_map<uint32_t, int>           m_BlasRoots;  // model handle -> root in m_GPUBlasNodes
		std::unordered_map<uint32_t, Vector4>       m_ModelOutlines; // how big those that glow look (measure_outline)
		bool m_BlasDirty = true;                                   // the model buffers need an upload
		std::vector<raytrail::render::gpu::GPUMaterial>   m_GPUMaterials;
		std::vector<raytrail::render::gpu::GPUPrimitive>  m_GPUPrimitives;
		std::vector<raytrail::render::gpu::GPUPointLight> m_GPUPointLights;
		std::vector<raytrail::render::gpu::GPUDirLight>   m_GPUDirLights;
		std::vector<raytrail::render::gpu::GPUEmitter>    m_GPUEmitters;
		std::vector<uint32_t>             m_EmitterEntities;  // the entity of each emitter (the CPU's shadow rays aim at it)
		std::unordered_map<uint32_t, int> m_EmitterOfEntity;  // and back: an emissive entity's index in the list

		// --- SSBO IDs (VRAM Pointers) ---
		unsigned int m_ssboNodes = 0;
		unsigned int m_ssboBlasNodes = 0;
		unsigned int m_ssboTriangles = 0;
		unsigned int m_ssboMaterials = 0;
		unsigned int m_ssboPrimitives = 0;
		unsigned int m_ssboPointLights = 0;
		unsigned int m_ssboDirLights = 0;
		unsigned int m_ssboEmitters = 0;

		// Allocated byte size of each SSBO. upload_to_gpu updates buffers in place
		// (rlUpdateShaderBuffer) when the new data fits, and only reallocates when
		// it must grow — avoiding a VRAM free+alloc for all seven buffers every
		// frame (which is what RT Play used to do).
		unsigned int m_capNodes = 0;
		unsigned int m_capBlasNodes = 0;
		unsigned int m_capTriangles = 0;
		unsigned int m_capMaterials = 0;
		unsigned int m_capPrimitives = 0;
		unsigned int m_capPointLights = 0;
		unsigned int m_capDirLights = 0;
		unsigned int m_capEmitters = 0;

		// --- GPU Compute Variables ---
		std::string m_KernelSource; // raytracer.comp's, as on_start read it
		bool m_Compiling = false;   // the last on_update waited for a build
		bool m_HasImage = false;
		// What sample_ms tells.
		raytrail::render::GpuTimer m_SampleTimer;
		float m_CpuSampleMs = -1.0f;
		bool m_SampledOnGpu = true;

		// --- Noise filter ---
		raytrail::render::NoiseFilter m_Filter;
		bool m_FilterFailed = false; // a shader it needs didn't compile: the image goes without
		// Whether the image shows filtered, or a part of it: what noise_filter and Compare ask.
		bool filters(DebugView view, Compare cmp) const {
			return view == DebugView::Image && (noise_filter || cmp == Compare::Filter) && can_filter();
		}
		// The samples accumulated so far have what the filter needs: decided with the first,
		// and kept until they start over, so that turning it off and on again takes no more.
		bool m_ForFilter = false;
		bool m_Burst = false;      // in render_realtime_frame, whose every image is a finished one
		int  m_Guides = 0;         // samples of the guides so far; of them, those that are
		int  m_ExtraGuides = 0;    // more than the image has
		int  m_OwnGuides = 0;      // the image's samples whose own have been traced
		int  m_FilteredAt = 0;     // the samples the filtered image was made from (0: none is)
		// How the image shows, to draw it again only when it changes.
		struct Shown {
			int samples = 0, split = 0;
			bool left = false, right = false; // filtered, on each side of the split
			bool operator==(const Shown&) const = default;
		};
		Shown m_ShownAs;
		std::vector<Vector4> m_CpuSums; // the CPU's accumulation, on its way to the GPU
		// The image is to be filtered at so many samples: all of them, or enough more than the
		// last time.
		bool filter_due(int samples) const;
		// The guides of the samples traced since the last time, of the `samples` there are, and
		// some more if the image is short of them; once the filter needs them, or there are a
		// few to trace in one go.
		void add_guides(const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform, int samples);
		// Draws the image from the accumulation of so many samples, filtered where it should.
		void draw_filtered(int samples);

		// Compute-shader uniform locations, queried once when a build is ready
		// instead of every frame — trace_on_gpu runs every frame
		// in RT Play, and a glGetUniformLocation per uniform per frame is pure
		// overhead since the locations never change.
		struct GpuUniformLocs {
			int cam_pos = -1, cam_fwd = -1, cam_up = -1, cam_right = -1, cam_fov_scale = -1;
			int frame_count = -1, total_frames = -1, max_bounces = -1, row_offset = -1;
			int num_point_lights = -1, num_dir_lights = -1, num_emitters = -1;
			int ambient_strength = -1, sky_horizon = -1, sky_zenith = -1, sky_intensity = -1;
			int env_map = -1, env_turn = -1, env_average = -1; // the sky's map's builds only
			int env_sampling = -1, env_size = -1, env_sampled = -1;
			int exposure = -1, aperture = -1, focus_distance = -1, firefly_clamp = -1;
			int soft_shadows = -1, enable_reflections = -1, enable_refraction = -1, enable_indirect = -1;
			int specular_albedo_lut = -1;
			int first_bounce = -1, first_weight = -1, last_weight = -1; // the image's kernel only
			int techniques = -1, column_offset = -1, column_end = -1;
			int debug_view = -1, debug_scale = -1; // the debug build only
			int noise_scale = -1;                  // the Noise build only
			int num_primitives = -1;               // the builds without the BVH only
			int first_frame = -1, guide_samples = -1, guide_enough = -1; // the guides' only
		};
		static void cache_gpu_uniform_locations(unsigned int program, GpuUniformLocs& loc);

		// The builds of the shader (see raytracer.comp): one for each kind of view,
		// so that none carries another's code. In the image's, the few lines the
		// Noise view needs would make every image 4% slower (measured).
		enum class Kernel {
			Image,     // the image, and its light by bounce
			CameraRay, // the views of the camera ray's hit: Normals, Albedo, BVH Cost
			Bounces,   // the whole path, and how far it went
			Noise,     // the image's trace, with the squares of its samples summed: also what
			           // the noise filter works from
			Guides,    // and what that filter goes by: what each sample sees, no light traced
			Count
		};
		static Kernel kernel_of(DebugView view) {
			return shows_light(view) ? Kernel::Image : view == DebugView::Bounces ? Kernel::Bounces
				: view == DebugView::Noise ? Kernel::Noise : Kernel::CameraRay;
		}
		struct Build {
			raytrail::render::ComputeProgram program;
			GpuUniformLocs loc{};
		};
		// Of each kind: [0] through the BVH, [1] without it (NO_BVH, the BVH
		// technique switched off); and of those that trace paths, [1] for a sky with
		// an HDR map (ENV_MAP), whose code would make an image under a gradient sky
		// 3% slower on an Intel UHD (measured).
		// The guides, which say what is there and not how fast it is found, are always
		// traced through the BVH.
		Build m_Builds[static_cast<size_t>(Kernel::Count)][2][2];
		const Build& build_of(Kernel kind, bool bvh, bool map) const {
			return m_Builds[static_cast<size_t>(kind)][bvh || kind == Kernel::Guides ? 0 : 1][map && kind != Kernel::CameraRay ? 1 : 0];
		}
		Build& build_of(Kernel kind, bool bvh, bool map) {
			return const_cast<Build&>(static_cast<const RaytracerSystem*>(this)->build_of(kind, bvh, map));
		}
		// One of them, for the sky there is now: starts compiling it the first time,
		// and says how it's going.
		raytrail::render::ComputeProgram::State update_build(Kernel kind, bool bvh);
		void unload_builds();
		// The samples that the guides' build takes in one go (guide_samples in raytracer.comp):
		// `own` of the image's, from the `first` on, and `extras` that it doesn't have.
		struct GuideSamples {
			int first = 1, own = 0, first_extra = 1, extras = 0;
			bool enough = false; // there are guides enough: its own go to the image's sums only
		};
		// Traces a sample of every pixel on the GPU, the accumulation's `m_FrameCount`-th, and
		// adds it to its sums; or, the guides' build, all of `guides` to theirs.
		void trace_on_gpu(Kernel kind, const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform,
			const GuideSamples& guides);
	};

} // namespace raytrail::systems