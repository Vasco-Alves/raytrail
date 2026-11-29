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

		// A segment, cut where it passes behind the eye. False if all of it is behind.
		bool segment(Vector3 a, Vector3 b, Vector2& sa, Vector2& sb) const {
			const float za = depth(a), zb = depth(b);
			if (za < kNear && zb < kNear) return false;
			if (za < kNear) a = Vector3Lerp(a, b, (kNear - za) / (zb - za));
			else if (zb < kNear) b = Vector3Lerp(b, a, (kNear - zb) / (za - zb));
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
	// off by about sigma / sqrt(N), its standard error; and the mean after
	// each sample, settling as more come in, shows that error shrink.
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

} // namespace editor
