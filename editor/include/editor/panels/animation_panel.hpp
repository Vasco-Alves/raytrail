#pragma once

#include "editor/core/scene_animation.hpp"
#include "editor/core/icommands.hpp"

#include <raytrail/ecs/ecs.hpp>
#include <functional>

namespace editor {

	class PathInspectorPanel;
	class TrailViewPanel;

	// What the animation drives in the path inspector (Render mode): the Trail
	// View's camera, how far the inspected path has played back and how many
	// of its samples show. Null when there is nothing to drive (out of Render
	// mode, the Path Inspector closed).
	struct InspectorTargets {
		PathInspectorPanel* inspector = nullptr;
		TrailViewPanel* trail = nullptr;
	};

	// Applies the path inspector's tracks at time t to the targets there are
	// (the Trail View's camera only while it's on its keys).
	void apply_inspector_tracks(const SceneAnimation& anim, float t, const InspectorTargets& targets);

	// Timeline panel: a visual track view of the animation. The ruler scrubs the
	// playhead, keyframes are draggable diamonds (click to select, right-click for
	// options, double-click to jump), keys are captured AT the playhead from the
	// scene's current state, and the selected key can be retimed / value-edited /
	// re-captured / deleted below the timeline. Ctrl+scroll zooms the timeline.
	// All keyframe edits go through the command history (undoable).
	class AnimationPanel {
	public:
		void on_imgui_render(SceneAnimation& anim,
			raytrail::components::TransformComponent& cam_transform,
			raytrail::components::CameraComponent& camera,
			raytrail::systems::RaytracerSystem& raytracer,
			raytrail::Entity selected_entity,
			bool in_render_mode,
			editor::CommandHistory& history,
			const std::function<void()>& request_render,
			const InspectorTargets& targets);

		// Advances preview playback (at the animation's speed); call once per
		// frame with dt. Paused, it keeps a Trail View camera that's on its keys
		// on them, at the playhead.
		void update_preview(float dt, SceneAnimation& anim,
			raytrail::components::TransformComponent& cam_transform,
			raytrail::components::CameraComponent& camera,
			raytrail::systems::RaytracerSystem& raytracer,
			bool in_render_mode,
			const InspectorTargets& targets);

		bool is_previewing() const { return m_Previewing; }
		void stop_preview() { m_Previewing = false; }

	private:
		// Moves the whole animation (camera + environment + Light by bounce +
		// entity tracks, and the path inspector's) to t.
		void apply(SceneAnimation& anim, float t,
			raytrail::components::TransformComponent& cam_transform,
			raytrail::components::CameraComponent& camera,
			raytrail::systems::RaytracerSystem& raytracer,
			bool in_render_mode,
			const InspectorTargets& targets);

		// --- Playback ---
		float m_Time = 0.0f;       // playhead (timeline seconds)
		bool  m_Previewing = false;
		bool  m_Loop = true;

		// --- Track creation ---
		int m_NewTrackComp = 0;    // combo index for the add-track component

		// --- Timeline view ---
		float m_Zoom = 1.0f;       // 1 = fit; Ctrl+scroll zooms, Fit resets

		// --- Selection (which key is selected) ---
		// m_SelTrack: kSelNone, a fixed track (negative ids below), or an
		// entity-track index.
		static constexpr int kSelNone = -2;
		static constexpr int kSelCamera = -1;
		static constexpr int kSelEnv = -3;
		static constexpr int kSelTrail = -4;
		static constexpr int kSelPlayback = -5;
		static constexpr int kSelSamples = -6;
		static constexpr int kSelLight = -7;
		static constexpr int kSelWalk = -8;
		int  m_SelTrack = kSelNone;
		int  m_SelKey = -1;

		// --- Drag state ---
		bool  m_DraggingKey = false;
		bool  m_DraggingPlayhead = false;
		float m_DragStartTime = 0.0f; // key time when the drag began (undo no-op check)

		// --- Undo snapshot for in-progress widget edits (drag fields etc.) ---
		SceneAnimation m_BeforeEdit;
		bool m_BeforeEditValid = false;
	};

} // namespace editor
