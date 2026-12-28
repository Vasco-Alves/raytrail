#include "editor/learn/code_exercise.hpp"
#include "editor/ui/code_text.hpp"
#include "editor/ui/i18n.hpp"

#include <lua.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string_view>
#include <utility>

// Lua's own insides, for keep_callers() and nothing else.
extern "C" {
#include <lobject.h>
#include <lopcodes.h>
}

namespace editor::lessons {

	// =====================================================================
	// THE FILE
	// =====================================================================

	namespace {

		struct FileError {
			std::string message;
		};

		[[noreturn]] void fail(const std::string& what) { throw FileError{ what }; }
		[[noreturn]] void fail(int line, const std::string& what) { fail("line " + std::to_string(line) + ": " + what); }

		std::string trim(const std::string& s) {
			const size_t a = s.find_first_not_of(" \t");
			return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t") - a + 1);
		}

		struct Line {
			int number = 0;
			std::string text;
		};
		using Lines = std::vector<Line>;

		// The lines as they are, those blank at either end left out.
		std::string joined(const Lines& lines) {
			size_t from = 0, to = lines.size();
			while (from < to && trim(lines[from].text).empty()) ++from;
			while (to > from && trim(lines[to - 1].text).empty()) --to;
			std::string text;
			for (size_t i = from; i < to; ++i) text += (i > from ? "\n" : "") + lines[i].text;
			return text;
		}

		// A comment line's words; nothing if it isn't one.
		std::optional<std::string> comment(const std::string& line) {
			const std::string t = trim(line);
			return t.starts_with("--") ? std::optional(trim(t.substr(2))) : std::nullopt;
		}

		CodeCheck get_check(const Lines& lines) {
			CodeCheck check;
			std::string* last = &check.name; // what a comment that goes on goes on with
			int call_line = 0; // where its call starts
			for (const Line& line : lines) {
				const auto words = comment(line.text);
				if (!words) {
					if (!check.answer.empty()) fail(line.number, "a check has one call: a blank line comes before the next check");
					const size_t arrow = line.text.find("-->");
					const std::string part = line.text.substr(0, arrow);
					if (check.call.empty()) {
						call_line = line.number;
						check.call = trim(part);
					} else {
						check.call += "\n" + part.substr(0, part.find_last_not_of(" \t") + 1);
					}
					if (arrow == std::string::npos) continue; // the call goes on
					check.answer = trim(line.text.substr(arrow + 3));
					if (check.call.empty() || check.answer.empty()) fail(line.number, "a check has a call and what it gives: half(4) --> 2");
					last = nullptr;
				} else if (check.call.empty()) {
					*last += (last->empty() ? "" : " ") + *words;
				} else if (check.answer.empty()) {
					break; // its call isn't finished
				} else if (const bool when = words->starts_with("if "); when || words->starts_with("else:")) {
					const size_t colon = words->find(':');
					if (colon == std::string::npos) fail(line.number, "a hint is \"if 8: That's twice as much.\" or \"else: Half of 4 is 2.\"");
					if (!check.hints.empty() && check.hints.back().when.empty()) fail(line.number, "\"else\" is a check's last hint");
					CodeCheck::Hint hint{ when ? trim(words->substr(3, colon - 3)) : "", trim(words->substr(colon + 1)) };
					if (when && hint.when.empty()) fail(line.number, "\"if\" has no answer it's for");
					if (hint.text.empty()) fail(line.number, "the hint has no words");
					check.hints.push_back(std::move(hint));
					last = &check.hints.back().text;
				} else {
					if (!last) fail(line.number, "after a check's call come its hints: \"if 8: ...\" or \"else: ...\"");
					*last += " " + *words;
				}
			}
			if (check.call.empty()) fail(lines.front().number, "a check has no call: half(4) --> 2");
			if (check.answer.empty()) fail(call_line, "a check's call says what it gives: half(4) --> 2");
			if (check.name.empty()) fail(lines.front().number, "a check has no name: a comment over its call");
			return check;
		}

	} // namespace

	std::string CodeExercise::id() const { return std::filesystem::path(file).stem().string(); }

	std::optional<CodeExercise> parse_exercise(const std::string& text, std::string& error) {
		try {
			struct Section {
				const char* name;
				bool there = false;
				Lines lines;
			};
			Section sections[] = { { "given" }, { "start" }, { "solution" }, { "picture" }, { "checks" } };
			Section* section = nullptr;
			int number = 0;
			for (size_t at = 0; at < text.size();) {
				size_t end = text.find('\n', at);
				if (end == std::string::npos) end = text.size();
				std::string line = text.substr(at, end - at);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
				at = end + 1;
				++number;
				const bool heading = line.starts_with("--- ") && line.find_first_not_of("abcdefghijklmnopqrstuvwxyz", 4) == std::string::npos;
				if (heading) {
					const std::string name = line.substr(4);
					section = std::find_if(std::begin(sections), std::end(sections), [&](const Section& s) { return name == s.name; });
					if (section == std::end(sections)) fail(number, "no section is called \"" + name + "\": there are given, start, solution, picture and checks");
					if (section->there) fail(number, "the section \"" + name + "\" is there twice");
					section->there = true;
				} else if (section) {
					section->lines.push_back({ number, line });
				} else if (!line.empty() && !comment(line)) {
					fail(number, "before the first section, \"--- start\", there are only comments");
				}
			}
			const auto& [given, start, solution, picture, checks] = sections;
			CodeExercise ex;
			ex.given = joined(given.lines);
			ex.start = joined(start.lines);
			ex.solution = joined(solution.lines);
			ex.draws = picture.there;
			ex.picture = joined(picture.lines);
			if (ex.start.empty()) fail("it has no \"--- start\", the code the reader starts from");
			if (!solution.there && !checks.there) { // code to play with
				if (!ex.draws) fail("with no \"--- solution\" and no \"--- checks\" it's code to play with: it needs a \"--- picture\", to see what it does");
				return ex;
			}
			if (ex.solution.empty()) fail("it has no \"--- solution\"");
			Lines block;
			for (const Line& line : checks.lines) {
				if (!line.text.empty()) {
					block.push_back(line);
				} else if (!block.empty()) {
					ex.checks.push_back(get_check(block));
					block.clear();
				}
			}
			if (!block.empty()) ex.checks.push_back(get_check(block));
			if (ex.checks.empty()) fail("it has no \"--- checks\"");
			return ex;
		} catch (const FileError& e) {
			error = e.message;
			return std::nullopt;
		}
	}

	std::optional<CodeExercise> load_exercise(const std::filesystem::path& path, std::string& error) {
		std::ifstream in(path, std::ios::binary);
		if (!in) {
			error = "it isn't there";
			return std::nullopt;
		}
		return parse_exercise(std::string(std::istreambuf_iterator<char>(in), {}), error);
	}

