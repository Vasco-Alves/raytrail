#pragma once

#include <imgui.h>

namespace editor {

	// A prototype of a lesson page (Help > Lesson Page Prototype), to judge how
	// far Dear ImGui takes the lessons: rich text and formulas, a figure that
	// moves by itself and can be dragged, and the steps sliding from one to the
	// next. Three steps on where a ray meets a sphere.
	class LessonPagePrototype {
	public:
		void on_imgui_render(bool& open);

	private:
		void go(int step);
		void draw_dots();
		void draw_figure(float width, float height);
		// A step's page, faded to `alpha` and shifted `shift` pixels sideways.
		void draw_page(int step, float alpha, float shift, float width);

		int m_Step = 0;
		int m_From = 0;
		float m_Transition = 1.0f; // 0..1, from m_From's page to m_Step's
		float m_Clock = 0.0f;      // the figure's time
		float m_Dots[8] = {};      // each step dot's size, eased

		// The ray, in the figure's units (y up): its origin and its angle.
		ImVec2 m_Origin{ -3.0f, -0.55f };
		float m_Angle = 0.12f;
		bool m_Aimed = false; // dragged: the ray stays where it was left
		int m_Drag = 0;       // 1: the origin, 2: the direction's tip
		// The figure's parts coming and going with the steps, eased.
		float m_PointIn = 1.0f;
		float m_SphereIn = 0.0f;
		float m_HitsIn = 0.0f;
	};

} // namespace editor
