#pragma once

#include "editor/learn/code_exercise.hpp"
#include "editor/learn/code_painter.hpp"

#include <imgui.h>

#include <memory>
#include <string>

namespace editor {

	// A code exercise on its page: the picture the reader's code draws, its checks, the
	// box to write it in and the task; or, with nothing to solve, the picture and the code.
	// The code runs as it's typed: its checks at once, and the picture on threads of its
	// own, so that the page never waits for it. While what's typed can't run yet (half a
	// line), what ran last stays; what's wrong is said when the typing stops.
	class CodeView {
	public:
		CodeView();
		~CodeView();

		// What the reader wrote in an exercise ("" for the code it starts with), and
		// whether it ever passed all its checks. The editor keeps it with the progress.
		struct Written {
			std::string code;
			bool solved = false;
		};
		// What a frame of it changed.
		struct Changed {
			bool code = false;   // Written::code
			bool solved = false; // solved now for the first time
		};

		// The exercise at the cursor (which moves below it), `width` wide and `height`
		// high, or as high as it needs if that's 0. `task` is the step's, in rich text.
		Changed draw(const lessons::CodeExercise& exercise, const std::string& task, Written& mine, float width, float height);

		// A lesson begins: what was shown of the last one goes.
		void reset();

		// The picture isn't all there yet, and it's on the page.
		bool painting() const { return m_Painter.painting() && ImGui::GetFrameCount() <= m_DrawnAt + 1; }

	private:
		using Run = lessons::CodeRun;

		// The code in the box: the reader's, or the solution being shown.
		const std::string& code(const lessons::CodeExercise& exercise) const { return m_Solution ? exercise.solution : m_Text; }
		// Runs the code when it has changed.
		void run(const lessons::CodeExercise& exercise);
		// Takes the picture as far as it's painted, and why it lacks any of it.
		void take_picture();

		void draw_picture(ImVec2 size);
		void draw_checks(const lessons::CodeExercise& exercise, float width);
		void draw_code(const lessons::CodeExercise& exercise, float width, float height);
		void draw_notes(float width, float height); // under the code: what stops it, or the picture's cost
		void draw_summary(float width, float most); // Lua in ten lines, `most` high at most
		void draw_given(const lessons::CodeExercise& exercise, float width, float most); // what's written already
		void draw_task(const std::string& task, const Written& mine, float width);
		void draw_play(float width); // in the task's place, when there's nothing to solve
		void again(); // the code it starts with, or the reader's again after that
		const char* again_label() const;

		std::string m_Id;       // the exercise on the page
		std::string m_Language; // and the language it's in
		std::string m_Start;    // the code it starts with, as it was shown
		std::string m_Text;     // the reader's code
		std::string m_Before;   // ...and as it was before starting again
		bool m_Solution = false; // the solution is in the box, to look at

		std::unique_ptr<Run> m_Run;     // what the page shows
		std::unique_ptr<Run> m_Waiting; // the code as it is now, when it can't run
		std::string m_Ran;     // the code of the last run, either of them
		std::string m_Drawn;   // the code of the picture, with nothing but its words
		double m_Typed = 0.0;  // when it last changed

		lessons::CodePainter m_Painter;
		ImTextureData* m_Picture = nullptr;
		int m_Columns = 0, m_Rows = 0; // its pixels in use
		int m_Zoom = 1;                // the screen's for each of them
		int m_DrawnAt = -1;            // the frame it was last on the page
		float m_Seconds = 0.0f;        // the last one finished took

		// What's open under the code.
		enum class Panel { None, Summary, Given } m_Panel = Panel::None;
		float m_SummaryH = 0.0f, m_TaskH = 0.0f; // that box and the task's, as high as they were
	};

} // namespace editor
