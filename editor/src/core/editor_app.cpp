#include "editor/core/editor_app.hpp"
#include "editor/core/entity_commands.hpp"
#include "editor/core/spawn.hpp"
#include "editor/ui/about.hpp"
#include "editor/ui/toast.hpp"
#include "editor/ui/ui.hpp"
#include "editor/utils/file_dialogs.hpp"

#include "editor/ui/i18n.hpp"
#include <imgui.h>
#include <imgui_internal.h> // BeginViewportSideBar (toolbar + status bar)
#include <rlImGui.h>
#include <ImGuizmo.h>
#include <raymath.h>
#include <rlgl.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <cstdio>
#include <cstring>

#include <raytrail/core/engine.hpp>
#include <raytrail/core/vfs.hpp>
#include <raytrail/core/file_system.hpp>
#include <raytrail/core/events.hpp>
#include <raytrail/core/logger.hpp>
#include <raytrail/input/input.hpp>
#include <raytrail/audio/audio.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/ecs/script_component.hpp>
#include <raytrail/ecs/audio_components.hpp>
#include <raytrail/ecs/physics_components.hpp>
#include <raytrail/ecs/component_registry.hpp>
#include <raytrail/systems/camera_system.hpp>
#include <raytrail/systems/physics_system.hpp>
#include <raytrail/systems/audio_system.hpp>
#include <raytrail/render/bvh.hpp> // a model's local bounds (selection outline)

namespace editor {

	namespace {

		// The 12 edges of the box [lo, hi] through `m`, drawn as corner brackets
		// (a quarter of each edge from both ends): marks the object without
		// hiding it.
		void draw_box_corners(Vector3 lo, Vector3 hi, const Matrix& m, ::Color c) {
			Vector3 p[8];
			for (int i = 0; i < 8; ++i)
				p[i] = Vector3Transform({ (i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z }, m);
			for (int i = 0; i < 8; ++i) {
				for (int bit = 1; bit < 8; bit <<= 1) {
					if (i & bit) continue; // each edge once, from its lower corner
					const Vector3 a = p[i], b = p[i | bit];
					const Vector3 d = Vector3Scale(Vector3Subtract(b, a), 0.25f);
					DrawLine3D(a, Vector3Add(a, d), c);
					DrawLine3D(b, Vector3Subtract(b, d), c);
				}
			}
		}

		// Selected entities in the viewport: brackets on each one's oriented
		// bounds (primitive, or the model's mesh bounds), or a small box for
		// things with no geometry (lights, cameras, empties). The active
		// entity, which has the gizmo and fills the Inspector, is brighter.
		// `eye`: where they are seen from.
		void draw_selection_outlines(raytrail::Registry& reg, const std::vector<raytrail::entity::entity_id>& selection,
			raytrail::entity::entity_id active, const Vector3& eye) {
			using namespace raytrail::components;
			for (auto e : selection) {
				if (!reg.is_alive(e)) continue;
				auto* t = reg.try_get_component<TransformComponent>(e);
				if (!t) continue;

				Matrix m = t->model_matrix;
				Vector3 lo = { -1.0f, -1.0f, -1.0f }, hi = { 1.0f, 1.0f, 1.0f }; // unit primitives span -1..1
				const auto* model = reg.try_get_component<Model3DComponent>(e);
				const auto* blas = model ? raytrail::assets::internal_get_model_bvh(model->model) : nullptr;
				if (auto* shape = reg.try_get_component<Shape3DComponent>(e)) {
					if (shape->type == Shape3DComponent::Plane) lo.y = hi.y = 0.0f;
				} else if (blas && blas->local_bounds.valid()) {
					lo = blas->local_bounds.min;
					hi = blas->local_bounds.max;
				} else {
					m = MatrixTranslate(t->model_matrix.m12, t->model_matrix.m13, t->model_matrix.m14);
					lo = { -0.35f, -0.35f, -0.35f };
					hi = { 0.35f, 0.35f, 0.35f };
				}

				// ui::col::accent_text (active) and ui::col::accent.
				const ::Color c = (e == active) ? ::Color{ 187, 163, 255, 255 } : ::Color{ 139, 92, 246, 255 };

				// Seen from inside, a room's walls would hide its own brackets (they're as
				// far, or farther): over everything, then.
				const Vector3 p = Vector3Transform(eye, MatrixInvert(m));
				const bool inside = p.x > lo.x && p.x < hi.x && p.y > lo.y && p.y < hi.y && p.z > lo.z && p.z < hi.z;
				if (inside) {
					rlDrawRenderBatchActive(); // what's before, as it is
					rlDisableDepthTest();
				}
				draw_box_corners(lo, hi, m, c);
				if (inside) {
					rlDrawRenderBatchActive();
					rlEnableDepthTest();
				}
			}
		}

		bool is_hdr(const std::filesystem::path& path) {
			std::string ext = path.extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return ext == ".hdr";
		}

		// The HDR maps the sky can be: every .hdr in the project's assets, as the
		// scene names them (game://...), in order.
		std::vector<std::string> project_sky_maps(const std::filesystem::path& project) {
			std::vector<std::string> maps;
			std::error_code ec;
			const std::filesystem::path assets = project / "assets";
			for (std::filesystem::recursive_directory_iterator it(assets, ec), end; !ec && it != end; it.increment(ec)) {
				if (!it->is_regular_file(ec) || !is_hdr(it->path())) continue;
				maps.push_back("game://" + std::filesystem::relative(it->path(), assets, ec).generic_string());
			}
			std::sort(maps.begin(), maps.end());
			return maps;
		}

	} // namespace

