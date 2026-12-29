#include "raytrail/core/engine.hpp"
#include <algorithm>
#include <memory>
#include <utility>
#include <raylib.h>
#include <rlgl.h>
#include "raytrail/input/input.hpp" 
#include "raytrail/input/input_defaults.hpp"
#include "raytrail/audio/audio.hpp" 
#include "raytrail/assets/assets.hpp"
#include "raytrail/scripting/script_manager.hpp"
#include "raytrail/systems/script_system.hpp"
#include "raytrail/systems/transform_system.hpp"
#include "raytrail/systems/physics_system.hpp"
#include "raytrail/scene/scene_manager.hpp"
#include <raytrail/ecs/ecs.hpp>

#include "raytrail/ecs/components.hpp"
#include "raytrail/ecs/audio_components.hpp"
#include "raytrail/ecs/component_registry.hpp"

// GLFW's, which raylib is built with and doesn't offer: one handles the window's events
// as they come, waiting `timeout` seconds at most for the first, and the other gives the
// last error there was, with its words.
extern "C" void glfwWaitEventsTimeout(double timeout);
extern "C" int glfwGetError(const char** description);

namespace raytrail {

	struct EngineState {
		std::unique_ptr<Registry> registry;
		AppConfig config;
		bool running = false;
		bool is_playing = false;
		bool is_paused = false;
		int step_frames = 0;
		double idle_wait = 0.0;
		WindowError window_error;
	};

	static EngineState s_State;

	// InitWindow centres the window on its monitor's work area (the screen less the
	// taskbar) in unsigned arithmetic: a window wider or taller than that area wraps
	// around and lands far off screen, at 32767,32767 on Windows, where nobody sees it.
	// A 1920x1080 game on a 1080p screen is one. raylib fixed it after the copy in
	// vendor/ (raysan5/raylib#6119), but even then such a window opens with its title
	// bar above the screen. So if the window isn't wholly on one monitor, shrink it to
	// fit the primary monitor and centre it there. That also brings back a window
	// placed where a monitor no longer is (AppConfig::position, from a past session).
	static void keep_window_on_screen() {
		const int monitors = GetMonitorCount();
		if (monitors == 0) return;

		// The position raylib asked for, the wrapped one included. In floats: no
		// overflow, and exact for any real screen coordinate.
		const Vector2 at = GetWindowPosition();
		const float width = (float)GetScreenWidth();
		const float height = (float)GetScreenHeight();
		for (int m = 0; m < monitors; ++m) {
			const Vector2 origin = GetMonitorPosition(m);
			if (at.x >= origin.x && at.y >= origin.y
				&& at.x + width <= origin.x + GetMonitorWidth(m)
				&& at.y + height <= origin.y + GetMonitorHeight(m))
				return;
		}

		// Monitor 0 is the primary one. raylib gives a monitor's whole screen, not its
		// work area, so leave room for a taskbar and the title bar.
		const Vector2 origin = GetMonitorPosition(0);
		const int screen_w = GetMonitorWidth(0), screen_h = GetMonitorHeight(0);
		const int w = std::min(GetScreenWidth(), screen_w * 9 / 10);
		const int h = std::min(GetScreenHeight(), screen_h * 85 / 100);
		const int x = (int)origin.x + (screen_w - w) / 2;
		const int y = (int)origin.y + (screen_h - h) / 2;
		// Onto the monitor first: on one with another DPI scale, Windows resizes it.
		SetWindowPosition(x, y);
		SetWindowSize(w, h);
		SetWindowPosition(x, y);
		TraceLog(LOG_WARNING, "WINDOW: %ix%i at %.0f,%.0f was not wholly on a monitor, now %ix%i on the primary one",
			(int)width, (int)height, at.x, at.y, w, h);
	}

