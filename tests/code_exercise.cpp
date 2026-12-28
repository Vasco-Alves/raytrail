// Headless tests for the lessons' code exercises (editor/learn/code_exercise.hpp): the
// file's parser and its errors, what the reader's code can reach, how it's stopped, what
// it's told about its mistakes, its checks and hints, what it's given, the picture and
// the threads that paint it (editor/learn/code_painter.hpp); and code as text
// (editor/ui/code_text.hpp): its words told apart and how far in a line goes.
#include "editor/learn/code_exercise.hpp"
#include "editor/learn/code_painter.hpp"
#include "editor/ui/code_text.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {

	using namespace editor::lessons;
	using State = CodeResult::State;

	int g_failures = 0;

	void check(bool ok, const std::string& what) {
		std::printf("%s %s\n", ok ? "[ok]  " : "[FAIL]", what.c_str());
		if (!ok) ++g_failures;
	}

	bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

	const char* kHalf = R"(-- Half of a number.

--- start
function half(x)
  return nil
end

--- solution
function half(x)
  return x / 2 -- that's all
end

--- picture
function pixel(u, v)
  return half(u), half(v), 0
end
function probe(u, v)
  return "half", half(u), "both", half(u), half(v)
end

--- checks
-- An even number
half(4) --> 2
-- if 8: That's twice
--   as much.
-- if nan: Not a number.
-- else: Half of 4 is 2.

