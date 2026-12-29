#include "editor/core/editor_app.hpp"
#include <raytrail/core/discrete_gpu.hpp>
#include <raytrail/core/engine.hpp>

int main() {
	raytrail::AppConfig config;
	config.title = "Raytrail";
	// The first time, maximized, and this size when un-maximized (shrunk on a
	// screen too small for it); after that, as the window was left.
	config.width = 2000;
	config.height = 1200;
	config.maximized = true;
	config.vsync = false;
	// The editor's title shows the open scene and its unsaved marker instead
	// (EditorApp::update_window_title); FPS lives in the status bar.
	config.fps_in_title = false;

	editor::EditorApp app;
	app.restore_window(config);
	if (!raytrail::run(app, config)) {
		app.explain_no_window();
		return 1;
	}

	return 0;
}
