#pragma once

#include <raylib.h>
#include <string>
#include <vector>
#include <map>
#include <optional>
#include <filesystem>

#include <raytrail/core/application.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/systems/raytracer_system.hpp>

// --- Panels ---
#include "editor/panels/scene_hierarchy_panel.hpp"
#include "editor/panels/inspector_panel.hpp"
#include "editor/panels/content_browser_panel.hpp"
#include "editor/panels/console_panel.hpp"
#include "editor/panels/viewport_panel.hpp"
#include "editor/panels/path_inspector_panel.hpp"
#include "editor/panels/trail_view_panel.hpp"
#include "editor/panels/camera_preview_panel.hpp"
#include "editor/panels/project_hub_panel.hpp"
#include "editor/panels/animation_panel.hpp"
#include "editor/panels/learn_panel.hpp"
#include "editor/panels/lesson_page_prototype.hpp"

#include "editor/core/scene_animation.hpp"

namespace editor {

	enum class SceneState {
		Edit = 0,
		Play = 1,
		Render = 2
	};

	class EditorApp : public raytrail::Application {
	public:
		EditorApp() = default;
		~EditorApp() = default;

		void on_start() override;
		void on_update(float dt) override;
		void on_render() override;
		void on_shutdown() override;
		void on_resize(int width, int height) override;
		bool on_close_requested() override;

		// The window as it was left (engine_config.json's "window"), for
		// raytrail::run to open it so; with none saved, `config` is left as it is.
		void restore_window(raytrail::AppConfig& config);

	private:
		// --- Events ---
		void subcribe_events();

		// --- Sub-Systems ---
		void poll_shortcuts();
		void draw_raster_view(const raytrail::components::TransformComponent* view_t,
			const raytrail::components::CameraComponent* view_c);
		void draw_menu_bar();
		void draw_toolbar();
		void draw_status_bar();
		void draw_raytracer_settings();
		void draw_modals();
		// PNG-export + animation-render dialogs and their progress/render loops
		// (defined in editor_offline_render.cpp).
		void draw_offline_render_modals();
		void draw_overlays();
		void update_window_title();

		// What the tracer shows and how it estimates it (the Raytracer Settings,
		// a lesson). On the GPU a build of the kernel it hasn't compiled yet (the
		// whole path tracer: the Bounces and Noise views, the image without the
		// BVH) freezes the window for seconds while the driver compiles it, so a
		// toast says so first and the change follows a few frames later, once the
		// toast is on screen.
		void set_tracer(raytrail::systems::DebugView view, raytrail::systems::RaytracerSystem::Techniques techniques,
			raytrail::systems::RaytracerSystem::Compare compare);

		// Points the editor camera from `position` at `target` (its yaw and pitch
		// too, so flying goes on from there).
		void aim_editor_camera(Vector3 position, Vector3 target, float fov);

		// --- Lessons (the Learn panel) ---
		// Starts lesson `lesson` (asking first about unsaved changes): its scene,
		// untitled, and its first step's setup.
		void start_lesson(int lesson);
		void begin_lesson(int lesson);
		// Sets the lab up as step `step` of the lesson being taken begins.
		void go_to_lesson_step(int step);
		void apply_lesson_setup(const lessons::Setup& setup);
		// Ends the lesson: the settings and the camera it changed come back, and,
		// with `reopen`, the scene open before it.
		void end_lesson(bool reopen);

		// Edit -> Render: starts the path tracer at the viewport's size.
		void enter_render_mode();
		// Render -> Edit: frees the path tracer and restores the Edit layout.
		void exit_render_mode();

		// Caps the frame rate to the monitor refresh in Edit/Play (no point
		// rendering the UI faster), uncaps it in Render (every frame = a sample)
		// until the preview has all its samples.
		void apply_frame_pacing();
		void update_render_pacing();
		bool m_RenderIdle = false; // Render mode with a converged preview

		// Swaps dock layouts when crossing Edit <-> Render (Play shares Edit's).
		void switch_mode_layout(SceneState from, SceneState to);

		// --- Layout persistence (explicit-save model) ---
		// ImGui's continuous imgui.ini autosave is disabled. Within a session,
		// mode switches keep your arrangement in memory; across sessions only
		// what you saved with "Save Layout" comes back. Fresh installs fall back
		// to the defaults shipped in assets/layouts/.
		void save_current_layout();      // writes layout_<mode>.ini next to the exe
		void reset_layout_to_default();  // reloads the shipped default for this mode
		void save_layout_as_default();   // exports current layout into assets/layouts/

