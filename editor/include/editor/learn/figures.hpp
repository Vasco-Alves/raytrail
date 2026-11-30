#pragma once

#include "editor/learn/lessons.hpp"

#include <imgui.h>

namespace editor {

	// The figures drawn above a lesson step's text (lessons::Figure says which, and
	// the parts it shows): drawn at the cursor, moving by themselves and dragged
	// with the mouse. It keeps the figure's state from step to step while a lesson
	// lasts: what the reader did to it, and its parts easing in and out.
	class FigureView {
	public:
		// A lesson begins: the figure as it starts, its parts still to come in.
		void reset();
		// The figure, `width` by `height`, at the cursor (which moves below it).
		void draw(const lessons::Figure& figure, float width, float height);

	private:
		void draw_ray_sphere(const lessons::Figure& figure, float width, float height);

		float m_Clock = 0.0f; // the figure's time

		// ray_sphere: the ray, in the figure's units (y up), by its origin and its angle.
		ImVec2 m_Origin{ -3.0f, -0.55f };
		float m_Angle = 0.12f;
		bool m_Aimed = false; // dragged: the ray stays where it was left
		int m_Drag = 0;       // 1: the origin, 2: the direction's tip
		// Its parts, eased in and out as the steps show them.
		float m_PointIn = 0.0f;
		float m_SphereIn = 0.0f;
		float m_HitsIn = 0.0f;
	};

} // namespace editor
