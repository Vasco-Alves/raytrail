#pragma once

#include "editor/core/lessons.hpp"

#include <filesystem>
#include <functional>
#include <vector>

namespace editor {

	// The Learn panel: the lessons (core/lessons.hpp), and the one being taken a
	// step at a time: what the step says, what to try, and the way through the
	// steps. The panel only shows them; the editor runs the lesson (its scene,
	// each step's setup) when the panel asks, and tells it where the lesson is.
	class LearnPanel {
	public:
		// Loads the lessons in `dir`; each one that doesn't load is logged.
		void load(const std::filesystem::path& dir);
		const std::vector<lessons::Lesson>& lessons() const { return m_Lessons; }

		// What the panel asks of the editor: start a lesson (which may wait for the
		// unsaved-changes question), go to a step of the lesson being taken, end it.
		std::function<void(int lesson)> on_start;
		std::function<void(int step)> on_step;
		std::function<void()> on_end;

		// The editor started `lesson`, on its first step; or it ended.
		void begin(int lesson);
		void end();
		bool taking() const { return m_Lesson >= 0; }
		int lesson() const { return m_Lesson; }
		int step() const { return m_Step; }

		void on_imgui_render(bool& open);

	private:
		void draw_list();
		void draw_lesson();
		// The steps as dots, the current one lit: a click goes to that step.
		void draw_dots(int count);
		void go(int step);

		std::vector<lessons::Lesson> m_Lessons;
		int m_Lesson = -1;
		int m_Step = 0;
		bool m_Reveal = false;    // just begun: bring the panel forward
		bool m_ScrollTop = false; // a step just shown: its text from the top
	};

} // namespace editor
