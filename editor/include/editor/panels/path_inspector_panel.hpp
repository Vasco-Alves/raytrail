#pragma once

#include <imgui.h>

#include <raytrail/render/path_record.hpp>

#include "editor/panels/path_view.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace raytrail::components {
	struct CameraComponent;
	struct TransformComponent;
}
namespace raytrail::systems {
	class RaytracerSystem;
}

namespace editor {

	// The path inspector (Render mode): pick a pixel of the path-traced image
	// and see one of its paths drawn over the view, with what happened at each
	// vertex: the surface, the light samples and their shadow rays, the bounce
	// and what each step added to the pixel. The path can be played back step
	// by step (the camera ray, then each bounce and its shadow rays), and the
	// paths of the pixel's first samples are drawn faint around it, so their
	// spread shows. The CPU tracer re-traces the paths whenever the
	// accumulation restarts, so they follow the scene and the settings as they
	// change; the GPU renders with the same algorithm.
	class PathInspectorPanel {
	public:
		void on_imgui_render(raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);

		// While picking, a click in the viewport picks a pixel (instead of
		// setting the depth-of-field focus).
		bool picking() const { return m_Picking; }
		// A pixel picked in the viewport, as a fraction of the image (0..1).
		void pick(float u, float v);

		// The paths over the viewport image (origin and size: the image on screen).
		void draw_overlay(ImDrawList* draw_list, ImVec2 origin, ImVec2 size,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) const;

		// Forgets the pixel (Render mode ended).
		void clear();

	private:
		// Re-traces the paths when the pixel, the sample, the number of samples
		// shown or the image changed (the image's accumulation restarted).
		void update_paths(raytrail::systems::RaytracerSystem& raytracer,
			const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform);
		void draw_playback();
		void draw_samples(float exposure);
		void draw_vertex(const raytrail::raytracing::PathVertex& v, int index, bool last, const ImVec4& title_colour);
		// What a step of the playback does, in a sentence or two.
		std::string step_caption(int step) const;
		// How much of the ray reaching vertex `vertex` shows, for the faint
		// paths: they follow the playback one depth at a time.
		float depth_reveal(int vertex) const;

		bool m_Picking = false;
		bool m_HasPick = false;
		float m_U = 0.0f, m_V = 0.0f;  // the picked pixel, as a fraction of the image
		int m_Sample = 0;
		raytrail::raytracing::PathRecord m_Record;
		int m_Hovered = -1;            // vertex under the mouse in the list (-1: none)

		// The playback of m_Record, and its steps.
		PathPlayback m_Playback;
		std::vector<PathStep> m_Steps;
		std::vector<int> m_RayStep;    // vertex -> the index of the step of the ray that reaches it
		bool m_Played = false;         // the playback was used on this pixel

		// The paths of the pixel's first samples, drawn faint.
		bool m_ShowSamples = true;
		int m_SampleCount = 32;
		std::vector<raytrail::raytracing::PathRecord> m_Samples;
		Vector3 m_Mean{};              // their mean, after the firefly clamp

		// What the paths were traced for: they are traced again when it changes.
		struct TraceKey {
			uint64_t restarts = 0;
			int x = -1, y = -1, w = 0, h = 0, sample = -1, samples = -1;
			bool operator==(const TraceKey&) const = default;
		};
		TraceKey m_Key;
	};

} // namespace editor
