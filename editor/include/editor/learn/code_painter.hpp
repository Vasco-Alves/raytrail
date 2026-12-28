#pragma once

#include "editor/learn/code_exercise.hpp"

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace editor::lessons {

	// The picture an exercise's code draws, painted off the editor's thread. A few threads
	// share its pixels, as they can because none needs another's answer, each with the code
	// in a Lua of its own. It comes rough first, the middle pixel of each block of 9 by 9,
	// then that of each block of 3 by 3, and then the rest.
	class CodePainter {
	public:
		CodePainter() = default;
		~CodePainter();
		CodePainter(const CodePainter&) = delete;
		CodePainter& operator=(const CodePainter&) = delete;

		// Begins a picture, the one `code` draws in `exercise`, `columns` by `rows` pixels.
		// The one before stops being painted, and stays where this one isn't yet (at this
		// one's size).
		void start(const CodeExercise& exercise, const std::string& code, int columns, int rows);
		// Paints no more, and forgets what there was.
		void clear();

		// Brings picture() up to what's painted. False if that's nothing new.
		bool update();
		// RGBA, row by row from the top. Where a pixel isn't painted yet there's the middle
		// one of its block (or, if that's as it was, what was there); 0 where there's nothing.
		const std::vector<std::uint32_t>& picture() const { return m_Picture; }
		int columns() const { return m_Columns; }
		int rows() const { return m_Rows; }

		// There's more of it to come.
		bool painting() const;
		// How long it took, once it's finished (0 until then).
		float seconds() const;
		// A pixel where the code gives no colour (its number, row by row; -1: none so far).
		// After one where it never ends, no more are painted.
		int without() const;

		// Where a pixel is, as the code is told it: v from -1 at the bottom to 1 at the top,
		// and u as many units across as the picture is wide.
		static std::pair<double, double> place(int x, int y, int columns, int rows);

	private:
		struct Job;
		void work(); // a thread's: one picture after another
		static void paint(Job& job);

		std::shared_ptr<Job> m_Job; // the last picture begun
		std::vector<std::uint32_t> m_Picture, m_Before; // and the one before it
		int m_Columns = 0, m_Rows = 0;
		int m_Seen = 0; // how much of it update() has seen: -1, not even its size

		std::vector<std::thread> m_Threads; // from the first picture on
		std::mutex m_Mutex;                 // over m_Job and these, as the threads read them
		std::condition_variable m_Wake;
		int m_Begun = 0; // pictures
		bool m_Quit = false;
	};

} // namespace editor::lessons