	// Why InitWindow opened no window: raylib only says so in its log, but GLFW keeps its
	// last error (the codes are glfw3.h's).
	static WindowError why_no_window() {
		WindowError error;
		error.opengl = rlGetVersion() == RL_OPENGL_43 ? "4.3" : "3.3"; // what raylib is built to ask for
		const char* details = nullptr;
		switch (glfwGetError(&details)) {
		case 0x00010006: // GLFW_API_UNAVAILABLE
		case 0x00010007: // GLFW_VERSION_UNAVAILABLE
		case 0x00010009: // GLFW_FORMAT_UNAVAILABLE
			error.cause = WindowError::Cause::NoOpenGL;
			break;
		case 0x0001000E: // GLFW_PLATFORM_UNAVAILABLE
		case 0:          // no error of GLFW's: raylib found no monitor to open it on
			error.cause = WindowError::Cause::NoScreen;
			break;
		}
		if (details) error.details = details;
		return error;
	}

	bool init(const AppConfig& config) {
		s_State.config = config;

		if (config.vsync)
			SetConfigFlags(FLAG_VSYNC_HINT);

		SetConfigFlags(FLAG_WINDOW_RESIZABLE);
		// Hidden until it is in its place: it doesn't show first where raylib puts it.
		SetConfigFlags(FLAG_WINDOW_HIDDEN);

		InitWindow(config.width, config.height, config.title.c_str());
		// Before anything else: with no window there is no OpenGL, and calling it crashes.
		if (!IsWindowReady()) {
			s_State.window_error = why_no_window();
			return false;
		}
		if (config.position) SetWindowPosition(config.position->x, config.position->y);
		keep_window_on_screen();
		if (!config.hidden) ClearWindowState(FLAG_WINDOW_HIDDEN);
		// Once shown: maximized while hidden, Windows would un-maximize it to where it
		// was created, not to where it was then put.
		if (config.maximized && !config.hidden) MaximizeWindow();
		SetExitKey(0);

		if (!config.vsync) {
			if (config.target_fps > 0) SetTargetFPS(config.target_fps);
			else SetTargetFPS(0);
		}

		raytrail::input::setup_default_bindings();
		raytrail::audio::init();
		raytrail::audio::set_master_volume(0.9f);
		raytrail::scripting::init();

		s_State.registry = std::make_unique<Registry>();

		s_State.running = true;
		return true;
	}

	void world_update(float dt) {
		// Canonical per-frame simulation order, shared by every front-end:
		//   1. scripts  — game logic sets velocities and spawns entities
		//   2. physics  — integrates those velocities, writes back positions
		//   3. collision callbacks — on_collision_enter/exit from the step just taken
		//   4. transforms — rebuild world matrices from the post-physics positions
		// Doing physics before the transform pass means the same frame renders the new
		// state (no one-frame lag). Scripts + physics are gated by play/pause/step;
		// transforms always run so edit-mode gizmo/inspector edits still rebuild.
		if (s_State.is_playing) {
			if (!s_State.is_paused) {
				raytrail::systems::script_update(dt);
				raytrail::physics::update(*s_State.registry, dt);
				raytrail::systems::script_dispatch_collisions();
			} else if (s_State.step_frames > 0) {
				const float fixed_dt = 1.0f / 60.0f;
				raytrail::systems::script_update(fixed_dt);
				raytrail::physics::update(*s_State.registry, fixed_dt);
				raytrail::systems::script_dispatch_collisions();
				s_State.step_frames--;
			}
		}

		raytrail::systems::transform_update();
	}

