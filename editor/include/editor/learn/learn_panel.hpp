#pragma once

#include "editor/learn/code_view.hpp"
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
	// one, fill Learn as a page of their own: on a wide page such a lesson is laid
	// out in columns, the part's lessons and its steps, the step's figure big, and
	// its words. The page only shows them; the editor runs the lesson (its scene,
	// each step's setup) when the page asks, and tells it where the lesson is.
	class LearnPanel {
	public:
		// Loads the course in `dir` (learn/lessons.hpp), in the language being shown
		// (ui/i18n); what doesn't load is logged.
		void load(const std::filesystem::path& dir);
		// The course's words in the language now shown, the rest as it was: the lesson
		// being taken stays at its step, its figure as it was left.
		void retranslate();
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
		// The code the reader wrote in each code exercise, by the exercise's id: kept too.
		std::map<std::string, CodeView::Written> code;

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
		// Learn is all page: the course's map, a lesson without a scene, or a step of one
		// with a scene that is a page.
		bool page() const { return !taking() || !m_Course.lessons[m_Lesson].in_lab(m_Step); }
		// A code exercise's picture is being painted.
		bool painting() const { return m_Code.painting(); }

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
		// How a lesson's page fits a window `avail` wide, in columns: the part's index
		// (0 when it doesn't fit), the stage for the step's figure, the column of its
		// words, the gap between them, and the margin left of them all. No stage: one
		// column fits best.
		struct Columns {
			float index = 0.0f, stage = 0.0f, text = 0.0f, gap = 0.0f, margin = 0.0f;
			bool wide() const { return stage > 0.0f; }
		};
		static Columns columns(float avail);

		void draw_contents();
		// The lesson being taken, in one column: its header, then the step (figure,
		// exercise, image and words) scrolling above the way through.
		void draw_lesson();
		// ...or, on a page wide enough, in columns: the part's lessons and this one's
		// steps, the step's figure as big as the page lets it be, and its words.
		void draw_lesson_wide(const Columns& columns);
		// The pieces of both. Those that return false left the lesson: its page is gone.
		void advance();                     // the step's words, coming and going, a frame on
		bool draw_header(bool breadcrumb);  // where it is, its title and its steps as dots
		// The step's figure, its exercise and its image, or its code exercise: `code_h`
		// high, or as high as it needs if that's 0.
		void draw_visual(const lessons::Step& step, float width, float figure_h, float code_h);
		void draw_words(float width);
		bool draw_footer();                 // back, again, on (or the arrow keys)
		bool draw_index();                  // the part's lessons, this one's steps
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

		std::filesystem::path m_Dir; // where the course was loaded from
		lessons::Course m_Course;
		int m_Lesson = -1;
		int m_Step = 0;
		int m_From = 0;            // the step whose page is leaving
		float m_Transition = 1.0f; // from m_From's page (0) to m_Step's (1)
		std::vector<float> m_Dots; // each step's dot, its size eased
		bool m_Reveal = false;     // just begun: bring the page forward
		bool m_ScrollTop = false;  // a step just shown: its words from the top
		FigureView m_Figure;
		CodeView m_Code;
		double m_CodeChanged = -1.0; // when, if it's still to be kept
		int m_Counted = 0;         // the figure's solved exercises already in the progress
		float m_ExerciseH = 0.0f;  // the exercise's box at its tallest: the room kept for it under a big figure
		std::map<std::string, Texture2D> m_Images; // by file
	};

} // namespace editor
