#pragma once

// A lesson's code exercise: a few lines of Lua for the reader to write, the picture
// they draw and the checks that say whether they do what they should. A step names
// its exercise ("code": "code/nearest_hit.lua", see lessons.hpp), a file of its own
// in assets/lessons/code, all Lua, in sections:
//
//   -- What the exercise is, for whoever opens the file.
//
//   --- given
//   -- What the reader's code can call without writing it.
//   function twice(x) return 2 * x end
//
//   --- start
//   -- The code the reader starts from.
//   function half(x)
//     return nil
//   end
//
//   --- solution
//   function half(x)
//     return x / 2
//   end
//
//   --- picture
//   function pixel(u, v)
//     return half(u), half(v), 0
//   end
//   function probe(u, v)
//     return "half", half(u)
//   end
//
//   --- checks
//   -- An even number
//   half(4) --> 2
//   -- if 8: That's twice as much.
//   -- else: Half of 4 is 2.
//
//   -- Zero
//   half(0) --> 0
//
// What's given is optional: the functions of earlier exercises, most of the time. It
// runs before the reader's code, which calls it as its own, and the page shows it when
// asked. A mistake in a call to it is told of the call, not of the code in it.
//
// The picture is optional too. It runs after the reader's code and draws with it:
// pixel(u, v) gives the colour of a point of the picture, v from -1 (bottom) to 1
// (top) and u as far to each side as the picture is wide, as a vector or as three
// numbers, from 0 to 1. With nothing in the section, pixel is the reader's to write.
// probe(u, v), optional too, gives what to show with the mouse there: a name and its
// value, and another, as many as it takes.
//
// A check is a few lines together, blank ones between checks: its name in a comment,
// the call (over as many lines as it takes) and what it should give, then what to tell
// the reader when it gives something else: "if" for one wrong answer in particular (nan
// is one), "else" for any other. A comment that goes on in the next line is the same
// one. A check of pixel takes a colour as the picture does, a vector or three numbers.
//
// With no solution and no checks there's nothing to solve: it's code to play with, for
// the reader to change and see what it draws.
//
// Its words are all in comments, so another language's copy, in the folder named for
// it (es/code/half.lua), is the same code with other comments and hints: the lessons
// test checks that it is.
//
// The reader's code has vec3 and what GLSL has for vectors and numbers (kCodeCalls
// lists it all), math and table; nothing that reads files, waits or hides an error.
// It runs in a Lua state of its own, stopped if a call takes too many steps, calls
// itself without end or asks for too much memory: a mistake never holds the editor.

#include <filesystem>
#include "editor/ui/code_text.hpp"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor::lessons {

	// A check: a call, and the answer it should give.
	struct CodeCheck {
		std::string name;   // what it tries, in a few words
		std::string call;   // the Lua it runs
		std::string answer; // what that should give, Lua too
		struct Hint {
			std::string when; // the wrong answer it's for; "" for any other
			std::string text;
		};
		std::vector<Hint> hints;
	};

	struct CodeExercise {
		std::string file;     // as the step names it: "code/nearest_hit.lua"
		std::string given;    // code the reader's can call, written already ("": none)
		std::string start;    // the code the reader starts from
		std::string solution; // one way to do it ("" for code to play with)
		bool draws = false;   // it has a picture
		std::string picture;  // the code that draws it, over the reader's
		std::vector<CodeCheck> checks; // none for code to play with

		// There's something to solve in it.
		bool has_goal() const { return !checks.empty(); }

		// What the progress keeps the reader's code under: "nearest_hit".
		std::string id() const;
	};

	// An exercise file's text; nothing if it's wrong, and why.
	std::optional<CodeExercise> parse_exercise(const std::string& text, std::string& error);
	// The same from a file.
	std::optional<CodeExercise> load_exercise(const std::filesystem::path& path, std::string& error);
	// What makes `other` more than `one` in other words ("" if nothing does): their code,
	// their checks and the answers the hints are for have to be the same.
	std::string code_differs(const CodeExercise& one, const CodeExercise& other);
	// Code without its comments and with one space for each blank stretch: the same for two
	// versions that do the same but say it with other words.
	std::string bare_code(const std::string& code, ui::CodeLanguage language = ui::CodeLanguage::Lua);

	// What a lesson's code has besides Lua's own words, as it's written: "dot(a, b)", "pi"...
	extern const std::vector<std::string> kCodeCalls;
	// ...and their names alone: "dot".
	extern const std::vector<std::string> kCodeNames;

	// What stopped the reader's code: in their language, for someone new to Lua.
	struct CodeError {
		int line = 0;     // of the reader's code; 0 when it isn't in it
		std::string text; // rich text (ui/rich_text.hpp)
	};

	// How a check went.
	struct CodeResult {
		enum class State {
			Passed,
			Failed,  // it gave something else
			Broken,  // an error stopped it
			Skipped, // not run: the code never ended in one before
		};
		State state = State::Skipped;
		std::string given; // what the call gave, written as Lua would ("vec3(0, 1, 0)")
		std::string hint;  // the exercise's words for that answer, if it has any
		CodeError error;   // what stopped it, if Broken
	};

	// The reader's code, run: its checks, and the picture a pixel at a time.
	class CodeRun {
	public:
		// Runs what `exercise` gives, `code`, and its checks on it. With `stop` it's for the
		// picture alone, on any thread: it makes no checks, doesn't put into words what goes
		// wrong (that's in the editor's language, and so on its thread), and is stopped as
		// if it never ended once `stop` is true.
		CodeRun(const CodeExercise& exercise, const std::string& code, const std::atomic<bool>* stop = nullptr);
		~CodeRun();
		CodeRun(const CodeRun&) = delete;
		CodeRun& operator=(const CodeRun&) = delete;

		// What is wrong with the code: it doesn't read as Lua, it stops as it is run or in
		// a check, or it never ends.
		const std::optional<CodeError>& error() const { return m_Error; }
		// It didn't even run: there are no checks, and nothing to draw.
		bool broken() const { return m_Broken; }
		const std::vector<CodeResult>& results() const { return m_Results; }
		int passed() const;
		bool solved() const { return !m_Results.empty() && passed() == static_cast<int>(m_Results.size()); }

		// There is a picture to draw with it.
		bool draws() const;
		// The colour at (u, v), from 0 to 1 each; false if the code stops there or gives no
		// colour, and why in pixel_error(). After one that never ends, draws() is false.
		bool pixel(double u, double v, float rgb[3]);
		const std::optional<CodeError>& pixel_error() const { return m_PixelError; }

		// What the code answers at (u, v), for the mouse there: names and values, or what
		// stops it.
		struct Answer {
			std::string name, value;
		};
		struct Probe {
			std::vector<Answer> answers;
			std::optional<CodeError> error;
		};
		Probe probe(double u, double v);

		// The most a call may do: past any of these it's stopped.
		static constexpr long kSteps = 5'000'000;      // of Lua's machine: about 20 ms
		static constexpr long kPlaySteps = 30'000'000; // of code to play with: its first pixel can draw a whole image for the rest
		static constexpr int kMilliseconds = 500; // when its steps are slow ones
		static constexpr int kDepth = 10'000;     // calls in calls
		static constexpr size_t kMemory = 32u << 20;

	private:
		struct State;
		CodeError explained() const; // the last error
		std::unique_ptr<State> m_State;
		std::string m_Code, m_Given;
		std::optional<CodeError> m_Error, m_PixelError;
		std::vector<CodeResult> m_Results;
		bool m_Broken = false;
	};

} // namespace editor::lessons
