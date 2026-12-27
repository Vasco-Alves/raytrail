#pragma once

#include <raylib.h>

#include "editor/panels/path_view.hpp"

#include <cstdint>
#include <string>

namespace raytrail::components {
	struct CameraComponent;
	struct TransformComponent;
}
namespace raytrail::systems {
	class RaytracerSystem;
}

namespace editor {

	class PathInspectorPanel;

	// The Trail View (Render mode, with the path inspector): the scene,
	// rasterized, from a camera of its own that orbits what the inspector
	// shows. The paths are drawn in 3D, hidden where the scene is in front of
	// them and faintly visible through it; the render camera is a pyramid with
	// its image on the image plane and the picked pixel marked on it; the
	// lights show as wire spheres. For seeing paths from the side, which the
	// render camera can't: from there a camera ray is a single point.
	//
	// Its camera is its own, apart from the render camera the animation moves:
	// it frames each new pixel or point until the user moves it (dragging it
	// round its target, or flying it as the Scene View's camera flies), can
	// follow the ray a playback is on, and can be keyed on the animation's
	// timeline (its Trail View track) — and taken off those keys by hand while
	// the animation plays on. Exported animations can render this view instead
	// of the image.
	class TrailViewPanel {
	public:
		// Draws the view into its texture. Call before the ImGui frame while the
		// window is open; it draws the inspector's overlay of the frame before,
		// at the window's size then.
		void render(const PathInspectorPanel& inspector, raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);
		// The window: the texture, the mouse's camera controls (drag to orbit,
		// middle-drag to pan, the wheel to zoom; a click selects the inspector's
		// ray under it; the right button flies it, see fly), the toolbar, and
		// the numbered vertices and dots over it. `has_keys`: the Trail View
		// track has keys to put the camera on. `open` goes false when closed.
		void on_imgui_render(PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, bool has_keys, bool& open);
		void shutdown();

		// The mouse is over the window, and it has the focus (as of the last
		// on_imgui_render: stale once the window is no longer drawn).
		bool hovered() const { return m_Hovered; }
		bool focused() const { return m_Focused; }
		// Flies the camera with the Scene View's controls, for the editor to
		// call while the right button pressed over this view is held: the mouse
		// turns it, WASD moves it and Q/E take it down and up (Shift faster,
		// Ctrl slower), or with Alt the mouse turns it round its target. The
		// speed and sensitivity are `like`'s, the editor camera's. Moving it
		// takes the camera, as a drag does.
		void fly(const raytrail::components::CameraComponent& like, bool orbit, float dt);
		// Frames the paths and the render camera, and new picks again: the
		// toolbar's Frame, or F for this view.
		void request_frame();

		// Renders the view at w x h into a PNG at `path` (a frame of an exported
		// animation), with the numbered vertices, dots and labels drawn into it;
		// `dt` moves a following camera on. False when the file can't be written.
		bool export_frame(const PathInspectorPanel& inspector, raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform,
			int width, int height, float dt, const std::string& path);

		// The camera, for the animation's Trail View track to key and to drive.
		const OrbitCamera& orbit() const { return m_Orbit; }
		void set_orbit(const OrbitCamera& orbit);
		// Who moves the camera: its keys (the Trail View track, while it has
		// any), the ray it follows, or the user, who takes it off the other two
		// by moving it, or with Frame. The toolbar's key button, and capturing
		// a key, put it back on its keys. Exported frames see the same camera.
		bool on_keys() const { return m_OnKeys; }
		void set_on_keys(bool on);
		bool following() const { return m_Follow; }
		void set_following(bool on);

	private:
		// Moved by hand: off the ray it followed and off its keys, and new
		// picks no longer frame it (until Frame).
		void take_camera();
		void observer(raytrail::components::CameraComponent& camera, raytrail::components::TransformComponent& transform) const;
		// Aims the camera at what the inspector shows and the render camera, from
		// their side, for a view `aspect` times as wide as it is high.
		void frame(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, float aspect);
		// Frames a new pick, and what it shows again when the view's shape
		// changes; and moves a following camera on by dt.
		void update_camera(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, float aspect, float dt);
		// The view into `target` (w x h): the scene, the paths, the render camera,
		// and for an export the overlay's 2D parts, which the window draws with ImGui.
		void draw(RenderTexture2D& target, int w, int h, float line_scale, bool overlay_2d, const PathInspectorPanel& inspector,
			raytrail::systems::RaytracerSystem& raytracer, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform);

		RenderTexture2D m_Texture{};
		RenderTexture2D m_ExportTexture{};
		Font m_Font{};               // for the labels drawn into exported frames
		bool m_FontLoaded = false;
		Vector2 m_Size{};            // the image in the window, last frame
		bool m_Hovered = false;      // the window, last frame
		bool m_Focused = false;
		OrbitCamera m_Orbit{};
		// The view frames itself when it first shows, on every new pick and when
		// its shape changes, until the user moves its camera (or the animation
		// drives it); Frame frames it again and hands it back to the picks.
		bool m_Framed = false;
		bool m_FrameRequest = false;
		bool m_UserMoved = false;
		uint32_t m_FramedPick = 0;
		float m_FramedAspect = 1.0f; // the shape it was framed for
		bool m_Follow = false;       // the camera follows the ray a playback is on
		bool m_OnKeys = true;        // the Trail View track's keys move it (when it has any)
		bool m_XRay = true;          // the paths, faintly, through the scene
		bool m_ShowCamera = true;    // the render camera and its image
	};

} // namespace editor