	void EditorApp::on_start() {
		raytrail::input::bind_digital_axis("MoveY", raytrail::input::Key::Q, raytrail::input::Key::E, 1.0f);

		// Mount the root folder (where the executable lives)
		raytrail::vfs::mount("root", ".");

		// Mount the engine assets folder
		raytrail::vfs::mount("engine", "assets");

		// While the driver compiles the path tracer's shader, the view shows the
		// rasterized scene and says so (ViewportPanel).
		m_Raytracer.compile_in_background = true;

		// Window/taskbar icon (the .exe file icon is baked in via resources/app.rc).
		{
			Image icon = LoadImage("assets/icon.png");
			if (icon.data) {
				ImageFormat(&icon, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
				SetWindowIcon(icon);
				UnloadImage(icon);
			}
		}

		rlImGuiSetup(true);
		ui::load_fonts();
		ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
		// A plain click (no drag) on a numeric field starts typing, as in Blender,
		// instead of requiring a double-click; dragging still scrubs the value.
		ImGui::GetIO().ConfigDragClickToInputText = true;

		// Explicit-save layout model: disable ImGui's continuous imgui.ini
		// autosave. The layout you see on startup is the last one you SAVED
		// (layout_edit.ini), falling back to the default shipped with the app —
		// so a fresh install looks the same as the author's setup.
		ImGui::GetIO().IniFilename = nullptr;
		{
			auto user_file = raytrail::vfs::resolve("root://layout_edit.ini");
			if (std::filesystem::exists(user_file)) m_PendingLayoutLoad = "root://layout_edit.ini";
			else m_PendingLayoutLoad = "root://assets/layouts/layout_edit.ini"; // skipped if absent
		}

		ui::apply_theme();

		subcribe_events();

		// Wire up the Project Hub Callbacks
		m_HubPanel.on_project_open = [this](const std::filesystem::path& p) { load_project(p); };
		m_HubPanel.on_project_create = [this](const std::filesystem::path& p) { create_project(p); };
		m_HubPanel.on_recent_remove = [this](const std::string& p) {
			m_RecentProjects.erase(std::remove(m_RecentProjects.begin(), m_RecentProjects.end(), p), m_RecentProjects.end());
			m_HubPanel.set_recent_projects(m_RecentProjects);
			save_engine_config();
			};
		// The hub's Learn side: the course's map, a click from a lesson.
		m_HubPanel.draw_learn = [this]() { m_LearnPanel.draw_course(); };
		m_HubPanel.on_tab_changed = [this]() { save_engine_config(); };
		// Between frames: what tr() gave this frame stays good until it ends. The
		// course's words change too, the lesson being taken staying where it is.
		m_HubPanel.on_language = [this](const std::string& code) {
			next_frame([this, code] {
				i18n::set_language(code);
				m_LearnPanel.retranslate();
				save_engine_config();
			});
		};

		// Content Browser double-click on a model: add it where the editor view
		// looks (dragging it into the viewport places it under the mouse).
		m_BrowserPanel.on_spawn_model = [this](const std::string& vfs_path) {
			if (m_SceneState == SceneState::Play) {
				// Play runs on a copy of the scene that Stop throws away.
				ui::toast(ui::ToastKind::Info, tr("Stop playing to add models to the scene."));
				return;
			}
			const auto id = spawn_model(raytrail::get_registry(), m_CommandHistory, vfs_path,
				view_spawn_point(m_EditorCameraTransform.position, m_EditorCamera.target));
			raytrail::get_event_bus().publish<raytrail::events::EntitySelectedEvent>(id);
			};

		load_engine_config();
		m_ViewportPanel.on_start();

		// The course, shipped in assets/lessons; the Learn page asks, the editor runs
		// it. From the hub (no project yet) a lesson opens the Learn workspace.
		m_LearnPanel.load("assets/lessons");
		m_LearnPanel.on_start = [this](int lesson, int step) {
			next_frame([this, lesson, step] {
				if (!m_IsProjectLoaded) open_learn_workspace(lesson, step);
				else start_lesson(lesson, step);
				});
			};
		m_LearnPanel.on_step = [this](int step) { next_frame([this, step] { go_to_lesson_step(step); }); };
		m_LearnPanel.on_end = [this]() { next_frame([this] { end_lesson(); }); };
		m_LearnPanel.on_open_in_create = [this]() { next_frame([this] { leave_learn(true); }); };
		m_LearnPanel.on_progress = [this]() { save_engine_config(); };
		apply_frame_pacing();

		raytrail::render::init();
		raytrail::physics::init();

		// Any edit, undo or redo marks the scene dirty (window-title "*") and, in
		// Render mode, restarts the raytracer accumulation.
		m_CommandHistory.on_scene_changed = [this]() {
			m_SceneDirty = true;
			if (m_SceneState == SceneState::Render) {
				m_Raytracer.reset_accumulation(&raytrail::get_registry());
			}
			};
	}

	void EditorApp::on_shutdown() {
		save_engine_config(); // the window as it is left
		m_LearnPanel.unload_images();
		m_Raytracer.on_stop(); // its textures, if it closes in Render mode
		raytrail::physics::shutdown();
		raytrail::render::shutdown();
		m_TrianglesTimer.unload();
		m_ViewportPanel.on_shutdown();
		m_TrailViewPanel.shutdown();
		m_CameraPreviewPanel.shutdown();
		rlImGuiShutdown();
	}

	void EditorApp::subcribe_events() {
		auto& bus = raytrail::get_event_bus();
		bus.subscribe<raytrail::events::LogEvent>([](auto* e) {
			ConsolePanel::add_log(e->message, e->level);
			if (e->level == raytrail::logger::LogLevel::Info) return;

			// Warnings and errors also show as a notice, so they're seen with
			// the Console closed: the first line (details stay in the Console),
			// one notice per level so a burst updates it instead of stacking.
			std::string line = e->message.substr(0, e->message.find('\n'));
			if (line.size() != e->message.size()) {
				while (!line.empty() && (line.back() == ':' || line.back() == ' ')) line.pop_back();
				line += std::string(" ") + tr("(details in the Console)");
			}
			if (line.size() > 180) {
				size_t cut = 177; // don't split a UTF-8 character
				while (cut > 0 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) --cut;
				line = line.substr(0, cut) + "...";
			}
			const bool error = (e->level == raytrail::logger::LogLevel::Error);
			ui::toast(error ? ui::ToastKind::Error : ui::ToastKind::Warning, std::move(line),
				error ? "log.error" : "log.warning");
			});
		bus.subscribe<raytrail::events::SceneLoadedEvent>([this](auto* e) {
			// Every load rebuilds all entities under new ids, so the undo
			// history (and the selection) can't survive the swap.
			m_CommandHistory.Clear();
			m_HierarchyPanel.set_selected_entity(raytrail::entity::null);
			m_CameraPreviewPanel.unpin();
			// A load during play is a runtime transition (Lua's Scene.load), not
			// an editing operation: leave the current-scene path, the dirty flag
			// and the animation sidecar alone — otherwise Ctrl+S after stopping
			// would write the restored edit scene over the script-loaded file.
			if (raytrail::is_playing()) return;
			// A lesson's scene stays untitled: Save asks where in the project to
			// keep it, never over the lesson's own file.
			if (m_LoadingLessonScene) {
				m_CurrentScenePath.clear();
				m_SceneDirty = false;
				m_Animation = SceneAnimation{};
				return;
			}
			if (e->filepath.find(".temp_play.json") == std::string::npos) {
				// Another scene, opened during a lesson, ends it.
				if (m_LearnPanel.taking()) end_lesson();
				m_CurrentScenePath = e->filepath;
				m_SceneDirty = false; // freshly loaded == on-disk state
				load_animation_sidecar();
				remember_last_scene(); // reopen this scene next time the project loads
			}
			});
		bus.subscribe<raytrail::events::SceneOpenRequestEvent>([this](auto* e) {
			request_open_scene(e->filepath);
			});
		bus.subscribe<raytrail::events::EntitySelectedEvent>([this](auto* e) {
			if (e->toggle) m_HierarchyPanel.toggle_selected(e->entity_id);
			else m_HierarchyPanel.set_selected_entity(e->entity_id);

			// Orbit around the active entity.
			auto& reg = raytrail::get_registry();
			const auto active = m_HierarchyPanel.get_selected_entity().get_id();
			if (auto* t = reg.try_get_component<raytrail::components::TransformComponent>(active)) {
				m_OrbitTarget = { t->position.x, t->position.y, t->position.z };
			}
			});

		bus.subscribe<raytrail::events::PlayStateChangedEvent>([](auto* e) {});
		bus.subscribe<raytrail::events::PauseStateChangedEvent>([](auto* e) {});

		// Lua's Engine.quit(): in the editor that means "leave play mode" — but it
		// fires mid-script-update, and stopping reloads the scene (destroying the
		// script pool being iterated). Park it; on_update honors it after the frame.
		bus.subscribe<raytrail::events::QuitRequestedEvent>([this](auto*) {
			if (raytrail::is_playing()) m_QuitToEditorRequested = true;
			});
	}

	void EditorApp::on_resize(int width, int height) {}

	void EditorApp::on_update(float dt) {
		m_FrameTime = dt;
		track_window();
		update_idle(dt);

		if (raytrail::input::action_pressed("Quit") && !ImGui::GetIO().WantCaptureKeyboard) {
			request_exit(); // prompts about unsaved changes instead of dropping them
		}

		// What was asked last frame (see m_NextFrame): a call may ask for more,
		// which wait for the frame after.
		if (!m_NextFrame.empty()) {
			auto calls = std::move(m_NextFrame);
			m_NextFrame.clear();
			for (auto& call : calls) call();
		}

		if (!m_IsProjectLoaded) {
			update_window_title(); // the hub's: no project in it
			return;
		}

		// Learn as a page shows no scene: nothing to play, nor to trace, nor to
		// edit (the editor's shortcuts would act on a scene out of sight).
		if (m_Workspace == Workspace::Learn && m_LearnPanel.page()) {
			end_fly();
			if (m_SceneState == SceneState::Play) on_stop();
			if (m_SceneState == SceneState::Render) exit_render_mode();
			update_window_title();
			return;
		}

		// Before anything this frame can create an entity (and reuse the id of
		// one destroyed last frame), forget the destroyed ones.
		m_HierarchyPanel.prune_selection();

		// A script's Engine.quit() arrived during world_update; stop play now,
		// at a safe point outside the script iteration.
		if (m_QuitToEditorRequested) {
			m_QuitToEditorRequested = false;
			if (m_SceneState == SceneState::Play) on_stop();
		}

		// During Play, the *game* owns the view + mouse only when the scene has
		// an active camera. With no scene camera the play view falls back to the
		// editor fly-cam (see on_render), so that camera must stay drivable.
		const bool game_owns_view = (m_SceneState == SceneState::Play) && has_active_scene_camera();

		// Playtest focus: click the viewport to hand input + cursor to the game;
		// press Escape to take them back for the editor. The gate suppresses the
		// game's input and frees the cursor while unfocused (ImGui/raylib calls
		// here are editor-level, never gated). Done before poll_shortcuts so the
		// Escape that unfocuses doesn't also reach anything else.
		if (game_owns_view) {
			if (!m_PlaytestFocused) {
				if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && m_ViewportPanel.is_hovered()) {
					m_PlaytestFocused = true;
					raytrail::input::set_input_gate(true); // game gets input; its lock intent applies
				}
			} else if (IsKeyPressed(KEY_ESCAPE)) {
				m_PlaytestFocused = false;
				raytrail::input::set_input_gate(false); // free the mouse for the editor
			}
		} else if (m_SceneState == SceneState::Play) {
			// Play with no scene camera: the editor fly-cam is the view, so keep
			// input flowing to it (gate open) and skip the focus handover.
			m_PlaytestFocused = false;
			if (!raytrail::input::is_input_gate_open()) raytrail::input::set_input_gate(true);
		}

		if (m_FlySpeedToastTimer > 0.0f) m_FlySpeedToastTimer -= dt;

		// Animation preview playback (moves the editor camera along the track).
		// Paused while an offline render owns the raytracer.
		if (!m_IsExporting) {
			m_AnimationPanel.update_preview(dt, m_Animation,
				m_EditorCameraTransform, m_EditorCamera, m_Raytracer,
				m_SceneState == SceneState::Render, inspector_targets());
		}

		// OS-Level File Dropping
		if (IsFileDropped()) {
			FilePathList dropped_files = LoadDroppedFiles();
			std::filesystem::path target_dir = m_BrowserPanel.get_current_directory();

			for (unsigned int i = 0; i < dropped_files.count; i++) {
				try {
					std::filesystem::copy(dropped_files.paths[i], target_dir / std::filesystem::path(dropped_files.paths[i]).filename(),
						std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
					raytrail::logger::info("Imported: " + std::filesystem::path(dropped_files.paths[i]).filename().string());
				} catch (const std::exception& e) {
					raytrail::logger::error("Failed to import file: " + std::string(e.what()));
				}
			}
			UnloadDroppedFiles(dropped_files);
			m_BrowserPanel.refresh(); // show the imported files right away
		}

		// Editor Camera Flying. Runs whenever the editor fly-cam owns the view:
		// always in Edit/Render, and in Play only when the scene has no active
		// camera (game_owns_view is false). When the game owns the view its scene
		// camera is in charge and the mouse belongs to the game, so the RMB-to-fly
		// grab must not run here or right-clicking would steal/release the cursor.
		// RMB over the Trail View flies its own camera the same way instead.
		if (!game_owns_view) {
			if (!m_IsFlying && raytrail::input::action_pressed("MouseRight")) {
				const bool trail = trail_view_shown() && m_TrailViewPanel.hovered();
				if (trail || m_ViewportPanel.is_hovered()) begin_fly(trail);
			}

			if (m_IsFlying) {
				// Scroll while flying tunes the base fly speed (Shift/Ctrl in the
				// camera system give a temporary sprint/precision modifier on top).
				// One speed for both views: they fly through the same scene.
				float wheel = GetMouseWheelMove();
				if (wheel != 0.0f) {
					m_EditorCamera.move_speed = std::clamp(m_EditorCamera.move_speed * (1.0f + 0.15f * wheel), 0.5f, 100.0f);
					m_FlySpeedToastTimer = 1.25f; // show the new speed briefly
				}

				bool orbiting = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
				if (m_FlyingTrailView)
					m_TrailViewPanel.fly(m_EditorCamera, orbiting, dt);
				else if (orbiting)
					raytrail::camera::orbit_editor_camera(m_EditorCameraTransform, m_EditorCamera, m_OrbitTarget, dt);
				else
					raytrail::camera::update_editor_camera(m_EditorCameraTransform, m_EditorCamera, dt);

				if (raytrail::input::action_released("MouseRight")) end_fly();
			}
		}

		// ==========================================
		// RAYTRACER UPDATE
		// ==========================================
		// While exporting, the progress modal drives the renders at the export
		// resolution — pause the viewport pass so all time goes to the export.
		if (m_SceneState == SceneState::Render && !m_IsExporting) {
			m_Raytracer.on_update(raytrail::get_registry(), m_EditorCamera, m_EditorCameraTransform);
		}
		update_render_pacing();

		// RT Play mode: one burst of path-traced samples per frame, rendered from
		// the scene's active camera (the same view the raster play pass would use).
		if (m_SceneState == SceneState::Play && m_RaytracePlayMode && !m_IsExporting) {
			auto& reg = raytrail::get_registry();
			const raytrail::components::TransformComponent* view_t = &m_EditorCameraTransform;
			const raytrail::components::CameraComponent* view_c = &m_EditorCamera;
			for (auto [e, cam] : reg.view<raytrail::components::CameraComponent>()) {
				if (!cam.active) continue;
				if (auto* t = reg.try_get_component<raytrail::components::TransformComponent>(e)) {
					view_t = t;
					view_c = &cam;
					break;
				}
			}
			m_Raytracer.render_realtime_frame(reg, *view_c, *view_t);
		}

		poll_shortcuts();
		update_window_title();

		// ==========================================
		// 3D AUDIO SPATIAL UPDATE
		// ==========================================
		// Calculate the Editor Camera's forward vector
		Vector3 editor_pos = { m_EditorCameraTransform.position.x, m_EditorCameraTransform.position.y, m_EditorCameraTransform.position.z };
		Vector3 editor_target = { m_EditorCamera.target.x, m_EditorCamera.target.y, m_EditorCamera.target.z };
		Vector3 editor_forward = Vector3Normalize(Vector3Subtract(editor_target, editor_pos));
		Vector3 editor_up = { m_EditorCamera.up.x, m_EditorCamera.up.y, m_EditorCamera.up.z };

		raytrail::systems::audio_update(raytrail::get_registry(), editor_pos, editor_forward, editor_up);
	}

	void EditorApp::on_render() {
		if (!m_IsProjectLoaded) {
			m_HubPanel.on_imgui_render(m_FrameTime);
			return;
		}

		// Choose the viewport camera: the editor fly-cam while editing; the active
		// scene CameraComponent while playing (falling back to the editor cam if the
		// scene has none, so the view never goes black).
		const raytrail::components::TransformComponent* view_t = &m_EditorCameraTransform;
		const raytrail::components::CameraComponent* view_c = &m_EditorCamera;
		if (m_SceneState == SceneState::Play) {
			auto& reg = raytrail::get_registry();
			for (auto [e, cam] : reg.view<raytrail::components::CameraComponent>()) {
				if (!cam.active) continue;
				if (auto* t = reg.try_get_component<raytrail::components::TransformComponent>(e)) {
					view_t = t;
					view_c = &cam;
					break;
				}
			}
		}

		// Learn as a page (the course's map, a lesson without a scene): no scene on
		// screen, nothing of it to draw, no panels but the page.
		const bool learn_page = m_Workspace == Workspace::Learn && m_LearnPanel.page();

		// The path tracer's image replaces the raster view in Render mode and in
		// RT Play: drawing the scene (and its shadow map) there would be thrown away.
		// But until it has one (its shader compiling), the raster view stands in.
		const bool rt_view = ((m_SceneState == SceneState::Render) ||
			(m_SceneState == SceneState::Play && m_RaytracePlayMode)) && m_Raytracer.has_image();
		if (!rt_view && !learn_page) draw_raster_view(view_t, view_c);
		// Beside it, past the split screen's line, the scene drawn with triangles.
		if (rt_view && !learn_page && m_SceneState == SceneState::Render && !m_IsExporting
			&& m_Raytracer.compare == raytrail::systems::RaytracerSystem::Compare::Triangles) draw_triangles_side();

		// The path inspector's Trail View, rasterized like the viewport and before
		// the UI (in Render mode the rasterizer has nothing else to draw).
		if (trail_view_shown() && !learn_page)
			m_TrailViewPanel.render(m_PathInspectorPanel, m_Raytracer, m_EditorCamera, m_EditorCameraTransform);
		// And what a scene camera sees.
		if (active_panels().camera_preview && !m_IsExporting && !learn_page)
			m_CameraPreviewPanel.render(m_HierarchyPanel.get_selected_entity(), m_ExportGameW, m_ExportGameH, m_Raytracer.exposure);

		// 2. Render the UI
		ClearBackground(BLACK);
		rlImGuiBeginDelta(m_FrameTime);
		ImGuizmo::BeginFrame();
		// The view a flight began over takes the focus, as a click would give it
		// (ImGui doesn't see the right button that began it: see begin_fly).
		if (m_FocusWindow) {
			ImGui::SetWindowFocus(m_FocusWindow);
			m_FocusWindow = m_FocusAfter;
			m_FocusAfter = nullptr;
		}

		// ==========================================
		// DEFERRED UI LAYOUT LOADING & SAVING
		// ==========================================
		// Layout files are saved/loaded by name so the same machinery serves the
		// user's custom layout AND the automatic per-mode (Edit/Render) layouts.
		if (!m_PendingLayoutSave.empty()) {
			std::string path = raytrail::vfs::resolve(m_PendingLayoutSave);
			ImGui::SaveIniSettingsToDisk(path.c_str());
			raytrail::logger::info("Saved layout to: " + path);
			ui::toast(ui::ToastKind::Success, tr("Layout saved"));
			m_PendingLayoutSave.clear();
		}

		const bool new_layout = !m_PendingLayoutLoad.empty() || !m_PendingLayoutLoadMem.empty();
		if (!m_PendingLayoutLoad.empty()) {
			std::string path = raytrail::vfs::resolve(m_PendingLayoutLoad);
			// A mode layout that was never saved simply keeps the current layout.
			if (std::filesystem::exists(path)) {
				load_layout(raytrail::fs::read_text(m_PendingLayoutLoad));
				raytrail::logger::info("Loaded layout from: " + path);
			}
			m_PendingLayoutLoad.clear();
		}

		if (!m_PendingLayoutLoadMem.empty()) {
			// In-session stash from the mode we're returning to.
			load_layout(m_PendingLayoutLoadMem);
			m_PendingLayoutLoadMem.clear();
		}

		// Learn's layout, the first time it is needed and none was saved: built on
		// the dockspace before the dockspace is submitted this frame. (Before the
		// first frame has submitted it, its id is the one DockSpaceOverViewport
		// gives it: "DockSpace" in the window it makes over the viewport.)
		if (m_BuildLearnLayout) {
			ImGuiID id = m_DockspaceId;
			if (id == 0) {
				char host[48];
				ImFormatString(host, sizeof(host), "WindowOverViewport_%08X", ImGui::GetMainViewport()->ID);
				id = ImHashStr("DockSpace", 0, ImHashStr(host));
			}
			m_BuildLearnLayout = false;
			build_learn_layout(id);
		}

		const ImGuiID dockspace = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
		m_DockspaceId = dockspace;
		// The Trail View's first time in a layout that has no place for it: beside the
		// Scene View, taking part of its place, so neither covers the other or the
		// panels around them, as a floating window would. Not in a layout's first frame,
		// when the panels around the Scene View aren't in it yet and it's too wide.
		// (Windows are found by their IDs, "###" and their English names: see window_title.)
		if (m_PlaceTrailView && !new_layout && trail_view_shown() && !learn_page) {
			ImGuiWindow* scene_view = ImGui::FindWindowByName("###Scene View");
			if (scene_view && scene_view->DockId) {
				ImGuiID trail_node = 0, scene_node = 0;
				ImGui::DockBuilderSplitNode(scene_view->DockId, ImGuiDir_Right, 0.42f, &trail_node, &scene_node);
				ImGui::DockBuilderDockWindow("###Trail View", trail_node);
				ImGui::DockBuilderFinish(dockspace);
			}
			m_PlaceTrailView = !scene_view;
		}

		draw_menu_bar();
		if (!learn_page) draw_toolbar();
		draw_status_bar();

		// Learn as a page: the page alone, over the dockspace its panels wait in.
		if (learn_page) {
			m_LearnPanel.on_imgui_render();
			draw_modals();
			ui::draw_toasts();
			rlImGuiEnd();
			return;
		}

		// --- Draw Panels (per-mode visibility; toggled in View > Panels) ---
		PanelSet& panels = active_panels();

		// The Hierarchy's "+" menu places new entities where the editor view looks.
		m_HierarchyPanel.set_view(m_EditorCameraTransform.position, m_EditorCamera.target);
		if (panels.hierarchy) m_HierarchyPanel.on_imgui_render(m_CommandHistory);
		raytrail::Entity selected_entity = m_HierarchyPanel.get_selected_entity();

		// Keep orbit target in sync with whatever is selected
		if (selected_entity.is_valid()) {
			auto* t = selected_entity.try_get_component<raytrail::components::TransformComponent>();
			if (t) m_OrbitTarget = { t->position.x, t->position.y, t->position.z };
		}

		if (panels.inspector) m_InspectorPanel.on_imgui_render(selected_entity, m_HierarchyPanel.get_selection(), m_CommandHistory);
		if (panels.browser) m_BrowserPanel.on_imgui_render();
		if (panels.console) m_ConsolePanel.on_imgui_render();
		if (panels.animation) {
			m_AnimationPanel.on_imgui_render(m_Animation,
				m_EditorCameraTransform, m_EditorCamera, m_Raytracer,
				selected_entity,
				m_SceneState == SceneState::Render,
				m_CommandHistory,
				[this]() { m_ShowAnimRenderModal = true; },
				inspector_targets());
		}

		int active_gizmo = (m_SceneState == SceneState::Edit) ? m_GizmoType : -1;
		bool is_rendering = (m_SceneState == SceneState::Render);
		// The raytracer's output replaces the raster view in Render mode and in
		// RT Play, once it has any; passing nullptr shows the regular viewport texture.
		bool show_rt_view = (is_rendering || (m_SceneState == SceneState::Play && m_RaytracePlayMode)) && m_Raytracer.has_image();

		if (is_rendering && panels.path_inspector) {
			const bool had_trail_view = panels.trail_view;
			m_PathInspectorPanel.on_imgui_render(m_Raytracer, m_EditorCamera, m_EditorCameraTransform, panels.trail_view);
			if (panels.trail_view != had_trail_view) save_engine_config();
		}

		m_ViewportPanel.on_imgui_render(
			m_EditorCameraTransform,
			m_EditorCamera,
			selected_entity,
			m_HierarchyPanel.selection_roots(),   // what a gizmo drag moves
			active_gizmo,
			m_CommandHistory,
			show_rt_view ? m_Raytracer.get_texture() : nullptr,
			is_rendering,                         // Pass the state boolean
			m_SceneState == SceneState::Play,     // For the mode-colored frame
			&m_Raytracer,                         // For click-to-focus (DoF)
			is_rendering && panels.path_inspector ? &m_PathInspectorPanel : nullptr
		);

		// The path inspector's Trail View (its image was drawn before the UI).
		if (is_rendering && panels.path_inspector && panels.trail_view && !m_PlaceTrailView) {
			bool open = true;
			m_TrailViewPanel.on_imgui_render(m_PathInspectorPanel, m_EditorCamera, m_EditorCameraTransform,
				!m_Animation.trail_keys.empty(), open);
			if (!open) {
				panels.trail_view = false;
				save_engine_config();
			}
		}

		// Learn mode's page: the course, or the lesson being taken.
		if (m_Workspace == Workspace::Learn) m_LearnPanel.on_imgui_render();

		// The Camera Preview (its image was drawn before the UI).
		if (panels.camera_preview && !m_IsExporting) {
			bool open = true;
			m_CameraPreviewPanel.on_imgui_render(selected_entity, open);
			if (!open) {
				panels.camera_preview = false;
				save_engine_config();
			}
		}

		// ==========================================
		// RAYTRACER SETTINGS WINDOW
		// ==========================================
		// Keep the raytracer sized to the viewport in Render mode (and RT Play) —
		// independent of whether the settings window itself is visible. Skipped
		// while exporting: the offline render owns the resolution then, and this
		// tracker would stomp it back to viewport size (resetting accumulation
		// and silently exporting at viewport resolution).
		const bool rt_play_active = (m_SceneState == SceneState::Play && m_RaytracePlayMode);
		if ((m_SceneState == SceneState::Render || rt_play_active) && !m_IsExporting) {
			int new_w = (int)(m_ViewportPanel.get_bounds().x * m_Raytracer.resolution_scale);
			int new_h = (int)(m_ViewportPanel.get_bounds().y * m_Raytracer.resolution_scale);
			if (new_w < 1) new_w = 1;
			if (new_h < 1) new_h = 1;
			if (new_w != m_Raytracer.get_width() || new_h != m_Raytracer.get_height()) {
				m_Raytracer.resize(new_w, new_h);
			}
		}

		if ((m_SceneState == SceneState::Render || rt_play_active) && panels.raytracer_settings)
			draw_raytracer_settings();

		draw_overlays();
		draw_modals();
		ui::draw_toasts();

		rlImGuiEnd();
	}

	// The rasterized viewport (Edit, and Play with the rasterizer): shadow map,
	// scene, grid, editor gizmos and selection, into the viewport texture.
	void EditorApp::draw_raster_view(const raytrail::components::TransformComponent* view_t,
		const raytrail::components::CameraComponent* view_c) {
		// 1. Shadow pass — binds its own depth framebuffer, so it must run BEFORE the viewport texture is bound.
		raytrail::render::render_shadows({ view_t->position.x, view_t->position.y, view_t->position.z });

		// 2. Render the 3D World to the Viewport Texture
		m_ViewportPanel.begin_render();

		raytrail::render::clear_world(raytrail::Color{ 30, 30, 30, 255 });
		// The scene's sky behind it, as Render mode shows it (the same exposure).
		raytrail::render::draw_sky(raytrail::scene::environment(raytrail::get_registry()), *view_t, *view_c, m_Raytracer.exposure);
		raytrail::render::render_world(view_t, view_c, m_Raytracer.exposure);

		// --- Pack ECS data into a raw Raylib struct to draw the grid & gizmos ---
		Camera3D gridCam = { 0 };
		gridCam.position = view_t->world_position();
		gridCam.target = { view_c->target.x, view_c->target.y, view_c->target.z };
		gridCam.up = { view_c->up.x, view_c->up.y, view_c->up.z };
		gridCam.fovy = view_c->fov;
		gridCam.projection = (view_c->projection == 1) ? CAMERA_ORTHOGRAPHIC : CAMERA_PERSPECTIVE;

		BeginMode3D(gridCam);

		// Draw the baseline editor grid (edit mode only — keep the play view clean)
		if (m_SceneState == SceneState::Edit) DrawGrid(100, 1.0f);

		// ==========================================
		// DRAW EDITOR GIZMOS (Lights, Cameras, etc.)
		// ==========================================
		if (m_SceneState == SceneState::Edit) {
			auto& reg = raytrail::get_registry();

			// A light switched off draws gray, as an inactive camera does.
			const ::Color off = { 150, 150, 150, 255 };

			// 1. Point Light Gizmos (A simple wireframe sphere)
			for (auto [e, l, t] : reg.view<raytrail::components::LightComponent, raytrail::components::TransformComponent>()) {
				(void)e;
				::Color c = l.enabled ? ::Color{ l.color.r, l.color.g, l.color.b, 255 } : off;
				DrawSphereWires(t.world_position(), 0.25f, 8, 8, c);
			}

			// 2. Directional Light Gizmo (A sphere with a directional arrow)
			for (auto [e, dl, t] : reg.view<raytrail::components::DirectionalLightComponent, raytrail::components::TransformComponent>()) {
				(void)e;
				::Color c = dl.enabled ? ::Color{ dl.color.r, dl.color.g, dl.color.b, 255 } : off;
				Vector3 pos = t.world_position();

				// The way it shines, as the views and the path tracer take it.
				const Vector3 dir = t.world_forward();

				// Draw the Sun origin and the line pointing out
				DrawSphereWires(pos, 0.5f, 12, 12, c);

				Vector3 endPos = { pos.x + dir.x * 3.0f, pos.y + dir.y * 3.0f, pos.z + dir.z * 3.0f };
				DrawLine3D(pos, endPos, c);

				// Draw a tiny solid sphere at the end to act as an arrowhead
				DrawSphere(endPos, 0.15f, c);
			}

			// 3. Camera Gizmos (a wireframe body + the view frustum toward the target)
			for (auto [e, cam, t] : reg.view<raytrail::components::CameraComponent, raytrail::components::TransformComponent>()) {
				(void)e;

				// The active (rendering) camera draws warm yellow; inactive ones gray.
				::Color c = cam.active ? ::Color{ 245, 200, 70, 255 } : ::Color{ 150, 150, 150, 255 };
				Vector3 pos = t.world_position();

				// Camera body
				DrawCubeWires(pos, 0.45f, 0.35f, 0.6f, c);

				// View basis from the look-at target (what the camera actually renders).
				Vector3 fwd = Vector3Subtract({ cam.target.x, cam.target.y, cam.target.z }, pos);
				if (Vector3LengthSqr(fwd) < 1e-6f) fwd = { 0.0f, 0.0f, 1.0f };
				fwd = Vector3Normalize(fwd);
				Vector3 up_ref = Vector3Normalize({ cam.up.x, cam.up.y, cam.up.z });
				Vector3 right = Vector3CrossProduct(fwd, up_ref);
				if (Vector3LengthSqr(right) < 1e-6f) right = { 1.0f, 0.0f, 0.0f };
				right = Vector3Normalize(right);
				Vector3 up = Vector3Normalize(Vector3CrossProduct(right, fwd));

				// A short frustum pyramid sized by the camera's FOV (16:9 face).
				const float depth = 1.4f;
				float half_h = std::tan(cam.fov * 0.5f * DEG2RAD) * depth;
				float half_w = half_h * (16.0f / 9.0f);

				Vector3 center = { pos.x + fwd.x * depth, pos.y + fwd.y * depth, pos.z + fwd.z * depth };
				Vector3 corners[4];
				for (int k = 0; k < 4; ++k) {
					float sx = (k == 0 || k == 3) ? -1.0f : 1.0f;
					float sy = (k < 2) ? 1.0f : -1.0f;
					corners[k] = {
						center.x + right.x * half_w * sx + up.x * half_h * sy,
						center.y + right.y * half_w * sx + up.y * half_h * sy,
						center.z + right.z * half_w * sx + up.z * half_h * sy
					};
				}
				for (int k = 0; k < 4; ++k) {
					DrawLine3D(pos, corners[k], c);
					DrawLine3D(corners[k], corners[(k + 1) % 4], c);
				}

				// A small "up" tick on the top edge so orientation reads at a glance.
				Vector3 top_mid = {
					(corners[0].x + corners[1].x) * 0.5f,
					(corners[0].y + corners[1].y) * 0.5f,
					(corners[0].z + corners[1].z) * 0.5f
				};
				DrawLine3D(top_mid, { top_mid.x + up.x * 0.25f, top_mid.y + up.y * 0.25f, top_mid.z + up.z * 0.25f }, c);
			}

			// 4. Selection: corner brackets on each selected entity's bounds.
			draw_selection_outlines(reg, m_HierarchyPanel.get_selection(), m_HierarchyPanel.get_selected_entity().get_id(), gridCam.position);
		}

		// --- Draw Physics Hitboxes ---
		raytrail::physics::draw_debug(raytrail::get_registry());

		EndMode3D();
		m_ViewportPanel.end_render();
	}

	// The scene as a game would draw it, without the grid and the rest that Edit adds,
	// from the camera the path tracer has and in as many pixels as its image, for the
	// split screen (Compare: Real-time view).
	void EditorApp::draw_triangles_side() {
		using raytrail::render::Shown;
		ViewportPanel::TrianglesSide& side = m_ViewportPanel.triangles;
		const auto& eye = m_EditorCameraTransform;
		// Timed only beside the path tracer's samples: with nothing else to do, a
		// graphics card slows down, and would seem to take longer over the same.
		const bool timed = side.shown == Shown::Lit && !m_RenderIdle;
		if (timed) m_TrianglesTimer.begin();
		if (side.shown == Shown::Lit) raytrail::render::render_shadows(eye.world_position());
		m_ViewportPanel.begin_render(m_Raytracer.get_width(), m_Raytracer.get_height());
		raytrail::render::clear_world(side.shown == Shown::Distances ? raytrail::Color::black : raytrail::Color{ 30, 30, 30, 255 });
		if (side.shown == Shown::Lit)
			raytrail::render::draw_sky(raytrail::scene::environment(raytrail::get_registry()), eye, m_EditorCamera, m_Raytracer.exposure);
		raytrail::render::render_world(&eye, &m_EditorCamera, m_Raytracer.exposure, 0.0f, side.shown);
		m_ViewportPanel.end_render();
		if (timed) m_TrianglesTimer.end();
		side.count = raytrail::render::triangles_drawn();
		side.ms = m_TrianglesTimer.ms();
	}

	void EditorApp::poll_shortcuts() {
		bool ctrl = ImGui::GetIO().KeyCtrl;
		bool shift = ImGui::GetIO().KeyShift;
		bool wantText = ImGui::GetIO().WantTextInput;
		raytrail::entity::entity_id selected = m_HierarchyPanel.get_selected_entity();

		// Play / Stop toggle (Ctrl + P) — the ONLY editor shortcut allowed during
		// Play. Everything below either edits the scene or competes for keys the
		// running game wants (WASD overlaps the W/S gizmo switches, Delete, etc.),
		// so while playing the game owns the keyboard and we bail right after
		// handling stop. A shipped/exported game has no editor shortcuts at all.
		// `false`: no key repeat. Held past ImGui's repeat delay (0.275 s), a
		// toggle like this fired twice — Play started and stopped at once.
		if (!wantText && !m_IsFlying && ctrl && ImGui::IsKeyPressed(ImGuiKey_P, false)) {
			if (m_SceneState == SceneState::Edit) {
				on_play();
				raytrail::set_paused(false);
			} else if (m_SceneState == SceneState::Render) {
				exit_render_mode(); // on_stop() would restore a Play snapshot that doesn't exist
			} else {
				on_stop();
			}
			return;
		}
		if (m_SceneState == SceneState::Play) return;

		// Global shortcuts — always fire (unless typing in a text box or flying,
		// where Ctrl/Shift are the camera speed modifiers and S flies backward).
		if (!wantText && !m_IsFlying) {

			// Save Scene (Ctrl + S) / Save Scene As (Ctrl + Shift + S)
			// (No key repeat for these either: a held Ctrl+S saved again and again.)
			if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
				open_save_as_modal();
			} else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
				if (save_scene()) raytrail::logger::info("Saved scene in " + m_CurrentScenePath);
			}

			// New Scene (Ctrl + N)
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) {
				request_new_scene();
			}

