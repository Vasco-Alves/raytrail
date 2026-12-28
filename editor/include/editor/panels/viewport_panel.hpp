#pragma once

#include <raylib.h>
#include <string>
#include <vector>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/render/renderer.hpp>
#include "editor/core/icommands.hpp"

namespace raytrail::systems { class RaytracerSystem; }
namespace editor { class PathInspectorPanel; }

namespace editor {

	class ViewportPanel {
	public:
		void on_start();
		void on_shutdown() const;

		void begin_render(); // in as many pixels as the view has
		void begin_render(int width, int height);
		void end_render();

		// The scene drawn with triangles, past the split screen's line, beside the path
		// tracer's image (RaytracerSystem::Compare::Triangles): the host draws it, between
		// begin_render and end_render, in as many pixels as the tracer's image has.
		struct TrianglesSide {
			raytrail::render::Shown shown = raytrail::render::Shown::Lit; // (its tag chooses it too)
			float ms = -1.0f; // the GPU's time for an image; below 0, it isn't known yet
			int count = 0;    // the triangles that were sent
		};
		TrianglesSide triangles;
		// What it can show, in words, in the order of Shown (for tr()).
		static const char* const kTrianglesShown[3];

		void on_imgui_render(
			raytrail::components::TransformComponent& cam_transform,
			raytrail::components::CameraComponent& camera,
			raytrail::Entity selected_entity,      // the active entity: carries the gizmo
			// What a gizmo drag moves: the selected entities with no selected
			// ancestor (SceneHierarchyPanel::selection_roots).
			const std::vector<raytrail::entity::entity_id>& selection_roots,
			int gizmo_type,
			editor::CommandHistory& command_history,
			Texture2D* raytraced_texture,
			bool is_render_mode,
			bool is_play_mode,
			raytrail::systems::RaytracerSystem* raytracer,
			// Render mode: picks pixels and draws their path over the image.
			PathInspectorPanel* path_inspector = nullptr
		);

		bool is_focused() const { return m_IsFocused; }
		bool is_hovered() const { return m_IsHovered; }

		Vector2 get_bounds() const { return m_Bounds; }

	private:
		// The ray under the mouse, from the editor camera through the viewport
		// whose top-left corner is `viewport_pos` (screen space).
		Ray mouse_ray(Vector2 viewport_pos, const raytrail::components::TransformComponent& cam_transform,
			const raytrail::components::CameraComponent& camera) const;
		// A Content Browser item dropped on the viewport (Edit mode): models are
		// placed where the mouse points, scripts attach to the object under it.
		void handle_asset_drop(const std::string& vfs_path, const Ray& ray, editor::CommandHistory& command_history);

	private:
		RenderTexture2D m_Texture;
		Vector2 m_Bounds = { 1080.0f, 720.0f };

		bool m_IsFocused = false;
		bool m_IsHovered = false;
		bool m_SplitDragging = false; // the split screen's line, being dragged (Render mode, Compare)
		double m_CompilingSince = -1.0; // ImGui's time when the path tracer's shader began to compile (< 0: it isn't)
	};

}