-- Zero
half(0) --> 0
)";

	CodeExercise exercise(const std::string& text) {
		std::string error;
		const auto ex = parse_exercise(text, error);
		if (!ex) {
			check(false, "an exercise of these tests parses: " + error);
			return {};
		}
		return *ex;
	}

	// An exercise with one check: f() gives 1.
	CodeExercise gives_one() {
		return exercise("--- start\nfunction f() end\n--- solution\nfunction f() return 1 end\n--- checks\n-- One\nf() --> 1\n");
	}

	void test_format() {
		std::string error;
		const auto ex = parse_exercise(kHalf, error);
		check(ex.has_value(), "an exercise parses " + error);
		if (!ex) return;
		check(ex->start == "function half(x)\n  return nil\nend" && ex->solution == "function half(x)\n  return x / 2 -- that's all\nend",
			"the start and the solution are their sections' lines, those blank at either end left out");
		check(ex->draws && contains(ex->picture, "function probe"), "the picture's code is its section's");
		check(ex->checks.size() == 2 && ex->checks[0].name == "An even number" && ex->checks[0].call == "half(4)" && ex->checks[0].answer == "2",
			"a check has a name, a call and its answer");
		if (ex->checks.size() == 2) {
			const auto& hints = ex->checks[0].hints;
			check(hints.size() == 3 && hints[0].when == "8" && hints[0].text == "That's twice as much." && hints[2].when.empty() &&
				hints[2].text == "Half of 4 is 2." && ex->checks[1].hints.empty(),
				"its hints, each for an answer or for any other, over as many lines as they take");
		}
		CodeExercise named = *ex;
		named.file = "code/half.lua";
		check(named.id() == "half", "the reader's code is kept under the file's name");

		std::string windows(kHalf);
		for (size_t at = 0; (at = windows.find('\n', at)) != std::string::npos; at += 2) windows.insert(at, 1, '\r');
		const auto crlf = parse_exercise(windows, error);
		check(crlf && crlf->start == ex->start && crlf->checks.size() == 2, "a file with Windows' line ends is the same exercise");

		const std::string start = "--- start\nx = 1\n", solution = "--- solution\nx = 2\n", checks = "--- checks\n-- X\nx --> 2\n";
		const auto play = parse_exercise(start + "--- picture\nfunction pixel() return x end\n", error);
		check(play && !play->has_goal() && play->draws && play->given.empty() && ex->has_goal(),
			"with no solution and no checks it's code to play with " + error);
		const auto more = parse_exercise("--- given\n\n-- Two of them.\ntwo = 2\n\n" + start + solution +
			"--- checks\n-- X\nf({\n  1,  \n  2,\n}) --> 2\n-- else: No.\n\n-- Y\nx --> 2\n", error);
		check(more && more->given == "-- Two of them.\ntwo = 2", "what's given is its section's lines " + error);
		check(more && more->checks.size() == 2 && more->checks[0].call == "f({\n  1,\n  2,\n})" && more->checks[0].answer == "2" &&
			more->checks[0].hints.size() == 1, "a check's call may take several lines");
		const struct {
			std::string text;
			std::vector<const char*> says;
		} mistakes[] = {
			{ solution + checks, { "--- start" } },
			{ start + checks, { "--- solution" } },
			{ start + solution, { "--- checks" } },
			{ start, { "play", "--- picture" } },
			{ start + solution + checks + "--- start\n", { "line 8", "\"start\"", "twice" } },
			{ start + "--- pictures\n" + solution + checks, { "line 3", "\"pictures\"", "picture" } },
			{ "x = 3\n" + start + solution + checks, { "line 1", "comments" } },
			{ start + solution + "--- checks\nx --> 2\n", { "line 6", "no name" } },
			{ start + solution + "--- checks\n-- X\n", { "line 6", "no call" } },
			{ start + solution + "--- checks\n-- X\nx\n", { "line 7", "what it gives", "-->" } },
			{ start + solution + "--- checks\n-- X\nf({\n  1,\n})\n-- else: No.\n", { "line 7", "what it gives", "-->" } },
			{ start + solution + "--- checks\n-- X\nx -->\n", { "line 7", "what it gives" } },
			{ start + solution + "--- checks\n-- X\nx --> 2\nx --> 3\n", { "line 8", "one call" } },
			{ start + solution + "--- checks\n-- X\nx --> 2\n-- Y\n", { "line 8", "hints" } },
			{ start + solution + "--- checks\n-- X\nx --> 2\n-- if 3\n", { "line 8", "hint" } },
			{ start + solution + "--- checks\n-- X\nx --> 2\n-- if 3:\n", { "line 8", "no words" } },
			{ start + solution + "--- checks\n-- X\nx --> 2\n-- else: No.\n-- if 3: Yes.\n", { "line 9", "last" } },
		};
		for (const auto& m : mistakes) {
			std::string e;
			const bool parsed = parse_exercise(m.text, e).has_value();
			bool named_it = !parsed && !e.empty();
			for (const char* part : m.says) named_it = named_it && contains(e, part);
			check(named_it, "a mistake in the file is caught and named: " + e);
		}
	}

	void test_same_code() {
		check(bare_code("local  a = 1 -- one\n\n--[[ two\nlines ]] return a") == bare_code("local a = 1\nreturn a -- uno"),
			"code without its comments and blanks is the same said in other words");
		check(bare_code("return 'a -- b'") != bare_code("return 'a '"), "what looks like a comment in a text isn't one");
		const CodeExercise one = exercise(kHalf);
		std::string other(kHalf);
		const auto change = [&](const char* from, const char* to) {
			std::string text(kHalf);
			text.replace(text.find(from), std::string(from).size(), to);
			return code_differs(one, exercise(text));
		};
		check(change("-- that's all", "-- eso es todo").empty() && change("That's twice", "Es el doble").empty(),
			"another language's copy has other comments and hints");
		check(contains(change("return nil", "return 0"), "start"), "but not another start");
		check(contains(change("x / 2", "x * 0.5"), "solution"), "nor another solution");
		check(contains(change("half(v), 0", "half(v), 1"), "picture"), "nor another picture");
		check(contains(change("--- start", "--- given\ntwo = 2\n--- start"), "given"), "nor something given that the other isn't");
		check(contains(change("half(0) --> 0", "half(0) --> 1"), "Zero"), "nor another check");
		check(contains(change("if 8", "if 7"), "7"), "nor a hint for another answer");
	}

	void test_checks() {
		const CodeExercise ex = exercise(kHalf);
		const CodeRun solved(ex, ex.solution);
		check(solved.solved() && solved.passed() == 2 && !solved.error() && !solved.broken(), "the solution passes every check");
		const CodeRun start(ex, ex.start);
		check(!start.solved() && start.results()[0].state == State::Failed && start.results()[0].given == "nil" &&
			start.results()[0].hint == "Half of 4 is 2.", "the start gives nil, and the hint for any answer");
		const CodeRun twice(ex, "function half(x) return x * 2 end");
		check(twice.passed() == 1 && twice.results()[0].given == "8" && twice.results()[0].hint == "That's twice as much.",
			"a wrong answer gets the hint that's for it");
		const CodeRun nan(ex, "function half(x) return 0 / 0 end");
		check(nan.results()[0].given == "nan" && nan.results()[0].hint == "Not a number.", "nan is an answer a hint can be for");
		check(nan.results()[1].hint.empty(), "a check without hints has nothing more to say");
		const CodeRun close(ex, "function half(x) return x * 0.500001 end");
		check(close.passed() == 2, "an answer is right to four decimals");

		const CodeExercise endless = exercise("--- start\nx = 1\n--- solution\nx = 2\n--- checks\n-- No end\nf() --> inf\n-- if -inf: The other one.\n\n"
			"-- Five\nf() --> 5\n-- if inf: Too much.\n-- else: No.\n");
		const CodeRun huge(endless, "function f() return math.huge end"), seven(endless, "function f() return 7 end");
		check(huge.passed() == 1 && huge.results()[1].hint == "Too much.", "infinity is an answer, right or wrong");
		check(seven.passed() == 0 && seven.results()[0].hint.empty() && seven.results()[1].hint == "No.", "and no number is taken for it");

		const CodeExercise forms = exercise("--- start\nx = 1\n--- solution\nx = 2\n--- checks\n"
			"-- A vector\nv() --> vec3(0, 1.5, -2)\n\n-- Two values\ntwo() --> 1, true\n\n-- Nothing\nnone() --> nil\n\n-- A text\ntext() --> \"yes\"\n");
		const CodeRun right(forms, "function v() return vec3(0, 1, -2) + vec3(0, 0.5, 0) end\nfunction two() return 1, true end\n"
			"function none() end\nfunction text() return 'yes' end");
		check(right.passed() == 4, "an answer may be a vector, several values, none at all or a text");
		const CodeRun wrong(forms, "function v() return 1.5 end\nfunction two() return 1 end\nfunction none() return 0.00001, vec3(1/3) end\n"
			"function text() return v end");
		check(wrong.passed() == 0 && wrong.results()[0].given == "1.5" && wrong.results()[1].given == "1" &&
			wrong.results()[2].given == "1e-05, vec3(0.3333, 0.3333, 0.3333)" && wrong.results()[3].given == "function",
			"what was given is written as Lua would: " + wrong.results()[2].given);

		// A colour comes as the picture takes it.
		const CodeExercise colours = exercise("--- start\nx = 1\n--- solution\nx = 2\n--- picture\n--- checks\n-- Orange\npixel(0, 0) --> vec3(1, 0.5, 0)\n"
			"-- if vec3(0, 0.5, 1): The other way round.\n\n-- Grey\npixel(1, 0) --> 0.5\n");
		check(CodeRun(colours, "function pixel(x, y) if x > 0 then return 0.5 end return 1, 0.5, 0 end").solved() &&
			CodeRun(colours, "function pixel(x, y) if x > 0 then return vec3(0.5) end return vec3(1, 0.5, 0) end").solved(),
			"a colour is the same answer as a vector and as numbers");
		const CodeRun swapped(colours, "function pixel(x, y) return 0, 0.5, 1 end");
		check(swapped.passed() == 0 && swapped.results()[0].given == "0, 0.5, 1" && swapped.results()[0].hint == "The other way round.",
			"and a wrong one finds its hint, written as it was given");
		const CodeRun bare(gives_one(), "function f() return vec3(1) end");
		check(!bare.solved(), "another function's numbers are not a vector");
	}

	// What's given to the reader: code written already, for theirs to call.
	void test_given() {
		const CodeExercise ex = exercise("--- given\nlocal function square(x) return x * x end\nfunction area(w, h) return w * h end\n"
			"function big(v) return square(v.x) + dot(v, v) end\n--- start\nfunction f() end\n--- solution\nfunction f() return area(1, 1) end\n"
			"--- picture\nfunction pixel(u, v) return area(f(), 1) end\n--- checks\n-- One\nf() --> 1\n");
		check(CodeRun(ex, ex.solution).solved(), "the reader's code calls what it's given");
		check(!CodeRun(ex, ex.start).solved(), "and has its own to write");
		check(CodeRun(ex, "function area(w, h) return 3 end\nfunction f() return area(1, 1) - 2 end").solved(), "or writes it again its own way");

		const struct {
			const char* code;
			int line;
			std::vector<const char*> says;
		} mistakes[] = {
			{ "function f()\n  local w\n  return area(2, w)\nend", 3, { "`area` is given in place 2", "`nil`" } },
			{ "function f()\n  local g = area\n  return g()\nend", 3, { "`g` is given in place 1", "`nil`" } },
			{ "function f()\n  return big(3)\nend", 2, { "`big` can't go on with" } },
			{ "function f()\n  return area(2, vec3(1)) + 'a'\nend", 2, { "neither" } },
			{ "function f()\n  return aera(1, 1)\nend", 2, { "no function called `aera`", "`area`" } },
			{ "function f()\n  return square(1)\nend", 2, { "no function called `square`." } },
		};
		for (const auto& m : mistakes) {
			const CodeRun run(ex, m.code);
			const CodeError e = run.error().value_or(CodeError{ -1, "(no error)" });
			bool said = e.line == m.line;
			for (const char* part : m.says) said = said && contains(e.text, part);
			check(said, "a mistake in calling it is the call's: line " + std::to_string(e.line) + ": " + e.text);
		}
		CodeRun nothing(ex, "function f() end");
		float rgb[3];
		check(!nothing.pixel(0.0, 0.0, rgb) && nothing.pixel_error() && nothing.pixel_error()->line == 0 && contains(nothing.pixel_error()->text, "What your code gives"),
			"but not when it's the lesson that calls it");
		const CodeRun round(ex, "function big(v)\n  return 1\nend\nfunction f()\n  while true do area(1, 1) end\nend");
		check(round.error() && round.error()->line == 5 && contains(round.error()->text, "never ends"), "a runaway that calls it is the reader's");

		CodeExercise broken = ex;
		broken.given = "function area(w, h return w * h end";
		const CodeRun bad(broken, ex.solution);
		check(bad.broken() && bad.error() && bad.error()->line == 0 && contains(bad.error()->text, "given:1:"), "how it's written is for the lesson's writer: " +
			(bad.error() ? bad.error()->text : ""));
	}

	// The error of a piece of code whose f() should give 1.
	CodeError error_of(const std::string& code) {
		const CodeRun run(gives_one(), code);
		return run.error().value_or(CodeError{ -1, "(no error)" });
	}

	void test_mistakes() {
		const struct {
			const char* code;
			int line;
			std::vector<const char*> says;
		} mistakes[] = {
			// How it's written.
			{ "function f()\n  if true then\n    return 1\nend", 4, { "`end` is missing", "`function`", "line 1" } },
			{ "function f()\n  return 1\nend\nend", 4, { "one `end` too many" } },
			{ "function f()\n  return (1 + 2\nend", 3, { "`)` is missing", "`(`", "line 2" } },
			{ "function f() return (1 + 2 end", 1, { "`)` is missing before `end`" } },
			{ "function f()\n  if 1 < 2 return 1 end\nend", 2, { "`then` is missing before `return`" } },
			{ "function f()\n  local t = \nend", 3, { "didn't expect `end`" } },
			{ "function f()\n  return 1 +", 2, { "stops halfway" } },
			{ "function f()\n  local x 5\n  return 1\nend", 2, { "didn't expect `5`" } },
			{ "function f()\n  local 2x = 5\nend", 2, { "`2x`", "digit" } },
			{ "function f()\n  return 'one\nend", 2, { "quotes" } },
			{ "function f()\n  local x = 1\n  if x = 1 then return 1 end\nend", 3, { "`==`" } },
			{ "function f()\n  return nil\n  local x = 1\n  return x\nend", 3, { "`return` is the last", "`local`" } },
			{ "function f()\n  if true then\n    return 1\n  return 2\nend", 4, { "`end` is missing before this", "`if` in line 2" } },
			{ "function f()\n  if true then return 1\n  else return 2\n  local x = 1\nend", 4, { "`end` is missing before this", "`if` in line 2" } },
			{ "function f()\n  while true do\n  else\n  end\nend", 3, { "didn't expect `else`" } },
			// Ways of other languages.
			{ "function f()\n  if 1 != 2 then return 1 end\nend", 2, { "`!=` is written `~=`" } },
			{ "function f()\n  if true && true then return 1 end\nend", 2, { "`&&` is written `and`" } },
			{ "function f()\n  if false || true then return 1 end\nend", 2, { "`||` is written `or`" } },
			{ "function f()\n  if !false then return 1 end\nend", 2, { "`!` is written `not`" } },
			{ "function f()\n  local x = 0\n  x += 1\n  return x\nend", 3, { "`x += 1` is written `x = x + 1`" } },
			{ "function f()\n  // one\n  return 1\nend", 2, { "`//` is written `--`" } },
			{ "function f()\n  float x = 1\n  return x\nend", 2, { "`float x` is written `local x`" } },
			{ "function f()\n  if false then\n    return 0\n  else if true then\n    return 1\n  end\nend", 7, { "`else if` is written `elseif`" } },
			{ "function f()\n  return 1 != 2\nend", 2, { "`!=` is written `~=`" } },
			{ "function f()\n  return pow(1, 2)\nend", 2, { "`pow(x, y)` is written `x ^ y`" } },
			// As it runs.
			{ "function f()\n  local x\n  return x + 1\nend", 3, { "`x` has no value", "`nil`" } },
			{ "function f()\n  local disc = 1\n  return dics + 1\nend", 3, { "Nothing here is called `dics`", "`disc`" } },
			{ "function f()\n  return zebra + 1\nend", 2, { "Nothing here is called `zebra`." } },
			{ "function f()\n  return Sqrt(1)\nend", 2, { "no function called `Sqrt`", "`sqrt`" } },
			{ "function f()\n  return normalise(vec3(1))\nend", 2, { "`normalise`", "`normalize`" } },
			{ "function f()\n  print(1)\n  return 1\nend", 2, { "`print`", "mouse" } },
			{ "function f()\n  local x = 2\n  return x(1)\nend", 3, { "`x` isn't a function" } },
			{ "function f()\n  return 2(1 + 1)\nend", 2, { "`*`" } },
			{ "function f()\n  local x = 2\n  return x.y\nend", 3, { "`x` is a number", "`y`" } },
			{ "function f()\n  return sqrt + 1\nend", 2, { "`sqrt` is a function", "`( )`" } },
			{ "function f()\n  local yes = true\n  return yes + 1\nend", 3, { "`yes` is neither" } },
			{ "function f()\n  local a\n  if a < 1 then return 1 end\nend", 3, { "compared", "`nil`" } },
			{ "function f()\n  if vec3(1) < vec3(2) then return 1 end\nend", 2, { "`<` for vectors", "length" } },
			{ "function f()\n  local n\n  return vec3(1) * n\nend", 3, { "One side of the `*`", "`nil`" } },
			{ "function f()\n  return true - vec3(1)\nend", 2, { "One side of the `-`", "neither" } },
			{ "function f()\n  return dot(vec3(1), 2)\nend", 2, { "`dot` needs a vector in place 2" } },
			{ "function f()\n  local n\n  return dot(n, vec3(1))\nend", 3, { "`dot` is given in place 1", "`nil`" } },
			{ "local function half(v)\n  return dot(v, 1)\nend\nfunction f()\n  local x = half(vec3(1))\n  return x\nend", 2, { "`dot` needs a vector in place 2" } },
			{ "function f()\n  return vec3(1, 2)\nend", 2, { "`vec3` is given in place 3", "`nil`" } },
			{ "function f()\n  return sqrt()\nend", 2, { "`sqrt` is given in place 1", "`nil`" } },
			{ "function f()\n  return math.sqrt(nil)\nend", 2, { "`sqrt` is given in place 1", "`nil`" } },
			{ "function f()\n  return vec3(1).w\nend", 2, { "no `w`" } },
			{ "function f()\n  for i = 1, 'a' do end\n  return 1\nend", 2, { "`for`" } },
			{ "function f()\n  error('mine')\nend", 2, { "`mine`" } },
			// What the lesson calls isn't there.
			{ "function g() return 1 end", 0, { "The lesson calls `f`" } },
			{ "local function f() return 1 end", 0, { "`f` is `local`" } },
			{ "local x = nil + 1\nfunction f() return 1 end", 1, { "no value" } },
		};
		for (const auto& m : mistakes) {
			const CodeError e = error_of(m.code);
			bool said = e.line == m.line;
			for (const char* part : m.says) said = said && contains(e.text, part);
			check(said, "line " + std::to_string(e.line) + ": " + e.text + (said ? "" : "   <- " + std::string(m.code)));
		}
	}

	void test_limits() {
		using Clock = std::chrono::steady_clock;
		const struct {
			const char* code;
			int from, to; // the lines it goes round
			const char* says;
			// What fills the memory bit by bit doesn't end either: on a busy machine its time
			// can be up first, and that is as true.
			const char* or_says = nullptr;
		} runaways[] = {
			{ "function f()\n  while true do end\nend", 2, 2, "never ends" },
			{ "function f()\n  local i = 0\n  repeat\n    i = i + 0\n  until i > 1\nend", 4, 5, "never ends" },
			{ "while true do end", 1, 1, "never ends" },
			{ "function f(x)\n  return 1 + f(x)\nend", 2, 2, "calls itself" },
			{ "function f(x)\n  return f(x)\nend", 2, 2, "calls itself" },
			{ "function f()\n  local s = 'a'\n  while true do\n    s = s .. s\n  end\nend", 4, 4, "memory" },
			{ "function f()\n  local t = {}\n  while true do\n    t[#t + 1] = vec3(1)\n  end\nend", 4, 5, "memory", "never ends" },
			{ "function f()\n  local s = { 'aaaaaaaaaaaaaaaa' }\n  while true do\n    for i = 1, 1000 do s[i] = s[1] end\n    s = { table.concat(s) }\n  end\nend", 4, 6, "memory", "never ends" },
			{ "function f()\n  local t = {}\n  while true do table.insert(t, 1, 0) end\nend", 3, 3, "never ends" },
		};
		for (const auto& r : runaways) {
			const auto t0 = Clock::now();
			const CodeRun run(gives_one(), r.code);
			const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
			const CodeError e = run.error().value_or(CodeError{ -1, "(no error)" });
			char took[32];
			std::snprintf(took, sizeof took, " (%.0f ms)", ms);
			const bool said = contains(e.text, r.says) || (r.or_says && contains(e.text, r.or_says));
			check(said && e.line >= r.from && e.line <= r.to && ms < 4000.0,
				"a runaway is stopped: line " + std::to_string(e.line) + ": " + e.text + took);
		}

		// After one that never ends, the rest isn't tried.
		const CodeExercise ex = exercise(kHalf);
		const CodeRun stuck(ex, "function half(x) while true do end end");
		check(stuck.results()[0].state == State::Broken && stuck.results()[1].state == State::Skipped && !stuck.draws(),
			"after a call that never ends the other checks are skipped and nothing is drawn");
		// A lot of work that does end is let be.
		const CodeRun busy(gives_one(), "function f() local n = 0 for i = 1, 200000 do n = n + 1 end return n / 200000 end");
		check(busy.solved(), "a long loop that ends is no runaway");
		// What's thrown away isn't memory kept: 40 MB of texts in all, one after another.
		const CodeRun litter(gives_one(), "function f()\n  local a, b = 'a'\n  for i = 1, 20 do a = a .. a end\n  for i = 1, 40 do b = a .. i end\n  return b and 1\nend");
		check(litter.solved(), "a megabyte thrown away over and over doesn't run out of memory: " + (litter.error() ? litter.error()->text : "solved"));
		CodeRun all(exercise(kHalf), "function half(x)\n  local v = vec3(x)\n  for i = 1, 20 do v = v + vec3(1) end\n  return (v.x - 20) / 2\nend");
		bool drawn = all.solved();
		float rgb[3];
		for (int i = 0; i < 20'000 && drawn; ++i) drawn = all.pixel(0.5, 0.5, rgb);
		check(drawn, "nor does a picture of vectors");
	}

	void test_reach() {
		for (const char* gone : { "io", "os", "load", "loadfile", "dofile", "require", "package", "debug", "pcall", "xpcall", "coroutine",
			"collectgarbage", "setmetatable", "getmetatable", "rawset", "print", "string", "_G" }) {
			const CodeRun run(gives_one(), std::string("function f() return ") + gone + " == nil and 1 end");
			check(run.solved(), std::string("the reader's code has no ") + gone);
		}
		check(CodeRun(gives_one(), "function f() return table.move == nil and 1 end").solved(), "nor table.move, which could go on for ever");
		for (const std::string& name : kCodeNames)
			check(CodeRun(gives_one(), "function f() return " + name + " ~= nil and 1 end").solved(), "it has " + name);

		const struct {
			const char* expression;
			const char* gives;
		} library[] = {
			{ "vec3(1, 2, 3) + vec3(1)", "vec3(2, 3, 4)" },
			{ "2 * vec3(1, 2, 3) - 1", "vec3(1, 3, 5)" },
			{ "vec3(1, 2, 3) * vec3(2, 0, 1)", "vec3(2, 0, 3)" },
			{ "-vec3(1, 2, 3) / 2", "vec3(-0.5, -1, -1.5)" },
			{ "dot(vec3(1, 2, 3), vec3(4, 5, 6))", "32" },
			{ "cross(vec3(1, 0, 0), vec3(0, 1, 0))", "vec3(0, 0, 1)" },
			{ "length(vec3(3, 4, 0))", "5" },
			{ "normalize(vec3(0, 3, 0))", "vec3(0, 1, 0)" },
			{ "reflect(vec3(1, -1, 0), vec3(0, 1, 0))", "vec3(1, 1, 0)" },
			{ "mix(0, 10, 0.25)", "2.5" },
			{ "mix(vec3(0), vec3(1, 2, 4), 0.5)", "vec3(0.5, 1, 2)" },
			{ "clamp(3, 0, 1)", "1" },
			{ "clamp(vec3(-1, 0.5, 2), 0, 1)", "vec3(0, 0.5, 1)" },
			{ "max(0, vec3(-1, 0.5, 2))", "vec3(0, 0.5, 2)" },
			{ "min(3, 1, 2)", "1" },
			{ "abs(vec3(-1, 2, -3))", "vec3(1, 2, 3)" },
			{ "floor(1.9)", "1" },
			{ "sqrt(16)", "4" },
			{ "cos(pi)", "-1" },
			{ "vec3(1, 2, 3) == vec3(1, 2, 3)", "true" },
			{ "vec3(1, 2, 3).y", "2" },
			{ "tostring(vec3(1, 2, 3))", "\"vec3(1, 2, 3)\"" },
		};
		for (const auto& l : library) {
			const CodeRun run(gives_one(), std::string("function f() return ") + l.expression + " end");
			const std::string given = run.results()[0].given;
			check(given == l.gives || (run.solved() && std::string(l.gives) == "1"), std::string(l.expression) + " gives " + l.gives + " (" + given + ")");
		}

		// The lesson's own code goes on with the library's names whatever the reader does to them.
		const CodeExercise ex = exercise("--- start\nx = 1\n--- solution\nx = 2\n--- checks\n-- A length\nlength(vec3(0, 2, 0)) + f() --> 3\n");
		check(CodeRun(ex, "length = 5\nfunction f() return 1 end").solved(), "a name of the library's given a number by mistake is still the library's to the checks");
		check(CodeRun(ex, "function length(v) return v.y + 1 end\nfunction f() return 0 end").solved(), "a function the reader writes in its place is the one they use");
	}

	void test_picture() {
		const CodeExercise ex = exercise(kHalf);
		float rgb[3] = {};
		CodeRun run(ex, ex.solution);
		check(run.draws() && run.pixel(1.0, 0.5, rgb) && std::abs(rgb[0] - 0.5f) < 1e-6f && std::abs(rgb[1] - 0.25f) < 1e-6f && rgb[2] == 0.0f,
			"the picture is drawn with the reader's code");
		check(run.pixel(6.0, -4.0, rgb) && rgb[0] == 1.0f && rgb[1] == 0.0f, "a colour stays between 0 and 1");
		const CodeRun::Probe probe = run.probe(1.0, 0.5);
		check(!probe.error && probe.answers.size() == 2 && probe.answers[0].name == "half" && probe.answers[0].value == "0.5" &&
			probe.answers[1].name == "both" && probe.answers[1].value == "0.5, 0.25", "the mouse on it tells the names and values the exercise gives");
		check(run.pixel(1.0, 0.5, rgb) && std::abs(rgb[0] - 0.5f) < 1e-6f, "and the picture goes on after it");

		CodeRun start(ex, ex.start);
		check(!start.pixel(0.0, 0.0, rgb) && start.pixel_error() && contains(start.pixel_error()->text, "`nil, nil, 0`"),
			"what isn't a colour is said: " + (start.pixel_error() ? start.pixel_error()->text : ""));
		CodeRun half_wrong(ex, "function half(x)\n  local y\n  if x < 0 then return y + 1 end\n  return x\nend");
		check(half_wrong.solved() == false && half_wrong.pixel(0.5, 0.5, rgb) && !half_wrong.pixel(-0.5, 0.5, rgb) && half_wrong.pixel(0.25, 0.5, rgb) &&
			half_wrong.pixel_error() && half_wrong.pixel_error()->line == 3, "a pixel its code stops at is no reason not to draw the others");
		const CodeRun::Probe broken = half_wrong.probe(-0.5, 0.5);
		check(broken.error && broken.error->line == 3 && contains(broken.error->text, "`y`"), "the mouse on it says why");

		// With nothing in its section, the picture is the reader's.
		const CodeExercise own = exercise("--- start\nfunction pixel(u, v) end\n--- solution\nfunction pixel(u, v) return u end\n--- picture\n--- checks\n-- The middle\npixel(0, 0) --> 0\n");
		CodeRun grey(own, own.solution);
		check(grey.draws() && grey.pixel(0.25, 0.0, rgb) && rgb[0] == 0.25f && rgb[2] == 0.25f, "a pixel function of the reader's draws it; a number alone is a grey");
		const CodeRun::Probe there = grey.probe(0.25, 0.0);
		check(there.answers.size() == 1 && there.answers[0].name == "pixel(0.25, 0)" && there.answers[0].value == "0.25", "and the mouse tells what it gives");
		check(!CodeRun(own, "x = 1").draws(), "without one there's no picture");
		check(!CodeRun(gives_one(), "function f() return 1 end\nfunction pixel() return 1 end").draws(), "an exercise without a picture draws none");

		// A picture's worth of pixels, and one that turns out never to end.
		CodeRun late(ex, "function half(x)\n  while x > 5 do end\n  return x / 2\nend");
		check(late.solved() && late.pixel(1.0, 1.0, rgb) && !late.pixel(6.0, 1.0, rgb) && !late.draws() && late.pixel_error() &&
			late.pixel_error()->line == 2, "a pixel that never ends stops the picture, and says where");
	}

	// Lets a picture be painted to its end. False if it takes too long.
	bool finish(CodePainter& painter, double most = 20.0) {
		const auto t0 = std::chrono::steady_clock::now();
		while (painter.painting()) {
			if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > most) return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		painter.update();
		return true;
	}

	// The pixels of `painter`'s picture that aren't what the code gives there.
	int wrong_pixels(const CodePainter& painter, const CodeExercise& ex, const std::string& code, int columns, int rows) {
		if (painter.picture().size() != static_cast<size_t>(columns * rows)) return columns * rows;
		CodeRun run(ex, code);
		int wrong = 0;
		for (int i = 0; i < columns * rows; ++i) {
			const auto [u, v] = CodePainter::place(i % columns, i / columns, columns, rows);
			float rgb[3];
			if (!run.pixel(u, v, rgb)) continue;
			std::uint32_t colour = 0xFF000000u;
			for (int c = 0; c < 3; ++c) colour |= static_cast<std::uint32_t>(rgb[c] * 255.0f + 0.5f) << (8 * c);
			if (painter.picture()[static_cast<size_t>(i)] != colour) ++wrong;
		}
		return wrong;
	}

	void test_painter() {
		const auto [left, top] = CodePainter::place(0, 0, 160, 90);
		const auto [right, bottom] = CodePainter::place(159, 89, 160, 90);
		check(std::abs(left + right) < 1e-9 && std::abs(top + bottom) < 1e-9 && std::abs(top - 89.0 / 90.0) < 1e-9 && std::abs(right - 159.0 / 90.0) < 1e-9,
			"a pixel's place is its middle: v from -1 to 1, and u as far as the picture is wide");

		const CodeExercise ex = exercise("--- start\nfunction pixel(u, v) return (u + 2) / 4, (v + 1) / 2, 0.5 end\n--- picture\n");
		for (const auto& [columns, rows] : { std::pair(160, 90), std::pair(163, 91), std::pair(7, 5), std::pair(1, 1) }) {
			CodePainter painter;
			painter.start(ex, ex.start, columns, rows);
			const bool finished = finish(painter);
			check(finished && wrong_pixels(painter, ex, ex.start, columns, rows) == 0 && painter.without() < 0 && painter.seconds() > 0.0f,
				"a picture of " + std::to_string(columns) + " by " + std::to_string(rows) + " is the code's, pixel by pixel");
		}

		// While it's painted there's a rough one, and what hasn't changed keeps its detail.
		CodePainter painter;
		const std::string stripes = "function pixel(u, v) return floor(u * 40) % 2 end";
		const std::string half = "function pixel(u, v) if u > 0 then return v > 0.99 and 1 or 0.5 end return floor(u * 40) % 2 end";
		const std::string slow = "function pixel(u, v)\n  for i = 1, 3000 do end\n  if u > 0 then return 0.5 end\n  return floor(u * 40) % 2\nend";
		painter.start(ex, stripes, 320, 180);
		finish(painter);
		const std::vector<std::uint32_t> before = painter.picture();
		painter.start(ex, slow, 320, 180);
		check(painter.picture() == before, "the picture before stays until there's something of the new one");
		// (Columns 153 to 161 are a block with some of each half.)
		int changed = 0, kept = 0;
		while (painter.painting() && changed < 158 * 180) {
			std::this_thread::sleep_for(std::chrono::microseconds(200));
			if (!painter.update()) continue;
			changed = kept = 0;
			for (int i = 0; i < 320 * 180; ++i) {
				const std::uint32_t colour = painter.picture()[static_cast<size_t>(i)];
				if (i % 320 >= 162) changed += colour == 0xFF808080u;
				else if (i % 320 < 153) kept += colour == before[static_cast<size_t>(i)];
			}
		}
		check(changed == 158 * 180 && kept == 153 * 180, "a rough picture comes first, with " + std::to_string(changed) +
			" pixels of 28440 as they'll be, and " + std::to_string(kept) + " of 27540 that don't change as they were");
		// Another in its place at once, whatever it was doing.
		painter.start(ex, half, 320, 180);
		check(finish(painter) && wrong_pixels(painter, ex, half, 320, 180) == 0, "another picture takes the place of one half painted");
		painter.start(ex, slow, 160, 90);
		check(painter.update() && painter.columns() == 160 && painter.rows() == 90 && painter.picture().size() == 160 * 90 && painter.picture()[90 * 80 + 120] != 0,
			"at another size there's the one before from the first moment");
		for (int i = 0; i < 30; ++i) painter.start(ex, i % 2 ? slow : stripes, 100 + i, 60);
		painter.start(ex, stripes, 200, 100);
		check(finish(painter) && wrong_pixels(painter, ex, stripes, 200, 100) == 0, "thirty begun and left don't get in its way");
		painter.clear();
		check(painter.picture().empty() && !painter.painting() && !painter.update(), "and cleared there's nothing");

		// Where the code gives no colour.
		painter.start(ex, "function pixel(u, v)\n  if u > 1 then return u + nil end\n  return 0.5\nend", 160, 90);
		const bool all = finish(painter);
		check(all && painter.without() >= 0 && painter.without() % 160 >= 125 && std::count(painter.picture().begin(), painter.picture().end(), 0xFF808080u) == 125 * 90,
			"pixels without a colour are told, and the others painted");
		painter.start(ex, "function pixel(u, v)\n  while u > 1 do end\n  return 0.5\nend", 160, 90);
		check(finish(painter) && painter.without() % 160 >= 125 && painter.seconds() == 0.0f, "one that never ends stops the picture");
		// Its last threads are still going round when it's told to leave it all.
		const auto t0 = std::chrono::steady_clock::now();
		{
			CodePainter leaving;
			leaving.start(ex, "function pixel(u, v)\n  while true do end\nend", 160, 90);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		char took[40];
		std::snprintf(took, sizeof took, " (%.0f ms)", ms);
		check(ms < 1000.0, std::string("a painter goes at once, even from one that never ends") + took);

		// A run told to stop says nothing in words: those are the editor's thread's.
		std::atomic<bool> stop{ false };
		CodeRun quiet(ex, "function pixel(u, v)\n  return v + nil\nend", &stop);
		float rgb[3];
		check(!quiet.pixel(0.0, 0.0, rgb) && quiet.draws() && quiet.pixel_error() && quiet.pixel_error()->line == 2 && quiet.pixel_error()->text.empty(),
			"off the editor's thread a mistake is only its line");
		stop = true;
		CodeRun stopped(ex, "for i = 1, 100000 do end\nfunction pixel(u, v) return 1 end", &stop);
		check(!stopped.draws(), "and one told to stop does");
	}

	// GLSL's words told apart, to be read in a lesson.
	void test_glsl() {
		using editor::ui::CodeLanguage;
		using Kind = editor::ui::CodeToken::Kind;
		const auto told = [](const std::string& code) {
			std::string out;
			for (const auto& t : editor::ui::code_tokens(code, CodeLanguage::Glsl)) {
				constexpr char kLetters[] = { 'k', 'n', 'c', '0', 's', '-', '+' }; // keyword, name, call, number, string, comment, sign
				out += (out.empty() ? "" : " ") + code.substr(t.from, t.to - t.from) + "'" + kLetters[static_cast<int>(t.kind)];
			}
			return out;
		};
		const std::string line = told("vec3 c = vec3(1.0) * length(p.xy); // a colour");
		check(line == "vec3'k c'n ='+ vec3'c ('+ 1.0'0 )'+ *'+ length'c ('+ p'n .'+ xy'n )'+ ;'+ // a colour'-", "GLSL's words: " + line);
		const std::string more = told("#version 430\nif (i++ >= 2u && !on) x -= .5; /* all\nof it */ return;");
		check(more == "#version'k 430'0 if'k ('+ i'n ++'+ >='+ 2u'0 &&'+ !'+ on'n )'+ x'n -='+ .5'0 ;'+ /* all\nof it */'- return'k ;'+", "and more of them: " + more);
		check(told("a /* open") == "a'n /* open'-" && told("x = \"").size() > 0 && told("#").size() > 0, "code that isn't finished is told apart too");
		check(bare_code("float x=1.0; // one", CodeLanguage::Glsl) == bare_code("float  x = 1.0;", CodeLanguage::Glsl) &&
			bare_code("x = 1.0;", CodeLanguage::Glsl) != bare_code("x = 2.0;", CodeLanguage::Glsl), "the same GLSL with other comments is the same");
	}

	void test_text() {
		using editor::ui::CodeToken;
		using Kind = CodeToken::Kind;
		const std::string code = "local n = sqrt (x2) -- nota\nreturn n ~= 0x1F, 1.5e-3, 'it\\'s', [[two\nlines]], a..b\n--[==[ long\n]] ]==] end";
		std::string words;
		std::vector<Kind> kinds;
		for (const CodeToken& t : editor::ui::lua_tokens(code)) {
			words += (words.empty() ? "" : "|") + code.substr(t.from, t.to - t.from);
			kinds.push_back(t.kind);
		}
		check(words == "local|n|=|sqrt|(|x2|)|-- nota|return|n|~=|0x1F|,|1.5e-3|,|'it\\'s'|,|[[two\nlines]]|,|a|..|b|--[==[ long\n]] ]==]|end",
			"code is told apart into its words");
		check(kinds.size() == 24 && kinds[0] == Kind::Keyword && kinds[1] == Kind::Name && kinds[3] == Kind::Call && kinds[7] == Kind::Comment &&
			kinds[11] == Kind::Number && kinds[13] == Kind::Number && kinds[15] == Kind::String && kinds[17] == Kind::String &&
			kinds[22] == Kind::Comment && kinds[23] == Kind::Keyword, "each of its kind");
		for (const char* half : { "local s = 'abc", "x = [[never closed\nand on", "--[[ nor this", "a = \xC3\xB1\xC3\xA1 + 1", "\\", "'", "[=", "1.", "0x" }) {
			const auto tokens = editor::ui::lua_tokens(half);
			bool fine = !tokens.empty();
			int at = 0;
			for (const CodeToken& t : tokens) {
				fine = fine && t.from >= at && t.to > t.from && t.to <= static_cast<int>(std::string(half).size());
				at = t.to;
			}
			check(fine, std::string("code half typed has its words too: ") + half);
		}

		const struct {
			const char* code;
			int after;
		} indents[] = {
			{ "", 0 },
			{ "function f(x)", 2 },
			{ "  if x then", 4 },
			{ "  if x then return end", 2 },
			{ "  else", 4 },
			{ "  elseif y then", 4 },
			{ "  for i = 1, 3 do -- again", 4 },
			{ "  repeat", 4 },
			{ "  until x", 2 },
			{ "  end", 2 },
			{ "    ", 4 },
			{ "  local t = {", 4 },
			{ "  }", 2 },
			{ "  foo(function()", 4 },
			{ "  end)", 2 },
			{ "  -- then", 2 },
			{ "  x = 'do'", 2 },
		};
		for (const auto& i : indents) {
			const std::string text = std::string("local a = 1\n") + i.code;
			const int got = editor::ui::indent_after(text, static_cast<int>(text.size()));
			check(got == i.after, "after \"" + std::string(i.code) + "\" a line goes " + std::to_string(i.after) + " in (" + std::to_string(got) + ")");
		}

		const std::string block = "function f(x)\n  if x\n    and y then\n      z = 1\n      else\n      z = 2\n      end\n  for i = 1, 2 do\n    w = { 1,\n    }\n    end\nend\nend";
		const auto closing = [&](int line) {
			size_t at = 0;
			for (int i = 1; i < line; ++i) at = block.find('\n', at) + 1;
			return editor::ui::closing_indent(block, static_cast<int>(at));
		};
		check(closing(5) == 2 && closing(7) == 2 && closing(10) == 4 && closing(11) == 2 && closing(12) == 0,
			"what closes a block goes where the block starts");
		check(closing(4) == -1 && closing(13) == -1, "a line that closes nothing, or has nothing to close, stays where it is");
	}

} // namespace

int main() {
	test_format();
	test_same_code();
	test_checks();
	test_given();
	test_mistakes();
	test_limits();
	test_reach();
	test_picture();
	test_painter();
	test_glsl();
	test_text();
	std::printf("\n%s (%d failed)\n", g_failures == 0 ? "code_exercise: all passed" : "code_exercise: FAILED", g_failures);
	return g_failures == 0 ? 0 : 1;
}
