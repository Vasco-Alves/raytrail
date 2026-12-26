#pragma once

#include <optional>
#include <string>

namespace raytrail {

	struct AppConfig {
		std::string title = "Raytrail";
		int width = 1280;
		int height = 720;
		// Where the window opens: centred on its monitor, or with the top-left of its
		// contents at `position` (screen coordinates), as when an application brings
		// back its last window. If it isn't wholly on a monitor there, it is moved
		// onto the primary one, shrunk if it doesn't fit.
		struct Position { int x = 0; int y = 0; };
		std::optional<Position> position;
		// Opens maximized; un-maximized, it has the size and place above.
		bool maximized = false;
		// Never shown, for a tool that only needs the GL context.
		bool hidden = false;
		bool vsync = false;
		int target_fps = 0;
		// Appends " | FPS: N" to the window title every frame. Applications that
		// manage their own title (the editor shows the open scene) turn it off.
		bool fps_in_title = true;
	};

	class Application {
	public:
		virtual ~Application() = default;

		// Called once when the engine starts
		virtual void on_start() {}

		// Called when the window changes size
		virtual void on_resize(int width, int height) {}

		// Called every frame. dt = delta time in seconds.
		virtual void on_update(float dt) {}

		// Called every frame after clearing the screen
		virtual void on_render() {}

		// Called when the window's close button is pressed. Returning false keeps the
		// window open, to ask about unsaved changes, say; close_application() then
		// closes it.
		virtual bool on_close_requested() { return true; }

		// Called when the window is closing
		virtual void on_shutdown() {}
	};

} // namespace raytrail