		// --- Entity Operations (undoable, shared by shortcuts and the Edit menu) ---
		void delete_selected_entity();
		void duplicate_selected_entity();

		// --- Project Management ---
		void create_project(const std::filesystem::path& path);
		void load_project(const std::filesystem::path& path);
		void load_engine_config();
		void save_engine_config();
		void track_window(); // keeps m_Window up to date, every frame
		void add_recent_project(const std::string& path);

		// Picks which scene to open when a project loads: the one last edited in
		// that project, else the first scene file present, else "" (start fresh).
		std::string resolve_startup_scene(const std::filesystem::path& path);
		// Records m_CurrentScenePath as this project's last-edited scene (persisted
		// in the engine config) so the next open reopens it.
		void remember_last_scene();

		// Packages the prebuilt game runtime (game.exe, built with the engine)
		// together with this project's assets into a standalone game folder.
		void export_game();

		// --- Animation (camera track + entity component tracks) ---
		// The tracks live in a sidecar next to the scene ("foo.anim.json"),
		// saved with Ctrl+S and loaded whenever the scene loads.
		std::string anim_sidecar_path() const;
		void save_animation_sidecar();
		void load_animation_sidecar();
		void start_animation_render();
		// Moves camera + entity tracks to time t and restarts accumulation
		// (with a transform + BVH/SSBO rebuild when entity tracks exist).
		void apply_animation_at(float t);
		// What the animation's path inspector tracks drive: the Path Inspector
		// and the Trail View, when they are open (Render mode).
		InspectorTargets inspector_targets();

		// --- Scene Management ---
		void new_scene();
		// Returns true if the scene was written. An untitled scene (no path yet)
		// instead opens the Save As modal and returns false, so callers that had
		// queued a follow-up action can wait until a name is chosen.
		bool save_scene();
		void open_save_as_modal();
		void open_scene(const std::string& vfs_path);
		void on_play();
		void on_stop();

		// True when the scene has a camera that can drive the play view: an
		// active CameraComponent that also has a Transform (the same condition
		// on_render uses to pick the play camera). When false during Play the
		// editor fly-cam is the fallback view, so it must stay drivable.
		bool has_active_scene_camera();

		// --- Unsaved-changes guard ---
		// request_* check m_SceneDirty first; if dirty they park the action and
		// show the "Unsaved Changes" modal, which then calls perform_pending_action.
		enum class PendingAction { None, NewScene, OpenScene, Exit, StartLesson };
		void request_exit();
		void request_new_scene();
		void request_open_scene(const std::string& vfs_path);
		void perform_pending_action();

	private:
		// --- State Variables ---
		bool m_IsProjectLoaded = false;
		std::filesystem::path m_ProjectPath;
		std::string m_CurrentScenePath;
		SceneState m_SceneState = SceneState::Edit;
		std::vector<std::string> m_RecentProjects;
		// Folder the last project was created in: the hub offers it again.
		std::string m_LastProjectLocation;
		// Per-project last-edited scene (project folder -> vfs scene path), so a
		// project reopens where you left off instead of a fixed "main.json".
		std::map<std::string, std::string> m_LastScenes;
		// The window as save_engine_config writes it: whether it is maximized, and
		// the size and place it has when it isn't (kept while it is).
		struct SavedWindow {
			std::optional<raytrail::AppConfig::Position> position;
			int width = 0;
			int height = 0;
			bool maximized = false;
		};
		SavedWindow m_Window;

		char m_NewSceneInput[256] = "my_new_scene";
		int m_GizmoType = 7; // ImGuizmo::TRANSLATE

		// --- Modals ---
		bool m_ShowNewSceneModal = false;
		bool m_ShowSaveAsModal = false;
		bool m_ShowUnsavedModal = false;

		// --- Game export (File > Export Game...) ---
		bool m_ShowExportGameModal = false;
		char m_ExportGameName[128] = "";
		char m_ExportGameDir[512] = "";
		int  m_ExportGameW = 1280;
		int  m_ExportGameH = 720;
		bool m_ExportGameVsync = true;
		// Ship the game with the path tracer as its renderer (retro/pixelated
		// real-time RT). The rt settings are captured from the Raytracer
		// Settings panel at export time.
		bool m_ExportGameRaytraced = false;
		std::string m_ExportGameScene; // vfs path of the scene the game boots into
		PendingAction m_PendingAction = PendingAction::None;
		std::string m_PendingScenePath;

