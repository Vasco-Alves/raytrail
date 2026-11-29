#include "raytrail/core/engine.hpp"
#include <memory>
#include <raylib.h>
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

namespace raytrail {

	struct EngineState {
		std::unique_ptr<Registry> registry;
		AppConfig config;
		bool running = false;
		bool is_playing = false;
		bool is_paused = false;
		int step_frames = 0;
	};

	static EngineState s_State;

	bool init(const AppConfig& config) {
		s_State.config = config;

		if (config.vsync)
			SetConfigFlags(FLAG_VSYNC_HINT);

		SetConfigFlags(FLAG_WINDOW_RESIZABLE);

		InitWindow(config.width, config.height, config.title.c_str());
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

	void run(Application& app, const AppConfig& config) {
		if (!init(config)) return;

		app.on_start();

		int last_width = s_State.config.width;
		int last_height = s_State.config.height;

		while (s_State.running && !WindowShouldClose()) {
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
			float dt = GetFrameTime();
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
		}

		app.on_shutdown();

		s_State.registry.reset();
		raytrail::scripting::shutdown();
		raytrail::assets::release_all();
		raytrail::audio::shutdown();

		CloseWindow();
	}

	Registry& get_registry() { return *s_State.registry; }
	void set_playing(bool playing) { s_State.is_playing = playing; }
	bool is_playing() { return s_State.is_playing; }
	void close_application() { s_State.running = false; }
	void set_target_fps(int fps) { SetTargetFPS(fps); }
	int get_window_width() { return GetScreenWidth(); }
	int get_window_height() { return GetScreenHeight(); }
	void set_paused(bool paused) { s_State.is_paused = paused; }
	bool is_paused() { return s_State.is_paused; }
	void step(int frames) { if (s_State.is_paused) s_State.step_frames = frames; }

} // namespace raytrail