#pragma once

#include "editor/learn/lessons.hpp"

#include <imgui.h>

#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace editor {

	struct FigureCanvas; // a figure's frame on the screen (learn/figures.cpp)

	// The figures drawn above a lesson step's words (lessons::Figure says which, the
	// parts it shows and the exercise it sets): drawn at the cursor, moving by
	// themselves and dragged with the mouse, points snapping to the grid. It keeps
	// the figure's state from step to step while a lesson lasts: what the reader
	// did to it, its parts easing in and out, and the exercise being done.
	class FigureView {
	public:
		// A lesson begins: the figure as it starts, its parts still to come in.
		void reset();
		// The figure, `width` by `height`, at the cursor (which moves below it).
		void draw(const lessons::Figure& figure, float width, float height);

		// The exercise of the figure last drawn, if it sets one.
		struct Exercise {
			bool active = false;  // the figure sets one
			bool solved = false;  // the figure is as the goal asks, now
			bool done = false;    // this target was solved (it stays so until Another one)
			bool random = false;  // its targets are random: there can be another
			int solved_count = 0; // targets solved in this lesson
		};
		const Exercise& exercise() const { return m_Exercise; }
		// Another target, for a random goal.
		void another();
		// A task's words with the target's values in them: {x}, {y}, {k}, {length}.
		std::string task_words(const std::string& task) const;

	private:
		// Each figure, drawn on its canvas; each sets m_Exercise.solved for its goal.
		void draw_point(FigureCanvas& c, const lessons::Figure& f);
		void draw_vector(FigureCanvas& c, const lessons::Figure& f);
		void draw_vector_sum(FigureCanvas& c, const lessons::Figure& f);
		void draw_length(FigureCanvas& c, const lessons::Figure& f);
		void draw_dot(FigureCanvas& c, const lessons::Figure& f);
		void draw_line(FigureCanvas& c, const lessons::Figure& f);
		void draw_circle(FigureCanvas& c, const lessons::Figure& f);
		void draw_ray(FigureCanvas& c, const lessons::Figure& f, bool sphere);
		// Space and transforms (learn/figures_space.cpp).
		void draw_space(FigureCanvas& c, const lessons::Figure& f);
		void draw_cross(FigureCanvas& c, const lessons::Figure& f);
		void draw_matrix(FigureCanvas& c, const lessons::Figure& f);
		void draw_transform(FigureCanvas& c, const lessons::Figure& f);
		void draw_frames(FigureCanvas& c, const lessons::Figure& f);
		void draw_projection(FigureCanvas& c, const lessons::Figure& f);
		// A 3D figure's view turned by dragging the figure where nothing else is.
		void orbit(FigureCanvas& c);

		// A figure of another kind (or the first): its points where they start.
		void start(lessons::Figure::Kind kind);
		// The figure's goal, as the step sets it: a new one starts afresh.
		void set_goal(const lessons::Figure& f);
		// A random target for the goal.
		void pick_target();
		// A part coming in (`on`) or going out, eased: 0 gone, 1 there.
		float part(const char* name, bool on);
		// Drags the first `count` handles (the points that can be dragged): the one
		// under the mouse when the button goes down follows it, snapped to `snap`
		// units (0: free). m_Hot is the one under the mouse.
		void drag_handles(FigureCanvas& c, float snap, int count);
		// A slider in the figure's bottom right corner (the `index`th from the bottom),
		// for a number: `value` from `lo` to `hi` in steps of `step`, `unit` after it.
		void slider(FigureCanvas& c, int index, const char* name, float& value, float lo, float hi, float step, ImU32 colour,
			const char* unit = "");

		float m_Clock = 0.0f;   // the figure's time
		float m_Dt = 0.0f;      // this frame's
		bool m_Started = false;
		lessons::Figure::Kind m_Kind = lessons::Figure::Kind::Point;
		std::map<std::string, float> m_Parts; // each part, eased in
		std::set<std::string> m_Shows;        // the parts the figure shows, as the step says
		std::vector<ImVec2> m_Handles;        // the points that can be dragged, in the figure's units
		int m_Drag = -1;                      // the handle being dragged
		int m_Hot = -1;                       // the handle under the mouse
		int m_SliderDrag = -1;                // the slider being dragged
		float m_K = 1.5f;                     // vector_sum's k
		float m_T = 1.5f;                     // line's t

		// 3D figures: the view, turned round the scene by dragging.
		float m_Yaw = 0.62f, m_Pitch = 0.42f;
		bool m_Orbit = false;
		float m_Fit = 12.0f;                  // cross: units across the view, eased to hold a × b
		float m_P3[3] = { 2.0f, 1.5f, 1.0f }; // space: P
		float m_Turn = 30.0f;                 // transform's angle, frames' turn, in degrees
		float m_Sx = 1.0f, m_Sy = 1.0f;       // transform's scale
		float m_ChildTurn = 40.0f;            // frames: the child's turn, in degrees
		float m_Focal = 1.5f;                 // projection: the image's distance from the eye
		std::string m_TargetName;             // matrix: the name of a random target
		float m_Flash = 0.0f;                 // a goal just met: a ring that grows and fades
		ImVec2 m_FlashAt{};

		// ray_circle and ray_sphere: the ray by its origin and its angle.
		ImVec2 m_Origin{ -3.0f, -0.55f };
		float m_Angle = 0.12f;
		bool m_Aimed = false; // dragged: the ray stays where it was left

		// The exercise.
		std::string m_Goal;
		std::vector<float> m_Target;
		bool m_Random = false;
		Exercise m_Exercise;
		std::mt19937 m_Rng{ std::random_device{}() };
	};

} // namespace editor
