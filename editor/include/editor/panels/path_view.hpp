#pragma once

// How the path inspector (PathInspectorPanel) shows a path, kept free of ImGui
// so the tests can check it: the path tracer's camera run backwards, which puts
// a path's points on the image (and forwards, from a point of the image to the
// ray through it); the steps a path is played back in; the clock of that
// playback; and what a set of samples says about the value they estimate.

#include <raylib.h>
#include <raymath.h>

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/path_record.hpp>
#include <raytrail/render/raytracing_math.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace editor {

	// The path tracer's pinhole camera (RaytracerSystem::generate_camera_ray),
	// run backwards: world points to the image, which is drawn at `origin` with
	// `size` on screen. Pixel (x, y) of a w x h render covers [x, x + 1] x
	// [y, y + 1] of an image at origin 0 with size (w, h).
	struct PathProjector {
		static constexpr float kNear = 0.01f;

		Vector3 eye{}, fwd{}, right{}, up{};
		float scale_x = 1.0f, scale_y = 1.0f;
		Vector2 origin{}, size{};

		PathProjector(const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& t,
			Vector2 o, Vector2 s) : origin(o), size(s) {
			eye = t.world_position();
			fwd = Vector3Normalize(Vector3Subtract({ camera.target.x, camera.target.y, camera.target.z }, eye));
			right = Vector3Normalize(Vector3CrossProduct(fwd, Vector3Normalize({ camera.up.x, camera.up.y, camera.up.z })));
			up = Vector3CrossProduct(right, fwd);
			const float tan_half = std::tan(camera.fov * 0.5f * DEG2RAD);
			scale_y = tan_half;
			scale_x = tan_half * (size.y > 0.0f ? size.x / size.y : 1.0f);
		}

		// How far in front of the eye a point is.
		float depth(const Vector3& p) const { return Vector3DotProduct(Vector3Subtract(p, eye), fwd); }

		Vector2 screen(const Vector3& p) const {
			const Vector3 d = Vector3Subtract(p, eye);
			const float z = std::max(Vector3DotProduct(d, fwd), kNear);
			const float nx = Vector3DotProduct(d, right) / (z * scale_x);
			const float ny = Vector3DotProduct(d, up) / (z * scale_y);
			return { origin.x + (nx + 1.0f) * 0.5f * size.x, origin.y + (1.0f - ny) * 0.5f * size.y };
		}

		// The other way: the unit direction from the eye through a point of the
		// image, the one the tracer's pinhole camera traces there.
		Vector3 direction(Vector2 s) const {
			const float nx = size.x > 0.0f ? 2.0f * (s.x - origin.x) / size.x - 1.0f : 0.0f;
			const float ny = size.y > 0.0f ? 1.0f - 2.0f * (s.y - origin.y) / size.y : 0.0f;
			return Vector3Normalize(Vector3Add(fwd, Vector3Add(Vector3Scale(right, nx * scale_x), Vector3Scale(up, ny * scale_y))));
		}

		// The point at `distance` in front of the eye that shows at point s of
		// the image: on the image plane, when the camera is drawn in 3D.
		Vector3 plane_point(Vector2 s, float distance) const {
			const float nx = size.x > 0.0f ? 2.0f * (s.x - origin.x) / size.x - 1.0f : 0.0f;
			const float ny = size.y > 0.0f ? 1.0f - 2.0f * (s.y - origin.y) / size.y : 0.0f;
			const Vector3 d = Vector3Add(fwd, Vector3Add(Vector3Scale(right, nx * scale_x), Vector3Scale(up, ny * scale_y)));
			return Vector3Add(eye, Vector3Scale(d, distance));
		}

		// Cuts a segment where it passes behind the eye. False if all of it is behind.
		bool clip(Vector3& a, Vector3& b) const {
			const float za = depth(a), zb = depth(b);
			if (za < kNear && zb < kNear) return false;
			if (za < kNear) a = Vector3Lerp(a, b, (kNear - za) / (zb - za));
			else if (zb < kNear) b = Vector3Lerp(b, a, (kNear - zb) / (za - zb));
			return true;
		}

		// A segment on the image, cut where it passes behind the eye. False if
		// all of it is behind.
		bool segment(Vector3 a, Vector3 b, Vector2& sa, Vector2& sb) const {
			if (!clip(a, b)) return false;
			sa = screen(a);
			sb = screen(b);
			return true;
		}
	};

	// One step of a path's playback, in the order the tracer takes them: the
	// ray that reaches a vertex (the camera ray, then each bounce), then the
	// shadow rays that vertex sends toward the lights, if it sends any.
	struct PathStep {
		enum class Kind : uint8_t { Ray, Shadows };
		Kind kind = Kind::Ray;
		int  vertex = 0;
	};

	inline std::vector<PathStep> path_steps(const raytrail::raytracing::PathRecord& record) {
		std::vector<PathStep> steps;
		steps.reserve(record.vertices.size() * 2);
		for (int i = 0; i < static_cast<int>(record.vertices.size()); ++i) {
			steps.push_back({ PathStep::Kind::Ray, i });
			if (!record.vertices[i].shadows.empty()) steps.push_back({ PathStep::Kind::Shadows, i });
		}
		return steps;
	}

	// Plays a path back step by step. The position counts the steps shown:
	// whole ones, plus the share of the one coming in. While playing, a step
	// takes 1 / speed seconds: its rays grow in during the first kGrow of it
	// and then stay a moment before the next one starts. Stepped by hand, it
	// shows whole steps. It starts on the whole path, and goes back there when
	// a playback ends. Every call takes the path's step count, which may change
	// from one frame to the next (the scene changed, another sample): the
	// position is kept and clamped to it, and the whole path stays the whole
	// path.
	class PathPlayback {
	public:
		static constexpr float kGrow = 0.6f;
		float speed = 1.0f; // steps per second

		bool playing() const { return m_Playing; }
		bool at_end(int steps) const { return m_End || m_Position >= static_cast<float>(steps); }
		float position(int steps) const {
			return at_end(steps) ? static_cast<float>(steps) : std::clamp(m_Position, 0.0f, static_cast<float>(steps));
		}

		// Plays from where it is, or from the start when the whole path shows.
		void play(int steps) {
			if (at_end(steps)) restart();
			m_Playing = steps > 0;
		}
		void pause() { m_Playing = false; }
		void toggle(int steps) {
			if (m_Playing) pause();
			else play(steps);
		}
		// One whole step on or back, finishing or taking back the step coming
		// in. The first step (the camera ray) is the least it shows.
		void next(int steps) { set(std::floor(position(steps)) + 1.0f, steps); }
		void prev(int steps) { set(std::ceil(position(steps)) - 1.0f, steps); }
		void first(int steps) { set(1.0f, steps); }
		void last() {
			m_Playing = false;
			m_End = true;
		}
		// Back to the start, nothing shown yet (playing on a path that changed).
		void restart() {
			m_End = false;
			m_Position = 0.0f;
		}
		// Shows `position` steps, whole or not, without playing: a timeline
		// moving the playback (0 shows nothing yet, `steps` the whole path).
		void seek(float position, int steps) {
			m_Playing = false;
			m_End = position >= static_cast<float>(steps);
			m_Position = std::clamp(position, 0.0f, static_cast<float>(std::max(0, steps)));
		}

		// Moves the clock on while playing; at the end it stops on the whole path.
		void update(float dt, int steps) {
			if (!m_Playing) return;
			m_Position += std::max(0.0f, dt) * speed;
			if (m_Position >= static_cast<float>(steps)) last();
		}

		// How much of step `i` shows: 0 none of it, 1 all of it, in between
		// the part of its rays grown in so far.
		float reveal(int i, int steps) const {
			const float into = position(steps) - static_cast<float>(i);
			if (into <= 0.0f) return 0.0f;
			return std::min(1.0f, into / kGrow);
		}
		// The step shown last, or coming in (0-based); -1 before the first.
		int current(int steps) const {
			return std::clamp(static_cast<int>(std::ceil(position(steps))) - 1, -1, steps - 1);
		}

	private:
		void set(float position, int steps) {
			m_Playing = false;
			m_End = position >= static_cast<float>(steps);
			m_Position = std::clamp(position, std::min(1.0f, static_cast<float>(steps)), static_cast<float>(steps));
		}

		float m_Position = 0.0f;
		bool m_End = true;
		bool m_Playing = false;
	};

	// What N samples of a value say about it, which is how Monte Carlo
	// integration works: their mean is the estimate; one sample strays from
	// it by about sigma (the spread of their luminance), so the mean of N is
	// off by about sigma / sqrt(N), its standard error (less, with the samples'
	// random numbers spread evenly); and the mean after each sample, settling as
	// more come in, shows that error shrink.
	struct SampleStats {
		Vector3 mean{};
		float sigma = 0.0f;         // one sample's spread (standard deviation of the luminance)
		float std_error = 0.0f;     // the mean's: sigma / sqrt(N)
		std::vector<float> running; // the mean's luminance after the first 1, 2 ... N samples
	};

	inline SampleStats sample_stats(const std::vector<Vector3>& values) {
		SampleStats stats;
		const size_t n = values.size();
		if (n == 0) return stats;
		stats.running.reserve(n);
		Vector3 sum{};
		double lum_sum = 0.0, lum_squares = 0.0;
		for (size_t i = 0; i < n; ++i) {
			sum = Vector3Add(sum, values[i]);
			const double lum = raytrail::raytracing::luminance(values[i]);
			lum_sum += lum;
			lum_squares += lum * lum;
			stats.running.push_back(raytrail::raytracing::luminance(sum) / static_cast<float>(i + 1));
		}
		stats.mean = Vector3Scale(sum, 1.0f / static_cast<float>(n));
		if (n > 1) {
			const double m = lum_sum / static_cast<double>(n);
			const double variance = std::max(0.0, (lum_squares - static_cast<double>(n) * m * m) / static_cast<double>(n - 1));
			stats.sigma = static_cast<float>(std::sqrt(variance));
			stats.std_error = stats.sigma / std::sqrt(static_cast<float>(n));
		}
		return stats;
	}

	// ---- What the inspector draws ----

	// The colours of the rays, by how each one was made.
	namespace path_colours {
		inline constexpr ::Color camera   { 242, 242, 242, 255 }; // the first ray: from the camera, or to the point
		inline constexpr ::Color diffuse  { 255, 156, 64, 255 };
		inline constexpr ::Color specular { 80, 210, 255, 255 };
		inline constexpr ::Color glass    { 110, 240, 140, 255 };
		inline constexpr ::Color lit      { 255, 226, 80, 170 };  // shadow rays that reach their light
		inline constexpr ::Color blocked  { 240, 80, 80, 170 };
		inline constexpr ::Color tinted   { 255, 170, 60, 170 };  // through glass
		inline constexpr ::Color normal   { 200, 170, 255, 230 };
		inline constexpr ::Color glow     { 139, 92, 246, 255 };  // around a ray under the mouse or selected: the editor's accent
	}

	// How far rays that leave the scene are drawn (to the sky, toward the sun).
	inline constexpr float kOpenRayLength = 200.0f;

	inline ::Color with_alpha(::Color c, int alpha) {
		c.a = static_cast<unsigned char>(std::clamp(alpha, 0, 255));
		return c;
	}

	inline ::Color ray_colour(raytrail::raytracing::PathVertex::Next how) {
		using Next = raytrail::raytracing::PathVertex::Next;
		switch (how) {
		case Next::Diffuse: return path_colours::diffuse;
		case Next::Specular:
		case Next::Mirror: return path_colours::specular;
		case Next::Reflect:
		case Next::Refract: return path_colours::glass;
		default: return path_colours::camera;
		}
	}

	// The colour of the ray that reached vertex i of a path.
	inline ::Color arriving_colour(const raytrail::raytracing::PathRecord& r, size_t i) {
		return i == 0 ? path_colours::camera : ray_colour(r.vertices[i - 1].next);
	}

	inline ::Color shadow_colour(const raytrail::raytracing::ShadowSample& s) {
		const float v = std::max({ s.visibility.x, s.visibility.y, s.visibility.z });
		if (v <= 0.0f) return path_colours::blocked;
		if (v < 0.999f) return path_colours::tinted;
		return path_colours::lit;
	}

	// Where the ray that reached a vertex ends: on the surface, or far along it
	// when it left the scene.
	inline Vector3 ray_end(const raytrail::raytracing::PathVertex& v) {
		return v.hit == raytrail::raytracing::PathVertex::Hit::Sky
			? Vector3Add(v.ray_origin, Vector3Scale(v.ray_direction, kOpenRayLength)) : v.position;
	}

	// Where a ray from `from` to `to` ends while `reveal` of it (0..1) has
	// grown in, eased in and out. A ray that leaves the scene (`open`) grows
	// evenly on screen toward its vanishing point instead: z e / (1 - e) along
	// it, z being how far from the eye it starts.
	inline Vector3 revealed_end(const Vector3& from, const Vector3& to, bool open, float reveal, const Vector3& eye) {
		if (reveal >= 1.0f) return to;
		const float r = std::max(0.0f, reveal);
		const float e = r * r * (3.0f - 2.0f * r);
		if (!open) return Vector3Lerp(from, to, e);
		const Vector3 d = Vector3Subtract(to, from);
		const float length = Vector3Length(d);
		if (length <= 0.0f) return from;
		const float z = std::max(1.0f, Vector3Distance(eye, from));
		return Vector3Add(from, Vector3Scale(d, std::min(1.0f, z * e / std::max(1e-3f, 1.0f - e) / length)));
	}

	// What the inspector draws that the mouse can point at: the ray that
	// reaches a vertex of a path (the path shown, or a faint sample's), a
	// shadow ray of the path shown, or a vertex of the path shown (its
	// numbered dot, where its rays meet).
	struct RayId {
		enum class Kind : uint8_t { None, Path, Shadow, Vertex };
		Kind kind = Kind::None;
		int sample = -1; // a faint sample's number, or -1: the path shown
		int vertex = 0;  // the vertex the ray reaches (Path) or leaves from (Shadow), or the vertex (Vertex)
		int shadow = 0;  // which of that vertex's shadow rays
		bool operator==(const RayId&) const = default;
		explicit operator bool() const { return kind != Kind::None; }
	};

	// What the path inspector draws, in the world, for one frame: the rays as
	// far as the playback has revealed them, the dots and the numbered
	// vertices. Built once, then drawn by each view: over the image from the
	// render camera, or in the Trail View from a camera of its own.
	struct PathOverlay {
		struct Line {
			Vector3 a, b;
			::Color colour;
			float width;       // in pixels, before the UI scale
			RayId id{};        // the ray it draws (none: the normal at a point)
			bool halo = false; // the glow around a ray under the mouse or selected, under its line
		};
		struct Dot { Vector3 p; ::Color colour; float radius; };
		// A numbered vertex: bold while it's the one in the list or the
		// playback's, and with a glow ring while the mouse is on it or it's
		// selected (glow: the ring's opacity).
		struct Marker { Vector3 p; int number; bool hot; unsigned char glow = 0; };
		struct Label { Vector3 p; const char* text; ::Color colour; }; // the words in English: tr() where they're drawn
		std::vector<Line> lines;     // the faint paths first, then the shadow rays, then the path
		std::vector<Dot> dots;
		std::vector<Marker> markers; // the vertices the path has reached
		std::vector<Label> labels;
		// What a view frames: where the path lands, however much of it shows,
		// and the spots its first vertex's shadow rays aim at, on the lights that
		// are somewhere (not a directional one or the sky).
		std::vector<Vector3> vertices;
		std::vector<Vector3> lights;
		bool pixel = false;          // a pixel is picked, at `uv` of the image (0..1)
		Vector2 uv{};
		uint32_t pick = 0;           // changes with every new pixel or point picked
		// While the path plays back: the ray of the step on screen, from its
		// start to as far as it has grown (for a camera following it).
		bool focused = false;
		Vector3 focus_from{}, focus_to{};
		// While a BVH walk plays back (bvh_walk_view.hpp): the box or shape of
		// the step on screen, as a sphere around it (for a camera following it).
		bool boxed = false;
		Vector3 box_centre{};
		float box_radius = 0.0f;
		bool empty() const { return lines.empty() && markers.empty(); }
	};

	// What the overlay is built from: the path shown and its playback, the
	// faint samples (or none), whether they all leave one point, the vertex to
	// draw bold, the rays under the mouse and selected (drawn again on top,
	// with a glow; for a vertex, the rays that bring it light), and the render
	// camera's eye (how far open rays have grown, how big a point's lobe is
	// drawn).
	struct PathOverlayInput {
		const raytrail::raytracing::PathRecord* record = nullptr;
		const std::vector<raytrail::raytracing::PathRecord>* samples = nullptr;
		const std::vector<PathStep>* steps = nullptr;
		const PathPlayback* playback = nullptr;
		bool point = false;
		int hovered = -1;
		RayId hovered_ray{}, selected_ray{};
		Vector3 eye{};
		// The deepest vertex the faint samples show (-1: as deep as the playback
		// has gone, all of them at its end). The path shown up to a step, its
		// samples go no deeper, even when the path ended before that step.
		int sample_depth = -1;
	};

	inline PathOverlay build_path_overlay(const PathOverlayInput& in) {
		using raytrail::raytracing::PathRecord;
		using raytrail::raytracing::PathVertex;
		using raytrail::raytracing::ShadowSample;
		PathOverlay o;
		if (!in.record || in.record->empty() || !in.steps || !in.playback) return o;
		const PathRecord& rec = *in.record;
		if (in.point && rec.vertices[0].hit == PathVertex::Hit::Sky) return o;
		const std::vector<PathStep>& steps = *in.steps;
		const PathPlayback& playback = *in.playback;
		const int n = static_cast<int>(steps.size());

		std::vector<int> ray_step(rec.vertices.size(), 0); // vertex -> the step of the ray that reaches it
		for (int s = 0; s < n; ++s)
			if (steps[s].kind == PathStep::Kind::Ray && steps[s].vertex < static_cast<int>(ray_step.size())) ray_step[steps[s].vertex] = s;
		// The vertex the playback is on, drawn bold like a vertex hovered in the list.
		const bool playing_back = !playback.at_end(n);
		const int current = playback.current(n);
		const int on_vertex = playing_back && current >= 0 ? steps[current].vertex : -1;
		// How much of the ray reaching depth `vertex` shows: the faint paths
		// follow the playback one depth at a time, all shown at its end.
		const auto depth_reveal = [&](int vertex) {
			if (in.sample_depth >= 0 && vertex > in.sample_depth) return 0.0f;
			if (playback.at_end(n)) return 1.0f;
			return vertex < static_cast<int>(ray_step.size()) ? playback.reveal(ray_step[vertex], n) : 0.0f;
		};
		const auto add_ray = [&](const Vector3& from, const Vector3& to, bool open, float reveal, ::Color colour, float width, RayId id) {
			if (reveal > 0.0f) o.lines.push_back({ from, revealed_end(from, to, open, reveal, in.eye), colour, width, id });
		};

		// The faint samples, thin, as deep as the playback has gone. A point's
		// samples share their first ray, drawn with the path.
		if (in.samples && !in.samples->empty()) {
			const int alpha = std::clamp(static_cast<int>(600.0f / std::sqrt(static_cast<float>(in.samples->size()))), 40, 150);
			for (size_t k = 0; k < in.samples->size(); ++k) {
				const PathRecord& r = (*in.samples)[k];
				for (size_t i = in.point ? 1 : 0; i < r.vertices.size(); ++i) {
					const float reveal = depth_reveal(static_cast<int>(i));
					if (reveal <= 0.0f) break;
					const PathVertex& v = r.vertices[i];
					const bool open = v.hit == PathVertex::Hit::Sky;
					add_ray(v.ray_origin, ray_end(v), open, reveal, with_alpha(arriving_colour(r, i), alpha), 1.0f,
						{ RayId::Kind::Path, static_cast<int>(k), static_cast<int>(i) });
					if (!open && reveal >= 1.0f) o.dots.push_back({ v.position, with_alpha(::Color{ 255, 255, 255, 255 }, alpha), 1.75f });
				}
			}
		}

		// A point: its normal, and its lobe, a dot on each sample's first
		// bounce, all as far from the point (a share of its distance from the
		// eye, so that it shows at about the same size from there).
		if (in.point) {
			const PathVertex& p = rec.vertices[0];
			const float reach = 0.15f * std::max(1e-3f, Vector3Distance(in.eye, p.position));
			const Vector3 tip = Vector3Add(p.position, Vector3Scale(p.normal, reach * 0.7f));
			o.lines.push_back({ p.position, tip, path_colours::normal, 1.5f });
			o.labels.push_back({ tip, "n", path_colours::normal });
			if (in.samples && depth_reveal(1) >= 1.0f) {
				for (const PathRecord& r : *in.samples) {
					if (r.vertices.size() < 2) continue;
					o.dots.push_back({ Vector3Add(p.position, Vector3Scale(r.vertices[1].ray_direction, reach)),
						with_alpha(ray_colour(r.vertices[0].next), 210), 2.25f });
				}
			}
		}

		// The shadow rays, under the path. Each step shows less than the one
		// before, so the first one hidden ends the walk.
		for (int s = 0; s < n; ++s) {
			const float reveal = playback.reveal(s, n);
			if (reveal <= 0.0f) break;
			if (steps[s].kind != PathStep::Kind::Shadows) continue;
			const int i = steps[s].vertex;
			const bool hot = i == in.hovered || i == on_vertex;
			const std::vector<ShadowSample>& shadows = rec.vertices[i].shadows;
			for (size_t k = 0; k < shadows.size(); ++k) {
				const ShadowSample& sh = shadows[k];
				const bool open = !(sh.length < 1e30f);
				const Vector3 end = Vector3Add(sh.origin, Vector3Scale(sh.direction, open ? kOpenRayLength : sh.length));
				add_ray(sh.origin, end, open, reveal, shadow_colour(sh), hot ? 2.5f : 1.25f, { RayId::Kind::Shadow, -1, i, static_cast<int>(k) });
			}
		}

		// The path: the first ray (from the camera, or to the point), then each bounce.
		for (int s = 0; s < n; ++s) {
			const float reveal = playback.reveal(s, n);
			if (reveal <= 0.0f) break;
			if (steps[s].kind != PathStep::Kind::Ray) continue;
			const int i = steps[s].vertex;
			const PathVertex& v = rec.vertices[i];
			const bool hot = i == in.hovered || i == on_vertex;
			add_ray(v.ray_origin, ray_end(v), v.hit == PathVertex::Hit::Sky, reveal, arriving_colour(rec, static_cast<size_t>(i)), hot ? 4.0f : 2.0f,
				{ RayId::Kind::Path, -1, i });
		}

		// The ray under the mouse and the one selected, again on top of the
		// rest: a glow under it, and the ray itself, opaque and a little wider.
		// (The last line drawing it: a faint sample's copy of the path's own
		// ray lies under the path's.)
		const auto highlight = [&](const RayId& id, unsigned char glow, float wider) {
			if (!id) return;
			for (size_t j = o.lines.size(); j-- > 0;) {
				if (!(o.lines[j].id == id)) continue;
				PathOverlay::Line line = o.lines[j];
				o.lines.push_back({ line.a, line.b, with_alpha(path_colours::glow, glow), std::max(line.width, 2.0f) + wider + 5.0f, id, true });
				line.colour = with_alpha(line.colour, 255);
				line.width = std::max(line.width, 2.0f) + wider;
				o.lines.push_back(line);
				return;
			}
		};
		// A vertex: the rays that bring it light, its shadow rays and the
		// bounce ray that leaves it (light comes back along it).
		const auto light_up = [&](const RayId& id, unsigned char glow, float wider) {
			if (id.kind != RayId::Kind::Vertex) {
				highlight(id, glow, wider);
				return;
			}
			if (id.vertex < 0 || id.vertex >= static_cast<int>(rec.vertices.size())) return;
			const std::vector<ShadowSample>& shadows = rec.vertices[static_cast<size_t>(id.vertex)].shadows;
			for (size_t k = 0; k < shadows.size(); ++k) highlight({ RayId::Kind::Shadow, -1, id.vertex, static_cast<int>(k) }, glow, wider);
			highlight({ RayId::Kind::Path, -1, id.vertex + 1 }, glow, wider);
		};
		if (!(in.hovered_ray == in.selected_ray)) light_up(in.hovered_ray, 110, 0.5f);
		light_up(in.selected_ray, 200, 1.5f);

		for (const PathVertex& v : rec.vertices)
			if (v.hit != PathVertex::Hit::Sky) o.vertices.push_back(v.position);
		if (!rec.vertices.empty())
			for (const ShadowSample& sh : rec.vertices.front().shadows)
				if (sh.light == ShadowSample::Light::Point || sh.light == ShadowSample::Light::Emitter)
					o.lights.push_back(Vector3Add(sh.origin, Vector3Scale(sh.direction, sh.length)));

		// The ray of the step on screen while playing back: the one growing in,
		// or, at a vertex's shadow rays, the ray that reached it.
		if (playing_back && current >= 0) {
			const PathStep& st = steps[current];
			const PathVertex& v = rec.vertices[st.vertex];
			const bool growing = st.kind == PathStep::Kind::Ray;
			o.focused = true;
			o.focus_from = v.ray_origin;
			o.focus_to = growing ? revealed_end(v.ray_origin, ray_end(v), v.hit == PathVertex::Hit::Sky, playback.reveal(current, n), in.eye)
				: ray_end(v);
		}

		// The vertices the path has reached, numbered; the one under the mouse
		// or selected with a glow.
		const auto pointed = [&](const RayId& id, int vi) { return id.kind == RayId::Kind::Vertex && id.vertex == vi; };
		for (size_t i = 0; i < rec.vertices.size(); ++i) {
			if (playback.reveal(ray_step[i], n) < 1.0f) break;
			const PathVertex& v = rec.vertices[i];
			if (v.hit == PathVertex::Hit::Sky) continue;
			const int vi = static_cast<int>(i);
			const unsigned char glow = pointed(in.selected_ray, vi) ? 200 : pointed(in.hovered_ray, vi) ? 110 : 0;
			o.markers.push_back({ v.position, vi + 1, vi == in.hovered || vi == on_vertex || glow > 0, glow });
		}
		return o;
	}

	// How far a point is from a segment, on screen.
	inline float distance_to_segment(Vector2 p, Vector2 a, Vector2 b) {
		const Vector2 ab = Vector2Subtract(b, a);
		const float length2 = Vector2DotProduct(ab, ab);
		const float t = length2 > 0.0f ? std::clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / length2, 0.0f, 1.0f) : 0.0f;
		return Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
	}

	// What is drawn under `mouse` (screen pixels) in an overlay seen through
	// `projection`, within `radius` pixels: a numbered vertex first (its rays
	// all meet there), the nearest; else the nearest ray, the one drawn last
	// when two are as near. The path shown comes first: a faint sample's ray
	// takes it only when it is nearer by half the radius (a pixel's camera
	// rays all but overlap, and pointing at the path's shouldn't switch
	// samples). None when nothing is that close.
	inline RayId ray_at(const PathOverlay& o, const PathProjector& projection, Vector2 mouse, float radius) {
		RayId vertex{};
		float vertex_distance = radius;
		for (const PathOverlay::Marker& m : o.markers) {
			if (projection.depth(m.p) < PathProjector::kNear) continue;
			const float d = Vector2Distance(mouse, projection.screen(m.p));
			if (d <= vertex_distance) {
				vertex_distance = d;
				vertex = { RayId::Kind::Vertex, -1, m.number - 1 };
			}
		}
		if (vertex) return vertex;

		RayId best{};
		float best_score = std::numeric_limits<float>::max();
		for (const PathOverlay::Line& l : o.lines) {
			if (!l.id) continue;
			Vector2 a, b;
			if (!projection.segment(l.a, l.b, a, b)) continue;
			const float d = distance_to_segment(mouse, a, b);
			if (d > radius) continue;
			const float score = d + (l.id.sample >= 0 ? 0.5f * radius : 0.0f);
			if (score <= best_score) {
				best_score = score;
				best = l.id;
			}
		}
		return best;
	}

	// What the pixel gets through the ray that reaches vertex `i` of a path:
	// the light added there and at every vertex after it (path weight x light
	// added). The first ray brings back the whole sample.
	inline Vector3 brought_back(const raytrail::raytracing::PathRecord& r, int i) {
		Vector3 sum{};
		for (size_t j = static_cast<size_t>(std::max(0, i)); j < r.vertices.size(); ++j)
			sum = Vector3Add(sum, Vector3Multiply(r.vertices[j].throughput, r.vertices[j].emitted));
		return sum;
	}

	// The light arriving back along that ray, as this one sample estimates it:
	// what the ray brings back, before the path's weight on it.
	inline Vector3 radiance_along(const raytrail::raytracing::PathRecord& r, int i) {
		if (i < 0 || i >= static_cast<int>(r.vertices.size())) return {};
		const Vector3 back = brought_back(r, i), weight = r.vertices[static_cast<size_t>(i)].throughput;
		const auto over = [](float x, float y) { return y > 0.0f ? x / y : 0.0f; };
		return { over(back.x, weight.x), over(back.y, weight.y), over(back.z, weight.z) };
	}

	// The light arriving at vertex i of a path, and what the vertex sends back
	// of it along the ray that reached it, as this one sample estimates it.
	// What it sends back is its own light (the lights it samples, each through
	// a shadow ray, and the ambient fill; or an emitter's or the sky's light)
	// plus what its bounce ray brings back to it, weighed by the bounce.
	struct ArrivingLight {
		Vector3 own{};         // its own light (PathVertex::emitted): a surface's lights and ambient fill, or an emitter's or the sky's
		Vector3 lights{};      // of a surface's, what comes through its shadow rays (each one's: ShadowSample::radiance)
		Vector3 ambient{};     // and the ambient fill, the rest of it
		Vector3 bounce_in{};   // the radiance arriving along its bounce ray (none when the path stopped)
		Vector3 bounce{};      // what that adds to what it sends back: bounce_in x the bounce weight
		Vector3 sent_back{};   // all it sends back along the ray that reached it (radiance_along)
	};
	inline ArrivingLight arriving_light(const raytrail::raytracing::PathRecord& r, int i) {
		using raytrail::raytracing::PathVertex;
		ArrivingLight a;
		if (i < 0 || i >= static_cast<int>(r.vertices.size())) return a;
		const PathVertex& v = r.vertices[static_cast<size_t>(i)];
		a.own = v.emitted;
		for (const raytrail::raytracing::ShadowSample& s : v.shadows) a.lights = Vector3Add(a.lights, s.radiance);
		if (v.hit == PathVertex::Hit::Surface) a.ambient = Vector3Max(Vector3Subtract(v.emitted, a.lights), Vector3{});
		a.sent_back = radiance_along(r, i);
		a.bounce_in = radiance_along(r, i + 1);
		a.bounce = Vector3Max(Vector3Subtract(a.sent_back, v.emitted), Vector3{});
		return a;
	}

	// The light samples bring back, bounce by bounce: entry k is the mean over
	// them of what their vertex k adds (path weight x light added there), the
	// light their k-th bounce ray finds (0: the camera ray's, or the point's
	// own). The entries add up to the samples' mean, before the firefly clamp.
	inline std::vector<Vector3> light_by_bounce(const std::vector<raytrail::raytracing::PathRecord>& samples) {
		std::vector<Vector3> layers;
		if (samples.empty()) return layers;
		for (const raytrail::raytracing::PathRecord& r : samples) {
			if (layers.size() < r.vertices.size()) layers.resize(r.vertices.size(), Vector3{});
			for (size_t i = 0; i < r.vertices.size(); ++i)
				layers[i] = Vector3Add(layers[i], Vector3Multiply(r.vertices[i].throughput, r.vertices[i].emitted));
		}
		const float n = static_cast<float>(samples.size());
		for (Vector3& l : layers) l = Vector3Scale(l, 1.0f / n);
		return layers;
	}

	// ---- The Trail View's camera ----

	// A camera orbiting a target: from `yaw` around the vertical (0 sits on the
	// +z side of the target) and `pitch` above the horizon, in radians, and
	// `distance` away. The Trail View's camera, and what its animation track keys.
	struct OrbitCamera {
		// How far above or below the horizon it goes (radians): short of
		// straight up or down, where the yaw would stop meaning anything.
		static constexpr float kMaxPitch = 1.5f;

		Vector3 target{};
		float yaw = 0.8f, pitch = 0.5f, distance = 12.0f;
		Vector3 eye() const {
			const float cp = std::cos(pitch);
			return Vector3Add(target, Vector3Scale({ cp * std::sin(yaw), std::sin(pitch), cp * std::cos(yaw) }, distance));
		}
	};

	// The orbit camera as the editor's fly camera (raytrail::camera, which
	// moves the Scene View's) keeps a camera: at its eye, with a rotation in
	// degrees, x the pitch and y the yaw, looking along (sin y cos x, sin x,
	// cos y cos x). It looks from its eye to its target: the other way from
	// where yaw and pitch put the eye, seen from the target.
	inline Vector3 fly_rotation(const OrbitCamera& o) {
		return { -o.pitch * RAD2DEG, (o.yaw + PI) * RAD2DEG, 0.0f };
	}

	// And back: the camera at `eye` with the fly rotation `rotation` (its
	// pitch kept to the orbit's), its target `distance` in front of it.
	inline OrbitCamera orbit_from_fly(const Vector3& eye, const Vector3& rotation, float distance) {
		OrbitCamera o;
		o.yaw = rotation.y * DEG2RAD - PI;
		o.pitch = std::clamp(-rotation.x * DEG2RAD, -OrbitCamera::kMaxPitch, OrbitCamera::kMaxPitch);
		o.distance = distance;
		o.target = Vector3Subtract(eye, o.eye()); // o.eye(), with the target at the origin: the eye's offset from it
		return o;
	}

	// The angle from a to b the short way round, in (-pi, pi].
	inline float angle_delta(float a, float b) {
		float d = std::fmod(b - a, 2.0f * PI);
		if (d > PI) d -= 2.0f * PI;
		else if (d <= -PI) d += 2.0f * PI;
		return d;
	}

	// u of the way (0..1) from one orbit to another: the target along a line,
	// the yaw the short way round, the distance by ratio (a zoom from 1 to
	// 100 passes 10 halfway, as it looks).
	inline OrbitCamera blend_orbit(const OrbitCamera& a, const OrbitCamera& b, float u) {
		OrbitCamera o;
		o.target = Vector3Lerp(a.target, b.target, u);
		o.yaw = a.yaw + angle_delta(a.yaw, b.yaw) * u;
		o.pitch = a.pitch + (b.pitch - a.pitch) * u;
		const float da = std::max(a.distance, 1e-3f), db = std::max(b.distance, 1e-3f);
		o.distance = da * std::pow(db / da, u);
		return o;
	}

	// Where the Trail View's camera goes to follow a ray from `from` to `to`
	// (the part of it grown so far): onto the ray's last stretch, from the side
	// and a little above and behind, far enough to see it. A ray off to the
	// sky is followed for its first few units.
	inline OrbitCamera follow_camera(const Vector3& from, const Vector3& to) {
		const Vector3 d = Vector3Subtract(to, from);
		const float length = Vector3Length(d);
		const Vector3 dir = length > 1e-5f ? Vector3Scale(d, 1.0f / length) : Vector3{ 0.0f, 0.0f, -1.0f };
		Vector3 side = Vector3CrossProduct(dir, { 0.0f, 1.0f, 0.0f });
		side = Vector3Length(side) > 1e-3f ? Vector3Normalize(side) : Vector3{ 1.0f, 0.0f, 0.0f };
		const float seen = std::min(length, 6.0f);
		const Vector3 view = Vector3Normalize(Vector3Add(Vector3Add(Vector3Scale(side, 0.9f), { 0.0f, 0.45f, 0.0f }), Vector3Scale(dir, -0.3f)));
		OrbitCamera o;
		o.target = Vector3Add(from, Vector3Scale(dir, seen * 0.6f));
		o.distance = std::max(1.5f, 1.3f * seen);
		o.pitch = std::asin(std::clamp(view.y, -0.99f, 0.99f));
		o.yaw = std::atan2(view.x, view.z);
		return o;
	}

	// A point the Trail View keeps in its frame, with the scene `around` it.
	struct FramedPoint {
		Vector3 p{};
		float around = 0.0f;
	};

	// What the Trail View frames: the render camera's eye, first, and the path's
	// first vertex (the surface of the picked pixel, or the picked point) with
	// some of the scene around it; then the rest of the path and the lights that
	// vertex looks for, where they stay within twice the eye's distance of it.
	// A bounce that lands far away (a grazing ray across a floor that runs to the
	// horizon) would otherwise push the camera back until the scene is a dot; it
	// is still drawn, past the edge of the frame. `vertices` and `lights` as
	// PathOverlay's; with no vertices (a pixel of sky), a point a few units along
	// `forward` stands for them.
	inline std::vector<FramedPoint> framed_points(const Vector3& eye, const Vector3& forward, const std::vector<Vector3>& vertices,
		const std::vector<Vector3>& lights) {
		if (vertices.empty()) return { { eye }, { Vector3Add(eye, Vector3Scale(forward, 5.0f)) } };
		const Vector3& first = vertices.front();
		const float away = Vector3Distance(eye, first);
		std::vector<FramedPoint> points = { { eye }, { first, 0.15f * away } };
		const auto add = [&](const Vector3& p) {
			if (Vector3Distance(p, first) <= 2.0f * away) points.push_back({ p });
		};
		for (size_t i = 1; i < vertices.size(); ++i) add(vertices[i]);
		for (const Vector3& p : lights) add(p);
		return points;
	}

	// The Trail View's camera on `points`, from where `yaw` and `pitch` put it
	// (as OrbitCamera's), in a view of `fov` degrees from top to bottom, `aspect`
	// times as wide as it is high: near enough to see them well, and as much
	// further back as it takes to have them all in view, which in a view
	// narrower than it is high can be a lot.
	inline OrbitCamera framing_orbit(const std::vector<FramedPoint>& points, float yaw, float pitch, float fov, float aspect) {
		OrbitCamera o;
		o.yaw = yaw;
		o.pitch = pitch;
		if (points.empty()) return o;
		const Vector3 into = Vector3Normalize(Vector3Subtract(o.target, o.eye()));
		const Vector3 across = Vector3Normalize(Vector3CrossProduct(into, { 0.0f, 1.0f, 0.0f }));
		const Vector3 up = Vector3CrossProduct(across, into);

		Vector3 lo = points.front().p, hi = lo;
		for (const FramedPoint& f : points) {
			lo = Vector3Min(lo, f.p);
			hi = Vector3Max(hi, f.p);
		}
		const float middle = 0.5f * Vector3DotProduct(Vector3Add(lo, hi), into); // how deep the target is
		const float radius = std::max(0.5f, 0.5f * Vector3Distance(lo, hi));
		const float half = fov * 0.5f * DEG2RAD;

		// Along one of the view's axes, how deep the camera can stand (`into`
		// grows away from it) for every point to show at most `t` times its
		// depth to either side of the centre, and where along the axis that is.
		const auto fit = [&](const Vector3& axis, float t, float& centre) {
			float low = std::numeric_limits<float>::max(), high = -low;
			for (const FramedPoint& f : points) {
				const float at = Vector3DotProduct(f.p, axis), spread = t * Vector3DotProduct(f.p, into);
				const float around = f.around * std::sqrt(1.0f + t * t);
				low = std::min(low, at - around + spread);
				high = std::max(high, at + around - spread);
			}
			centre = 0.5f * (low + high);
			return (low - high) / (2.0f * t);
		};
		// Short of the edges, and of the toolbar and the help along two of them.
		float x = 0.0f, y = 0.0f;
		const float depth = std::min(fit(across, 0.92f * std::tan(half) * aspect, x), fit(up, 0.82f * std::tan(half), y));
		o.target = Vector3Add(Vector3Add(Vector3Scale(across, x), Vector3Scale(up, y)), Vector3Scale(into, middle));
		o.distance = std::max(middle - depth, 0.9f * radius / std::sin(half));
		return o;
	}

} // namespace editor