			// Undo (Ctrl + Z) / Redo (Ctrl + Shift + Z or Ctrl + Y)
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
				if (shift) m_CommandHistory.Redo();
				else       m_CommandHistory.Undo();
			}
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
				m_CommandHistory.Redo();
			}
		}

		// Entity shortcuts — only when not flying and not typing
		if (!m_IsFlying && !wantText) {

			// 4. Escape to deselect, Ctrl + A to select everything
			if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_HierarchyPanel.set_selected_entity(raytrail::entity::null);
			}
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A)) {
				m_HierarchyPanel.select_all();
			}

			// 5. Delete the selected entities (undoable)
			if (selected != raytrail::entity::null && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
				delete_selected_entity();
			}

			// 6. Duplicate them (Ctrl + D, undoable)
			if (selected != raytrail::entity::null && ctrl && ImGui::IsKeyPressed(ImGuiKey_D)) {
				duplicate_selected_entity();
			}

			// 7. Rename selected entity (F2)
			if (selected != raytrail::entity::null && ImGui::IsKeyPressed(ImGuiKey_F2)) {
				m_HierarchyPanel.begin_rename(selected);
			}

			// F: the Trail View frames its paths, when F goes to it; otherwise the
			// Scene View's camera goes to the selected entity.
			if (ImGui::IsKeyPressed(ImGuiKey_F) && trail_view_targeted()) {
				m_TrailViewPanel.request_frame();
			} else if (selected != raytrail::entity::null && ImGui::IsKeyPressed(ImGuiKey_F)) {
				auto* transform = raytrail::get_registry().try_get_component<raytrail::components::TransformComponent>(selected);
				if (transform) {
					Vector3 wp = transform->world_position();
					m_OrbitTarget = { wp.x, wp.y, wp.z };
					m_EditorCamera.target = { wp.x, wp.y, wp.z };
					float distance = 10.0f;
					m_EditorCameraTransform.position.x = wp.x - std::sin(m_EditorCameraTransform.rotation.y * (PI / 180.0f)) * distance;
					m_EditorCameraTransform.position.y = wp.y + 5.0f;
					m_EditorCameraTransform.position.z = wp.z - std::cos(m_EditorCameraTransform.rotation.y * (PI / 180.0f)) * distance;
					m_EditorCameraTransform.rotation.x = -25.0f;
				}
			}
		}

		// Viewport-focused shortcuts
		//if (m_ViewportPanel.is_focused() && !m_IsFlying && !wantText) {
		// (!ctrl keeps Ctrl+S / Ctrl+Shift+S from also switching the gizmo)
		if (!m_IsFlying && !wantText && !ctrl) {

			// 8. Gizmo tool switching (Q / W / R / S)
			if (ImGui::IsKeyPressed(ImGuiKey_Q)) m_GizmoType = -1;
			if (ImGui::IsKeyPressed(ImGuiKey_W)) m_GizmoType = ImGuizmo::TRANSLATE;
			if (ImGui::IsKeyPressed(ImGuiKey_R)) m_GizmoType = ImGuizmo::ROTATE;
			if (ImGui::IsKeyPressed(ImGuiKey_S)) m_GizmoType = ImGuizmo::SCALE;
		}
	}

	// Both act on the whole selection through the command history (one undo
	// step each), shared by the shortcuts, the Edit menu and the Hierarchy's
	// context menu.
	void EditorApp::delete_selected_entity() {
		m_HierarchyPanel.delete_selection(m_CommandHistory);
	}

	void EditorApp::duplicate_selected_entity() {
		m_HierarchyPanel.duplicate_selection(m_CommandHistory);
	}

	// ====================================================================
	// PROJECT & SCENE LOGIC
	// ====================================================================

	void EditorApp::create_project(const std::filesystem::path& path, bool recent) {
		// The hub offers the same folder for the next new project.
		if (recent) {
			m_LastProjectLocation = path.parent_path().generic_string();
			m_HubPanel.set_project_location(m_LastProjectLocation);
		}

		raytrail::vfs::mount("game", (path / "assets").string());
		raytrail::fs::create_directory("game://scenes");
		raytrail::fs::create_directory("game://scripts");
		raytrail::fs::create_directory("game://models");
		raytrail::fs::create_directory("game://textures");
		raytrail::fs::create_directory("game://audio");

		// Seed the new project with the shipped demo (scene + model + script +
		// sound + a sample animation), so the first thing a user sees shows both
		// halves of the engine: press Play and SPACE makes the cube jump; press
		// Render and the same scene path-traces with glass, a mirror and glow.
		std::error_code ec;
		std::filesystem::path demo_dir = std::filesystem::path(GetApplicationDirectory()) / "assets" / "demo";
		if (std::filesystem::exists(demo_dir)) {
			std::filesystem::copy(demo_dir, path / "assets",
				std::filesystem::copy_options::recursive | std::filesystem::copy_options::skip_existing, ec);
			if (ec) raytrail::logger::warn("Could not seed the demo project: " + ec.message());
		}

		load_project(path, recent);
	}

	void EditorApp::load_project(const std::filesystem::path& path, bool recent) {
		// Guard every entry point (hub, recents, future CLI): loading a project
		// folder that doesn't exist would crash the content browser's iterator.
		if (!std::filesystem::exists(path)) {
			raytrail::logger::error("Project folder not found: " + path.generic_string());
			return;
		}
		if (m_IsProjectLoaded) close_project();

		m_HubPanel.unload_background(); // leaving the hub — free its texture
		if (recent) add_recent_project(path.generic_string());

		m_ProjectPath = path;
		m_IsProjectLoaded = true;
		raytrail::vfs::mount("game", (m_ProjectPath / "assets").string());

		m_HierarchyPanel.set_context(&raytrail::get_registry());
		m_BrowserPanel.set_project_path(path);

		// Reopen the scene last edited in this project (see resolve_startup_scene).
		// If the project has no scenes at all, start an untitled one — Ctrl+S then
		// prompts for a name. Nothing here creates or assumes a "main.json".
		std::string startup_scene = resolve_startup_scene(path);
		if (!startup_scene.empty()) {
			m_CurrentScenePath = startup_scene;
			raytrail::scene_manager::load(startup_scene); // SceneLoadedEvent does the bookkeeping
		} else {
			new_scene();
			m_CurrentScenePath.clear(); // untitled until the first Save As
		}

		m_CommandHistory.Clear();
		m_SceneDirty = false;
	}

	void EditorApp::close_project() {
		if (!m_IsProjectLoaded) return;
		end_fly();
		if (m_SceneState == SceneState::Play) on_stop();
		// Render's tracer and Learn's lesson end here; Create's layout is the one
		// the next project opens with.
		if (m_SceneState == SceneState::Render) exit_render_mode();
		const LayoutFamily from = layout_family();
		if (m_LearnPanel.taking()) m_LearnPanel.end();
		m_Workspace = Workspace::Create;
		switch_layout(from);
		m_PathInspectorPanel.clear();
		m_CameraPreviewPanel.unpin();

		// The scene goes (its models released), and with it what referred to it.
		raytrail::scene_manager::clear();
		m_HierarchyPanel.set_selected_entity(raytrail::entity::null);
		m_CommandHistory.Clear();
		m_Animation = SceneAnimation{};
		m_CurrentScenePath.clear();
		m_SceneDirty = false;
		m_CreateState = {};

		m_IsProjectLoaded = false;
		m_ProjectPath.clear();
		m_HubPanel.set_recent_projects(m_RecentProjects);
	}

	void EditorApp::request_close_project() {
		if (m_SceneState == SceneState::Play) on_stop();
		if (m_SceneDirty) {
			m_PendingAction = PendingAction::CloseProject;
			m_ShowUnsavedModal = true;
		} else {
			next_frame([this] { close_project(); });
		}
	}

	void EditorApp::request_open_project(const std::filesystem::path& path) {
		if (m_SceneState == SceneState::Play) on_stop();
		if (m_SceneDirty) {
			m_PendingAction = PendingAction::OpenProject;
			m_PendingProjectPath = path;
			m_ShowUnsavedModal = true;
		} else {
			next_frame([this, path] { load_project(path); });
		}
	}

	void EditorApp::request_new_project() {
		if (m_SceneState == SceneState::Play) on_stop();
		if (m_SceneDirty) {
			m_PendingAction = PendingAction::NewProject;
			m_ShowUnsavedModal = true;
		} else {
			next_frame([this] {
				close_project();
				m_HubPanel.show_new_project();
				});
		}
	}

	std::string EditorApp::resolve_startup_scene(const std::filesystem::path& path) {
		// 1. The scene last edited in this project, if it still exists on disk.
		if (auto it = m_LastScenes.find(path.generic_string()); it != m_LastScenes.end()) {
			if (raytrail::fs::exists(it->second)) return it->second;
		}

		// 2. Otherwise the first real scene in the project's scenes folder
		//    (alphabetical; skip the play scratch file and ".anim.json" sidecars).
		std::filesystem::path scenes_dir = path / "assets" / "scenes";
		std::vector<std::string> names;
		if (std::filesystem::exists(scenes_dir)) {
			for (const auto& entry : std::filesystem::directory_iterator(scenes_dir)) {
				if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
				std::string fname = entry.path().filename().string();
				if (fname == ".temp_play.json") continue;
				if (fname.size() >= 10 && fname.compare(fname.size() - 10, 10, ".anim.json") == 0) continue;
				names.push_back(fname);
			}
		}
		std::sort(names.begin(), names.end());
		if (!names.empty()) return "game://scenes/" + names.front();

		// 3. No scenes — the caller starts a fresh untitled scene.
		return "";
	}

	void EditorApp::remember_last_scene() {
		if (m_ProjectPath.empty() || m_CurrentScenePath.empty()) return;
		if (m_CurrentScenePath.find(".temp_play.json") != std::string::npos) return;
		m_LastScenes[m_ProjectPath.generic_string()] = m_CurrentScenePath;
		save_engine_config();
	}

	void EditorApp::new_scene() {
		raytrail::scene_manager::clear();
		m_HierarchyPanel.set_selected_entity(raytrail::entity::null);
		// The history references entities from the old scene — they're gone now.
		m_CommandHistory.Clear();
		m_SceneDirty = true; // unsaved until the first Ctrl+S

		// Create a Directional Light Source (The Sun)
		auto sun = raytrail::get_registry().create_entity();
		sun.add_component(raytrail::components::TagComponent{ "Directional Light" });
		sun.add_component(raytrail::components::TransformComponent{
			{0.0f, 20.0f, 0.0f},   // Position
			{35.0f, 135.0f, 0.0f}, // Rotation: pitch > 0 aims down; lights the default view from the front-left
			{1.0f, 1.0f, 1.0f}     // Scale
			});
		sun.add_component(raytrail::components::DirectionalLightComponent{ raytrail::Color::white, 1.0f });

		// Create a simple Cube
		auto cube = raytrail::get_registry().create_entity();
		cube.add_component(raytrail::components::TagComponent{ "Cube" });
		cube.add_component(raytrail::components::TransformComponent{ {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f} });
		cube.add_component(raytrail::components::Shape3DComponent{ raytrail::components::Shape3DComponent::Cube, raytrail::Color::white });

		// Grid of colorfull balls
		//for (int x = 0; x < 10; ++x) {
		//	for (int y = 0; y < 10; ++y) {
		//		for (int z = 0; z < 10; ++z) {
		//			auto e = raytrail::get_registry().create_entity();

		//			raytrail::components::TransformComponent t;
		//			t.position = { x * 2.5f - 10.0f, y * 2.5f, z * 2.5f - 10.0f };
		//			t.scale = { 1.0f, 1.0f, 1.0f };
		//			t.is_dirty = true;
		//			raytrail::get_registry().add_component(e, t);

		//			raytrail::components::Shape3DComponent s;
		//			s.type = raytrail::components::Shape3DComponent::Sphere;
		//			s.color = raytrail::Color{ (unsigned char)(x * 25), (unsigned char)(y * 25), (unsigned char)(z * 25), 255 };
		//			raytrail::get_registry().add_component(e, s);
		//		}
		//	}
		//}
	}

	bool EditorApp::save_scene() {
		// Play runs the game on the scene, which Stop puts back as it was: saving now
		// would write the game's state over the scene being edited.
		if (m_SceneState == SceneState::Play) {
			ui::toast(ui::ToastKind::Info, tr("Stop playing to save the scene."));
			return false;
		}
		// An untitled scene (e.g. a fresh project with no scenes) has no path yet —
		// route Save to Save As so the user names the file instead of failing.
		if (m_CurrentScenePath.empty()) { open_save_as_modal(); return false; }
		// A failed write leaves the scene dirty; its error shows as a notice.
		if (!raytrail::scene_manager::save(m_CurrentScenePath)) return false;
		save_animation_sidecar();
		m_SceneDirty = false;
		ui::toast(ui::ToastKind::Success, fmt(tr("Saved %s"), m_CurrentScenePath.substr(m_CurrentScenePath.find_last_of('/') + 1).c_str()));
		return true;
	}


	void EditorApp::open_save_as_modal() {
		if (m_SceneState == SceneState::Play) {
			ui::toast(ui::ToastKind::Info, tr("Stop playing to save the scene."));
			return;
		}
		m_ShowSaveAsModal = true;
		// Seed the name field with the current scene's filename (minus extension).
		std::string name = m_CurrentScenePath;
		if (auto pos = name.find_last_of('/'); pos != std::string::npos) name = name.substr(pos + 1);
		if (auto pos = name.rfind(".json"); pos != std::string::npos) name = name.substr(0, pos);
		if (name.empty()) name = "my_new_scene";
		snprintf(m_NewSceneInput, sizeof(m_NewSceneInput), "%s", name.c_str());
	}

	EditorApp::LayoutFamily EditorApp::layout_family() const {
		if (m_Workspace == Workspace::Learn) return LayoutFamily::Learn;
		// With Per-Mode Layouts off, Edit and Render share one.
		return m_SceneState == SceneState::Render && m_AutoModeLayouts ? LayoutFamily::Render : LayoutFamily::Edit;
	}

	const char* EditorApp::layout_file(LayoutFamily family) {
		switch (family) {
		case LayoutFamily::Render: return "layout_render.ini";
		case LayoutFamily::Learn: return "layout_learn.ini";
		default: return "layout_edit.ini";
		}
	}

	std::string& EditorApp::layout_stash(LayoutFamily family) {
		switch (family) {
		case LayoutFamily::Render: return m_LayoutMemRender;
		case LayoutFamily::Learn: return m_LayoutMemLearn;
		default: return m_LayoutMemEdit;
		}
	}

	// Each family keeps its own dock layout; crossing between them stashes the
	// layout being left IN MEMORY (the session keeps your arrangement, but disk
	// only changes via Save Layout) and brings in the other's: session stash
	// first, then the user's saved file, then the default shipped in
	// assets/layouts/ (Learn's is made on the spot when none was shipped).
	void EditorApp::switch_layout(LayoutFamily from) {
		const LayoutFamily to = layout_family();
		if (from == to) return; // same layout family — nothing to swap

		// The layout on screen is the one being left, unless the one asked for
		// before hasn't come in yet: then it never was on screen, and comes back
		// as it was asked for.
		if (m_PendingLayoutLoad.empty() && m_PendingLayoutLoadMem.empty() && !m_BuildLearnLayout) {
			size_t len = 0;
			const char* ini = ImGui::SaveIniSettingsToMemory(&len);
			layout_stash(from).assign(ini, len);
		}
		m_PendingLayoutLoad.clear();
		m_PendingLayoutLoadMem.clear();
		m_BuildLearnLayout = false;

		if (const std::string& stash = layout_stash(to); !stash.empty()) {
			m_PendingLayoutLoadMem = stash;
			return;
		}
		const std::string user_file = std::string("root://") + layout_file(to);
		const std::string shipped = std::string("root://assets/layouts/") + layout_file(to);
		if (std::filesystem::exists(raytrail::vfs::resolve(user_file))) m_PendingLayoutLoad = user_file;
		else if (to != LayoutFamily::Learn || std::filesystem::exists(raytrail::vfs::resolve(shipped))) m_PendingLayoutLoad = shipped;
		else m_BuildLearnLayout = true;
	}

	void EditorApp::build_learn_layout(ImGuiID dockspace) {
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		ImGui::DockBuilderRemoveNode(dockspace);
		ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(dockspace, viewport->WorkSize);
		ImGuiID page = 0, rest = 0, below = 0, views = 0, trail = 0, view = 0;
		ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Left, 0.4f, &page, &rest);
		ImGui::DockBuilderSplitNode(rest, ImGuiDir_Down, 0.34f, &below, &views);
		// The Trail View beside the Scene View when a lesson shows it (its node
		// hides while it is closed).
		ImGui::DockBuilderSplitNode(views, ImGuiDir_Right, 0.42f, &trail, &view);
		ImGui::DockBuilderDockWindow("###Learn", page);
		ImGui::DockBuilderDockWindow("###Scene View", view);
		ImGui::DockBuilderDockWindow("###Trail View", trail);
		// The panels Learn hides, where they'd come back if opened.
		for (const char* window : { "###Path Inspector", "###Raytracer Settings", "###Scene Hierarchy", "###Inspector",
			"###Content Browser", "###Console", "###Animation" })
			ImGui::DockBuilderDockWindow(window, below);
		ImGui::DockBuilderFinish(dockspace);
		m_PlaceTrailView = false;
	}

	void EditorApp::load_layout(const std::string& ini) {
		const auto has = [&](const char* panel) { return ini.find(std::string(panel) + "]") != std::string::npos; };
		// As if it had never been open: it goes beside the Raytracer Settings.
		if (!has("Path Inspector")) ImGui::ClearWindowSettings("###Path Inspector");
		m_PlaceTrailView = !has("Trail View");
		ImGui::LoadIniSettingsFromMemory(ini.c_str(), ini.size());
	}

	void EditorApp::save_current_layout() {
		m_PendingLayoutSave = std::string("root://") + layout_file(layout_family());
	}

	void EditorApp::reset_layout_to_default() {
		const LayoutFamily family = layout_family();
		layout_stash(family).clear(); // drop the session stash
		const std::string shipped = std::string("root://assets/layouts/") + layout_file(family);
		if (family == LayoutFamily::Learn && !std::filesystem::exists(raytrail::vfs::resolve(shipped))) m_BuildLearnLayout = true;
		else m_PendingLayoutLoad = shipped;
	}

	// Exports the current arrangement as the app's shipped default (used by
	// fresh installs that have no saved layout yet). Written into the runtime
	// assets folder; copy assets/layouts/ back into editor/assets/ in the repo
	// to make it part of the source tree.
	void EditorApp::save_layout_as_default() {
		std::filesystem::path dir = raytrail::vfs::resolve("root://assets/layouts");
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);

		const LayoutFamily family = layout_family();
		const char* name = family == LayoutFamily::Learn ? tr("Learn") : family == LayoutFamily::Render ? tr("Render") : tr("Edit");
		std::filesystem::path file = dir / layout_file(family);
		ImGui::SaveIniSettingsToDisk(file.string().c_str());

		// Ship the panel-visibility defaults along with the dock layout.
		nlohmann::json pj;
		auto write_panels = [](const PanelSet& p) {
			return nlohmann::json{
				{"hierarchy", p.hierarchy}, {"inspector", p.inspector},
				{"browser", p.browser}, {"console", p.console},
				{"animation", p.animation}, {"raytracer_settings", p.raytracer_settings},
				{"path_inspector", p.path_inspector}, {"trail_view", p.trail_view},
				{"camera_preview", p.camera_preview}
			};
			};
		pj["panels_edit"] = write_panels(m_PanelsEdit);
		pj["panels_render"] = write_panels(m_PanelsRender);
		pj["panels_learn"] = write_panels(m_PanelsLearn);
		std::ofstream ofs(dir / "default_panels.json");
		if (ofs) ofs << pj.dump(4);

		raytrail::logger::info("Saved shipped default (" + std::string(name) + ") to: " + file.string());
		raytrail::logger::info("To ship it with the app, copy assets/layouts/ into editor/assets/ in the repo.");
		ui::toast(ui::ToastKind::Success, fmt(tr("Saved as the default %s layout"), name));
	}

	void EditorApp::apply_frame_pacing() {
		if (m_SceneState == SceneState::Render && !m_RenderIdle) {
			raytrail::set_target_fps(0); // uncapped — accumulate samples as fast as possible
		} else {
			int refresh = GetMonitorRefreshRate(GetCurrentMonitor());
			raytrail::set_target_fps(refresh > 0 ? refresh : 60);
			// raytrail::set_target_fps(0); // Uncapped edit mode: enable only to measure raw viewport FPS (stress tests)
		}
	}

	// Render mode runs uncapped while samples accumulate. Once the preview has
	// all of them the path tracer rests, and the editor drops back to the
	// monitor's rate instead of redrawing an unchanged image as fast as it can.
	// Any change that restarts the accumulation (a camera move, an edit) lifts
	// the cap again on the next frame. The same while its shader compiles.
	void EditorApp::update_render_pacing() {
		const bool idle = m_SceneState == SceneState::Render && (m_Raytracer.compiling() || (!m_IsExporting &&
			m_Raytracer.accumulate && m_Raytracer.get_sample_count() >= m_Raytracer.preview_samples));
		if (idle == m_RenderIdle) return;
		m_RenderIdle = idle;
		apply_frame_pacing();
	}

	// Whether something moves is seen in what ImGui draws: a lesson's figure, a toast
	// leaving, a page sliding in, or whatever is added later. Only what moves without
	// changing any of that has to be named, in moves_unseen: a picture's contents. One
	// forgotten there goes at ten frames a second when nobody touches anything.
	void EditorApp::update_idle(float dt) {
		constexpr float kIdleAfter = 6.0f;  // seconds; more than most figures rest between two rounds
		constexpr float kIdleWait = 0.1f;   // seconds between frames; fewer frames save nothing more
		constexpr float kLookEvery = 0.1f;
		constexpr float kCaretAfter = 5.0f; // Windows' own text cursor stops blinking after as long

		dt = std::min(dt, 0.25f); // what stopped the loop (a file dialog, a long load) wasn't rest

		const bool used = raytrail::input::in_use();
		bool stirred = used || moves_unseen();
		m_Unlooked += dt;
		if (!stirred && m_Unlooked >= kLookEvery) {
			m_Unlooked = 0.0f;
			stirred = drawing_changed();
		}
		m_Unused = used ? 0.0f : m_Unused + dt;
		m_Still = stirred ? 0.0f : m_Still + dt;

		const bool idle = m_Still > kIdleAfter;
		m_Awake = idle ? 0.0f : m_Awake + dt;
		raytrail::set_idle_wait(idle ? kIdleWait : 0.0f);

		// A text field left with its cursor blinking would never let it idle.
		ImGui::GetIO().ConfigInputTextCursorBlink = m_Unused < kCaretAfter;

		// raylib stops the loop while the window is minimized. Not during an export,
		// which nobody has to look at: it goes on.
		if (m_IsExporting != IsWindowState(FLAG_WINDOW_ALWAYS_RUN)) {
			if (m_IsExporting) SetWindowState(FLAG_WINDOW_ALWAYS_RUN);
			else ClearWindowState(FLAG_WINDOW_ALWAYS_RUN);
		}
	}

	bool EditorApp::drawing_changed() {
		const ImDrawData* drawn = ImGui::GetDrawData();
		if (!drawn) return true; // the first frame is still to come
		// These two tell the frame rate, another every frame.
		const ImGuiWindow* bar = ImGui::FindWindowByName("##StatusBar");
		const ImGuiWindow* stats = ImGui::FindWindowByName("##StatsOverlay");
		std::vector<ImDrawVert> drawing;
		drawing.reserve(drawn->TotalVtxCount);
		for (const ImDrawList* list : drawn->CmdLists) {
			if ((bar && list == bar->DrawList) || (stats && list == stats->DrawList)) continue;
			drawing.insert(drawing.end(), list->VtxBuffer.begin(), list->VtxBuffer.end());
		}
		const bool changed = drawing.size() != m_Drawing.size()
			|| std::memcmp(drawing.data(), m_Drawing.data(), drawing.size() * sizeof(ImDrawVert)) != 0;
		m_Drawing = std::move(drawing);
		return changed;
	}

	bool EditorApp::moves_unseen() const {
		return m_SceneState == SceneState::Play || (m_SceneState == SceneState::Render && !m_RenderIdle)
			|| m_IsExporting || m_AnimationPanel.is_previewing() || m_PathInspectorPanel.playing()
			|| m_LearnPanel.painting() || raytrail::audio::music_playing(); // (each frame reads the music's next stretch)
	}

	void EditorApp::open_scene(const std::string& vfs_path) {
		// Leave play/render mode first — swapping the scene mid-simulation would
		// mix the old simulation state into the new scene.
		if (m_SceneState == SceneState::Play) {
			on_stop();
		} else if (m_SceneState == SceneState::Render) {
			exit_render_mode();
		}
		raytrail::scene_manager::load(vfs_path); // SceneLoadedEvent does the bookkeeping
		raytrail::logger::info("Opened scene: " + vfs_path);
	}

	bool EditorApp::on_close_requested() {
		request_exit(); // asks about unsaved changes, as File > Exit does
		return false;
	}

	void EditorApp::request_exit() {
		// Leave Play first: its scene is the game's, which Save would write over the
		// one being edited.
		if (m_SceneState == SceneState::Play) on_stop();
		if (m_SceneDirty) {
			m_PendingAction = PendingAction::Exit;
			m_ShowUnsavedModal = true;
		} else {
			raytrail::close_application();
		}
	}

	void EditorApp::request_new_scene() {
		if (m_SceneDirty) {
			m_PendingAction = PendingAction::NewScene;
			m_ShowUnsavedModal = true;
		} else {
			m_ShowNewSceneModal = true;
			snprintf(m_NewSceneInput, sizeof(m_NewSceneInput), "%s", "my_new_scene");
		}
	}

	void EditorApp::request_open_scene(const std::string& vfs_path) {
		if (m_SceneDirty) {
			m_PendingAction = PendingAction::OpenScene;
			m_PendingScenePath = vfs_path;
			m_ShowUnsavedModal = true;
		} else {
			open_scene(vfs_path);
		}
	}

	void EditorApp::perform_pending_action() {
		PendingAction action = m_PendingAction;
		m_PendingAction = PendingAction::None;

		switch (action) {
		case PendingAction::Exit:
			raytrail::close_application();
			break;
		case PendingAction::NewScene:
			m_ShowNewSceneModal = true;
			snprintf(m_NewSceneInput, sizeof(m_NewSceneInput), "%s", "my_new_scene");
			break;
		// The answer comes in the middle of a frame that has drawn the scene: what
		// changes it waits for the next one (see m_NextFrame).
		case PendingAction::OpenScene:
			next_frame([this, path = m_PendingScenePath] { open_scene(path); });
			break;
		case PendingAction::StartLesson:
			next_frame([this, lesson = m_PendingLesson, step = m_PendingLessonStep] { begin_lesson(lesson, step); });
			break;
		case PendingAction::CloseProject:
			next_frame([this] { close_project(); });
			break;
		case PendingAction::OpenProject:
			next_frame([this, path = m_PendingProjectPath] { load_project(path); });
			break;
		case PendingAction::NewProject:
			next_frame([this] {
				close_project();
				m_HubPanel.show_new_project();
				});
			break;
		default:
			break;
		}
	}

	// "<scene>[*] - <project> - Raytrail" in the OS window title, like most
	// editors; the star marks unsaved changes.
	void EditorApp::update_window_title() {
		std::string title = "Raytrail";
		if (m_IsProjectLoaded && m_Workspace == Workspace::Learn && m_LearnPanel.page()) {
			// Learn as a page: the lesson, or the course.
			title = (m_LearnPanel.taking() ? m_LearnPanel.lessons()[m_LearnPanel.lesson()].title : std::string(tr("The course"))) +
				"  -  Raytrail  [" + tr("Learn") + "]";
		} else if (m_IsProjectLoaded) {
			std::string scene = !m_CurrentScenePath.empty() ? m_CurrentScenePath
				: m_LearnPanel.taking() ? fmt(tr("Lesson: %s"), m_LearnPanel.lessons()[m_LearnPanel.lesson()].title.c_str()) : tr("Untitled");
			if (auto pos = scene.find_last_of('/'); pos != std::string::npos) scene = scene.substr(pos + 1);
			if (m_SceneDirty) scene += " *";
			const std::string project = m_ProjectPath == learn_workspace_path() ? tr("Learn workspace") : m_ProjectPath.filename().string();
			title = scene + "  -  " + project + "  -  Raytrail";
			if (m_Workspace == Workspace::Learn)         title += std::string("  [") + tr("Learn") + "]";
			if (m_SceneState == SceneState::Play)        title += std::string("  [") + tr("Playing") + "]";
			else if (m_SceneState == SceneState::Render) title += std::string("  [") + tr("Rendering") + "]";
		}
		if (title != m_LastWindowTitle) {
			SetWindowTitle(title.c_str());
			m_LastWindowTitle = title;
		}
	}

	// Mirrors on_render's play-camera pick: an active CameraComponent that also
	// has a Transform can drive the play view. When none exists, on_render falls
	// back to the editor fly-cam, so we keep that camera drivable during Play.
	bool EditorApp::has_active_scene_camera() {
		auto& reg = raytrail::get_registry();
		for (auto [e, cam] : reg.view<raytrail::components::CameraComponent>()) {
			if (cam.active && reg.try_get_component<raytrail::components::TransformComponent>(e))
				return true;
		}
		return false;
	}

	// While a camera flies, the mouse turns it: the cursor is locked (hidden,
	// with no screen edge to stop at), and ImGui neither sees the mouse (nothing
	// under the locked cursor lights up or takes the click) nor changes the
	// cursor, which would unlock it (rlImGui shows the cursor to change it).
	static constexpr ImGuiConfigFlags kFlyingImGuiFlags = ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;

	void EditorApp::begin_fly(bool trail_view) {
		m_IsFlying = true;
		m_FlyingTrailView = trail_view;
		m_FlyCursor = GetMousePosition();
		m_FocusWindow = trail_view ? "###Trail View" : "###Scene View";
		m_FocusAfter = nullptr;
		raytrail::input::lock_cursor();
		ImGui::GetIO().ConfigFlags |= kFlyingImGuiFlags;
	}

	void EditorApp::end_fly() {
		if (!m_IsFlying) return;
		m_IsFlying = false;
		m_FlyingTrailView = false;
		raytrail::input::unlock_cursor(); // puts it in the middle of the window
		SetMousePosition(static_cast<int>(m_FlyCursor.x), static_cast<int>(m_FlyCursor.y));
		ImGui::GetIO().ConfigFlags &= ~kFlyingImGuiFlags;
	}

	bool EditorApp::trail_view_shown() {
		return m_SceneState == SceneState::Render && !m_IsExporting && active_panels().path_inspector && active_panels().trail_view;
	}

	bool EditorApp::trail_view_targeted() {
		if (!trail_view_shown()) return false;
		return m_TrailViewPanel.hovered() || (m_TrailViewPanel.focused() && !m_ViewportPanel.is_hovered());
	}

	void EditorApp::on_play() {
		m_SceneState = SceneState::Play;
		raytrail::logger::info("Mode set to: PLAYING");
		raytrail::scene_manager::save("game://scenes/.temp_play.json");

		// Start the physics simulation and load the bodies
		raytrail::physics::on_play(raytrail::get_registry());

		// RT Play: bring the path tracer up at the viewport resolution (scaled),
		// exactly like entering Render mode does.
		if (m_RaytracePlayMode) {
			float raw_w = m_ViewportPanel.get_bounds().x;
			float raw_h = m_ViewportPanel.get_bounds().y;
			if (raw_w <= 0 || raw_h <= 0) { raw_w = 1280.0f; raw_h = 720.0f; }
			int w = std::max(1, (int)(raw_w * m_Raytracer.resolution_scale));
			int h = std::max(1, (int)(raw_h * m_Raytracer.resolution_scale));
			m_Raytracer.on_start(w, h);
		}

		// Play starts UNfocused: the game receives no input and the cursor stays
		// free, so you can tweak panels first. Click the viewport to engage.
		m_PlaytestFocused = false;
		end_fly(); // never carry an editor fly-grab into play
		raytrail::input::set_input_gate(false);

		raytrail::set_playing(true);
		raytrail::get_event_bus().publish<raytrail::events::PlayStateChangedEvent>(true);
	}

	void EditorApp::on_stop() {
		const LayoutFamily from = layout_family();
		m_SceneState = SceneState::Edit;
		apply_frame_pacing();
		switch_layout(from); // nothing to swap: Play shares Edit's layout
		raytrail::logger::info("Mode set to: EDIT");
		raytrail::set_playing(false);
		raytrail::get_event_bus().publish<raytrail::events::PlayStateChangedEvent>(false);

		// Returning to the editor: re-open the input gate (edit-mode camera fly
		// needs it) and release the cursor a game script may have locked.
		m_PlaytestFocused = false;
		raytrail::input::set_input_gate(true);
		raytrail::input::unlock_cursor();

		// Destroy all live physics bodies
		raytrail::physics::on_stop();

		// RT Play owned the raytracer for the session — free the VRAM/buffers.
		if (m_RaytracePlayMode) m_Raytracer.on_stop();

		// ==========================================
		// SILENCE ALL ACTIVE AUDIO
		// ==========================================
		auto& registry = raytrail::get_registry();

		// Stop any looping music streams
		for (auto [e, music] : registry.view<raytrail::components::BackgroundMusicComponent>()) {
			(void)e;
			raytrail::audio::stop_music(music.stream);
		}

		// Stop any long-playing sound effects
		for (auto [e, sfx] : registry.view<raytrail::components::AudioSourceComponent>()) {
			(void)e;
			raytrail::audio::stop(sfx.clip);
		}

		raytrail::scene_manager::load("game://scenes/.temp_play.json");
		raytrail::fs::remove("game://scenes/.temp_play.json");

		// Reloading the scene re-creates every entity under new ids, so the
		// pre-play history would act on dead entities — drop it.
		m_CommandHistory.Clear();
	}

	// Packaging, Godot-style: the runtime executable was compiled when the
	// engine was built; exporting only copies files. Output layout:
	//   <out>/<Name>.exe        the renamed game runtime
	//   <out>/game_config.json  window settings + boot scene
	//   <out>/assets/shaders/   engine runtime shaders   (game mounts engine://)
	//   <out>/data/             this project's content   (game mounts game://)
	void EditorApp::export_game() {
		namespace fs = std::filesystem;
		std::error_code ec;

		fs::path exe_dir = GetApplicationDirectory();
#ifdef _WIN32
		fs::path runtime = exe_dir / "game.exe";
#else
		fs::path runtime = exe_dir / "game";
#endif
		if (!fs::exists(runtime)) {
			raytrail::logger::error("Game runtime not found next to the editor (" + runtime.string() + ").");
			raytrail::logger::error("Packaged install: restore the missing file. Source build: build the 'game' target.");
			return;
		}

		// A raytraced export needs a runtime that knows the renderer exists. The
		// runtime embeds a capability marker string; a game.exe from an older
		// build lacks it and would silently render raster — refuse instead.
		if (m_ExportGameRaytraced) {
			std::ifstream rt_check(runtime, std::ios::binary);
			std::string runtime_bytes((std::istreambuf_iterator<char>(rt_check)), std::istreambuf_iterator<char>());
			if (runtime_bytes.find("me-runtime-cap:raytraced;") == std::string::npos) {
				raytrail::logger::error("Export aborted: the game runtime next to the editor is from an older build "
					"without the raytraced renderer - the exported game would silently fall back to raster.");
				raytrail::logger::error("Rebuild the 'game' target with the same build as the editor, then export again. (" + runtime.string() + ")");
				return;
			}
		}

		std::string name = m_ExportGameName[0] ? std::string(m_ExportGameName) : "game";
		fs::path out = m_ExportGameDir;
		fs::create_directories(out, ec);
		if (!fs::exists(out)) {
			raytrail::logger::error("Could not create the export folder: " + out.string());
			return;
		}

		// 1. The runtime, renamed to the game.
#ifdef _WIN32
		fs::path game_exe = out / (name + ".exe");
#else
		fs::path game_exe = out / name;
#endif
		fs::copy_file(runtime, game_exe, fs::copy_options::overwrite_existing, ec);
		if (ec) {
			raytrail::logger::error("Export failed copying the runtime: " + ec.message());
			return;
		}

		// 2. Engine runtime shaders.
		fs::create_directories(out / "assets" / "shaders", ec);
		fs::copy(exe_dir / "assets" / "shaders", out / "assets" / "shaders",
			fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
		if (ec) raytrail::logger::warn("Export: copying engine shaders reported: " + ec.message());

		// 3. The project's content. Start clean so deleted assets don't linger.
		fs::remove_all(out / "data", ec);
		ec.clear();
		fs::copy(m_ProjectPath / "assets", out / "data",
			fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
		if (ec) {
			raytrail::logger::error("Export failed copying project assets: " + ec.message());
			return;
		}
		fs::remove(out / "data" / "scenes" / ".temp_play.json", ec); // editor-only scratch

		// 4. The game's boot config.
		nlohmann::json j;
		j["name"] = name;
		j["main_scene"] = m_ExportGameScene.empty() ? m_CurrentScenePath : m_ExportGameScene;
		j["width"] = std::max(320, m_ExportGameW);
		j["height"] = std::max(240, m_ExportGameH);
		j["vsync"] = m_ExportGameVsync;
		j["renderer"] = m_ExportGameRaytraced ? "raytraced" : "raster";
		// The tone curve's exposure (Raytracer Settings > Camera & Lens): the path
		// tracer's image, or the raster view, as the editor shows them.
		j["exposure"] = m_Raytracer.exposure;
		if (m_ExportGameRaytraced) {
			// Snapshot of the Raytracer Settings the game will boot with.
			nlohmann::json rt;
			rt["resolution_scale"] = m_Raytracer.resolution_scale;
			rt["samples_per_frame"] = m_Raytracer.play_samples_per_frame;
			rt["bounces"] = m_Raytracer.max_bounces;
			rt["lock_noise_pattern"] = m_Raytracer.lock_noise_pattern;
			rt["noise_filter"] = m_Raytracer.noise_filter;
			rt["firefly_clamp"] = m_Raytracer.firefly_clamp;
			// (The sky isn't here: it's the scene's, saved in its file.)
			// Feature toggles — the game ships with exactly the look you set here.
			rt["soft_shadows"] = m_Raytracer.enable_soft_shadows;
			rt["reflections"] = m_Raytracer.enable_reflections;
			rt["refraction"] = m_Raytracer.enable_refraction;
			rt["indirect"] = m_Raytracer.enable_indirect;
			j["rt"] = rt;
		}
		std::ofstream ofs(out / "game_config.json");
		if (!ofs || !(ofs << j.dump(4))) {
			raytrail::logger::error("Export failed writing game_config.json in: " + out.string());
			return;
		}

		raytrail::logger::info("Game exported to: " + out.string());
		ui::toast(ui::ToastKind::Success, fmt(tr("Exported %s to %s"), name.c_str(), out.string().c_str()));
		editor::utils::open_folder_dialog(out.string());
	}

	void EditorApp::restore_window(raytrail::AppConfig& config) {
		std::ifstream ifs("engine_config.json");
		if (ifs.is_open()) {
			try {
				nlohmann::json j;
				ifs >> j;
				if (j.contains("window")) {
					const auto& w = j["window"];
					config.width = std::max(640, w.value("width", config.width));
					config.height = std::max(360, w.value("height", config.height));
					config.maximized = w.value("maximized", config.maximized);
					if (w.contains("x") && w.contains("y"))
						config.position = raytrail::AppConfig::Position{ w["x"].get<int>(), w["y"].get<int>() };
				}
			} catch (...) {}
		}
		m_Window = { config.position, config.width, config.height, config.maximized };
	}

	void EditorApp::explain_no_window() {
		raytrail::vfs::mount("root", "."); // where the languages are: on_start() never ran
		restore_language();
		raytrail::show_error("Raytrail", raytrail::window_error().text("Raytrail", tr));
	}

	void EditorApp::restore_language() {
		i18n::set_language(i18n::system_language());
		std::ifstream ifs("engine_config.json");
		if (!ifs.is_open()) return;
		try {
			nlohmann::json j;
			ifs >> j;
			if (j.contains("language") && j["language"].is_string()) i18n::set_language(j["language"].get<std::string>());
		} catch (...) {}
	}

	void EditorApp::track_window() {
		if (IsWindowMinimized()) return;
		m_Window.maximized = IsWindowMaximized();
		if (m_Window.maximized) return; // keeps the size and place it un-maximizes to
		const Vector2 at = GetWindowPosition();
		m_Window.position = raytrail::AppConfig::Position{ (int)at.x, (int)at.y };
		m_Window.width = GetScreenWidth();
		m_Window.height = GetScreenHeight();
	}

	void EditorApp::load_engine_config() {
		// First run (no per-user config yet): adopt the shipped panel-visibility
		// defaults so a fresh install matches the author's setup.
		if (!std::filesystem::exists("engine_config.json")) {
			std::ifstream dfs("assets/layouts/default_panels.json");
			if (dfs.is_open()) {
				try {
					nlohmann::json dj;
					dfs >> dj;
					auto read_defaults = [](PanelSet& p, const nlohmann::json& pj) {
						p.hierarchy = pj.value("hierarchy", p.hierarchy);
						p.inspector = pj.value("inspector", p.inspector);
						p.browser = pj.value("browser", p.browser);
						p.console = pj.value("console", p.console);
						p.animation = pj.value("animation", p.animation);
						p.raytracer_settings = pj.value("raytracer_settings", p.raytracer_settings);
						p.path_inspector = pj.value("path_inspector", p.path_inspector);
						p.trail_view = pj.value("trail_view", p.trail_view);
						p.camera_preview = pj.value("camera_preview", p.camera_preview);
						};
					if (dj.contains("panels_edit"))   read_defaults(m_PanelsEdit, dj["panels_edit"]);
					if (dj.contains("panels_render")) read_defaults(m_PanelsRender, dj["panels_render"]);
					if (dj.contains("panels_learn"))  read_defaults(m_PanelsLearn, dj["panels_learn"]);
				} catch (...) {}
			}
		}

		restore_language();

		std::ifstream ifs("engine_config.json");
		if (ifs.is_open()) {
			nlohmann::json j;
			try {
				ifs >> j;
				if (j.contains("recent_projects")) {
					for (const auto& path : j["recent_projects"]) m_RecentProjects.push_back(path.get<std::string>());
					m_HubPanel.set_recent_projects(m_RecentProjects); // Pass to hub!
				}
				if (j.contains("last_scenes")) {
					for (auto& [project, scene] : j["last_scenes"].items())
						m_LastScenes[project] = scene.get<std::string>();
				}
				if (j.contains("ui_scale")) ui::set_ui_scale(j["ui_scale"].get<float>());
				if (j.contains("last_project_location")) m_LastProjectLocation = j["last_project_location"].get<std::string>();
				if (j.contains("auto_mode_layouts")) m_AutoModeLayouts = j["auto_mode_layouts"].get<bool>();

				auto read_panels = [](PanelSet& p, const nlohmann::json& pj) {
					p.hierarchy = pj.value("hierarchy", p.hierarchy);
					p.inspector = pj.value("inspector", p.inspector);
					p.browser = pj.value("browser", p.browser);
					p.console = pj.value("console", p.console);
					p.animation = pj.value("animation", p.animation);
					p.raytracer_settings = pj.value("raytracer_settings", p.raytracer_settings);
					p.path_inspector = pj.value("path_inspector", p.path_inspector);
					p.trail_view = pj.value("trail_view", p.trail_view);
					p.camera_preview = pj.value("camera_preview", p.camera_preview);
					};
				if (j.contains("panels_edit"))   read_panels(m_PanelsEdit, j["panels_edit"]);
				if (j.contains("panels_render")) read_panels(m_PanelsRender, j["panels_render"]);
				if (j.contains("panels_learn"))  read_panels(m_PanelsLearn, j["panels_learn"]);

				// How far each lesson was taken, and the one taken last.
				if (j.contains("learn") && j["learn"].is_object()) {
					const auto& lj = j["learn"];
					m_LearnPanel.last = lj.value("last", std::string());
					if (lj.contains("lessons") && lj["lessons"].is_object()) {
						for (const auto& [id, p] : lj["lessons"].items()) {
							if (!p.is_object()) continue;
							LearnPanel::Progress progress;
							progress.step = std::max(0, p.value("step", 0));
							progress.done = p.value("done", false);
							progress.solved = std::max(0, p.value("solved", 0));
							m_LearnPanel.progress[id] = progress;
						}
					}
					// And what was written in its code exercises.
					if (lj.contains("code") && lj["code"].is_object()) {
						for (const auto& [id, c] : lj["code"].items())
							if (c.is_object()) m_LearnPanel.code[id] = { c.value("text", std::string()), c.value("solved", false) };
					}
				}
				// The hub opens on the side it was left on.
				if (j.contains("hub_tab")) m_HubPanel.set_learn_tab(j.value("hub_tab", std::string()) == "learn");
			} catch (...) {}
		}

		// New projects go where the last one was created, else next to the
		// most recent project.
		if (!m_LastProjectLocation.empty())
			m_HubPanel.set_project_location(m_LastProjectLocation);
		else if (!m_RecentProjects.empty())
			m_HubPanel.set_project_location(std::filesystem::path(m_RecentProjects.front()).parent_path().generic_string());
	}

	void EditorApp::save_engine_config() {
		nlohmann::json j;
		j["recent_projects"] = m_RecentProjects;
		j["last_scenes"] = m_LastScenes;
		j["ui_scale"] = ui::ui_scale();
		j["language"] = i18n::language();
		if (!m_LastProjectLocation.empty()) j["last_project_location"] = m_LastProjectLocation;
		j["auto_mode_layouts"] = m_AutoModeLayouts;

		auto write_panels = [](const PanelSet& p) {
			return nlohmann::json{
				{"hierarchy", p.hierarchy}, {"inspector", p.inspector},
				{"browser", p.browser}, {"console", p.console},
				{"animation", p.animation}, {"raytracer_settings", p.raytracer_settings},
				{"path_inspector", p.path_inspector}, {"trail_view", p.trail_view},
				{"camera_preview", p.camera_preview}
			};
			};
		j["panels_edit"] = write_panels(m_PanelsEdit);
		j["panels_render"] = write_panels(m_PanelsRender);
		j["panels_learn"] = write_panels(m_PanelsLearn);
		{
			nlohmann::json lessons = nlohmann::json::object();
			for (const auto& [id, p] : m_LearnPanel.progress) lessons[id] = { {"step", p.step}, {"done", p.done}, {"solved", p.solved} };
			nlohmann::json code = nlohmann::json::object();
			for (const auto& [id, c] : m_LearnPanel.code)
				if (!c.code.empty() || c.solved) code[id] = { {"text", c.code}, {"solved", c.solved} };
			j["learn"] = { {"last", m_LearnPanel.last}, {"lessons", lessons}, {"code", code} };
		}
		j["hub_tab"] = m_HubPanel.learn_tab() ? "learn" : "create";
		if (m_Window.width > 0) {
			nlohmann::json window = { {"width", m_Window.width}, {"height", m_Window.height}, {"maximized", m_Window.maximized} };
			if (m_Window.position) {
				window["x"] = m_Window.position->x;
				window["y"] = m_Window.position->y;
			}
			j["window"] = window;
		}
		// (Text pasted into an exercise may not be UTF-8, and dump() would throw.)
		const std::string text = j.dump(4, ' ', false, nlohmann::json::error_handler_t::replace);
		std::ofstream ofs("engine_config.json");
		ofs << text;
	}

	void EditorApp::add_recent_project(const std::string& path) {
		auto it = std::remove(m_RecentProjects.begin(), m_RecentProjects.end(), path);
		m_RecentProjects.erase(it, m_RecentProjects.end());
		m_RecentProjects.insert(m_RecentProjects.begin(), path);
		if (m_RecentProjects.size() > 10) m_RecentProjects.pop_back();
		m_HubPanel.set_recent_projects(m_RecentProjects); // Update hub!
		save_engine_config();
	}

	// ====================================================================
	// UI DRAW HELPERS
	// ====================================================================

	void EditorApp::draw_menu_bar() {
		if (ImGui::BeginMainMenuBar()) {

			// --- File Menu ---
			if (ImGui::BeginMenu(tr("File"))) {
				if (ImGui::MenuItemEx(tr("New Scene"), ICON_FA_FILE, "Ctrl+N")) request_new_scene();

				// Open Scene: every .json in the project's scenes folder.
				if (ImGui::BeginMenuEx(tr("Open Scene"), ICON_FA_FOLDER_OPEN)) {
					bool any = false;
					std::filesystem::path scenes_dir = m_ProjectPath / "assets" / "scenes";
					if (std::filesystem::exists(scenes_dir)) {
						for (const auto& entry : std::filesystem::directory_iterator(scenes_dir)) {
							if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
							std::string fname = entry.path().filename().string();
							if (fname == ".temp_play.json") continue;
							any = true;
							std::string vfs_path = "game://scenes/" + fname;
							bool is_current = (vfs_path == m_CurrentScenePath);
							if (ImGui::MenuItemEx(fname.c_str(), ICON_FA_MOUNTAIN_SUN, nullptr, is_current)) {
								request_open_scene(vfs_path);
							}
						}
					}
					if (!any) ImGui::TextDisabled("%s", tr("(no scenes found)"));
					ImGui::EndMenu();
				}

				const bool can_save = m_SceneState != SceneState::Play; // see save_scene
				if (ImGui::MenuItemEx(tr("Save Scene"), ICON_FA_FLOPPY_DISK, "Ctrl+S", false, can_save)) save_scene();
				if (ImGui::MenuItemEx(tr("Save Scene As..."), ICON_FA_FILE_PEN, "Ctrl+Shift+S", false, can_save)) open_save_as_modal();

				// Projects: another one, or back to the hub.
				ImGui::Separator();
				if (ImGui::MenuItemEx(tr("New Project..."), ICON_FA_FOLDER_PLUS)) request_new_project();
				if (ImGui::MenuItemEx(tr("Open Project..."), ICON_FA_FOLDER_OPEN)) {
					const std::string from = m_ProjectPath.parent_path().generic_string();
					std::string dir = editor::utils::select_folder_dialog(tr("Open a project folder"), from.c_str());
					std::replace(dir.begin(), dir.end(), '\\', '/');
					if (dir.empty()) {
						// Cancelled.
					} else if (!std::filesystem::exists(std::filesystem::path(dir) / "assets")) {
						ui::toast(ui::ToastKind::Warning, tr("That folder doesn't look like a project (no assets/ inside)."));
					} else {
						request_open_project(dir);
					}
				}
				if (ImGui::BeginMenuEx(tr("Open Recent"), ICON_FA_CLOCK_ROTATE_LEFT)) {
					bool any = false;
					for (const std::string& recent : m_RecentProjects) {
						if (std::filesystem::path(recent) == m_ProjectPath) continue;
						std::error_code ec;
						const bool missing = !std::filesystem::exists(recent, ec);
						any = true;
						const std::string name = std::filesystem::path(recent).filename().string();
						if (ImGui::MenuItemEx(name.c_str(), missing ? ICON_FA_TRIANGLE_EXCLAMATION : ICON_FA_CUBE, nullptr, false, !missing))
							request_open_project(recent);
						ui::tooltip(missing ? fmt(tr("%s (not found)"), recent.c_str()).c_str() : recent.c_str());
					}
					if (!any) ImGui::TextDisabled("%s", tr("(no other projects)"));
					ImGui::EndMenu();
				}
				if (ImGui::MenuItemEx(tr("Close Project"), ICON_FA_HOUSE)) request_close_project();

				ImGui::Separator();
				if (ImGui::MenuItemEx(tr("Export Game..."), ICON_FA_FILE_EXPORT)) {
					m_ShowExportGameModal = true;
					snprintf(m_ExportGameName, sizeof(m_ExportGameName), "%s", m_ProjectPath.filename().string().c_str());
					snprintf(m_ExportGameDir, sizeof(m_ExportGameDir), "%s", (m_ProjectPath / "export").string().c_str());
					// Default the game's boot scene to the one currently open; the
					// export modal lets the user pick a different one.
					m_ExportGameScene = m_CurrentScenePath;
				}

				ImGui::Separator();
				if (ImGui::MenuItemEx(tr("Exit"), ICON_FA_RIGHT_FROM_BRACKET)) request_exit();
				ImGui::EndMenu();
			}

			// --- Edit Menu ---
			if (ImGui::BeginMenu(tr("Edit"))) {
				if (ImGui::MenuItemEx(tr("Undo"), ICON_FA_ROTATE_LEFT, "Ctrl+Z", false, m_CommandHistory.CanUndo())) m_CommandHistory.Undo();
				if (ImGui::MenuItemEx(tr("Redo"), ICON_FA_ROTATE_RIGHT, "Ctrl+Y", false, m_CommandHistory.CanRedo())) m_CommandHistory.Redo();
				ImGui::Separator();
				bool has_selection = m_HierarchyPanel.get_selected_entity().is_valid();
				if (ImGui::MenuItemEx(tr("Select All"), ICON_FA_OBJECT_GROUP, "Ctrl+A")) m_HierarchyPanel.select_all();
				if (ImGui::MenuItemEx(tr("Duplicate"), ICON_FA_CLONE, "Ctrl+D", false, has_selection)) duplicate_selected_entity();
				if (ImGui::MenuItemEx(tr("Delete"), ICON_FA_TRASH_CAN, "Del", false, has_selection)) delete_selected_entity();
				ImGui::EndMenu();
			}

			// --- Layout Menu ---
			if (ImGui::BeginMenu(tr("Layout"))) {

				// Explicit-save model: arrange freely, then save. The saved
				// layout is what comes back on the next start; unsaved changes
				// last only for this session.
				bool render_mode = (m_SceneState == SceneState::Render);
				if (ImGui::MenuItemEx(render_mode ? tr("Save Layout (Render)") : tr("Save Layout (Edit)"), ICON_FA_FLOPPY_DISK)) {
					save_current_layout();
				}
				if (ImGui::MenuItemEx(tr("Reset Layout to Default"), ICON_FA_ROTATE_LEFT)) {
					reset_layout_to_default();
				}

				ImGui::Separator();
				// Edit and Render each remember their own panel arrangement and
				// swap automatically when switching modes (Play shares Edit's).
				if (ImGui::MenuItemEx(tr("Per-Mode Layouts (Auto)"), ICON_FA_TABLE_COLUMNS, nullptr, m_AutoModeLayouts)) {
					m_AutoModeLayouts = !m_AutoModeLayouts;
					save_engine_config();
				}

				ImGui::Separator();
				// Exports the current arrangement (+ panel visibility) as the
				// default a fresh install starts with.
				if (ImGui::MenuItem(tr("Save As Shipped Default"))) {
					save_layout_as_default();
				}

				ImGui::Separator();
				ImGui::TextDisabled("%s", tr("UI Scale"));
				ImGui::Separator();

				float current_scale = ui::ui_scale();
				float scales[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };
				const char* scale_labels[] = { "75%", tr("100% (Default)"), "125%", "150%", "200%" };

				for (int i = 0; i < 5; ++i) {
					if (ImGui::MenuItem(scale_labels[i], "", current_scale == scales[i])) {
						ui::set_ui_scale(scales[i]);
						save_engine_config();
					}
				}

				ImGui::EndMenu();
			}

			// --- View Menu ---
			if (ImGui::BeginMenu(tr("View"))) {

				// Lighting Toggle Checkbox
				bool lighting = raytrail::render::is_lighting_enabled();
				if (ImGui::MenuItemEx(tr("Lit Mode (Lighting)"), ICON_FA_LIGHTBULB, nullptr, lighting)) {
					raytrail::render::set_lighting_enabled(!lighting);
				}

				if (ImGui::MenuItemEx(tr("Stats Overlay"), ICON_FA_CHART_SIMPLE, nullptr, m_ShowStats)) m_ShowStats = !m_ShowStats;
				if (ImGui::MenuItemEx(tr("Controls"), ICON_FA_KEYBOARD, nullptr, m_ShowControlsWindow)) m_ShowControlsWindow = !m_ShowControlsWindow;

				// The editor's language, each in its own name ("Language" in English too,
				// for whoever can't read the one shown), switched between frames.
				const std::string language_menu = i18n::language() == "en" ? std::string("Language")
					: fmt("%s (Language)", tr("Language"));
				if (ImGui::BeginMenuEx(language_menu.c_str(), ICON_FA_LANGUAGE)) {
					for (const i18n::Language& l : i18n::languages()) {
						if (ImGui::MenuItem(l.name.c_str(), nullptr, l.code == i18n::language())) {
							next_frame([this, code = l.code] {
								i18n::set_language(code);
								m_LearnPanel.retranslate();
								save_engine_config();
							});
						}
					}
					ImGui::EndMenu();
				}

				// Per-mode panel visibility — each mode remembers its own set, so
				// Edit can stay a scene-building workspace and Render a film one.
				ImGui::Separator();
				ImGui::TextDisabled("%s", m_Workspace == Workspace::Learn ? tr("Panels (Learn)")
					: m_SceneState == SceneState::Render ? tr("Panels (Render mode)") : tr("Panels (Edit mode)"));
				PanelSet& p = active_panels();
				bool changed = false;
				changed |= ImGui::MenuItem(tr("Scene Hierarchy"), nullptr, &p.hierarchy);
				changed |= ImGui::MenuItem(tr("Inspector"), nullptr, &p.inspector);
				changed |= ImGui::MenuItem(tr("Content Browser"), nullptr, &p.browser);
				changed |= ImGui::MenuItem(tr("Console"), nullptr, &p.console);
				changed |= ImGui::MenuItem(tr("Animation"), nullptr, &p.animation);
				changed |= ImGui::MenuItem(tr("Camera Preview"), nullptr, &p.camera_preview);
				if (m_SceneState == SceneState::Render) {
					changed |= ImGui::MenuItem(tr("Raytracer Settings"), nullptr, &p.raytracer_settings);
					changed |= ImGui::MenuItem(tr("Path Inspector"), nullptr, &p.path_inspector);
					changed |= ImGui::MenuItem(tr("Trail View"), nullptr, &p.trail_view);
				}
				if (changed) save_engine_config();

				ImGui::EndMenu();
			}

			// --- Help Menu ---
			if (ImGui::BeginMenu(tr("Help"))) {
				if (ImGui::MenuItemEx(tr("Lessons"), ICON_FA_GRADUATION_CAP, nullptr, m_Workspace == Workspace::Learn))
					next_frame([this] { enter_learn(); });
				if (ImGui::MenuItemEx(tr("Controls"), ICON_FA_KEYBOARD, nullptr, m_ShowControlsWindow)) m_ShowControlsWindow = !m_ShowControlsWindow;
				ImGui::Separator();
				if (ImGui::MenuItemEx(tr("About Raytrail"), ICON_FA_CIRCLE_INFO)) m_ShowAboutModal = true;
				ImGui::EndMenu();
			}

			// --- Learn | Create, in the middle of the bar ---
			{
				using namespace ui;
				const ImGuiStyle& style = ImGui::GetStyle();
				const struct { const char* label; Workspace workspace; const char* tip; } segments[] = {
					{ tr(ICON_FA_GRADUATION_CAP, "Learn"), Workspace::Learn, tr("The course: lessons with figures that move, beside the scene") },
					{ tr(ICON_FA_CUBE, "Create"), Workspace::Create, tr("The editor: build, light, render and animate scenes of your own") },
				};
				float widths[2];
				float total = 0.0f;
				for (int i = 0; i < 2; ++i) total += widths[i] = ImGui::CalcTextSize(segments[i].label).x + style.FramePadding.x * 4.0f;
				const float bar_h = ImGui::GetWindowHeight();
				const float x = std::max(ImGui::GetCursorPosX() + 24.0f, (ImGui::GetWindowWidth() - total) * 0.5f);
				ImGui::SetCursorPosX(x);
				ImDrawList* dl = ImGui::GetWindowDrawList();
				const ImVec2 origin(ImGui::GetWindowPos().x + x, ImGui::GetWindowPos().y);
				const float inset = 2.0f;
				dl->AddRectFilled(ImVec2(origin.x, origin.y + inset), ImVec2(origin.x + total, origin.y + bar_h - inset),
					ImGui::GetColorU32(col::field), (bar_h - 2.0f * inset) * 0.5f);
				float at = origin.x;
				for (int i = 0; i < 2; ++i) {
					const bool on = m_Workspace == segments[i].workspace;
					ImGui::SetCursorScreenPos(ImVec2(at, origin.y));
					const bool clicked = ImGui::InvisibleButton(segments[i].label, ImVec2(widths[i], bar_h));
					const bool hovered = ImGui::IsItemHovered();
					const ImVec2 a(at + inset, origin.y + inset), b(at + widths[i] - inset, origin.y + bar_h - inset);
					if (on) dl->AddRectFilled(a, b, ImGui::GetColorU32(col::accent), (b.y - a.y) * 0.5f);
					else if (hovered) dl->AddRectFilled(a, b, ImGui::GetColorU32(col::field_hover), (b.y - a.y) * 0.5f);
					const ImVec2 ts = ImGui::CalcTextSize(segments[i].label);
					dl->AddText(ImVec2(at + (widths[i] - ts.x) * 0.5f, origin.y + (bar_h - ts.y) * 0.5f),
						ImGui::GetColorU32(on ? col::text : hovered ? col::text : col::text_dim), segments[i].label);
					tooltip(segments[i].tip);
					if (clicked && !on) {
						if (segments[i].workspace == Workspace::Learn) next_frame([this] { enter_learn(); });
						else next_frame([this] { leave_learn(false); });
					}
					at += widths[i];
				}
			}

			ImGui::EndMainMenuBar();
		}
	}

	// ====================================================================
	// MODE SWITCHES
	// ====================================================================

	void EditorApp::enter_render_mode() {
		const LayoutFamily from = layout_family();
		m_SceneState = SceneState::Render;
		apply_frame_pacing(); // uncap: every frame is a raytrace sample
		switch_layout(from);

		// Size the path tracer to the viewport (with a fallback for the first
		// frames, before the viewport has a size).
		float raw_width = m_ViewportPanel.get_bounds().x;
		float raw_height = m_ViewportPanel.get_bounds().y;
		if (raw_width <= 0 || raw_height <= 0) {
			raw_width = 1280.0f;
			raw_height = 720.0f;
		}
		int scaled_width = std::max(1, (int)(raw_width * m_Raytracer.resolution_scale));
		int scaled_height = std::max(1, (int)(raw_height * m_Raytracer.resolution_scale));

		m_Raytracer.on_start(scaled_width, scaled_height);
		m_Raytracer.reset_accumulation(&raytrail::get_registry());
	}

	void EditorApp::exit_render_mode() {
		const LayoutFamily from = layout_family();
		m_PathInspectorPanel.clear();
		m_Raytracer.on_stop();           // free the VRAM and vectors
		m_SceneState = SceneState::Edit;
		apply_frame_pacing();            // re-cap to the monitor refresh
		switch_layout(from);
	}

	// ====================================================================
	// TOOLBAR: transform tools (left), mode controls (center), mode badge
	// (right). A fixed bar under the menu, not a dockable panel.
	// ====================================================================

	void EditorApp::draw_toolbar() {
		using namespace ui;
		const float pad_y = 6.0f;
		const float bar_h = ImGui::GetFrameHeight() + pad_y * 2.0f;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, pad_y));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, col::chrome);
		const bool open = ImGui::BeginViewportSideBar("##Toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, bar_h,
			ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleColor();
		ImGui::PopStyleVar(2);

		if (open) {
			const ImGuiStyle& style = ImGui::GetStyle();
			const float frame_h = ImGui::GetFrameHeight();
			ImDrawList* dl = ImGui::GetWindowDrawList();
			const ImVec2 wpos = ImGui::GetWindowPos();
			const ImVec2 wsize = ImGui::GetWindowSize();
			dl->AddLine(ImVec2(wpos.x, wpos.y + wsize.y - 1.0f), ImVec2(wpos.x + wsize.x, wpos.y + wsize.y - 1.0f),
				ImGui::GetColorU32(col::border));

			auto width_of = [&](const char* label) {
				return ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
			};
			auto center_group = [&](float group_w) {
				ImGui::SameLine(std::floor((ImGui::GetWindowWidth() - group_w) * 0.5f));
			};

			// --- Transform tools (left) ---
			struct Tool { int type; const char* icon; const char* name; const char* key; };
			static const Tool tools[] = {
				{ -1,                  ICON_FA_ARROW_POINTER,                      N_("Select"),  "Q" },
				{ ImGuizmo::TRANSLATE, ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT,          N_("Move"),    "W" },
				{ ImGuizmo::ROTATE,    ICON_FA_ROTATE,                             N_("Rotate"),  "R" },
				{ ImGuizmo::SCALE,     ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, N_("Scale"),   "S" },
			};
			const bool can_edit = (m_SceneState == SceneState::Edit);
			if (!can_edit) ImGui::BeginDisabled();
			for (int i = 0; i < IM_ARRAYSIZE(tools); ++i) {
				if (i > 0) ImGui::SameLine(0.0f, 2.0f);
				if (icon_button(tools[i].icon, m_GizmoType == tools[i].type)) m_GizmoType = tools[i].type;
				tooltip(tr(tools[i].name), tools[i].key);
			}
			if (!can_edit) ImGui::EndDisabled();

			// --- Mode controls (center) ---
			if (m_SceneState == SceneState::Edit) {
				const char* play_label = m_RaytracePlayMode ? tr(ICON_FA_PLAY, "Play  (path traced)") : tr(ICON_FA_PLAY, "Play");
				const char* render_label = tr(ICON_FA_CAMERA, "Render");
				const float caret_w = frame_h * 0.85f;
				center_group(width_of(play_label) + 1.0f + caret_w + 10.0f + width_of(render_label));

				if (button(play_label, Kind::Success)) {
					on_play();
					raytrail::set_paused(false);
				}
				tooltip(m_RaytracePlayMode ? tr("Play the scene through the path tracer") : tr("Play the scene"), tr("Ctrl+P"));

				// Play options: which renderer Play uses.
				ImGui::SameLine(0.0f, 1.0f);
				if (arrow_button("##PlayOptions", ImGuiDir_Down, Kind::Success, ImVec2(caret_w, frame_h)))
					ImGui::OpenPopup("##PlayOptionsPopup");
				tooltip(tr("Play options"));
				if (ImGui::BeginPopup("##PlayOptionsPopup")) {
					ImGui::TextDisabled("%s", tr("Play renders with"));
					if (ImGui::RadioButton(tr("Rasterizer (real-time)"), !m_RaytracePlayMode)) m_RaytracePlayMode = false;
					if (ImGui::RadioButton(tr("Path tracer (low resolution)"), m_RaytracePlayMode)) m_RaytracePlayMode = true;
					ImGui::Spacing();
					ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 260.0f);
					ImGui::TextDisabled("%s", tr("The path tracer uses the Raytracer Settings' resolution scale; "
						"tune samples per frame there while playing."));
					ImGui::PopTextWrapPos();
					ImGui::EndPopup();
				}

				ImGui::SameLine(0.0f, 10.0f);
				if (button(render_label, Kind::Primary)) enter_render_mode();
				tooltip(tr("Path-trace the scene in the viewport, then export images or animations"));

			} else if (m_SceneState == SceneState::Play) {
				const bool is_paused = raytrail::is_paused();
				const char* stop_label = tr(ICON_FA_STOP, "Stop");
				const char* pause_label = is_paused ? tr(ICON_FA_PLAY, "Resume") : tr(ICON_FA_PAUSE, "Pause");
				const float step_w = frame_h + 6.0f;
				center_group(width_of(stop_label) + 6.0f + width_of(pause_label) + 6.0f + step_w);

				if (button(stop_label, Kind::Danger)) on_stop();
				tooltip(tr("Stop and restore the scene"), tr("Ctrl+P"));

				ImGui::SameLine(0.0f, 6.0f);
				if (button(pause_label, is_paused ? Kind::Success : Kind::Warning)) {
					raytrail::set_paused(!is_paused);
					raytrail::get_event_bus().publish<raytrail::events::PauseStateChangedEvent>(!is_paused);
				}

				ImGui::SameLine(0.0f, 6.0f);
				if (!is_paused) ImGui::BeginDisabled();
				if (button(ICON_FA_FORWARD_STEP "##Step", Kind::Secondary, ImVec2(step_w, 0.0f))) raytrail::step(1);
				if (!is_paused) ImGui::EndDisabled();
				tooltip(tr("Advance one frame (while paused)"));

			} else if (m_SceneState == SceneState::Render) {
				const char* stop_label = tr(ICON_FA_STOP, "Stop Render");
				const char* export_label = tr(ICON_FA_IMAGE, "Export Image...");
				const float progress_w = 190.0f * ui_scale();
				center_group(width_of(stop_label) + 8.0f + progress_w + 8.0f + width_of(export_label));

				if (button(stop_label, Kind::Danger)) exit_render_mode();
				tooltip(tr("Back to editing"));

				// Accumulation progress: noise falls as samples add up.
				ImGui::SameLine(0.0f, 8.0f);
				const int done = m_Raytracer.get_sample_count();
				const int target = std::max(1, m_Raytracer.preview_samples);
				char overlay[64];
				if (m_Raytracer.compiling()) snprintf(overlay, sizeof(overlay), "%s", tr("Compiling..."));
				else if (m_Raytracer.accumulate) snprintf(overlay, sizeof(overlay), tr("%d / %d samples"), done, target);
				else snprintf(overlay, sizeof(overlay), "%s", tr("Live (accumulation off)"));
				const float fraction = m_Raytracer.accumulate ? std::min(1.0f, (float)done / (float)target) : 0.0f;
				ImGui::PushStyleColor(ImGuiCol_FrameBg, col::field);
				ImGui::ProgressBar(fraction, ImVec2(progress_w, frame_h), overlay);
				ImGui::PopStyleColor();
				tooltip(tr("Samples accumulated for the preview: it keeps refining while the view is still"));

				ImGui::SameLine(0.0f, 8.0f);
				if (button(export_label, Kind::Primary)) m_ShowExportModal = true;
				tooltip(tr("Render the current view at high resolution and save it as a PNG"));
			}

			// --- Mode badge (right) ---
			const char* mode_label = tr("EDIT");
			ImVec4 mode_col = col::text_dim;
			const char* hint = nullptr;
			if (m_SceneState == SceneState::Play) {
				mode_label = tr("PLAYING");
				mode_col = col::success;
				hint = m_PlaytestFocused ? tr("Esc gives the mouse back to the editor") : tr("Click the viewport to control the game");
			} else if (m_SceneState == SceneState::Render) {
				mode_label = tr("RENDERING");
				mode_col = col::accent_text;
			}

			ImGui::PushFont(nullptr, kFontSizeSmall);
			const ImVec2 text_sz = ImGui::CalcTextSize(mode_label);
			const float pill_pad = 10.0f;
			const float pill_w = text_sz.x + pill_pad * 2.0f;
			const float pill_x = ImGui::GetWindowWidth() - style.WindowPadding.x - pill_w;
			if (hint) {
				const float hint_w = ImGui::CalcTextSize(hint).x;
				ImGui::SameLine(pill_x - 12.0f - hint_w);
				ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (frame_h - ImGui::GetTextLineHeight()) * 0.5f);
				ImGui::TextColored(col::text_faint, "%s", hint);
			}
			ImGui::SameLine(pill_x);
			const ImVec2 p = ImGui::GetCursorScreenPos();
			const float pill_h = std::floor(frame_h * 0.78f);
			const ImVec2 pmin(p.x, std::floor(wpos.y + (wsize.y - pill_h) * 0.5f));
			const ImVec2 pmax(p.x + pill_w, pmin.y + pill_h);
			dl->AddRectFilled(pmin, pmax, ImGui::GetColorU32(col::alpha(mode_col, 0.14f)), pill_h * 0.5f);
			dl->AddRect(pmin, pmax, ImGui::GetColorU32(col::alpha(mode_col, 0.55f)), pill_h * 0.5f);
			dl->AddText(ImVec2(pmin.x + pill_pad, pmin.y + (pill_h - text_sz.y) * 0.5f), ImGui::GetColorU32(mode_col), mode_label);
			ImGui::PopFont();
			ImGui::Dummy(ImVec2(pill_w, 1.0f));
		}
		ImGui::End();
	}

	// ====================================================================
	// STATUS BAR: scene + unsaved marker and selection (left), counters
	// (right). Fixed at the bottom of the window.
	// ====================================================================

	void EditorApp::draw_status_bar() {
		using namespace ui;
		ImGui::PushFont(nullptr, kFontSizeSmall);
		const float bar_h = ImGui::GetTextLineHeight() + 10.0f;
		ImGui::PopFont();

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 5.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, col::chrome);
		const bool open = ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, bar_h,
			ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
		ImGui::PopStyleColor();
		ImGui::PopStyleVar(2);

		if (open) {
			ImGui::PushFont(nullptr, kFontSizeSmall);
			const ImVec2 wpos = ImGui::GetWindowPos();
			ImGui::GetWindowDrawList()->AddLine(wpos, ImVec2(wpos.x + ImGui::GetWindowWidth(), wpos.y), ImGui::GetColorU32(col::border));

			// Scene file + unsaved marker.
			std::string scene = m_CurrentScenePath.empty() ? tr("Untitled scene") : m_CurrentScenePath;
			if (auto pos = scene.find_last_of('/'); pos != std::string::npos) scene = scene.substr(pos + 1);
			ImGui::TextColored(col::text_faint, ICON_FA_FILE);
			ImGui::SameLine(0.0f, 6.0f);
			ImGui::TextColored(col::text_dim, "%s", scene.c_str());
			if (m_SceneDirty) {
				ImGui::SameLine(0.0f, 10.0f);
				ImGui::TextColored(col::warning, "%s", tr(ICON_FA_CIRCLE_DOT, "Unsaved changes"));
				tooltip(tr("Save with Ctrl+S"));
			}

			// Selection: the active entity, and how many more are selected.
			raytrail::Entity selected = m_HierarchyPanel.get_selected_entity();
			if (selected.is_valid()) {
				std::string name = tr("Entity");
				if (auto* tag = selected.try_get_component<raytrail::components::TagComponent>())
					if (!tag->name.empty()) name = tag->name;
				int others = -1;
				for (auto e : m_HierarchyPanel.get_selection())
					if (raytrail::get_registry().is_alive(e)) ++others;
				ImGui::SameLine(0.0f, 24.0f);
				ImGui::TextColored(col::text_faint, ICON_FA_ARROW_POINTER);
				ImGui::SameLine(0.0f, 6.0f);
				ImGui::TextColored(col::text_dim, "%s", name.c_str());
				if (others > 0) {
					ImGui::SameLine(0.0f, 6.0f);
					ImGui::TextColored(col::text_faint, tr("+%d more"), others);
				}
			}

			// Counters (right-aligned).
			int entity_count = 0;
			for (auto e : raytrail::get_registry().view<raytrail::components::TransformComponent>()) { (void)e; ++entity_count; }
			char right[160];
			if (m_SceneState == SceneState::Render) {
				const char* backend = m_Raytracer.current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU";
				if (at_full_rate())
					snprintf(right, sizeof(right), tr("%s  %dx%d     %d entities     %d FPS"),
						backend, m_Raytracer.get_width(), m_Raytracer.get_height(), entity_count, GetFPS());
				else
					snprintf(right, sizeof(right), tr("%s  %dx%d     %d entities     idle"),
						backend, m_Raytracer.get_width(), m_Raytracer.get_height(), entity_count);
			} else if (!at_full_rate()) {
				snprintf(right, sizeof(right), tr("%d entities     idle"), entity_count);
			} else {
				snprintf(right, sizeof(right), tr("%d entities     %d FPS  (%.1f ms)"), entity_count, GetFPS(), GetFrameTime() * 1000.0f);
			}
			const float right_w = ImGui::CalcTextSize(right).x;
			ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - right_w);
			ImGui::TextColored(col::text_faint, "%s", right);
			ImGui::PopFont();
		}
		ImGui::End();
	}

	// ====================================================================
	// RAYTRACER SETTINGS (Render mode and path-traced Play)
	// ====================================================================

	namespace {
		// Going from one comparison to the other leaves the samples as they are: the noise
		// filter's shows the same ones that the image without a comparison has.
		bool keeps_samples(raytrail::systems::RaytracerSystem::Compare from, raytrail::systems::RaytracerSystem::Compare to) {
			using Compare = raytrail::systems::RaytracerSystem::Compare;
			const auto one_image = [](Compare c) { return c == Compare::None || c == Compare::Filter; };
			return from == to || (one_image(from) && one_image(to));
		}
	}

	void EditorApp::set_tracer(raytrail::systems::DebugView view, raytrail::systems::RaytracerSystem::Techniques techniques,
		raytrail::systems::RaytracerSystem::Compare compare) {
		const bool same = view == m_Raytracer.debug_view && techniques == m_Raytracer.techniques && keeps_samples(m_Raytracer.compare, compare);
		m_Raytracer.debug_view = view;
		m_Raytracer.techniques = techniques;
		m_Raytracer.compare = compare;
		if (!same) m_Raytracer.reset_accumulation();
	}

	void EditorApp::draw_noise_filter_row(bool image, const char* help) {
		const bool can = m_Raytracer.can_filter();
		ui::property(tr("Noise Filter"), !can ? tr("It doesn't run on this GPU. It needs compute shaders (OpenGL 4.3).")
			: !image ? tr("It filters the image, and the View is a debug view.") : help);
		// (Ticking it restarts nothing here: the tracer does, if its samples lack what it needs.)
		ImGui::BeginDisabled(!can || !image);
		ImGui::Checkbox("##NoiseFilter", &m_Raytracer.noise_filter);
		ImGui::EndDisabled();
	}

	void EditorApp::draw_raytracer_settings() {
		using namespace ui;
		ImGui::Begin(window_title("Raytracer Settings"));
		const bool rt_play_active = (m_SceneState == SceneState::Play && m_RaytracePlayMode);

		// --- Path-traced Play (real-time) ---
		if (rt_play_active) {
			if (section_header("##RtPlay", ICON_FA_GAMEPAD, tr("Path-Traced Play"))) {
				if (begin_properties("##RtPlayProps")) {
					property(tr("Samples / Frame"), tr("Paths traced per pixel each frame. Four times as many halve the noise, or better;\nlower the Resolution Scale to afford more. The Noise Filter (Sampling) smooths what is left."));
					ImGui::SliderInt("##SamplesPerFrame", &m_Raytracer.play_samples_per_frame, 1, 64);
					property(tr("Lock Noise"), tr("Reuse the same sample seeds every frame: residual noise becomes a\nstable dither pattern instead of animated static."));
					ImGui::Checkbox("##LockNoise", &m_Raytracer.lock_noise_pattern);
					end_properties();
				}
				ImGui::Spacing();
			}
		}

		// --- What the view shows: the image or a debug view (Render mode) ---
		if (!rt_play_active && section_header("##View", ICON_FA_EYE, tr("View"))) {
			using raytrail::systems::DebugView;
			struct ViewOption { const char* name; const char* about; };
			static const ViewOption views[] = {
				{ N_("Image"), N_("The path-traced image.") },
				{ N_("Normals"), N_("Which way each surface faces, as a colour: the normal's x, y and z become "
					"red, green and blue, 0.5 being zero, so a floor facing up is light green. "
					"The tracer lights every point with this normal.") },
				{ N_("Albedo"), N_("The base colour of each surface, without any light: what the material is "
					"before the tracer works out how it is lit. Glass shows its tint.") },
				{ N_("BVH Cost"), N_("How much work each camera ray does to find what it hits: the BVH nodes it "
					"enters plus the shapes and triangles it tests. Rays that pass near many objects or "
					"into a detailed model cost the most; the BVH lets the rest skip most of the scene.") },
				{ N_("Bounces"), N_("How many times the paths of each pixel bounce before they end, on average: "
					"at the sky, at a light, by the Russian roulette or at Max Bounces. Glass and "
					"corners keep the light bouncing; open floors let it escape.") },
				{ N_("Light by bounce"), N_("The image made of the light some bounces bring back. Bounce 0 is what the "
					"camera ray finds: the lights' direct light on the surface it lands on, or the sky or a light "
					"it sees. Bounce 1 is what the first bounce ray brings back from where it lands, and so on up "
					"to Max Bounces: the image is all of them added up. Up to a bounce, the image builds up as "
					"each one is added; a bounce alone shows what it adds: reflections, light in the shadows, "
					"colour bleeding off the walls. Only bounce rays find a gradient sky, so its light on the "
					"surfaces comes with bounce 1. Shadow rays aim at an HDR sky too: the light its sun casts "
					"comes with bounce 0, and most of the rest with bounce 1. Each bounce adds less than the one "
					"before, as every surface absorbs part of the light.") },
				{ N_("Noise"), N_("How uncertain each pixel still is, as the image accumulates: its standard error (how far "
					"one sample strays, over the square root of the samples) over its mean. Bright pixels need more "
					"samples, dark ones have converged; the error halves each time the samples quadruple. Glass, "
					"glossy reflections of lights and corners lit by bounces stay bright longest. With Compare, each "
					"side shows the noise of its technique. Random numbers spread evenly (Techniques) leave less noise "
					"than it says: it takes the samples for independent.") },
			};
			int current = (int)m_Raytracer.debug_view;
			if (begin_properties("##ViewProps")) {
				property(tr("Show"), tr("The image, or a debug view of what the tracer works with\nand how hard it works."));
				const char* names[IM_ARRAYSIZE(views)];
				for (int i = 0; i < IM_ARRAYSIZE(views); ++i) names[i] = tr(views[i].name);
				if (ImGui::Combo("##DebugView", &current, names, IM_ARRAYSIZE(names)))
					set_tracer((DebugView)current, m_Raytracer.techniques, m_Raytracer.compare);
				if (m_Raytracer.debug_view == DebugView::BvhCost) {
					property(tr("Scale"), tr("The cost shown brightest; costlier rays look the same."));
					if (ImGui::SliderInt("##CostScale", &m_Raytracer.bvh_cost_max, 10, 1000, tr("%d tests"), ImGuiSliderFlags_Logarithmic)) {
						m_Raytracer.bvh_cost_max = std::clamp(m_Raytracer.bvh_cost_max, 1, 100000);
						m_Raytracer.reset_accumulation();
					}
				}
				if (m_Raytracer.debug_view == DebugView::Noise) {
					property(tr("Scale"), tr("The relative error shown brightest; noisier pixels look the same."));
					float percent = m_Raytracer.noise_max * 100.0f;
					if (ImGui::SliderFloat("##NoiseScale", &percent, 1.0f, 100.0f, "%.0f%%", ImGuiSliderFlags_Logarithmic)) {
						m_Raytracer.noise_max = std::clamp(percent, 0.1f, 1000.0f) / 100.0f;
						m_Raytracer.reset_accumulation();
					}
				}
				if (m_Raytracer.debug_view == DebugView::LightByBounce) {
					const float top = static_cast<float>(std::max(0, m_Raytracer.max_bounces));
					float bounce = std::clamp(m_Raytracer.light_bounce, 0.0f, top);
					// Whole bounces by hand; the animation's Light by Bounce track
					// can leave it between two, the next one fading in.
					const bool whole = bounce == std::round(bounce);
					property(tr("Bounce"), tr("0: the light the camera ray finds. 1: what the first bounce ray brings back. "
						"And so on, up to Max Bounces (Sampling)."));
					if (ImGui::SliderFloat("##LightBounce", &bounce, 0.0f, top,
						!whole ? tr("bounce %.2f") : bounce == 0.0f ? tr("%.0f: direct light") : tr("bounce %.0f"))) {
						m_Raytracer.light_bounce = std::round(bounce);
						m_Raytracer.reset_accumulation();
					}
					property(tr("This one only"), tr("Off: every bounce up to this one, the image as it builds up.\n"
						"On: this bounce alone, the light it adds."));
					if (ImGui::Checkbox("##LightBounceOnly", &m_Raytracer.light_bounce_only)) m_Raytracer.reset_accumulation();
				}
				end_properties();
			}
			if (current > 0 && current < IM_ARRAYSIZE(views)) {
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(col::text_dim, "%s", tr(views[current].about));
				ImGui::PopTextWrapPos();
			}
			ImGui::Spacing();
		}

		// --- Sampling ---
		if (section_header("##Sampling", ICON_FA_SLIDERS, tr("Sampling"))) {
			if (begin_properties("##SamplingProps")) {
				property(tr("Backend"));
				const char* backend_names[] = { tr("CPU path tracer"), tr("GPU compute shader") };
				int current_backend = (int)m_Raytracer.current_backend;
				if (ImGui::Combo("##Backend", &current_backend, backend_names, IM_ARRAYSIZE(backend_names))) {
					m_Raytracer.current_backend = (raytrail::systems::RenderBackend)current_backend;
					m_Raytracer.reset_accumulation(&raytrail::get_registry());
				}

				property(tr("Progress"));
				const int done = m_Raytracer.get_sample_count();
				const int target = std::max(1, m_Raytracer.preview_samples);
				char overlay[48];
				snprintf(overlay, sizeof(overlay), "%d / %d", done, target);
				ImGui::ProgressBar(std::min(1.0f, (float)done / (float)target), ImVec2(-FLT_MIN, 0.0f), overlay);

				property(tr("Accumulate"), tr("Average samples over frames while the view is still.\nOff: every frame is a fresh, noisy sample."));
				if (ImGui::Checkbox("##Accumulate", &m_Raytracer.accumulate)) {
					if (m_Raytracer.accumulate) m_Raytracer.reset_accumulation(&raytrail::get_registry());
				}

				property(tr("Preview Samples"), tr("How many samples the preview accumulates before it stops refining."));
				if (ImGui::SliderInt("##PreviewSamples", &m_Raytracer.preview_samples, 1, 500)) {
					// Lowering the target below what's accumulated restarts it.
					if (m_Raytracer.get_sample_count() > m_Raytracer.preview_samples) {
						m_Raytracer.reset_accumulation();
					}
				}

				draw_noise_filter_row(rt_play_active || m_Raytracer.debug_view == raytrail::systems::DebugView::Image,
					tr("Mixes each pixel with the ones around it that show the same surface, as long as they differ by no more\n"
						"than noise: a few samples look like many more. What it can't tell from noise goes too, such as fine\n"
						"reflections, and where little light arrives, as indoors, soft blotches stay: with more samples, less of either.\n"
						"It runs on the GPU, whatever the Backend, over the average of the samples, and leaves them as they are.\n"
						"Path-traced Play, exports and exported games take it too.\n"
						"Compare (Techniques) shows it beside the image without it."));

				property(tr("Resolution Scale"), tr("Renders below the viewport resolution: faster, blockier."));
				if (ImGui::SliderFloat("##ResolutionScale", &m_Raytracer.resolution_scale, 0.1f, 1.0f, "%.2f")) {
					int new_w = std::max(1, (int)(m_ViewportPanel.get_bounds().x * m_Raytracer.resolution_scale));
					int new_h = std::max(1, (int)(m_ViewportPanel.get_bounds().y * m_Raytracer.resolution_scale));
					m_Raytracer.resize(new_w, new_h);
				}

				property(tr("Max Bounces"), tr("Light bounces per path. More = brighter interiors and deeper glass, slower."));
				if (ImGui::SliderInt("##MaxBounces", &m_Raytracer.max_bounces, 1, 16)) {
					m_Raytracer.reset_accumulation();
				}
				end_properties();
			}
			ImGui::Spacing();
		}

		// --- Render features (toggles + presets), CPU and GPU ---
		if (section_header("##Features", ICON_FA_WAND_MAGIC_SPARKLES, tr("Features"))) {
			// Presets are shortcuts for the four toggles below. Noise comes from
			// random sampling, so the lighter presets are both sharper and faster.
			using Preset = raytrail::systems::RenderQualityPreset;
			struct PresetButton { const char* label; Preset preset; const char* tip; };
			static const PresetButton presets[] = {
				{ N_("Full"), Preset::Full, N_("Everything on: GI, soft shadows, reflections, glass.\nReference quality - needs accumulation to converge.") },
				{ N_("Lite"), Preset::Lite, N_("No GI, hard shadows; keeps reflections and glass.\nOpaque surfaces are noise-free at 1 sample; glass stays a little grainy.") },
				{ N_("Flat"), Preset::Flat, N_("Direct light and hard shadows only. Fastest, flattest, zero noise.\nBest for a simple game that just wants crisp lit shapes.") },
			};
			// As wide as its word, in whichever language, and never narrower than it was.
			const float label_w = std::max(70.0f, ImGui::CalcTextSize(tr("Preset")).x + ImGui::GetStyle().ItemSpacing.x * 2.0f);
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(col::text_dim, "%s", tr("Preset"));
			const float preset_w = (ImGui::GetContentRegionAvail().x - label_w - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
			for (int i = 0; i < IM_ARRAYSIZE(presets); ++i) {
				if (i == 0) ImGui::SameLine(label_w);
				else ImGui::SameLine();
				if (button(tr(presets[i].label), Kind::Secondary, ImVec2(std::max(40.0f, preset_w), 0.0f))) {
					m_Raytracer.apply_quality_preset(presets[i].preset);
					m_Raytracer.reset_accumulation();
				}
				tooltip(tr(presets[i].tip));
			}

			if (begin_properties("##FeatureProps")) {
				bool changed = false;
				property(tr("Global Illumination"), tr("Bounced light. The biggest source of both realism and noise:\nturning it off gives a sharp image at 1 sample."));
				changed |= ImGui::Checkbox("##GI", &m_Raytracer.enable_indirect);
				property(tr("Soft Shadows"), tr("Penumbras from the light's size. Off = hard, crisp, noise-free shadows."));
				changed |= ImGui::Checkbox("##SoftShadows", &m_Raytracer.enable_soft_shadows);
				property(tr("Reflections"), tr("Specular bounces on opaque surfaces (mirrors).\nMirror reflections are deterministic: sharp, no noise."));
				changed |= ImGui::Checkbox("##Reflections", &m_Raytracer.enable_reflections);
				property(tr("Refraction"), tr("See-through glass. Off = glass renders as a solid matte object."));
				changed |= ImGui::Checkbox("##Refraction", &m_Raytracer.enable_refraction);
				if (changed) m_Raytracer.reset_accumulation();
				end_properties();
			}

			// Whether the current combination converges at once.
			const bool noise_free = !m_Raytracer.enable_indirect && !m_Raytracer.enable_soft_shadows && m_Raytracer.aperture <= 0.0f;
			if (noise_free) ImGui::TextColored(col::success, "%s", tr(ICON_FA_CIRCLE_CHECK, "Noise-free: sharp at 1 sample"));
			else ImGui::TextColored(col::text_faint, "%s", tr(ICON_FA_CIRCLE_INFO, "Needs accumulation to clean up"));
			ImGui::Spacing();
		}

		// --- Techniques: how the image is estimated (the lab's toggles), and the split screen ---
		if (section_header("##Techniques", ICON_FA_FLASK, tr("Techniques"))) {
			using Compare = raytrail::systems::RaytracerSystem::Compare;
			auto& t = m_Raytracer.techniques;
			if (begin_properties("##TechniqueProps")) {
				bool changed = false;
				property(tr("Next Event Estimation"), tr("At each surface, a shadow ray toward every light: its direct light at once.\n"
					"Glass tints it, but doesn't bend it.\n"
					"Off: the light comes only from what the bounce rays happen to hit, the emitters and the sky;\n"
					"point and directional lights, which no ray can hit, light nothing. Bounces do bend in\n"
					"glass, so they show the bright spots where a curved one gathers the light."));
				changed |= ImGui::Checkbox("##NEE", &t.nee);
				property(tr("Diffuse Bounces"), tr("How a diffuse bounce picks its direction. By the cosine: more rays where the\n"
					"surface takes more light (importance sampling). Uniform: every direction alike,\nthe same image, noisier."));
				int sampling = t.cosine ? 0 : 1;
				const char* samplings[] = { tr("By the cosine"), tr("Uniform") };
				if (ImGui::Combo("##DiffuseSampling", &sampling, samplings, IM_ARRAYSIZE(samplings))) {
					t.cosine = sampling == 0;
					changed = true;
				}
				property(tr("Russian Roulette"), tr("From the fourth hit on, stops weak paths at random and weighs the survivors up:\n"
					"the same image, faster. Off: every path runs to Max Bounces. Only with Global Illumination on."));
				changed |= ImGui::Checkbox("##Roulette", &t.roulette);
				property(tr("MIS"), tr("Multiple importance sampling. An emitter's light can be found two ways: by the shadow ray aimed at it,\nand by a "
					"bounce that happens to hit it. Each counts a share of it, by how likely its way was to find that\n"
					"direction (Veach's power heuristic): the shadow ray takes small emitters and matte surfaces, the\n"
					"bounce sharp reflections. A plane that fills nearly all a surface sees, as a glowing floor does,\n"
					"gets no shadow ray: the bounce finds it anyway. Off: a lobe sharper than roughness 0.2 leaves\n"
					"emitters to the bounce, any other to the shadow ray, so glossy reflections of large emitters are noisier.\n"
					"With Next Event Estimation, Soft Shadows and Global Illumination on."));
				ImGui::BeginDisabled(!t.nee);
				changed |= ImGui::Checkbox("##MIS", &t.mis);
				ImGui::EndDisabled();
				property(tr("Random Numbers"), tr("Where a path has a choice, as which way to bounce or which spot of a light to aim at, it takes random\n"
					"numbers. Spread evenly: each sample's fall where the pixel's samples before it left room (low-discrepancy\n"
					"sampling: Sobol's points, with Owen's scrambling). Independent: they bunch up in places and leave gaps\n"
					"in others, the same image, noisier."));
				int numbers = t.spread ? 0 : 1;
				const char* kinds[] = { tr("Spread evenly"), tr("Independent") };
				if (ImGui::Combo("##RandomNumbers", &numbers, kinds, IM_ARRAYSIZE(kinds))) {
					t.spread = numbers == 0;
					changed = true;
				}
				property(tr("BVH"), tr("The bounding volume hierarchy: boxes inside boxes around the shapes, so a ray tests\n"
					"only the shapes in the boxes it crosses (Walk the BVH, in the Path Inspector, shows how).\n"
					"Off: every ray tests every shape, the same image, as slow as the shapes are many.\n"
					"A model keeps its own BVH of triangles: without it, the GPU would take seconds a frame."));
				changed |= ImGui::Checkbox("##BVH", &t.bvh);
				property(tr("Compare"), tr("Splits the view: from the line on (drag it in the view), the image renders\n"
					"with this technique, or with the noise filter, the other way, or it's the real-time view's.\n"
					"The Path Inspector traces with its pixel's side."));
				int compare = static_cast<int>(m_Raytracer.compare);
				const char* compares[] = { tr("Off"), tr("Next event estimation"), tr("Diffuse bounces"), tr("Russian roulette"),
					tr("Multiple importance sampling"), tr("Random numbers"), "BVH", tr("Noise filter"), tr("Real-time view") };
				if (ImGui::Combo("##Compare", &compare, compares, IM_ARRAYSIZE(compares))) {
					changed |= !keeps_samples(m_Raytracer.compare, static_cast<Compare>(compare));
					m_Raytracer.compare = static_cast<Compare>(compare);
				}
				if (m_Raytracer.compare == Compare::Triangles) {
					property(tr("Its side shows"), tr("The image as the real-time view draws it; each triangle that was sent, in a colour\n"
						"of its own; or how far each pixel is, as the depth buffer keeps it."));
					int shown = static_cast<int>(m_ViewportPanel.triangles.shown);
					const char* names[IM_ARRAYSIZE(ViewportPanel::kTrianglesShown)];
					for (int i = 0; i < IM_ARRAYSIZE(names); ++i) names[i] = tr(ViewportPanel::kTrianglesShown[i]);
					if (ImGui::Combo("##TrianglesShown", &shown, names, IM_ARRAYSIZE(names)))
						m_ViewportPanel.triangles.shown = static_cast<raytrail::render::Shown>(shown);
				}
				if (changed) m_Raytracer.reset_accumulation();
				end_properties();
			}
			// What to look for.
			const char* about = tr("How the image is estimated, not what it shows: each way converges to the same image, with "
				"another noise or speed (but without next event estimation some lights can be missing, and curved glass gathers "
				"the light of the others in bright spots). Compare splits the view to see a technique both ways at once.");
			switch (m_Raytracer.compare) {
			case Compare::Nee:
				about = tr("Without next event estimation, the point and directional lights light nothing: no ray can hit them. "
					"The emitters and the sky still light the scene, but only when a bounce happens to find them: the same "
					"light, far noisier. An HDR sky's sun is found so rarely, and so bright, that the Firefly Clamp (Camera & "
					"Lens) cuts most of its light as noise: the image comes out darker. With the clamp at 0 the light is the "
					"same, in bright specks. Curved glass does change it: the bounces bend in it, and show the bright spots where it "
					"gathers the light; shadow rays go through it in a straight line, and leave a light shadow.");
				break;
			case Compare::Cosine:
				about = tr("Uniform bounces send as many rays to grazing angles, where a surface takes little light, as toward "
					"its normal: the same image, noisier, most on matte surfaces.");
				break;
			case Compare::Roulette:
				about = tr("Without the roulette every path runs to Max Bounces: the same image, a little less noisy per sample, "
					"but slower. View > Bounces shows how long the paths are on each side.");
				break;
			case Compare::Mis:
				about = tr("Without multiple importance sampling, a glossy surface reflects an emitter through shadow rays aimed "
					"all over it, few of which fall in its narrow lobe: the same image, with bright specks in those reflections, "
					"the more the larger the emitter. With it, the bounces take those reflections, and the shadow rays the rest.");
				break;
			case Compare::Spread:
				about = tr("Independent random numbers bunch up in places and leave gaps in others. Spread evenly, each sample goes "
					"where the ones before it left room: the same image, less noisy, and the more samples, the wider the "
					"difference. It's widest where a pixel's light hangs on few choices, as in soft shadows and in the glossy "
					"reflections of lights, and narrow where the light has bounced many times. View > Noise shows both sides alike: "
					"it takes every sample for independent.");
				break;
			case Compare::Bvh:
				about = tr("Without the BVH every ray tests every shape, and both sides show the very same image: the BVH changes "
					"what a ray costs, never what it finds. View > BVH Cost shows the work, the same count everywhere on the side "
					"without it. With a dozen shapes testing them all can even be faster than walking the tree; with hundreds, "
					"the BVH is many times faster.");
				break;
			case Compare::Filter:
				about = m_Raytracer.can_filter()
					? tr("The same samples on both sides, as they are and with the noise filter (Sampling). It mixes each pixel with "
						"the ones around it that show the same surface, as long as they differ by no more than noise. With few "
						"samples, look at what it can't tell from noise: the fine detail of reflections fades, and on the walls and "
						"corners where little light arrives, soft blotches take the noise's place. As the samples add up there is "
						"less for it to do, and the two sides come to the same image. Only the Image view is filtered.")
					: tr("The noise filter doesn't run on this GPU, and both sides show the image without it. It needs compute "
						"shaders (OpenGL 4.3).");
				break;
			case Compare::Triangles:
				about = tr("Two ways to draw the same scene, in as many pixels: the path tracer's rays on the left, and on the right "
					"triangles, as games draw them. The colours agree where the light comes straight from the sky, the lamps or the "
					"sun. What takes following rays is missing on the right: mirrors and glass, the light that bounces, soft shadows, "
					"and any shadow but the sun's. The times are your graphics card's.");
				break;
			default:
				break;
			}
			ImGui::PushTextWrapPos(0.0f);
			ImGui::TextColored(col::text_dim, "%s", about);
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
		}

		// --- Environment: the scene's sky (scene/environment.hpp), saved with it ---
		if (section_header("##Environment", ICON_FA_CLOUD_SUN, tr("Environment"))) {
			// It's the scene's, so it changes as a component does: live while a
			// widget moves, then one step in the undo history (which marks the
			// scene changed). Looking at it makes no environment for a scene
			// without one; the tracer takes each change in its next frame.
			using raytrail::scene::Environment;
			auto& reg = raytrail::get_registry();
			const Environment before = raytrail::scene::environment(reg);
			Environment env = before;
			const auto track = [&](bool changed) {
				if (ImGui::IsItemActivated()) m_EnvironmentBeforeEdit = before;
				if (changed) raytrail::scene::set_environment(reg, env);
				if (ImGui::IsItemDeactivatedAfterEdit() && m_EnvironmentBeforeEdit != env)
					m_CommandHistory.AddCommand(std::make_unique<ModifyComponentCommand<Environment>>(
						raytrail::scene::environment_entity(reg), m_EnvironmentBeforeEdit, env));
			};
			// A change at once (a map chosen): one undo step.
			const auto commit = [&](const Environment& after) {
				if (after == before) return;
				m_CommandHistory.AddCommand(std::make_unique<ModifyComponentCommand<Environment>>(
					raytrail::scene::environment_entity(reg), before, after));
			};
			if (begin_properties("##EnvironmentProps")) {
				// The sky: the gradient, or an HDR map from the project's assets.
				property(tr("Sky"), tr("A gradient from the horizon to the zenith, or an HDR map: a Radiance .hdr image of the\n"
					"whole sky around, from the project's assets (or dropped here from the Content Browser).\n"
					"It's the background, what mirrors and glass show, and light from every side."));
				const std::string current = env.map.empty() ? std::string(tr("Gradient")) : std::filesystem::path(env.map).filename().string();
				if (ImGui::BeginCombo("##SkyMap", current.c_str())) {
					if (ImGui::Selectable(tr("Gradient"), env.map.empty())) {
						Environment after = env;
						after.map.clear();
						commit(after);
					}
					// (Listed while the list is open: a .hdr just added shows up.)
					const std::vector<std::string> maps = project_sky_maps(m_ProjectPath);
					for (const std::string& map : maps) {
						if (!ImGui::Selectable(map.substr(std::strlen("game://")).c_str(), env.map == map)) continue;
						Environment after = env;
						after.map = map;
						commit(after);
					}
					if (maps.empty()) ImGui::TextDisabled("%s", tr("No .hdr images in the project's assets yet"));
					ImGui::EndCombo();
				}
				if (!env.map.empty()) tooltip(env.map.c_str());
				if (ImGui::BeginDragDropTarget()) {
					if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
						const std::string dropped = static_cast<const char*>(payload->Data);
						if (is_hdr(dropped)) {
							Environment after = env;
							after.map = dropped;
							commit(after);
						} else {
							ui::toast(ui::ToastKind::Info, tr("The sky takes a Radiance .hdr image."));
						}
					}
					ImGui::EndDragDropTarget();
				}
				// A map the tracer couldn't read shows the gradient (the Console says why).
				if (!env.map.empty() && m_Raytracer.environment().map == env.map && !m_Raytracer.environment_map()) {
					property("");
					ImGui::PushTextWrapPos(0.0f);
					ImGui::TextColored(col::warning, "%s", tr("This map can't be read: the gradient shows instead."));
					ImGui::PopTextWrapPos();
				}
				if (!env.map.empty()) {
					property(tr("Rotation"), tr("Turns the map about the vertical, against the clock seen from above:\n"
						"its sun, and every reflection of it, come round with it."));
					track(ImGui::SliderFloat("##SkyRotation", &env.rotation, 0.0f, 360.0f, "%.0f\xC2\xB0"));
				} else {
					// Sky gradient: also the background for rays that escape the scene.
					property(tr("Sky Horizon"));
					track(ImGui::ColorEdit3("##SkyHorizon", &env.horizon.x));
					property(tr("Sky Zenith"));
					track(ImGui::ColorEdit3("##SkyZenith", &env.zenith.x));
				}
				property(tr("Sky Intensity"), tr("Sky brightness; it also lights the scene. 0 = black background."));
				track(ImGui::SliderFloat("##SkyIntensity", &env.intensity, 0.0f, 2.0f, "%.2f"));
				// Ambient fill: the occlusion-free brightness floor. 0 = true black
				// where no direct or indirect light reaches.
				property(tr("Ambient Fill"), tr("Brightness floor where no light reaches. 0 = true black."));
				track(ImGui::SliderFloat("##AmbientFill", &env.ambient, 0.0f, 1.0f, "%.3f"));
				end_properties();
			}
			// One-click escape hatch from a black-screen / over-tweaked state.
			if (button(tr(ICON_FA_ROTATE_LEFT, "Reset Environment"), Kind::Ghost) && env != Environment{}) {
				m_CommandHistory.AddCommand(std::make_unique<ModifyComponentCommand<Environment>>(
					raytrail::scene::environment_entity(reg), env, Environment{}));
			}
			ImGui::PushTextWrapPos(0.0f);
			ImGui::TextColored(col::text_dim, "%s", tr("The scene's sky: saved with the scene, and behind the Scene View too."));
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
		}

		// --- Camera & lens ---
		if (section_header("##CameraLens", ICON_FA_CAMERA, tr("Camera & Lens"))) {
			if (begin_properties("##CameraLensProps")) {
				property(tr("Exposure"), tr("Overall brightness before the tone curve, in Render mode and in the real-time views."));
				if (ImGui::SliderFloat("##Exposure", &m_Raytracer.exposure, 0.0f, 3.0f, "%.2f")) m_Raytracer.reset_accumulation();
				property(tr("Aperture"), tr("Depth of field: 0 = pinhole (all sharp); larger = more blur.\nClick an object in the viewport to focus on it."));
				if (ImGui::SliderFloat("##Aperture", &m_Raytracer.aperture, 0.0f, 0.5f, "%.3f")) m_Raytracer.reset_accumulation();
				property(tr("Focus Distance"));
				if (ImGui::SliderFloat("##FocusDistance", &m_Raytracer.focus_distance, 0.1f, 100.0f, "%.2f")) m_Raytracer.reset_accumulation();
				// Firefly clamp: lower to suppress bright specks; raise above the
				// brightest emitter so it doesn't dim the lights. 0 turns it off.
				property(tr("Firefly Clamp"), tr("Caps very bright samples (fireflies). Keep it above your brightest\nemitter so lights aren't dimmed; 0 turns it off."));
				if (ImGui::SliderFloat("##FireflyClamp", &m_Raytracer.firefly_clamp, 0.0f, 50.0f, "%.1f")) m_Raytracer.reset_accumulation();
				end_properties();
			}
			ImGui::Spacing();
		}

		ImGui::Spacing();
		if (button(tr(ICON_FA_IMAGE, "Export Image..."), Kind::Primary, ImVec2(-FLT_MIN, ImGui::GetFrameHeight() + 6.0f))) {
			m_ShowExportModal = true;
		}

		ImGui::End();
	}

	void EditorApp::draw_overlays() {
		const ImGuiWindowFlags overlay_flags =
			ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
			ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
			ImGuiWindowFlags_NoDocking;

		const ImGuiViewport* vp = ImGui::GetMainViewport();

		// Fly-speed toast: brief feedback while scrolling to tune the camera speed.
		if (m_FlySpeedToastTimer > 0.0f) {
			ImGui::SetNextWindowPos({ vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + 48.0f }, ImGuiCond_Always, { 0.5f, 0.0f });
			ImGui::SetNextWindowBgAlpha(0.65f);
			if (ImGui::Begin("##FlySpeedToast", nullptr, overlay_flags)) {
				ImGui::Text(tr("Fly Speed: %.1f"), m_EditorCamera.move_speed);
			}
			ImGui::End();
		}

		// Stats overlay (View > Stats Overlay): frame timing + scene/raytracer info.
		if (m_ShowStats) {
			ImGui::SetNextWindowPos({ vp->WorkPos.x + vp->WorkSize.x - 12.0f, vp->WorkPos.y + 48.0f }, ImGuiCond_Always, { 1.0f, 0.0f });
			ImGui::SetNextWindowBgAlpha(0.55f);
			if (ImGui::Begin("##StatsOverlay", nullptr, overlay_flags)) {
				if (at_full_rate()) ImGui::Text(tr("FPS: %d (%.2f ms)"), GetFPS(), GetFrameTime() * 1000.0f);
				else ImGui::TextUnformatted(tr("FPS: idle"));
				int entity_count = 0;
				for (auto e : raytrail::get_registry().view<raytrail::components::TransformComponent>()) { (void)e; ++entity_count; }
				ImGui::Text(tr("Entities: %d"), entity_count);
				if (m_SceneState == SceneState::Render) {
					ImGui::Separator();
					ImGui::Text(tr("Raytracer: %dx%d (%s)"),
						m_Raytracer.get_width(), m_Raytracer.get_height(),
						m_Raytracer.current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU");
					ImGui::Text(tr("Samples: %d / %d"), m_Raytracer.get_sample_count(), m_Raytracer.preview_samples);
				}
			}
			ImGui::End();
		}
	}

	void EditorApp::draw_modals() {
		using namespace ui;
		const float s = ui_scale();
		const ImVec2 button_size(120.0f * s, 0.0f);

		// Center modals on the screen
		ImGui::SetNextWindowPos(ImVec2(GetScreenWidth() / 2.0f, GetScreenHeight() / 2.0f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

		// Scene-name prompt shared by New Scene and Save As: the field has focus
		// when the dialog opens, Enter confirms and Escape cancels.
		auto scene_name_field = [&](const char* id) {
			dim_text(tr("Scene name"));
			if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
			ImGui::SetNextItemWidth(300.0f * s);
			const bool entered = ImGui::InputText(id, m_NewSceneInput, sizeof(m_NewSceneInput), ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::PushFont(nullptr, kFontSizeSmall);
			ImGui::TextColored(col::text_faint, "%s", tr("Saved in assets/scenes/"));
			ImGui::PopFont();
			ImGui::Spacing();
			return entered && m_NewSceneInput[0] != '\0';
		};

		// ==========================================
		// CREATE NEW SCENE MODAL
		// ==========================================
		if (m_ShowNewSceneModal) ImGui::OpenPopup(window_title("New Scene"));
		if (ImGui::BeginPopupModal(window_title("New Scene"), &m_ShowNewSceneModal, ImGuiWindowFlags_AlwaysAutoResize)) {
			const bool entered = scene_name_field("##SceneName");
			if (button(tr("Create"), Kind::Primary, button_size) || entered) {
				std::string filename = std::string(m_NewSceneInput);
				if (filename.find(".json") == std::string::npos) filename += ".json";
				m_CurrentScenePath = "game://scenes/" + filename;
				new_scene();
				if (save_scene()) remember_last_scene();
				m_ShowNewSceneModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (button(tr("Cancel"), Kind::Secondary, button_size) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_ShowNewSceneModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		// ==========================================
		// SAVE SCENE AS MODAL
		// ==========================================
		if (m_ShowSaveAsModal) ImGui::OpenPopup(window_title("Save Scene As"));
		if (ImGui::BeginPopupModal(window_title("Save Scene As"), &m_ShowSaveAsModal, ImGuiWindowFlags_AlwaysAutoResize)) {
			const bool entered = scene_name_field("##SaveAsName");
			if (button(tr(ICON_FA_FLOPPY_DISK, "Save"), Kind::Primary, button_size) || entered) {
				std::string filename = std::string(m_NewSceneInput);
				if (filename.find(".json") == std::string::npos) filename += ".json";
				const std::string previous_path = m_CurrentScenePath;
				m_CurrentScenePath = "game://scenes/" + filename;
				const bool saved = save_scene();
				if (saved) {
					remember_last_scene();
					raytrail::logger::info("Saved scene as " + m_CurrentScenePath);
				} else {
					m_CurrentScenePath = previous_path; // nothing was written under the new name
				}
				m_ShowSaveAsModal = false;
				ImGui::CloseCurrentPopup();
				// If this Save As was the "Save" answer to an unsaved-changes prompt,
				// the queued action (exit / new / open) was waiting for a name. A
				// failed write cancels it, so the unsaved changes aren't dropped.
				if (saved && m_PendingAction != PendingAction::None) perform_pending_action();
				else m_PendingAction = PendingAction::None;
			}
			ImGui::SameLine();
			if (button(tr("Cancel"), Kind::Secondary, button_size) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				// Cancelling Save As also cancels any action that was waiting on it.
				m_PendingAction = PendingAction::None;
				m_ShowSaveAsModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		// ==========================================
		// EXPORT GAME MODAL
		// ==========================================
		if (m_ShowExportGameModal) ImGui::OpenPopup(window_title("Export Game"));
		// Fixed width (the property grid needs one), height fits the content.
		ImGui::SetNextWindowSize(ImVec2(500.0f * s, 0.0f));
		if (ImGui::BeginPopupModal(window_title("Export Game"), &m_ShowExportGameModal, ImGuiWindowFlags_NoResize)) {
			ImGui::PushTextWrapPos(0.0f);
			dim_text(tr("Packages the prebuilt game runtime together with this project's assets "
				"into a standalone folder. No compilation involved."));
			ImGui::PopTextWrapPos();
			ImGui::Spacing();

			if (begin_properties("##ExportGameProps")) {
				property(tr("Game Name"));
				ImGui::InputText("##GameName", m_ExportGameName, sizeof(m_ExportGameName));

				property(tr("Output Folder"));
				const float browse_w = ImGui::GetFrameHeight();
				ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - browse_w - ImGui::GetStyle().ItemSpacing.x);
				ImGui::InputText("##OutputFolder", m_ExportGameDir, sizeof(m_ExportGameDir));
				ImGui::SameLine();
				if (button(ICON_FA_FOLDER_OPEN "##BrowseExport", Kind::Secondary, ImVec2(browse_w, browse_w))) {
					std::string picked = editor::utils::select_folder_dialog(tr("Choose the export folder"), m_ExportGameDir);
					if (!picked.empty()) snprintf(m_ExportGameDir, sizeof(m_ExportGameDir), "%s", picked.c_str());
				}
				tooltip(tr("Browse..."));

				// Which scene the game boots into.
				property(tr("Main Scene"), tr("The scene the game opens with."));
				if (ImGui::BeginCombo("##MainScene", m_ExportGameScene.c_str())) {
					std::filesystem::path scenes_dir = m_ProjectPath / "assets" / "scenes";
					if (std::filesystem::exists(scenes_dir)) {
						for (const auto& entry : std::filesystem::directory_iterator(scenes_dir)) {
							if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
							std::string fname = entry.path().filename().string();
							if (fname == ".temp_play.json" || fname.ends_with(".anim.json")) continue;
							std::string vfs_path = "game://scenes/" + fname;
							if (ImGui::Selectable(fname.c_str(), vfs_path == m_ExportGameScene))
								m_ExportGameScene = vfs_path;
						}
					}
					ImGui::EndCombo();
				}

				property(tr("Window Size"));
				const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
				ImGui::SetNextItemWidth(half);
				ImGui::InputInt("##WindowWidth", &m_ExportGameW, 0);
				ImGui::SameLine();
				ImGui::SetNextItemWidth(half);
				ImGui::InputInt("##WindowHeight", &m_ExportGameH, 0);

				property(tr("VSync"));
				ImGui::Checkbox("##VSync", &m_ExportGameVsync);

				property(tr("Path-Traced"), tr("The game renders through the real-time path tracer instead of the\n"
					"rasterizer: meant for retro, pixelated games (the low internal resolution\n"
					"buys the samples). Needs a GPU with compute shaders (OpenGL 4.3);\n"
					"falls back to the (slow) CPU tracer without one.\n\n"
					"Resolution scale, samples/frame, bounces, the noise filter and exposure are\n"
					"captured from the current Raytracer Settings at export time; the sky is the scene's."));
				ImGui::Checkbox("##Raytraced", &m_ExportGameRaytraced);
				if (m_ExportGameRaytraced) {
					ImGui::PushTextWrapPos(0.0f);
					ImGui::TextColored(col::text_faint, m_Raytracer.noise_filter ? tr("%d x %d internal, %d samples/frame, %d bounces, noise filter")
						: tr("%d x %d internal, %d samples/frame, %d bounces"),
						std::max(1, (int)(m_ExportGameW * m_Raytracer.resolution_scale)),
						std::max(1, (int)(m_ExportGameH * m_Raytracer.resolution_scale)),
						m_Raytracer.play_samples_per_frame, m_Raytracer.max_bounces);
					ImGui::PopTextWrapPos();
				}
				end_properties();
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			if (button(tr(ICON_FA_FILE_EXPORT, "Export"), Kind::Primary, button_size)) {
				export_game();
				m_ShowExportGameModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (button(tr("Cancel"), Kind::Secondary, button_size) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_ShowExportGameModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		// ==========================================
		// ABOUT MODAL + CONTROLS WINDOW (Help menu)
		// ==========================================
		if (m_ShowAboutModal) ImGui::OpenPopup(window_title("About Raytrail"));
		if (ImGui::BeginPopupModal(window_title("About Raytrail"), &m_ShowAboutModal, ImGuiWindowFlags_AlwaysAutoResize)) {
			ui::about_contents();
			ImGui::Spacing();
			if (button(tr("Close"), Kind::Secondary, button_size) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_ShowAboutModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (m_ShowControlsWindow) {
			ImGui::SetNextWindowSize(ImVec2(460, 0), ImGuiCond_FirstUseEver);
			if (ImGui::Begin(window_title("Controls"), &m_ShowControlsWindow, ImGuiWindowFlags_AlwaysAutoResize)) {
				if (ImGui::BeginTable("##controls", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
					auto row = [](const char* action, const char* input) {
						ImGui::TableNextRow();
						ImGui::TableNextColumn(); ImGui::TextUnformatted(action);
						ImGui::TableNextColumn(); ImGui::TextDisabled("%s", input);
						};
					row(tr("Fly camera"), tr("Hold RMB + WASD, Q/E up/down"));
					row(tr("Camera sprint / precision"), tr("Shift / Ctrl while flying"));
					row(tr("Tune fly speed"), tr("Scroll while flying"));
					row(tr("Orbit camera"), tr("RMB + Alt"));
					row(tr("Focus selected"), tr("F"));
					row(tr("Trail View camera"), tr("The same, over the Trail View; F frames it"));
					row(tr("Gizmo: none/move/rotate/scale"), tr("Q / W / R / S  (Ctrl = snap)"));
					row(tr("Select object"), tr("Left-click in viewport"));
					row(tr("Add to / remove from selection"), tr("Ctrl+click (viewport or hierarchy)"));
					row(tr("Select a range / everything"), tr("Shift+click in hierarchy / Ctrl+A"));
					row(tr("Rename entity"), tr("F2 or double-click in hierarchy"));
					row(tr("Duplicate / delete"), tr("Ctrl+D / Del (all selected)"));
					row(tr("Copy / paste a component"), tr("Its ... button, or right-click its header"));
					row(tr("Undo / redo"), tr("Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z"));
					row(tr("Save / Save As / new scene"), tr("Ctrl+S / Ctrl+Shift+S / Ctrl+N"));
					row(tr("Play / stop"), tr("Ctrl+P or the toolbar"));
					row(tr("Fine-tune drag fields"), tr("Hold Alt (10x finer), Ctrl+click to type"));
					row(tr("Timeline zoom"), tr("Ctrl+scroll over the timeline"));
					row(tr("DoF focus (Render mode)"), tr("Click an object in the viewport"));
					ImGui::EndTable();
				}
			}
			ImGui::End();
		}

		// ==========================================
		// UNSAVED CHANGES GUARD (Exit / New Scene / Open Scene)
		// ==========================================
		if (m_ShowUnsavedModal) ImGui::OpenPopup(window_title("Unsaved Changes"));
		if (ImGui::BeginPopupModal(window_title("Unsaved Changes"), &m_ShowUnsavedModal, ImGuiWindowFlags_AlwaysAutoResize)) {
			std::string scene = m_CurrentScenePath.empty() ? tr("the scene") : m_CurrentScenePath;
			if (auto pos = scene.find_last_of('/'); pos != std::string::npos) scene = scene.substr(pos + 1);
			ImGui::TextColored(col::warning, ICON_FA_TRIANGLE_EXCLAMATION);
			ImGui::SameLine();
			ImGui::Text(tr("Save the changes to %s?"), scene.c_str());
			dim_text(tr("If you don't, they're lost."));
			ImGui::Spacing();

			const ImVec2 bsize(110.0f * s, 0.0f);
			if (button(tr(ICON_FA_FLOPPY_DISK, "Save"), Kind::Primary, bsize)) {
				bool saved = save_scene();
				m_ShowUnsavedModal = false;
				ImGui::CloseCurrentPopup();
				// If the scene was untitled, save_scene() opened Save As instead;
				// the parked action runs once a name is chosen (see Save As modal).
				// A failed write cancels it instead, keeping the changes.
				if (saved) perform_pending_action();
				else if (!m_ShowSaveAsModal) m_PendingAction = PendingAction::None;
			}
			ImGui::SameLine();
			if (button(tr("Don't Save"), Kind::Secondary, bsize)) {
				m_ShowUnsavedModal = false;
				ImGui::CloseCurrentPopup();
				perform_pending_action();
			}
			ImGui::SameLine();
			if (button(tr("Cancel"), Kind::Secondary, bsize) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_PendingAction = PendingAction::None;
				m_ShowUnsavedModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		draw_offline_render_modals();
	}

} // namespace editor