#pragma once

#include <raylib.h>

#include <raytrail/ecs/ecs.hpp>

namespace editor {

	// What a scene camera sees, in a window of its own (View > Panels > Camera
	// Preview): the camera pinned to the window, else the selected one. Floating,
	// the window shows only while there is one of those, so selecting a camera
	// brings it up; docked, it stays, showing the camera Play looks through when
	// neither is there. The scene is drawn as the game's raster view draws it
	// (its sky, shadows, no grid or gizmos), at the game's aspect ratio (its
	// export size), with bars where the window's differs.
	class CameraPreviewPanel {
	public:
		// Draws the camera's view into the texture, at the window's size in the last
		// frame; call before the ImGui frame. `aspect_w` x `aspect_h`: the game's size;
		// `exposure`: the sky's, as the game's (the path tracer's exposure).
		void render(raytrail::Entity selected, int aspect_w, int aspect_h, float exposure);
		// The window. `open` goes false when it is closed.
		void on_imgui_render(raytrail::Entity selected, bool& open);
		// Forgets the pinned camera: a scene load makes every entity anew.
		void unpin() { m_Pinned = {}; }
		void shutdown();

	private:
		// The camera to show; an invalid entity for none.
		raytrail::Entity shown(raytrail::Entity selected);

		RenderTexture2D m_Texture{};
		Vector2 m_Size{ 0.0f, 0.0f }; // the room for the image in the window, last frame
		raytrail::Entity m_Pinned;
		bool m_Docked = false;        // as of the last frame
		bool m_Held = false;          // the mouse holds the window: moving it, sizing it, undocking it
	};

} // namespace editor
