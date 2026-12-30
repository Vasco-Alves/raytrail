// Learn mode (the Learn page, learn/learn_panel.hpp; the lessons, learn/lessons.hpp):
// going into it and out of it, the Learn workspace, starting a lesson, setting the
// lab up as each of its steps begins, and ending it.

#include "editor/core/editor_app.hpp"
#include "editor/ui/toast.hpp"

#include "editor/ui/i18n.hpp"
#include <raymath.h>
#include <raytrail/core/engine.hpp>
#include <raytrail/core/logger.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/systems/transform_system.hpp>

#include <cmath>
#include <system_error>
#include <utility>

namespace editor {

	void EditorApp::aim_editor_camera(Vector3 position, Vector3 target, float fov) {
		m_EditorCameraTransform.position = position;
		// As raytrail::camera turns it: the yaw about y from +z, the pitch up from level.
		const Vector3 d = Vector3Subtract(target, position);
		m_EditorCameraTransform.rotation.y = std::atan2(d.x, d.z) * RAD2DEG;
		m_EditorCameraTransform.rotation.x = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)) * RAD2DEG;
		m_EditorCamera.target = target;
		m_EditorCamera.fov = fov;
		m_OrbitTarget = target;
	}

	EditorApp::LabState EditorApp::capture_lab() const {
		const auto& rt = m_Raytracer;
		LabState lab;
		lab.view = rt.debug_view;
		lab.light_bounce = rt.light_bounce;
		lab.light_bounce_only = rt.light_bounce_only;
		lab.preview_samples = rt.preview_samples;
		lab.max_bounces = rt.max_bounces;
		lab.gi = rt.enable_indirect;
		lab.soft_shadows = rt.enable_soft_shadows;
		lab.reflections = rt.enable_reflections;
		lab.refraction = rt.enable_refraction;
		lab.techniques = rt.techniques;
		lab.compare = rt.compare;
		lab.compare_split = rt.compare_split;
		lab.triangles_shown = m_ViewportPanel.triangles.shown;
		lab.noise_filter = rt.noise_filter;
		lab.aperture = rt.aperture;
		lab.focus_distance = rt.focus_distance;
		lab.cost_scale = rt.bvh_cost_max;
		lab.noise_scale = rt.noise_max;
		lab.environment = raytrail::scene::environment(raytrail::get_registry());
		lab.camera_transform = m_EditorCameraTransform;
		lab.camera = m_EditorCamera;
		lab.orbit_target = m_OrbitTarget;
		lab.path_samples_shown = m_PathInspectorPanel.show_samples();
		lab.path_sample_count = m_PathInspectorPanel.sample_count();
		return lab;
	}

	void EditorApp::restore_lab(const LabState& lab) {
		auto& rt = m_Raytracer;
		rt.light_bounce = lab.light_bounce;
		rt.light_bounce_only = lab.light_bounce_only;
		rt.preview_samples = lab.preview_samples;
		rt.max_bounces = lab.max_bounces;
		rt.enable_indirect = lab.gi;
		rt.enable_soft_shadows = lab.soft_shadows;
		rt.enable_reflections = lab.reflections;
		rt.enable_refraction = lab.refraction;
		rt.compare_split = lab.compare_split;
		m_ViewportPanel.triangles.shown = lab.triangles_shown;
		rt.noise_filter = lab.noise_filter;
		rt.aperture = lab.aperture;
		rt.focus_distance = lab.focus_distance;
		rt.bvh_cost_max = lab.cost_scale;
		rt.noise_max = lab.noise_scale;
		// (Not an edit: the scene isn't marked changed, as Learn's setup didn't.)
		raytrail::scene::set_environment(raytrail::get_registry(), lab.environment);
		m_EditorCameraTransform = lab.camera_transform;
		m_EditorCamera = lab.camera;
		m_OrbitTarget = lab.orbit_target;
		m_PathInspectorPanel.set_show_samples(lab.path_samples_shown);
		m_PathInspectorPanel.set_sample_count(lab.path_sample_count);
		set_tracer(lab.view, lab.techniques, lab.compare);
		if (m_SceneState == SceneState::Render) rt.reset_accumulation();
	}

	// ====================================================================
	// INTO LEARN AND OUT OF IT
	// ====================================================================

	void EditorApp::enter_learn() {
		if (!m_IsProjectLoaded || m_Workspace == Workspace::Learn) return;
		if (m_SceneState == SceneState::Play) on_stop();
		end_fly();
		// What Create has, to come back when Learn is left.
		m_CreateState.lab = capture_lab();
		m_CreateState.scene = m_CurrentScenePath;
		const LayoutFamily from = layout_family();
		m_Workspace = Workspace::Learn;
		switch_layout(from);
	}

	void EditorApp::leave_learn(bool keep_scene) {
		if (m_Workspace != Workspace::Learn) return;
		if (m_SceneState == SceneState::Play) on_stop();
		end_fly();
		if (m_LearnPanel.taking()) m_LearnPanel.end();
		const LayoutFamily from = layout_family();
		m_Workspace = Workspace::Create;
		switch_layout(from);
		const CreateState create = std::move(m_CreateState);
		m_CreateState = {};

		if (keep_scene) {
			// The scene, the camera and the tracer stay as the lesson left them, and
			// so do the Path Inspector and the Trail View, in Create's Render panels.
			m_PanelsRender.path_inspector = m_PanelsLearn.path_inspector;
			m_PanelsRender.trail_view = m_PanelsLearn.trail_view;
			ui::toast(ui::ToastKind::Info, m_CurrentScenePath.empty()
				? tr("The lesson's scene is yours now: Save (Ctrl+S) keeps it in this project.")
				: tr("The scene is in Create now."));
			save_engine_config();
			return;
		}
		m_PathInspectorPanel.clear();
		restore_lab(create.lab);
		// Create's scene, if a lesson took its place (asking first if the lesson's
		// was changed). An untitled one was asked about when the lesson began.
		if (!create.scene.empty() && create.scene != m_CurrentScenePath) request_open_scene(create.scene);
	}

	std::filesystem::path EditorApp::learn_workspace_path() const {
		return std::filesystem::path(GetApplicationDirectory()) / "learn_workspace";
	}

	void EditorApp::open_learn_workspace(int lesson, int step) {
		const std::filesystem::path path = learn_workspace_path();
		std::error_code ec;
		if (!std::filesystem::exists(path / "assets", ec)) {
			std::filesystem::create_directories(path, ec);
			if (ec) {
				raytrail::logger::error("Could not make the Learn workspace, " + path.generic_string() + ": " + ec.message());
				return;
			}
			create_project(path, false); // seeded with the demo, as a new project is
		} else {
			load_project(path, false);
		}
		if (!m_IsProjectLoaded) return;
		enter_learn();
		if (lesson >= 0) start_lesson(lesson, step);
	}

	// ====================================================================
	// LESSONS
	// ====================================================================

	void EditorApp::start_lesson(int lesson, int step) {
		if (lesson < 0 || lesson >= static_cast<int>(m_LearnPanel.lessons().size())) return;
		if (m_Workspace != Workspace::Learn) enter_learn();
		// Play runs on a copy of the scene that Stop puts back: stop first, as any
		// change of scene does.
		if (m_SceneState == SceneState::Play) on_stop();
		// A lesson with a scene of its own takes the scene's place: ask about the
		// one there first. A page lesson leaves it be.
		if (m_SceneDirty && m_LearnPanel.lessons()[lesson].has_scene()) {
			m_PendingAction = PendingAction::StartLesson;
			m_PendingLesson = lesson;
			m_PendingLessonStep = step;
			m_ShowUnsavedModal = true;
			return;
		}
		begin_lesson(lesson, step);
	}

	void EditorApp::begin_lesson(int lesson, int step) {
		if (lesson < 0 || lesson >= static_cast<int>(m_LearnPanel.lessons().size())) return;
		const lessons::Lesson& l = m_LearnPanel.lessons()[lesson];
		if (m_SceneState == SceneState::Play) on_stop();
		if (m_SceneState == SceneState::Render) exit_render_mode();
		m_PathInspectorPanel.clear();

		// A page lesson: its words and figures alone, the scene left as it is.
		if (!l.has_scene()) {
			m_LearnPanel.begin(lesson, step);
			return;
		}

		// Its scene, untitled (see the SceneLoadedEvent handler).
		m_LoadingLessonScene = true;
		const bool loaded = raytrail::scene_manager::load(l.scene_path.generic_string());
		m_LoadingLessonScene = false;
		if (!loaded) {
			raytrail::logger::error("Could not open the lesson's scene, " + l.scene_path.generic_string());
			return;
		}
		// Its shapes where they belong now, not on the next frame: the first step
		// may start the path tracer at once, which builds its scene from them.
		raytrail::systems::transform_update(raytrail::get_registry());
		m_LessonEnvironment = raytrail::scene::environment(raytrail::get_registry());
		m_PathInspectorPanel.clear();
		m_LearnPanel.begin(lesson, step);
		go_to_lesson_step(m_LearnPanel.step());
	}

	void EditorApp::go_to_lesson_step(int step) {
		if (!m_LearnPanel.taking()) return;
		const lessons::Lesson& lesson = m_LearnPanel.lessons()[m_LearnPanel.lesson()];
		// A step that is a page sets nothing up: the lab waits, and stops tracing (on_update),
		// for the next one that isn't.
		if (lesson.in_lab(step)) apply_lesson_setup(lessons::setup_at(lesson, step));
	}

	void EditorApp::apply_lesson_setup(const lessons::Setup& s) {
		if (m_SceneState == SceneState::Play) on_stop();
		const bool render = s.render.value_or(true);
		if (render && m_SceneState != SceneState::Render) enter_render_mode();
		else if (!render && m_SceneState == SceneState::Render) exit_render_mode();

		if (s.camera) aim_editor_camera(s.camera->position, s.camera->target, s.camera->fov);

		auto& rt = m_Raytracer;
		if (s.light_bounce) rt.light_bounce = *s.light_bounce;
		if (s.light_bounce_only) rt.light_bounce_only = *s.light_bounce_only;
		if (s.cost_scale) rt.bvh_cost_max = *s.cost_scale;
		if (s.noise_scale) rt.noise_max = *s.noise_scale;
		// The sky: the lesson scene's own, with what the steps so far set (not an
		// edit of the scene). From the scene's, so a step is the same however reached.
		{
			raytrail::scene::Environment env = m_LessonEnvironment;
			if (s.sky) env.intensity = *s.sky;
			if (s.ambient) env.ambient = *s.ambient;
			raytrail::scene::set_environment(raytrail::get_registry(), env);
		}
		if (s.samples) rt.preview_samples = *s.samples;
		if (s.max_bounces) rt.max_bounces = *s.max_bounces;
		if (s.gi) rt.enable_indirect = *s.gi;
		if (s.soft_shadows) rt.enable_soft_shadows = *s.soft_shadows;
		if (s.reflections) rt.enable_reflections = *s.reflections;
		if (s.refraction) rt.enable_refraction = *s.refraction;
		if (s.compare_split) rt.compare_split = *s.compare_split;
		if (s.triangles) m_ViewportPanel.triangles.shown = *s.triangles;
		if (s.noise_filter) rt.noise_filter = *s.noise_filter;
		if (s.aperture) rt.aperture = *s.aperture;
		if (s.focus_distance) rt.focus_distance = *s.focus_distance;
		auto techniques = rt.techniques;
		if (s.nee) techniques.nee = *s.nee;
		if (s.cosine) techniques.cosine = *s.cosine;
		if (s.roulette) techniques.roulette = *s.roulette;
		if (s.mis) techniques.mis = *s.mis;
		if (s.spread) techniques.spread = *s.spread;
		if (s.bvh) techniques.bvh = *s.bvh;
		set_tracer(s.view.value_or(rt.debug_view), techniques, s.compare.value_or(rt.compare));

		// The Path Inspector's pixel, and the Trail View (Render mode), in Learn's panels.
		if (s.trail_view) m_PanelsLearn.trail_view = *s.trail_view;
		if (s.path_samples) {
			m_PathInspectorPanel.set_show_samples(*s.path_samples > 0);
			if (*s.path_samples > 0) m_PathInspectorPanel.set_sample_count(*s.path_samples);
		}
		if (s.inspect) {
			using Kind = lessons::Inspect::Kind;
			if (s.inspect->kind == Kind::None) {
				m_PathInspectorPanel.clear();
			} else {
				m_PanelsLearn.path_inspector = true;
				// In front of the tabs docked with it: the step talks about what it
				// shows. Then back to the lesson, which this window and the Trail View,
				// if it opens now, would take the keyboard from: its arrow keys change step.
				m_FocusWindow = "Path Inspector";
				m_FocusAfter = "Learn";
				if (s.inspect->kind == Kind::Pixel) m_PathInspectorPanel.inspect_world(s.inspect->at);
				else m_PathInspectorPanel.inspect_world_point(s.inspect->at);
				m_PathInspectorPanel.request_steps(s.path_steps.value_or(0));
				if (s.play) m_PathInspectorPanel.request_play();
				// The camera ray's walk through the BVH, once its path is traced.
				if (s.walk_bvh.value_or(false)) m_PathInspectorPanel.walk_camera_ray();
				else m_PathInspectorPanel.stop_walking();
			}
		}
		if (m_SceneState == SceneState::Render) rt.reset_accumulation();
	}

	void EditorApp::end_lesson() {
		if (!m_LearnPanel.taking()) return;
		m_LearnPanel.end();
		m_PathInspectorPanel.clear();
	}

} // namespace editor
