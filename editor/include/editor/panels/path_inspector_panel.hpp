#pragma once

#include <imgui.h>

#include <raytrail/render/path_record.hpp>
#include <raytrail/render/raytracing_math.hpp>

#include "editor/panels/bvh_walk_view.hpp"
#include "editor/panels/path_view.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace raytrail::components {
	struct CameraComponent;
	struct TransformComponent;
}
namespace raytrail::systems {
	class RaytracerSystem;
}

namespace editor {

	// The path inspector (Render mode). Pick a pixel of the path-traced image
	// and see one of its paths drawn over the view, with what happened at each
	// vertex: the surface, the light samples and their shadow rays, the bounce
	// and what each step added to the pixel. Or pick a point of the world (or
	// take one from a path's vertex) and see the paths that leave it: the
	// shape of its lobe, and the Monte Carlo estimate of the light it sends
	// back, sample by sample. A path plays back step by step (the camera ray,
	// then each bounce and its shadow rays), and the paths of the first
	// samples are drawn faint around it, so their spread shows. The CPU
	// tracer re-traces the paths whenever the accumulation restarts, so they
	// follow the scene and the settings as they change; the GPU renders with
	// the same algorithm. And any ray of the path can walk the BVH: how the
	// BVH finds what the ray hits, box by box, played back in the views.
	class PathInspectorPanel {
	public:
		// `show_trail_view` is the Trail View's visibility, which the panel's cube
		// button toggles.
		void on_imgui_render(raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform,
			bool& show_trail_view);

		// While picking, a click in the viewport picks a pixel or a point
		// (instead of setting the depth-of-field focus).
		bool picking() const { return m_Picking != Pick::None; }
		// A click in the viewport while picking, as a fraction of the image (0..1).
		void pick(float u, float v);
		// The pixel that sees `at`, a point of the world, wherever the camera and
		// the image's size put it from frame to frame, until another pixel or a
		// point is picked (a lesson's step shows a pixel so).
		void inspect_world(Vector3 at);
		// The point `at` itself, as Pick a point takes one: the camera's ray to
		// it, kept fixed in the world (it must reach `at`, nothing in the way).
		void inspect_world_point(Vector3 at) {
			m_PointAt = at;
			m_PointAtPending = true;
			m_Follow = false;
		}
		// Walks the BVH for the camera ray of the path shown, from its start.
		void walk_camera_ray() { start_walk({ RayId::Kind::Path, -1, 0, 0 }); }
		void stop_walking() { stop_walk(); }
		// How the path shows once it is traced: its first `steps` steps (0: all
		// of it), or played back from its start.
		void request_steps(int steps) { m_StepsRequest = std::max(0, steps); }
		void request_play() { m_PlayRequest = true; }
		// A playback is going on: the path's, or the BVH walk's.
		bool playing() const { return m_Playback.playing() || m_WalkPlayback.playing(); }
		// Whether the paths of the first samples show faint around the path.
		void set_show_samples(bool show) { m_ShowSamples = show; }
		bool show_samples() const { return m_ShowSamples; }

		// The paths over the viewport image (origin and size: the image on screen).
		void draw_overlay(ImDrawList* draw_list, ImVec2 origin, ImVec2 size,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) const;

		// The rays in a view seen through `projection`, at the mouse (screen
		// pixels): the one under it is highlighted in every view; a click
		// selects it, and the panel shows all its properties. A faint sample's
		// ray makes that sample the path shown. select_ray is false when no ray
		// was there, and the click clears the selection.
		void hover_ray(const PathProjector& projection, Vector2 mouse);
		bool select_ray(const PathProjector& projection, Vector2 mouse);

		// What the panel draws this frame, in the world (the Trail View draws it too).
		const PathOverlay& overlay() const { return m_Overlay; }
		// Draws an overlay seen through `projection`: its lines (unless a view
		// draws them itself), dots, labels and numbered vertices.
		static void draw_projected(ImDrawList* draw_list, const PathProjector& projection, const PathOverlay& overlay, bool lines);
		// Light by bounce (light_by_bounce's entries): a bar per bounce with its
		// share of the light, the bounces the raytracer's view shows in the
		// accent (a bounce fading in or out, as far as it has). bar_width 0
		// fills the row.
		static void draw_light_by_bounce(const std::vector<Vector3>& layers, const raytrail::systems::RaytracerSystem& raytracer,
			float bar_width = 0.0f);