	std::string bare_code(const std::string& code, ui::CodeLanguage language) {
		std::string bare;
		for (const ui::CodeToken& t : ui::code_tokens(code, language)) {
			if (t.kind == ui::CodeToken::Kind::Comment) continue;
			if (!bare.empty()) bare += ' ';
			bare.append(code, t.from, t.to - t.from);
		}
		return bare;
	}

	std::string code_differs(const CodeExercise& one, const CodeExercise& other) {
		const auto same = [](const std::string& a, const std::string& b) { return bare_code(a) == bare_code(b); };
		if (!same(one.given, other.given)) return "what's given isn't the same code";
		if (!same(one.start, other.start)) return "its start isn't the same code";
		if (!same(one.solution, other.solution)) return "its solution isn't the same code";
		if (one.draws != other.draws || !same(one.picture, other.picture)) return "its picture isn't the same code";
		if (one.checks.size() != other.checks.size())
			return "it has " + std::to_string(other.checks.size()) + " checks, not " + std::to_string(one.checks.size());
		for (size_t i = 0; i < one.checks.size(); ++i) {
			const CodeCheck& a = one.checks[i];
			const CodeCheck& b = other.checks[i];
			const std::string which = "its check \"" + b.name + "\" ";
			if (!same(a.call, b.call) || !same(a.answer, b.answer)) return which + "isn't the same: " + a.call + " --> " + a.answer;
			if (a.hints.size() != b.hints.size()) return which + "has " + std::to_string(b.hints.size()) + " hints, not " + std::to_string(a.hints.size());
			for (size_t h = 0; h < a.hints.size(); ++h)
				if (!same(a.hints[h].when, b.hints[h].when)) return which + "has a hint for another answer: " + b.hints[h].when;
		}
		return {};
	}

	// =====================================================================
	// WHAT THE CODE CAN CALL
	// =====================================================================

	const std::vector<std::string> kCodeCalls = {
		"vec3(x, y, z)", "dot(a, b)", "cross(a, b)", "length(v)", "normalize(v)", "reflect(d, n)", "mix(a, b, t)",
		"clamp(x, a, b)", "min(a, b)", "max(a, b)", "abs(x)", "floor(x)", "sqrt(x)", "sin(x)", "cos(x)", "tan(x)", "exp(x)", "pi",
	};
	const std::vector<std::string> kCodeNames = [] {
		std::vector<std::string> names;
		for (const std::string& call : kCodeCalls) names.push_back(call.substr(0, call.find('(')));
		return names;
	}();

	namespace {

