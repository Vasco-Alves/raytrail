#pragma once

#include "editor/learn/figures.hpp"
#include "editor/learn/lessons.hpp"

#include <raylib.h>

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace editor {

	// The Learn page, Learn mode's own: the course's map (its parts and their
	// lessons, and how far each was taken), and the lesson being taken a step at a
	// time: the step's figure, its exercise, its image and words, what to try, what
	// to read or watch after, and the way through. A lesson with a scene is taken
	// in the lab, its page docked beside the scene; the map, and a lesson without
	// one, fill Learn as a page of their own. The page only shows them; the editor
	// runs the lesson (its scene, each step's setup) when the page asks, and tells
	// it where the lesson is.
	class LearnPanel {
	public:
		// Loads the course in `dir` (learn/lessons.hpp); what doesn't load is logged.
		void load(const std::filesystem::path& dir);
		const lessons::Course& course() const { return m_Course; }
		const std::vector<lessons::Lesson>& lessons() const { return m_Course.lessons; }
		// The lessons' images, loaded as they're first shown: freed before the window closes.
		void unload_images();

		// How far each lesson was taken, by its id: the step it was left at, whether it
		// was finished, and how many of its exercises were solved. The editor keeps it
		// in its config.
		struct Progress {
			int step = 0;
			bool done = false;
			int solved = 0;
		};
		std::map<std::string, Progress> progress;
		std::string last; // the lesson last taken, by its id: Continue goes on with it

		// What the page asks of the editor: start a lesson at a step (which may wait
		// for the unsaved-changes question), go to a step of the lesson being taken,
		// end it (back to the course's map), carry its scene over to Create; and keep
		// the progress, which changed.
		std::function<void(int lesson, int step)> on_start;
		std::function<void(int step)> on_step;
		std::function<void()> on_end;
		std::function<void()> on_open_in_create;
		std::function<void()> on_progress;

		// The editor started `lesson` at `step`; or it ended.
		void begin(int lesson, int step);
		void end();
		bool taking() const { return m_Lesson >= 0; }
		int lesson() const { return m_Lesson; }
		int step() const { return m_Step; }
		// Learn is all page: the course's map, or a lesson without a scene.
		bool page() const { return !taking() || !m_Course.lessons[m_Lesson].has_scene(); }

		// The page: filling Learn's place when page(), else Learn's docked "Learn" window.
		void on_imgui_render();
		// The course's map, at the cursor (the hub shows it too): where to go on, and
		// each part with its lessons, a click away.
		void draw_course();

		// The lesson to go on with and the step to go on at: the last one taken, unless
		// it was finished, then the next one not finished. {-1, 0} when all are.
		std::pair<int, int> next() const;
		// How many lessons were finished.
		int finished() const;

	private:
		void draw_contents();
		void draw_lesson();
		void draw_dots(int count);
		// The step's exercise, under its figure: what to do, and whether it's done.
		void draw_exercise(const lessons::Step& step, float width);
		void draw_image(const lessons::Image& image, float width);
		// What to read or watch after the lesson.
		void draw_references(const lessons::Lesson& lesson, float width);
		// A step's words, faded to `alpha` and shifted `shift` pixels sideways.
		void draw_page(int step, float alpha, float shift, float width);
		void go(int step);
		// The lesson being taken reached `step` (`done`: it was finished): the progress.
		void reached(int step, bool done);
		// The part `lesson` is in, and its place there (from 0).
		std::pair<int, int> place(int lesson) const;

		lessons::Course m_Course;
		int m_Lesson = -1;
		int m_Step = 0;
		int m_From = 0;            // the step whose page is leaving
		float m_Transition = 1.0f; // from m_From's page (0) to m_Step's (1)
		std::vector<float> m_Dots; // each step's dot, its size eased
		bool m_Reveal = false;     // just begun: bring the page forward
		bool m_ScrollTop = false;  // a step just shown: its words from the top
		FigureView m_Figure;
		int m_Counted = 0;         // the figure's solved exercises already in the progress
		std::map<std::string, Texture2D> m_Images; // by file
	};

} // namespace editor