		// Forgets the pixel or point (Render mode ended).
		void clear();

		// What the animation's tracks drive: how far the playback has gone
		// through the path (0: nothing of it yet, 1: all of it) and how many
		// samples are drawn faint. A progress set now applies once this
		// frame's paths are traced, as their number of steps may change.
		float playback_progress() const;
		void set_playback_progress(float progress) { m_ProgressRequest = std::clamp(progress, 0.0f, 1.0f); }
		int sample_count() const { return m_SampleCount; }
		void set_sample_count(int count) { m_SampleCount = std::clamp(count, 4, 128); }
		// Traces the paths and builds what to draw outside the UI frame (the
		// frames of an exported animation).
		void refresh(raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);
		// While an exported animation draws its frames, a playing playback moves
		// on by their time (advance_playback, after each one), not the screen's:
		// a frame takes as long to render as it takes, and the video still plays
		// the path at its pace.
		void set_export_clock(bool on) { m_ExportClock = on; }
		void advance_playback(float dt) {
			m_Playback.update(dt, static_cast<int>(m_Steps.size()));
			m_WalkPlayback.update(dt, static_cast<int>(m_WalkSteps.size()));
		}

		// The BVH walk of a ray of the path shown (Walk the BVH, in the ray's
		// properties): how the BVH found what it hits, box by box, recorded on
		// the CPU (RaytracerSystem::walk_bvh) and played back step by step.
		// While it shows, the views draw it over the path, which goes faint.
		bool walking() const { return m_WalkOn; }
		// What the animation's BVH Walk track drives: how far the walk's
		// playback has gone (0: nothing of it yet, 1: all of it). A progress
		// set now applies once this frame's walk is recorded.
		float walk_progress() const;
		void set_walk_progress(float progress) { m_WalkProgressRequest = std::clamp(progress, 0.0f, 1.0f); }

	private:
		// What the paths start from: a pixel (each sample through its own spot
		// of it) or a point, the end of a ray fixed in the world (every sample
		// along the same ray).
		enum class Mode : uint8_t { Pixel, Point };
		enum class Pick : uint8_t { None, Pixel, Point };

		// Re-traces the paths when the pixel or point, the sample, the number
		// of samples shown or the image changed (the image's accumulation
		// restarted).
		void update_paths(raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);
		// Inspects the point a path's ray reached (the button on a vertex).
		// `u`: where across the image (0..1) it was picked, for the techniques
		// of that side of a split screen.
		void inspect_point(const raytrail::raytracing::Ray& ray, float u);
		// Where across the image the pixel or point shown was picked.
		float pick_u() const { return m_Mode == Mode::Pixel ? m_U : m_PointU; }
		// The window's contents.
		void draw_panel(const raytrail::systems::RaytracerSystem& raytracer, bool& show_trail_view);
		void draw_playback();
		void draw_samples(const raytrail::systems::RaytracerSystem& raytracer);
		void draw_vertex(const raytrail::raytracing::PathVertex& v, int index, bool last, const ImVec4& title_colour);
		// The selected ray: where it goes, how it was drawn, what it carries
		// and what it brings back.
		void draw_ray(const raytrail::systems::RaytracerSystem& raytracer);
		// The selected vertex: the light arriving there (from each light, the
		// ambient fill and back along its bounce ray) and what it sends back.
		void draw_arriving(const raytrail::systems::RaytracerSystem& raytracer);
		// The selected ray or vertex, while the path shown has it (none otherwise).
		RayId selected_ray() const;
		// What a step of the playback does, in a sentence or two.
		std::string step_caption(int step) const;
		// What to draw this frame (m_Overlay), seen from the render camera's eye.
		void build_overlay(const Vector3& eye);
		// Moves the playback where the animation asked, now that the paths are traced.
		void apply_progress_request();

		// The BVH walk: walks `ray` (a Path or Shadow ray of the path shown)
		// from its start, or stops walking.
		void start_walk(const RayId& ray);
		void stop_walk();
		// Records the walk again when its ray or the paths changed (on the
		// next sample, the same ray of that sample's path); none when the
		// path no longer has the ray.
		void update_walk(raytrail::systems::RaytracerSystem& raytracer);
		// The BVH Walk section: its playback, what each step does, the work so far.
		void draw_walk();
		// What a step of the walk does, in a sentence or two.
		std::string walk_caption(int step) const;
		// The ray walked, in words ("The camera ray", "Shadow ray to Point light 1").
		std::string walk_title() const;