	bool run(Application& app, const AppConfig& config) {
		if (!init(config)) return false;

		app.on_start();

		int last_width = s_State.config.width;
		int last_height = s_State.config.height;

		double waited = 0.0, waited_before = 0.0; // at rest, before this frame and before the last one

		// The window's close button ends the loop unless the application keeps it open.
		while (s_State.running && !(WindowShouldClose() && app.on_close_requested())) {
			if (s_State.config.fps_in_title) {
				std::string title = s_State.config.title + " | FPS: " + std::to_string(GetFPS());
				SetWindowTitle(title.c_str());
			}

			if (IsWindowResized()) {
				int current_width = GetScreenWidth();
				int current_height = GetScreenHeight();
				app.on_resize(current_width, current_height);
				last_width = current_width;
				last_height = current_height;
			}

			// -- Update Subsystems & Game --
			// raylib tells how long the last frame was, the wait before it included. What has
			// gone by since is the wait before this one instead (set_idle_wait): or the click
			// that ends it would seem to come up to that much sooner than it did, and the
			// second click of a double one, too late.
			float dt = GetFrameTime() + static_cast<float>(waited - waited_before);
			waited_before = std::exchange(waited, 0.0);
			raytrail::input::poll();

			// Advance the world (scripts -> physics -> transforms) in one shared order.
			world_update(dt);

			app.on_update(dt);

			// Pump streamed music buffers each frame (one-shot sounds don't need this).
			// Runs regardless of play state so the inspector's BGM Play/Pause controls
			// work while editing, not just in play mode.
			raytrail::audio::update();

			BeginDrawing();
			ClearBackground({ 0, 0, 0, 0 });
			app.on_render();
			EndDrawing();

			// ==========================================
			// 4. PROCESS ECS DEFERRED DELETIONS
			// ==========================================
			s_State.registry->process_deletions([&](raytrail::entity::entity_id e) {
				// Release native (GPU/audio) handles before the entity row is destroyed.
				raytrail::ecs::release_native_handles(*s_State.registry, e);
				});

			// ==========================================
			// 5. APPLY A DEFERRED SCENE SWITCH (Lua's Scene.load)
			// ==========================================
			// Applied here — after deletions, before the next frame — so no system is
			// mid-iteration over the registry when every entity is replaced. While the
			// simulation is live the physics world is rebuilt around the new scene;
			// the new scene's scripts run their start() on the next frame.
			if (raytrail::scene_manager::has_pending_load()) {
				if (s_State.is_playing) raytrail::physics::on_stop();
				raytrail::scene_manager::apply_pending_load();
				if (s_State.is_playing) raytrail::physics::on_play(*s_State.registry);
			}

			// ==========================================
			// 6. AT REST, WAIT FOR SOMETHING TO HAPPEN (set_idle_wait)
			// ==========================================
			// Only here, after EndDrawing: raylib reads the events as it ends, and what
			// comes from then on is new to the next frame, a key just pressed. If it has
			// read some already, the next frame is for them and there is no wait.
			if (s_State.idle_wait > 0.0 && !raytrail::input::in_use() && !IsWindowResized() && !WindowShouldClose()) {
				const double since = GetTime();
				glfwWaitEventsTimeout(s_State.idle_wait);
				waited = GetTime() - since;
			}
		}

		app.on_shutdown();

		s_State.registry.reset();
		raytrail::scripting::shutdown();
		raytrail::assets::release_all();
		raytrail::audio::shutdown();

		// Out of sight first: a driver in the middle of compiling a shader (see
		// ComputeProgram) holds the closing window until it's done.
		SetWindowState(FLAG_WINDOW_HIDDEN);
		CloseWindow();
		return true;
	}

	const WindowError& window_error() { return s_State.window_error; }

	Registry& get_registry() { return *s_State.registry; }
	void set_playing(bool playing) { s_State.is_playing = playing; }
	bool is_playing() { return s_State.is_playing; }
	void close_application() { s_State.running = false; }
	void set_target_fps(int fps) { SetTargetFPS(fps); }
	void set_idle_wait(double seconds) { s_State.idle_wait = seconds; }
	int get_window_width() { return GetScreenWidth(); }
	int get_window_height() { return GetScreenHeight(); }
	void set_paused(bool paused) { s_State.is_paused = paused; }
	bool is_paused() { return s_State.is_paused; }
	void step(int frames) { if (s_State.is_paused) s_State.step_frames = frames; }

} // namespace raytrail