		// Vectors as GLSL has them, in Lua. Its errors ("@operand + nil") are put into words
		// by explain(). It gives the reader's globals, and two functions: what the checks and
		// the picture see (the reader's functions over the library; a name the reader gave
		// something else by mistake stays the library's), and what the answers are written in.
		constexpr char kLibrary[] = R"lua(
local type, error, next, getmetatable, setmetatable = type, error, next, getmetatable, setmetatable
local V = { __name = "vector" }

local function new(x, y, z) return setmetatable({ x = x, y = y, z = z }, V) end
local function kind(v) return getmetatable(v) == V and "vector" or type(v) end
local function wrong(name, place, needs, v)
	error("@argument " .. name .. " " .. place .. " " .. needs .. " " .. kind(v), 0)
end
local function side(sign, a, b)
	if type(a) == "number" or getmetatable(a) == V then a = b end
	error("@operand " .. sign .. " " .. kind(a), 0)
end

V.__add = function(a, b)
	local va, vb = getmetatable(a) == V, getmetatable(b) == V
	if va and vb then return new(a.x + b.x, a.y + b.y, a.z + b.z) end
	if va and type(b) == "number" then return new(a.x + b, a.y + b, a.z + b) end
	if vb and type(a) == "number" then return new(a + b.x, a + b.y, a + b.z) end
	side("+", a, b)
end
V.__sub = function(a, b)
	local va, vb = getmetatable(a) == V, getmetatable(b) == V
	if va and vb then return new(a.x - b.x, a.y - b.y, a.z - b.z) end
	if va and type(b) == "number" then return new(a.x - b, a.y - b, a.z - b) end
	if vb and type(a) == "number" then return new(a - b.x, a - b.y, a - b.z) end
	side("-", a, b)
end
V.__mul = function(a, b)
	local va, vb = getmetatable(a) == V, getmetatable(b) == V
	if va and vb then return new(a.x * b.x, a.y * b.y, a.z * b.z) end
	if va and type(b) == "number" then return new(a.x * b, a.y * b, a.z * b) end
	if vb and type(a) == "number" then return new(a * b.x, a * b.y, a * b.z) end
	side("*", a, b)
end
V.__div = function(a, b)
	local va, vb = getmetatable(a) == V, getmetatable(b) == V
	if va and vb then return new(a.x / b.x, a.y / b.y, a.z / b.z) end
	if va and type(b) == "number" then return new(a.x / b, a.y / b, a.z / b) end
	if vb and type(a) == "number" then return new(a / b.x, a / b.y, a / b.z) end
	side("/", a, b)
end
V.__unm = function(a) return new(-a.x, -a.y, -a.z) end
V.__eq = function(a, b)
	return getmetatable(a) == V and getmetatable(b) == V and a.x == b.x and a.y == b.y and a.z == b.z
end
V.__index = function(_, k) error("@field " .. tostring(k), 0) end
V.__tostring = function(a) return "vec3(" .. a.x .. ", " .. a.y .. ", " .. a.z .. ")" end

local lib = {
	assert = assert, error = error, ipairs = ipairs, next = next, pairs = pairs, select = select,
	tonumber = tonumber, tostring = tostring, type = type, math = math, table = table,
	pi = math.pi,
}

function lib.vec3(x, y, z)
	if y == nil and z == nil then
		if type(x) == "number" then return new(x, x, x) end
		if getmetatable(x) == V then return new(x.x, x.y, x.z) end
	end
	if type(x) ~= "number" then wrong("vec3", 1, "number", x) end
	if type(y) ~= "number" then wrong("vec3", 2, "number", y) end
	if type(z) ~= "number" then wrong("vec3", 3, "number", z) end
	return new(x, y, z)
end

local function vectors(name, a, b)
	if getmetatable(a) ~= V then wrong(name, 1, "vector", a) end
	if getmetatable(b) ~= V then wrong(name, 2, "vector", b) end
end
function lib.dot(a, b)
	if getmetatable(a) ~= V or getmetatable(b) ~= V then vectors("dot", a, b) end
	return a.x * b.x + a.y * b.y + a.z * b.z
end
function lib.cross(a, b)
	vectors("cross", a, b)
	return new(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x)
end
function lib.reflect(d, n)
	vectors("reflect", d, n)
	local k = 2 * (d.x * n.x + d.y * n.y + d.z * n.z)
	return new(d.x - k * n.x, d.y - k * n.y, d.z - k * n.z)
end
local root = math.sqrt
function lib.length(v)
	if getmetatable(v) ~= V then wrong("length", 1, "vector", v) end
	return root(v.x * v.x + v.y * v.y + v.z * v.z)
end
function lib.normalize(v)
	if getmetatable(v) ~= V then wrong("normalize", 1, "vector", v) end
	local l = root(v.x * v.x + v.y * v.y + v.z * v.z)
	return new(v.x / l, v.y / l, v.z / l)
end
function lib.mix(a, b, t)
	if type(t) ~= "number" then wrong("mix", 3, "number", t) end
	if type(a) == "number" and type(b) == "number" then return a + (b - a) * t end
	vectors("mix", a, b)
	return new(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t)
end

-- On a vector, component by component, as in GLSL.
for name, f in next, { abs = math.abs, floor = math.floor, sqrt = root, sin = math.sin, cos = math.cos, tan = math.tan, exp = math.exp } do
	lib[name] = function(v)
		if type(v) == "number" then return f(v) end
		if getmetatable(v) == V then return new(f(v.x), f(v.y), f(v.z)) end
		wrong(name, 1, "number", v)
	end
end
for name, f in next, { min = math.min, max = math.max } do
	lib[name] = function(a, b, ...)
		local va, vb = getmetatable(a) == V, getmetatable(b) == V
		if not va and type(a) ~= "number" then wrong(name, 1, "number", a) end
		if not vb and type(b) ~= "number" then wrong(name, 2, "number", b) end
		if not va and not vb then return f(a, b, ...) end
		if not va then a = new(a, a, a) end
		if not vb then b = new(b, b, b) end
		return new(f(a.x, b.x), f(a.y, b.y), f(a.z, b.z))
	end
end
function lib.clamp(v, low, high)
	if type(low) ~= "number" then wrong("clamp", 2, "number", low) end
	if type(high) ~= "number" then wrong("clamp", 3, "number", high) end
	if type(v) == "number" then return math.min(math.max(v, low), high) end
	if getmetatable(v) ~= V then wrong("clamp", 1, "number", v) end
	return lib.min(lib.max(v, low), high)
end

table.move = nil -- it could go on for ever, out of the count's sight
math.randomseed(1)

local function copy(from)
	local to = {}
	for k, v in next, from do to[k] = v end
	return to
end
local reader = copy(lib)
local function seen()
	local env = copy(lib)
	for k, v in next, reader do
		if type(v) == "function" or lib[k] == nil then env[k] = v end
	end
	return env
end
return reader, seen, setmetatable({ nan = 0 / 0, inf = 1 / 0 }, { __index = lib }), V
)lua";

	} // namespace

	// =====================================================================
	// WHAT WENT WRONG, IN WORDS
	// =====================================================================

	namespace {

		using Kind = ui::CodeToken::Kind;

		// Text from outside in a code span of rich text: with none of its marks.
		std::string plain(std::string_view s) {
			std::string out(s);
			std::replace(out.begin(), out.end(), '`', '\'');
			return out;
		}

		// "'x'" -> "x"; "<eof>" as it is.
		std::string unquoted(std::string_view s) {
			if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') s = s.substr(1, s.size() - 2);
			return plain(s);
		}

		// What `s` has after `before`, up to `after` (or its end); nothing if `before` isn't in it.
		std::optional<std::string> between(std::string_view s, std::string_view before, std::string_view after = {}) {
			const size_t at = s.find(before);
			if (at == std::string_view::npos) return std::nullopt;
			s.remove_prefix(at + before.size());
			if (!after.empty()) s = s.substr(0, s.find(after));
			return std::string(s);
		}

		std::string lower(std::string s) {
			for (char& c : s)
				if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
			return s;
		}

		// How many slips of the finger apart two names are: a letter too many, one missing,
		// one for another, two swapped.
		int slips(const std::string& a, const std::string& b) {
			const size_t n = a.size(), m = b.size();
			std::vector<std::vector<int>> d(n + 1, std::vector<int>(m + 1));
			for (size_t i = 0; i <= n; ++i) d[i][0] = static_cast<int>(i);
			for (size_t j = 0; j <= m; ++j) d[0][j] = static_cast<int>(j);
			for (size_t i = 1; i <= n; ++i)
				for (size_t j = 1; j <= m; ++j) {
					d[i][j] = std::min({ d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] != b[j - 1]) });
					if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
				}
			return d[n][m];
		}

		// The name `name` may have been meant for: one of the library's, or one in `code`.
		std::string closest(const std::string& name, const std::string& code) {
			if (name.size() < 3) return {};
			std::vector<std::string> names = kCodeNames;
			for (const ui::CodeToken& t : ui::lua_tokens(code))
				if (t.kind == Kind::Name || t.kind == Kind::Call) names.push_back(code.substr(t.from, t.to - t.from));
			std::string found;
			int best = name.size() < 5 ? 2 : 3; // one slip in a short name, two in a longer one
			for (const std::string& n : names) {
				if (n == name || n.size() < 3) continue;
				if (const int d = slips(lower(name), lower(n)); d < best) {
					best = d;
					found = n;
				}
			}
			return found;
		}

		// What a line that doesn't read as Lua has from another language: "!=" is written "~=".
		// `no_end`: it's the code's last, with an `end` missing before it.
		std::optional<std::pair<std::string, std::string>> habit(const std::string& code, int line, bool no_end) {
			struct Way {
				std::string_view sign;
				const char* other;
				const char* lua;
			};
			static constexpr Way kWays[] = {
				{ "!=", "!=", "~=" }, { "&&", "&&", "and" }, { "||", "||", "or" }, { "+=", "x += 1", "x = x + 1" }, { "-=", "x -= 1", "x = x - 1" },
				{ "*=", "x *= 2", "x = x * 2" }, { "/=", "x /= 2", "x = x / 2" }, { "++", "x++", "x = x + 1" }, { "//", "//", "--" }, { "!", "!", "not" },
			};
			static constexpr std::string_view kTypes[] = { "float", "int", "double", "bool", "vec3", "let", "var", "const", "auto" };
			std::vector<ui::CodeToken> here;
			int row = 1;
			size_t counted = 0;
			const std::vector<ui::CodeToken> tokens = ui::lua_tokens(code);
			for (size_t i = 0; i < tokens.size(); ++i) {
				const ui::CodeToken& t = tokens[i];
				row += static_cast<int>(std::count(code.begin() + counted, code.begin() + t.from, '\n'));
				counted = t.from;
				const auto is = [&](size_t k, const char* w) { return k < tokens.size() && code.compare(tokens[k].from, tokens[k].to - tokens[k].from, w) == 0; };
				if (no_end && is(i, "else") && is(i + 1, "if") && code.find('\n', t.from) > static_cast<size_t>(tokens[i + 1].from))
					return std::pair("else if", "elseif");
				if (row == line && t.kind != Kind::Comment && t.kind != Kind::String) here.push_back(t);
			}
			if (no_end) return std::nullopt;
			const auto text = [&](const ui::CodeToken& t) { return std::string_view(code).substr(t.from, t.to - t.from); };
			for (const Way& way : kWays) {
				for (size_t i = 0; i < here.size(); ++i) {
					// Its signs one after the other, with nothing between them.
					size_t k = i;
					int end = here[i].from;
					std::string signs;
					while (k < here.size() && here[k].from == end && here[k].kind == Kind::Sign && signs.size() < way.sign.size()) {
						signs += text(here[k]);
						end = here[k++].to;
					}
					if (signs == way.sign) return std::pair(way.other, way.lua);
				}
			}
			if (here.size() >= 2 && here[0].kind == Kind::Name && here[1].kind == Kind::Name &&
				std::find(std::begin(kTypes), std::end(kTypes), text(here[0])) != std::end(kTypes))
				return std::pair(std::string(text(here[0])) + " " + std::string(text(here[1])), "local " + std::string(text(here[1])));
			return std::nullopt;
		}

		// A mistake in how the code is written: `what` is wrong at `near`.
		std::string explain_writing(const std::string& raw, const std::string& code, int line) {
			const size_t at = raw.rfind(" near ");
			const std::string what = raw.substr(0, at);
			const std::string near = at == std::string::npos ? std::string() : raw.substr(at + 6);
			const bool at_end = near == "<eof>";
			const std::string near_words = unquoted(near);
			const bool no_end = what.starts_with("'end' expected");
			if (const auto way = habit(code, line, no_end && at_end)) return fmt(tr("In Lua, `%s` is written `%s`."), way->first.c_str(), way->second.c_str());
			if (what.starts_with("'then' expected") && near_words == "=") return tr("To compare, it's `==`: a single `=` gives a name its value.");
			if (what == "<eof> expected" && near_words == "end") return fmt(tr("There's one `%s` too many."), "end");
			if (what == "<eof> expected" || (no_end && !at_end)) {
				// A block that ended before its `end`: what's here can't be in it, or a `return` came before.
				if (near_words == "(") return tr("What comes before the `(` isn't a function: is a `*` missing?");
				if (near_words == "else" || near_words == "elseif" || near_words == "until") return fmt(tr("Lua didn't expect `%s` here."), near_words.c_str());
				const auto open = between(what, "(to close ", " at line"), since = between(what, " at line ", ")");
				if (open && since && unquoted(*open) != "function")
					return fmt(tr("An `end` is missing before this: the `%s` in line %s is still open, and nothing can come after its `return`."),
						unquoted(*open).c_str(), since->c_str());
				return fmt(tr("A `return` is the last thing in its block: `%s` can't come after it."), near_words.c_str());
			}
			if (what.starts_with("<name> expected")) return at_end ? tr("The code stops halfway.") : fmt(tr("A name is missing before `%s`."), near_words.c_str());
			if (const size_t expected = what.find(" expected"); expected != std::string::npos && what.front() == '\'') {
				std::string_view first = std::string_view(what).substr(0, expected); // "'=' or 'in'": the first will do
				if (const size_t other = first.find("' or '"); other != std::string_view::npos) first = first.substr(0, other + 1);
				const std::string missing = unquoted(first);
				const auto opened = between(what, "(to close ", " at line");
				const auto where = between(what, " at line ", ")");
				if (opened && where) return fmt(tr("`%s` is missing: the `%s` in line %s is never closed."), missing.c_str(), unquoted(*opened).c_str(), where->c_str());
				if (at_end) return fmt(tr("`%s` is missing at the end."), missing.c_str());
				return fmt(tr("`%s` is missing before `%s`."), missing.c_str(), near_words.c_str());
			}
			if (what == "unfinished string") return tr("The quotes that close a text are missing.");
			if (what == "malformed number") return fmt(tr("`%s` is neither a number nor a name: a name can't start with a digit."), near_words.c_str());
			if (what == "unexpected symbol" || what == "syntax error" || what == "function arguments expected")
				return at_end ? std::string(tr("The code stops halfway.")) : fmt(tr("Lua didn't expect `%s` here."), near_words.c_str());
			return "`" + plain(raw) + "`";
		}

		// Where a mistake was as the code ran.
		struct Place {
			bool mine = false;    // in the reader's code, or in what it called: not in the lesson's
			std::string function; // in this one of those given to the reader, called with...
			int nil = 0;          // ...nothing in this place (0: something in all of them)
		};

		// The words a mistake reads better in, whether Lua found it ("attempt to call a nil value
		// (global 'x')") or the library did ("@argument dot 1 vector nil"). `given`: the code the
		// reader's can call.
		std::string explain_running(const std::string& raw, const std::string& code, const std::string& given, const Place& place) {
			// The name of what was wrong, and where Lua found it: local, global, field...
			std::string name, kind;
			if (const auto of = between(raw, " value (", ")")) {
				kind = of->substr(0, of->find(' '));
				name = unquoted(of->substr(std::min(of->size(), of->find(' ') + 1)));
				if (name == "?") name.clear();
			}
			const bool nil = raw.find("a nil value") != std::string::npos;
			const bool call = raw.starts_with("attempt to call");
			if (raw == "@endless") return tr("This never ends, or takes too long: it was stopped as it went round and round here.");
			if (raw == "@deep") return tr("This function calls itself over and over, with no end.");
			if (raw == "@memory") return tr("This asks for more and more memory: it was stopped at 32 MB.");
			if (!place.mine) {
				if (!call || !nil || kind != "global") return tr("What your code gives here isn't what the lesson can go on with.");
				if (bare_code(code).find("local function " + name + " (") != std::string::npos)
					return fmt(tr("`%s` is `local`, and the lesson can't see it: take its `local` out."), name.c_str());
				return fmt(tr("The lesson calls `%s`, and there's no function with that name in your code."), name.c_str());
			}
			if (!place.function.empty()) {
				if (place.nil > 0)
					return fmt(tr("What `%s` is given in place %s has no value: it's `nil`."), place.function.c_str(), std::to_string(place.nil).c_str());
				return fmt(tr("`%s` can't go on with what it's given here."), place.function.c_str());
			}
			const std::string names = code + "\n" + given; // what a name may have been meant for
			std::vector<std::string> words; // the library's own: "@argument", "dot"...
			for (size_t at = 0; at < raw.size() && raw.front() == '@';) {
				const size_t end = std::min(raw.size(), raw.find(' ', at));
				words.push_back(raw.substr(at, end - at));
				at = end + 1;
			}
			if (words.size() == 3 && words[0] == "@operand") {
				if (words[2] == "nil") return fmt(tr("One side of the `%s` has no value: it's `nil`."), words[1].c_str());
				return fmt(tr("One side of the `%s` is neither a number nor a vector."), words[1].c_str());
			}
			if (words.size() == 5 && words[0] == "@argument") {
				if (words[4] == "nil") return fmt(tr("What `%s` is given in place %s has no value: it's `nil`."), words[1].c_str(), words[2].c_str());
				if (words[3] == "vector") return fmt(tr("`%s` needs a vector in place %s."), words[1].c_str(), words[2].c_str());
				return fmt(tr("`%s` needs a number in place %s."), words[1].c_str(), words[2].c_str());
			}
			if (words.size() == 2 && words[0] == "@field") return fmt(tr("A vector has `x`, `y` and `z`, but no `%s`."), plain(words[1]).c_str());

			if (call) {
				if (nil && name == "print") return tr("`print` has nowhere to write here: leave the mouse on the picture to see what your code gives there.");
				if (nil && name == "pow") return fmt(tr("In Lua, `%s` is written `%s`."), "pow(x, y)", "x ^ y");
				if (nil && !name.empty()) {
					const std::string meant = closest(name, names);
					if (!meant.empty()) return fmt(tr("There's no function called `%s`: is it `%s`?"), name.c_str(), meant.c_str());
					return fmt(tr("There's no function called `%s`."), name.c_str());
				}
				if (!name.empty()) return fmt(tr("`%s` isn't a function: it can't be called with `( )`."), name.c_str());
				return tr("What comes before the `(` isn't a function: is a `*` missing?");
			}
			if (raw.starts_with("attempt to compare")) {
				if (raw.find("nil") != std::string::npos) return tr("One of the two values compared doesn't exist: it's `nil`.");
				if (raw.find("two vector") != std::string::npos) return tr("There's no `<` for vectors: compare a number of each one, such as its length.");
				return tr("These two values can't be compared: they aren't both numbers.");
			}
			if (nil) {
				if (name.empty()) return tr("Something here has no value: it's `nil`.");
				if (kind == "global") {
					const std::string meant = closest(name, names);
					if (!meant.empty()) return fmt(tr("Nothing here is called `%s`: is it `%s`?"), name.c_str(), meant.c_str());
					return fmt(tr("Nothing here is called `%s`."), name.c_str());
				}
				return fmt(tr("`%s` has no value here: it's `nil`."), name.c_str());
			}
			if (raw.starts_with("attempt to index a number") && !name.empty()) return fmt(tr("`%s` is a number here: it has no `x`, `y` or `z`."), name.c_str());
			if (raw.starts_with("attempt to perform arithmetic") && !name.empty()) {
				if (raw.find("a function value") != std::string::npos) return fmt(tr("`%s` is a function: to use it, call it with `( )`."), name.c_str());
				return fmt(tr("`%s` is neither a number nor a vector here."), name.c_str());
			}
			if (raw.starts_with("bad 'for'")) return tr("A `for` counts with numbers, and one of its isn't one.");
			// bad argument #1 to 'sqrt' (number expected, got nil)
			if (const auto place = between(raw, "bad argument #", " to"); place && raw.find("number expected") != std::string::npos) {
				const std::string function = plain(between(raw, " to '", "'").value_or(""));
				if (raw.find("got nil") != std::string::npos || raw.find("got no value") != std::string::npos)
					return fmt(tr("What `%s` is given in place %s has no value: it's `nil`."), function.c_str(), place->c_str());
				return fmt(tr("`%s` needs a number in place %s."), function.c_str(), place->c_str());
			}
			return "`" + plain(raw) + "`";
		}

	} // namespace

	// =====================================================================
	// RUNNING IT
	// =====================================================================

	namespace {

		// A value the code gave, out of Lua.
		struct Value {
			enum Kind { Nil, Boolean, Number, Vector, Text, Function, Table } kind = Nil;
			double n[3] = {};
			char text[40] = "";
		};
		constexpr int kValues = 12; // the most a call's are kept
		struct Values {
			int count = 0;
			Value list[kValues];
		};

		constexpr int kCount = 1000; // the steps between two looks at how it goes

		bool near(double a, double b) {
			if (std::isnan(a) || std::isnan(b)) return std::isnan(a) && std::isnan(b);
			if (std::isinf(a) || std::isinf(b)) return a == b; // no number is near it
			return std::abs(a - b) <= 1e-4 * std::max(1.0, std::abs(b));
		}

		bool same(const Value& a, const Value& b) {
			if (a.kind != b.kind) return false;
			switch (a.kind) {
			case Value::Boolean:
			case Value::Number: return near(a.n[0], b.n[0]);
			case Value::Vector: return near(a.n[0], b.n[0]) && near(a.n[1], b.n[1]) && near(a.n[2], b.n[2]);
			case Value::Text: return std::strcmp(a.text, b.text) == 0;
			case Value::Nil: return true;
			default: return false;
			}
		}

		// The same answer: what's missing at the end of one is nil.
		bool same(const Values& a, const Values& b) {
			for (int i = 0; i < std::max(a.count, b.count); ++i)
				if (!same(i < a.count ? a.list[i] : Value{}, i < b.count ? b.list[i] : Value{})) return false;
			return true;
		}

		// The colour a pixel function gives, as the picture takes it: three numbers, or one
		// alone (a grey), are the vector.
		void as_colour(Values& v) {
			const auto number = [&](int i) { return i < v.count && v.list[i].kind == Value::Number; };
			const bool three = number(0) && number(1) && number(2);
			if (!three && !(v.count == 1 && number(0))) return;
			Value colour;
			colour.kind = Value::Vector;
			for (int i = 0; i < 3; ++i) colour.n[i] = v.list[three ? i : 0].n[0];
			v.count = 1;
			v.list[0] = colour;
		}

		std::string written(double v) {
			if (std::isnan(v)) return "nan";
			if (std::isinf(v)) return v > 0.0 ? "inf" : "-inf";
			char s[40];
			if (const double size = std::abs(v); size != 0.0 && (size < 1e-3 || size >= 1e7)) {
				std::snprintf(s, sizeof s, "%.3g", v);
				return s;
			}
			std::snprintf(s, sizeof s, "%.4f", v);
			std::string out(s);
			out.erase(out.find_last_not_of('0') + 1);
			if (out.back() == '.') out.pop_back();
			return out == "-0" ? "0" : out;
		}

		std::string written(const Value& v) {
			switch (v.kind) {
			case Value::Boolean: return v.n[0] != 0.0 ? "true" : "false";
			case Value::Number: return written(v.n[0]);
			case Value::Vector: return "vec3(" + written(v.n[0]) + ", " + written(v.n[1]) + ", " + written(v.n[2]) + ")";
			case Value::Text: return '"' + std::string(v.text) + '"';
			case Value::Function: return "function";
			case Value::Table: return "table";
			default: return "nil";
			}
		}

		std::string written(const Values& v) {
			if (v.count == 0) return "nil";
			std::string out;
			for (int i = 0; i < v.count; ++i) out += (i > 0 ? ", " : "") + written(v.list[i]);
			return out;
		}

	} // namespace

	// The Lua state, and what its C functions leave for the C++ outside. A Lua error jumps
	// over whatever C++ is between it and the lua_pcall that catches it: those functions
	// (all static, below) hold nothing that has to be destroyed.
	struct CodeRun::State {
		lua_State* L = nullptr;

		// The memory the code has, and whether it's held to kMemory: only while it's the
		// reader's that runs, never as the lesson reads what it gave.
		size_t used = 0;
		bool held = false;

		bool full = false; // it has more than kMemory, its litter included

		const std::atomic<bool>* told_to_stop = nullptr; // from another thread

		long most = kSteps; // the steps a call may take
		long steps = 0;     // left to the one being made
		std::chrono::steady_clock::time_point first; // when its first ones were counted
		int seen = 0;          // the reader's line it was in at the last count
		bool runaway = false;  // a call had to be stopped: nothing more is run

		// The last error: Lua's words for it, and the reader's line it came from (0: none).
		char message[400] = "";
		int line = 0;
		bool writing = false; // it's in how the code is written
		char given[64] = "";  // the function given it was in, as the reader's line called it,
		int nil_place = 0;    // and the first of what it takes that was nil (0: none)

		int reader = LUA_NOREF, seen_by = LUA_NOREF, answers = LUA_NOREF, vector = LUA_NOREF; // the library's four
		int env = LUA_NOREF, pixel = LUA_NOREF, probe = LUA_NOREF;

		static State& of(lua_State* L) { return **static_cast<State**>(lua_getextraspace(L)); }

		static void* allocate(void* self, void* p, size_t before, size_t after) {
			State& s = *static_cast<State*>(self);
			if (!p) before = 0; // (Lua says there what the memory is for)
			if (after == 0) {
				std::free(p);
				s.used -= before;
				return nullptr;
			}
			if (s.held && after > before) {
				const size_t used = s.used - before + after;
				if (used > 3 * kMemory) return nullptr; // all at once
				if (used > kMemory && !s.full) {
					// Lua can't be asked anything from in here: count() looks at it next.
					s.full = true;
					lua_sethook(s.L, count, LUA_MASKCOUNT, 1);
				}
			}
			void* q = std::realloc(p, after);
			if (q) s.used = s.used - before + after;
			return q;
		}

		// The line of the reader's code that is running; 0 if none of it is.
		static int line_now(lua_State* L) {
			lua_Debug at;
			for (int level = 0; level < 200 && lua_getstack(L, level, &at); ++level) {
				lua_getinfo(L, "Sl", &at);
				if (at.currentline > 0 && std::strcmp(at.source, "=code") == 0) return at.currentline;
			}
			return 0;
		}

		// The function given that the reader's code had called as an error was raised, if it was
		// in one. (The one it called itself: that may have gone on to another.)
		static void find_given(lua_State* L) {
			State& s = of(L);
			s.given[0] = '\0';
			s.nil_place = 0;
			lua_Debug at;
			for (int level = 0; level < 200 && lua_getstack(L, level, &at); ++level) {
				lua_getinfo(L, "Snu", &at);
				if (std::strcmp(at.source, "=code") == 0) return;
				if (std::strcmp(at.source, "=given") != 0) continue;
				std::snprintf(s.given, sizeof s.given, "%s", at.name ? at.name : "?");
				s.nil_place = 0;
				for (int i = 1; i <= at.nparams && s.nil_place == 0; ++i) {
					if (!lua_getlocal(L, &at, i)) break;
					if (lua_isnil(L, -1)) s.nil_place = i;
					lua_pop(L, 1);
				}
			}
			s.given[0] = '\0'; // called by the lesson itself
		}

		static void count(lua_State* L, lua_Debug*) {
			State& s = of(L);
			if (const int line = line_now(L)) s.seen = line;
			if (s.full) {
				lua_gc(L, LUA_GCCOLLECT);
				if (s.used > kMemory) stop(L, "@memory");
				s.full = false; // it was only litter
				lua_sethook(L, count, LUA_MASKCOUNT, kCount);
				return;
			}
			if (s.told_to_stop && s.told_to_stop->load(std::memory_order_relaxed)) stop(L, "@endless");
			const auto now = std::chrono::steady_clock::now();
			if (s.steps == s.most) s.first = now;
			s.steps -= kCount;
			if (s.steps <= 0 || now - s.first > std::chrono::milliseconds(kMilliseconds)) stop(L, "@endless");
			lua_Debug at;
			if (lua_getstack(L, kDepth, &at)) stop(L, "@deep");
		}
		static void stop(lua_State* L, const char* why) {
			of(L).runaway = true;
			lua_pushstring(L, why);
			lua_error(L);
		}

		// Called where an error is raised, before anything is undone: what it says, and where.
		static int on_error(lua_State* L) {
			State& s = of(L);
			s.line = line_now(L);
			find_given(L);
			const char* message = lua_type(L, 1) == LUA_TSTRING ? lua_tostring(L, 1) : "error(...)";
			std::snprintf(s.message, sizeof s.message, "%s", message);
			return 1;
		}

		// Calls `f(L)` with `arg` as its light userdata. False if an error stopped it.
		bool call(lua_CFunction f, void* arg = nullptr) {
			lua_settop(L, 0);
			lua_pushcfunction(L, on_error);
			lua_pushcfunction(L, f);
			lua_pushlightuserdata(L, arg);
			return end(lua_pcall(L, 1, 0, 1));
		}
		// What a lua_pcall came to.
		bool end(int status) {
			held = false;
			if (full) {
				full = false;
				lua_sethook(L, count, LUA_MASKCOUNT, kCount);
			}
			if (status == LUA_ERRMEM) { // (no on_error then)
				std::snprintf(message, sizeof message, "@memory");
				line = seen;
				runaway = true;
			}
			return status == LUA_OK;
		}
		void begin() {
			steps = most;
			seen = 0;
			line = 0;
			message[0] = '\0';
			writing = false;
			given[0] = '\0';
			nil_place = 0;
		}

		static int open(lua_State* L) {
			State& s = of(L);
			luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
			luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
			luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
			if (luaL_loadbufferx(L, kLibrary, sizeof kLibrary - 1, "=library", "t") != LUA_OK) return lua_error(L);
			lua_call(L, 0, 4);
			s.vector = luaL_ref(L, LUA_REGISTRYINDEX);
			s.answers = luaL_ref(L, LUA_REGISTRYINDEX);
			s.seen_by = luaL_ref(L, LUA_REGISTRYINDEX);
			s.reader = luaL_ref(L, LUA_REGISTRYINDEX);
			lua_sethook(L, count, LUA_MASKCOUNT, kCount);
			return 0;
		}

		// In `return dot(a, b)` dot takes the place of the function that calls it (a tail
		// call), and an error in it no longer knows the reader's line. Made ordinary calls,
		// as here, they do; the `return` that follows, which Lua always writes, is the same.
		static void keep_callers(Proto* p) {
			for (int i = 0; i < p->sizecode; ++i) {
				if (GET_OPCODE(p->code[i]) != OP_TAILCALL) continue;
				SET_OPCODE(p->code[i], OP_CALL);
				SETARG_C(p->code[i], 0); // with all it gives
			}
			for (int i = 0; i < p->sizep; ++i) keep_callers(p->p[i]);
		}

		// Loads a chunk whose globals are those of `env`.
		static void load(lua_State* L, const std::string& code, const char* name, int env) {
			if (luaL_loadbufferx(L, code.data(), code.size(), name, "t") != LUA_OK) {
				of(L).writing = true;
				lua_error(L);
			}
			keep_callers(static_cast<const LClosure*>(lua_topointer(L, -1))->p);
			lua_rawgeti(L, LUA_REGISTRYINDEX, env);
			lua_setupvalue(L, -2, 1);
		}

		static int run_given(lua_State* L) {
			load(L, *static_cast<const std::string*>(lua_touserdata(L, 1)), "=given", of(L).reader);
			lua_call(L, 0, 0);
			return 0;
		}

		static int run_reader(lua_State* L) {
			State& s = of(L);
			load(L, *static_cast<const std::string*>(lua_touserdata(L, 1)), "=code", s.reader);
			s.held = true;
			lua_call(L, 0, 0);
			s.held = false;
			// What the checks and the picture will see of it.
			lua_rawgeti(L, LUA_REGISTRYINDEX, s.seen_by);
			lua_call(L, 0, 1);
			s.env = luaL_ref(L, LUA_REGISTRYINDEX);
			return 0;
		}

		static int run_picture(lua_State* L) {
			State& s = of(L);
			load(L, *static_cast<const std::string*>(lua_touserdata(L, 1)), "=picture", s.env);
			s.held = true;
			lua_call(L, 0, 0);
			s.held = false;
			lua_rawgeti(L, LUA_REGISTRYINDEX, s.env);
			for (const auto& [name, ref] : { std::pair("pixel", &s.pixel), std::pair("probe", &s.probe) }) {
				if (lua_getfield(L, -1, name) == LUA_TFUNCTION) *ref = luaL_ref(L, LUA_REGISTRYINDEX);
				else lua_pop(L, 1);
			}
			return 0;
		}

		// The value at `index`, out of Lua; nothing here raises an error.
		void get(int index, Value& v) const {
			switch (lua_type(L, index)) {
			case LUA_TNIL:
			case LUA_TNONE: v.kind = Value::Nil; break;
			case LUA_TBOOLEAN: v.kind = Value::Boolean, v.n[0] = lua_toboolean(L, index); break;
			case LUA_TNUMBER: v.kind = Value::Number, v.n[0] = lua_tonumber(L, index); break;
			case LUA_TSTRING: v.kind = Value::Text, std::snprintf(v.text, sizeof v.text, "%s", lua_tostring(L, index)); break;
			case LUA_TFUNCTION: v.kind = Value::Function; break;
			default: v.kind = get_vector(index, v.n) ? Value::Vector : Value::Table; break;
			}
		}
		bool get_vector(int index, double n[3]) const {
			if (!lua_istable(L, index) || !lua_getmetatable(L, index)) return false;
			lua_rawgeti(L, LUA_REGISTRYINDEX, vector);
			bool is = lua_rawequal(L, -1, -2) != 0;
			lua_pop(L, 2);
			index = lua_absindex(L, index);
			for (int i = 0; i < 3 && is; ++i) {
				static constexpr const char* kNames[] = { "x", "y", "z" };
				lua_pushstring(L, kNames[i]);
				is = lua_rawget(L, index) == LUA_TNUMBER;
				n[i] = lua_tonumber(L, -1);
				lua_pop(L, 1);
			}
			return is;
		}

		// An expression's values: a check's call (the reader's functions, held to the limits),
		// or an answer.
		struct Expression {
			std::string code;
			bool answer = false;
			Values values;
		};
		static int evaluate(lua_State* L) {
			State& s = of(L);
			Expression& e = *static_cast<Expression*>(lua_touserdata(L, 1));
			load(L, e.code, "=check", e.answer ? s.answers : s.env);
			s.held = !e.answer;
			lua_call(L, 0, LUA_MULTRET);
			s.held = false;
			e.values.count = std::min(lua_gettop(L) - 1, kValues);
			for (int i = 0; i < e.values.count; ++i) s.get(i + 2, e.values.list[i]);
			return 0;
		}

		struct Point {
			double u = 0.0, v = 0.0;
			int function = LUA_NOREF;
			Values values;
		};
		static int call_at(lua_State* L) {
			State& s = of(L);
			Point& p = *static_cast<Point*>(lua_touserdata(L, 1));
			lua_rawgeti(L, LUA_REGISTRYINDEX, p.function);
			lua_pushnumber(L, p.u);
			lua_pushnumber(L, p.v);
			s.held = true;
			lua_call(L, 2, LUA_MULTRET);
			s.held = false;
			p.values.count = std::min(lua_gettop(L) - 1, kValues);
			for (int i = 0; i < p.values.count; ++i) s.get(i + 2, p.values.list[i]);
			return 0;
		}

		// The last error, in words.
		CodeError explained(const std::string& code, const std::string& written_already) const {
			std::string raw(message);
			CodeError e{ line, {} };
			// (How the exercise's own code is written is for whoever wrote it: as Lua says it.)
			if (writing && !raw.starts_with("code:")) return { 0, "`" + plain(raw) + "`" };
			// "code:3: ..." -> the line and what's after it.
			if (const size_t colon = raw.find(':'); colon != std::string::npos && raw.front() != '@') {
				size_t end = colon + 1;
				while (end < raw.size() && raw[end] >= '0' && raw[end] <= '9') ++end;
				if (end > colon + 1 && raw.compare(end, 2, ": ") == 0) {
					if (raw.compare(0, colon, "code") == 0 && e.line == 0) e.line = std::atoi(raw.c_str() + colon + 1);
					raw.erase(0, end + 2);
				}
			}
			e.text = writing ? explain_writing(raw, code, e.line) : explain_running(raw, code, written_already, { e.line > 0, given, nil_place });
			return e;
		}
	};

	CodeError CodeRun::explained() const {
		return m_State->told_to_stop ? CodeError{ m_State->line, {} } : m_State->explained(m_Code, m_Given);
	}

	CodeRun::CodeRun(const CodeExercise& exercise, const std::string& code, const std::atomic<bool>* told_to_stop) : m_State(std::make_unique<State>()) {
		State& s = *m_State;
		s.told_to_stop = told_to_stop;
		if (!exercise.has_goal()) s.most = kPlaySteps;
		if (!told_to_stop) m_Results.resize(exercise.checks.size());
		s.L = lua_newstate(State::allocate, &s);
		if (!s.L) {
			m_Broken = true;
			return;
		}
		*static_cast<State**>(lua_getextraspace(s.L)) = &s;
		m_Code = code;
		m_Given = exercise.given;

		const auto stop = [&] {
			m_Broken = true;
			m_Error = explained();
		};
		s.begin();
		if (!s.call(State::open)) {
			stop();
			return;
		}
		s.begin();
		if (!m_Given.empty() && !s.call(State::run_given, &m_Given)) {
			stop();
			return;
		}
		s.begin();
		if (!s.call(State::run_reader, const_cast<std::string*>(&code))) {
			stop();
			return;
		}

		for (size_t i = 0; i < m_Results.size() && !s.runaway; ++i) {
			const CodeCheck& check = exercise.checks[i];
			CodeResult& r = m_Results[i];
			const auto evaluate = [&](const std::string& expression, bool answer, Values& values) {
				State::Expression e{ "return " + expression, answer, {} };
				s.begin();
				const bool ok = s.call(State::evaluate, &e);
				values = e.values;
				return ok;
			};
			// A colour is the same answer as a vector or as three numbers.
			const bool colour = check.call.starts_with("pixel(");
			const auto expect = [&](const std::string& expression, Values& values) {
				if (!evaluate(expression, true, values)) return false;
				if (colour) as_colour(values);
				return true;
			};
			Values given, wanted;
			if (!evaluate(check.call, false, given)) {
				r.state = CodeResult::State::Broken;
				r.error = explained();
				if (!m_Error) m_Error = r.error;
				continue;
			}
			r.given = written(given);
			if (colour) as_colour(given);
			if (expect(check.answer, wanted) && same(given, wanted)) {
				r.state = CodeResult::State::Passed;
				continue;
			}
			r.state = CodeResult::State::Failed;
			for (const CodeCheck::Hint& hint : check.hints) {
				Values when;
				if (hint.when.empty() || (expect(hint.when, when) && same(given, when))) {
					r.hint = hint.text;
					break;
				}
			}
		}

		if (exercise.draws && !s.runaway) {
			s.begin();
			if (!s.call(State::run_picture, const_cast<std::string*>(&exercise.picture)) && !m_Error) m_Error = explained();
		}
	}

	CodeRun::~CodeRun() {
		if (m_State->L) lua_close(m_State->L);
	}

	int CodeRun::passed() const {
		return static_cast<int>(std::count_if(m_Results.begin(), m_Results.end(),
			[](const CodeResult& r) { return r.state == CodeResult::State::Passed; }));
	}

	bool CodeRun::draws() const { return m_State->pixel != LUA_NOREF && !m_State->runaway; }

	bool CodeRun::pixel(double u, double v, float rgb[3]) {
		State& s = *m_State;
		lua_State* L = s.L;
		if (!draws()) return false;
		// A picture is a hundred thousand of these: the function stays on the stack from one
		// to the next, over what tells its errors.
		if (lua_gettop(L) != 2) {
			lua_settop(L, 0);
			lua_pushcfunction(L, State::on_error);
			lua_rawgeti(L, LUA_REGISTRYINDEX, s.pixel);
		}
		lua_pushvalue(L, 2);
		lua_pushnumber(L, u);
		lua_pushnumber(L, v);
		s.begin();
		s.held = true;
		if (!s.end(lua_pcall(L, 2, 3, 1))) {
			if (!m_PixelError) m_PixelError = explained();
			lua_settop(L, 0);
			return false;
		}
		double n[3] = { 0.0, 0.0, 0.0 };
		bool colour = false;
		if (lua_type(L, 3) == LUA_TNUMBER) {
			n[0] = lua_tonumber(L, 3);
			const bool three = lua_type(L, 4) == LUA_TNUMBER && lua_type(L, 5) == LUA_TNUMBER;
			colour = three || lua_isnil(L, 4); // one number alone is a grey
			n[1] = three ? lua_tonumber(L, 4) : n[0];
			n[2] = three ? lua_tonumber(L, 5) : n[0];
		} else {
			colour = s.get_vector(3, n);
		}
		colour = colour && !std::isnan(n[0]) && !std::isnan(n[1]) && !std::isnan(n[2]);
		if (!colour && !m_PixelError) {
			Values given;
			for (given.count = 3; given.count > 1 && lua_isnil(L, given.count + 2);) --given.count;
			for (int i = 0; i < given.count; ++i) s.get(i + 3, given.list[i]);
			m_PixelError = CodeError{ 0, s.told_to_stop ? std::string()
				: fmt(tr("A colour is three numbers from 0 to 1, or a vector, and here `pixel` gives `%s`."), written(given).c_str()) };
		}
		lua_settop(L, 2);
		for (int i = 0; i < 3; ++i) rgb[i] = colour ? static_cast<float>(std::clamp(n[i], 0.0, 1.0)) : 0.0f;
		return colour;
	}

	CodeRun::Probe CodeRun::probe(double u, double v) {
		State& s = *m_State;
		Probe probe;
		if (!draws()) return probe;
		State::Point p{ u, v, s.probe != LUA_NOREF ? s.probe : s.pixel, {} };
		s.begin();
		if (!s.call(State::call_at, &p)) {
			probe.error = explained();
			return probe;
		}
		if (s.probe == LUA_NOREF) {
			probe.answers.push_back({ "pixel(" + written(u) + ", " + written(v) + ")", written(p.values) });
			return probe;
		}
		// A name, then its values, up to the next name.
		for (int i = 0; i < p.values.count; ++i) {
			const Value& value = p.values.list[i];
			if (value.kind == Value::Text) probe.answers.push_back({ value.text, "" });
			else if (!probe.answers.empty()) probe.answers.back().value += (probe.answers.back().value.empty() ? "" : ", ") + written(value);
		}
		for (Answer& a : probe.answers)
			if (a.value.empty()) a.value = "nil"; // it gave nothing at all
		return probe;
	}

} // namespace editor::lessons