		Pick m_Picking = Pick::None;
		Mode m_Mode = Mode::Pixel;
		bool m_HasPick = false;
		float m_U = 0.0f, m_V = 0.0f;  // the picked pixel, as a fraction of the image
		// The point: where this ray lands. Fixed in the world, so it stays put
		// while the camera moves around it.
		raytrail::raytracing::Ray m_PointRay{};
		float m_PointU = 0.5f;         // where across the image it was picked
		bool m_HasPoint = false;
		uint32_t m_PointId = 0;        // changes with every new point
		bool m_PointPending = false;   // a point clicked at (m_PendingU, m_PendingV), made a ray on the next update
		float m_PendingU = 0.0f, m_PendingV = 0.0f;
		// The pixel follows a point of the world (inspect_world): m_U and m_V are
		// where it shows, worked out before each trace.
		bool m_Follow = false;
		Vector3 m_FollowAt{};
		// A point of the world to inspect, made the camera's ray to it on the next update.
		bool m_PointAtPending = false;
		Vector3 m_PointAt{};
		int m_StepsRequest = -1;       // steps to show once the paths are traced (-1: none asked)
		// The steps a lesson asked for, held while the playback stays where they
		// put it, through the paths traced again (the image resized, the pixel
		// moved): where that is, and how deep the samples show meanwhile (see
		// PathOverlayInput::sample_depth). -1: nothing held.
		int m_StepsHeld = -1;
		float m_HeldPosition = -1.0f;
		int m_SampleDepth = -1;
		// Shows the held steps of the paths as now traced.
		void hold_steps();
		void release_steps() {
			m_StepsHeld = -1;
			m_SampleDepth = -1;
		}
		bool m_PlayRequest = false;    // play the path from its start once it is traced

		int m_Sample = 0;
		raytrail::raytracing::PathRecord m_Record;
		int m_Hovered = -1;            // vertex under the mouse in the list (-1: none)
		RayId m_Selected{};            // a ray of the path shown, whose properties the panel shows
		bool m_RevealRay = false;      // just selected: bring the panel forward, scrolled to the ray
		// The ray under the mouse in a view: the views find it while they draw,
		// after the overlay is built, so it shows on the next frame's.
		RayId m_RayHover{}, m_RayHoverNext{};

		// The playback of m_Record, and its steps.
		PathPlayback m_Playback;
		std::vector<PathStep> m_Steps;
		bool m_Played = false;         // the playback was used on this pixel
		float m_ProgressRequest = -1.0f; // a progress the animation asked for (-1: none)
		bool m_ExportClock = false;    // an export moves the playback on, not the screen's clock
		PathOverlay m_Overlay;         // what the views draw this frame
		uint32_t m_PickId = 0;         // changes with every new pixel or point

		// The paths of the first samples, drawn faint, and what they estimate.
		bool m_ShowSamples = true;
		int m_SampleCount = 32;
		std::vector<raytrail::raytracing::PathRecord> m_Samples;
		SampleStats m_Stats;           // of their values, after the firefly clamp
		Vector3 m_Direct{};            // a point's: the mean light its light samples add (and the ambient fill)
		Vector3 m_Indirect{};          // and the mean light its bounces bring back

		// The BVH walk, of the ray m_WalkRay of the path shown, and its playback.
		bool m_WalkOn = false;
		RayId m_WalkRay{};
		bool m_WalkDirty = false;      // record it again (its ray, or the paths, changed)
		bool m_WalkStart = false;      // just asked for: play it from its start once recorded
		raytrail::raytracing::BvhWalk m_Walk;
		std::vector<WalkStep> m_WalkSteps;
		PathPlayback m_WalkPlayback;
		float m_WalkProgressRequest = -1.0f; // a progress the animation asked for (-1: none)

		// What the paths were traced for: they are traced again when it changes.
		struct TraceKey {
			uint64_t restarts = 0;
			Mode mode = Mode::Pixel;
			int x = -1, y = -1, w = 0, h = 0, sample = -1, samples = -1;
			uint32_t point = 0;
			bool operator==(const TraceKey&) const = default;
		};
		TraceKey m_Key;
	};

} // namespace editor