		// --- Unsaved-changes marker (window title "*") ---
		bool m_SceneDirty = false;
		std::string m_LastWindowTitle;

		// Set when a Lua script calls Engine.quit() during play; honored at the
		// top of on_update (stopping mid-script would destroy the script pool
		// while it's being iterated).
		bool m_QuitToEditorRequested = false;

		// Editor playtest focus. While playing, the game only receives input (and
		// its cursor lock applies) once the viewport is clicked; Escape hands the
		// mouse back to the editor so panels can be used without the camera
		// following. Reset false on Play; the input gate mirrors it.
		bool m_PlaytestFocused = false;

		// --- Help windows ---
		bool m_ShowAboutModal = false;
		// A prototype of a richer lesson page (Help > Lesson Page Prototype).
		LessonPagePrototype m_LessonPrototype;
		bool m_ShowLessonPrototype = false;
		bool m_ShowControlsWindow = false;

		// --- Overlays ---
		bool m_ShowStats = false;        // View menu toggle: FPS / entities / samples
		float m_FlySpeedToastTimer = 0.0f; // shows fly speed briefly after scrolling

		// --- Panel visibility (per mode; Play shares Edit's set) ---
		// Edit defaults to the scene-building panels; Render swaps the content
		// browser/console out for the animation timeline, so the two modes feel
		// like different workspaces. Toggled in View > Panels, saved in the
		// engine config.
		struct PanelSet {
			bool hierarchy = true;
			bool inspector = true;
			bool browser = true;
			bool console = true;
			bool animation = true;
			bool raytracer_settings = true; // only drawn in Render mode anyway
			bool path_inspector = true;     // Render mode only
			bool trail_view = false;        // the path inspector's Trail View (Render mode)
			bool camera_preview = true;     // what a scene camera sees (CameraPreviewPanel)
			bool learn = true;              // the lessons (LearnPanel)
		};
		PanelSet m_PanelsEdit{ .hierarchy = true, .inspector = true, .browser = true,
							   .console = true, .animation = false, .raytracer_settings = true };
		PanelSet m_PanelsRender{ .hierarchy = true, .inspector = true, .browser = false,
								 .console = false, .animation = true, .raytracer_settings = true };
		PanelSet& active_panels() { return m_SceneState == SceneState::Render ? m_PanelsRender : m_PanelsEdit; }

		// --- Animation (camera track + entity component tracks) ---
		SceneAnimation m_Animation;
		AnimationPanel m_AnimationPanel;
		bool m_ShowAnimRenderModal = false;
		bool m_IsRenderingAnim = false; // drives the frame loop in draw_modals
		bool m_AnimTrailView = false;   // render the Trail View (rasterized), not the path-traced image
		int  m_TrailImageSamples = 4;   // path-traced samples per frame for the image on its render camera
		int  m_AnimFps = 30;
		int  m_AnimRenderFrame = 0;
		int  m_AnimTotalFrames = 0;
		std::string m_AnimOutDir;

		// --- Export State Tracking ---
		bool m_ShowExportModal = false;
		bool m_IsExporting = false;
		int m_PreviewW = 0;
		int m_PreviewH = 0;
		// Viewport settings the export temporarily overrides, restored after.
		int m_ExportSavedPreviewSamples = 50;
		bool m_ExportSavedAccumulate = false;
		int m_ExportSavedBounces = 3;
		std::string m_ExportPath = "";

		// --- Camera ---
		raytrail::components::CameraComponent m_EditorCamera;
		// Three-quarter view of the origin, like Blender's default camera: it shows
		// two sides and the top of an object instead of a flat front face. The
		// rotation (atan(5/10) down, 225 deg) aims exactly at the default target, so
		// the view doesn't jump when flying starts.
		raytrail::components::TransformComponent m_EditorCameraTransform = {
			{7.07f, 5.0f, 7.07f},
			{-26.57f, 225.0f, 0.0f},
			{1.0f, 1.0f, 1.0f}
		};
		bool m_IsFlying = false;
		Vector3 m_OrbitTarget = { 0.0f, 0.0f, 0.0f };
		// The camera flying: the Scene View's (the editor camera) or the Trail
		// View's, whichever the right button was pressed over. The view flown
		// takes the focus, and the cursor comes back where the flight began.
		bool m_FlyingTrailView = false;
		Vector2 m_FlyCursor{};
		const char* m_FocusWindow = nullptr; // a window to focus in the next UI frame
		// The right button held over a view flies its camera: the mouse is the
		// camera's until it is let go (see begin_fly).
		void begin_fly(bool trail_view);
		void end_fly();
		// The Trail View is on screen (Render mode, with the Path Inspector).
		bool trail_view_shown();
		// F, for a view's camera, goes to the Trail View: it's under the mouse,
		// or it's the one selected and the Scene View isn't under the mouse.
		bool trail_view_targeted();

