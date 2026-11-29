#include "editor/core/editor_app.hpp"
#include <raytrail/core/engine.hpp>

int main() {
	raytrail::AppConfig config;
	config.title = "Raytrail";
	config.width = 2000;
	config.height = 1200;
	config.vsync = false;
	// The editor's title shows the open scene and its unsaved marker instead
	// (EditorApp::update_window_title); FPS lives in the status bar.
	config.fps_in_title = false;

	editor::EditorApp app;
	raytrail::run(app, config);

	return 0;
}
