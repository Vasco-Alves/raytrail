#pragma once

#include <string>

#include "raytrail/core/application.hpp"
#include "raytrail/ecs/ecs_fwd.hpp"

namespace raytrail {

	bool init(const AppConfig& config);
	void run(Application& app, const AppConfig& config = {});

	// Advances the simulation one frame (scripts -> physics -> transforms), honoring
	// play/pause/step state. run() already calls this each frame before on_update();
	// exposed for front-ends that drive their own loop.
	void world_update(float dt);

	// Global Accessors
	Registry& get_registry();

	// --- GAME STATE ---
	void set_playing(bool playing);
	bool is_playing();

	void close_application();

	// 0 = uncapped. Editors can relax the cap while path tracing (every frame
	// is a sample) and restore it for normal UI work to spare the GPU.
	void set_target_fps(int fps);

	// With nothing moving on screen there is no hurry for the next frame: run() then
	// waits up to this many seconds for something to happen, and the first input or
	// window event starts it at once. 0 (as it starts): no wait, frame after frame.
	void set_idle_wait(double seconds);

	int get_window_width();
	int get_window_height();

	// --- Time Controls ---
	void set_paused(bool paused);
	bool is_paused();
	void step(int frames = 1);

}