		// --- Sub-Systems ---
		raytrail::systems::RaytracerSystem m_Raytracer;

		// A view and techniques whose GPU build still has to be compiled: they
		// take over a few frames later, so that the toast saying the window is
		// about to freeze while it compiles is on screen first (set_tracer).
		raytrail::systems::DebugView m_PendingView = raytrail::systems::DebugView::Image;
		raytrail::systems::RaytracerSystem::Techniques m_PendingTechniques{};
		raytrail::systems::RaytracerSystem::Compare m_PendingCompare = raytrail::systems::RaytracerSystem::Compare::None;
		int m_PendingTracerFrames = 0;

		// --- Lessons ---
		LearnPanel m_LearnPanel;
		// What a lesson changes, to put back when it ends: the tracer's settings,
		// the editor camera, the panels it opens.
		struct LabState {
			raytrail::systems::DebugView view = raytrail::systems::DebugView::Image;
			float light_bounce = 1.0f;
			bool light_bounce_only = false;
			int preview_samples = 50;
			int max_bounces = 3;
			bool gi = true, soft_shadows = true, reflections = true, refraction = true;
			raytrail::systems::RaytracerSystem::Techniques techniques{};
			raytrail::systems::RaytracerSystem::Compare compare = raytrail::systems::RaytracerSystem::Compare::None;
			float compare_split = 0.5f;
			int cost_scale = 50;
			float noise_scale = 0.1f;
			float sky = 1.0f;
			float ambient = 0.03f;
			raytrail::components::TransformComponent camera_transform{};
			raytrail::components::CameraComponent camera{};
			Vector3 orbit_target{};
			bool path_inspector = true, trail_view = false;
			bool path_samples_shown = true;
			int path_sample_count = 32;
		};
		LabState capture_lab() const;
		void restore_lab(const LabState& lab);
		struct LessonRun {
			LabState lab;
			std::string return_scene; // the scene open before it ("": untitled)
		};
		LessonRun m_LessonRun;
		bool m_LoadingLessonScene = false; // the scene loading is a lesson's: it stays untitled
		// What the Learn panel asked this frame, run at the start of the next: it
		// may leave or enter Render mode, which frees or remakes the image the
		// Scene View has already drawn this frame.
		std::function<void()> m_LessonCall;
		int m_PendingLesson = -1;          // the lesson PendingAction::StartLesson starts

		// Play mode renders through the path tracer (toolbar "RT" toggle, set in
		// Edit mode). The raytracer starts/stops with play, renders one burst of
		// samples per frame from the scene camera, and the viewport shows its
		// output instead of the raster view.
		bool m_RaytracePlayMode = false;

		// --- UI Panels ---
		SceneHierarchyPanel m_HierarchyPanel;
		InspectorPanel m_InspectorPanel;
		ContentBrowserPanel m_BrowserPanel;
		ConsolePanel m_ConsolePanel;
		ViewportPanel m_ViewportPanel;
		PathInspectorPanel m_PathInspectorPanel; // Render mode: a pixel's path, ray by ray
		TrailViewPanel m_TrailViewPanel;             // its paths in 3D, from a camera of their own
		CameraPreviewPanel m_CameraPreviewPanel;     // what the selected camera sees
		ProjectHubPanel m_HubPanel;

		// --- Layout ---
		// Deferred layout IO: applied at the top of the next UI frame (vfs paths).
		std::string m_PendingLayoutSave;
		std::string m_PendingLayoutLoad;
		std::string m_PendingLayoutLoadMem; // ini text to load (session stash)
		bool m_AutoModeLayouts = true; // Edit/Render swap dock layouts automatically

		// In-session layout stash per mode: switching modes keeps the current
		// arrangement without touching disk (disk changes only via Save Layout).
		std::string m_LayoutMemEdit;
		std::string m_LayoutMemRender;

		// -- Command History --
		editor::CommandHistory m_CommandHistory;
	};

} // namespace editor