#pragma once

#include <raylib.h>

#include <cstddef>

namespace raytrail::components {
	struct CameraComponent;
	struct TransformComponent;
}
namespace raytrail::systems {
	class RaytracerSystem;
}

namespace editor {

	class PathInspectorPanel;

	// The 3D view (Render mode, with the path inspector): the scene, rasterized,
	// from a camera of its own that orbits what the inspector shows. The paths
	// are drawn in 3D, hidden where the scene is in front of them and faintly
	// visible through it; the render camera is a pyramid with its image on the
	// image plane and the picked pixel marked on it; the lights show as wire
	// spheres. For seeing paths from the side, which the render camera can't:
	// from there a camera ray is a single point.
	class RayViewPanel {
	public:
		// Draws the view into its texture. Call before the ImGui frame while the
		// window is open; it draws the inspector's overlay of the frame before,
		// at the window's size then.
		void render(const PathInspectorPanel& inspector, raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);
		// The window: the texture, the mouse's camera controls (drag to orbit,
		// right- or middle-drag to pan, the wheel to zoom), and the numbered
		// vertices and dots over it. `open` goes false when the window is closed.
		void on_imgui_render(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, bool& open);
		void shutdown();

	private:
		// The orbit camera: around m_Target, m_Distance away, from m_Yaw and
		// m_Pitch (radians; yaw 0 looks down -z).
		Vector3 eye() const;
		void observer(raytrail::components::CameraComponent& camera, raytrail::components::TransformComponent& transform) const;
		// Aims the camera at what the inspector shows and the render camera, from their side.
		void frame(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform);

		RenderTexture2D m_Texture{};
		Vector2 m_Size{};            // the image in the window, last frame
		Vector3 m_Target{};
		float m_Yaw = 0.8f, m_Pitch = 0.5f, m_Distance = 12.0f;
		// The view frames itself when it first shows and on every new path,
		// until the user moves its camera; the Frame button frames it again
		// and hands it back to the paths.
		bool m_Framed = false;
		bool m_FrameRequest = false;
		bool m_UserMoved = false;
		Vector3 m_FramedFirst{};     // the path framed last: its first vertex and how many it has
		size_t m_FramedCount = 0;
		bool m_XRay = true;          // the paths, faintly, through the scene
		bool m_ShowCamera = true;    // the render camera and its image
	};

} // namespace editor
