#pragma once

// Code as text: its words told apart, for the code box to colour them (ui/code_box.hpp),
// and how far in a line of Lua goes. No ImGui here: the lessons' exercises and the tests
// use it on its own.

#include <string_view>
#include <vector>

namespace editor::ui {

	enum class CodeLanguage {
		Lua,  // what the reader writes
		Glsl, // what the graphics card runs
	};

	struct CodeToken {
		enum class Kind {
			Keyword, // function, local, if, nil... or GLSL's: float, uniform, #version...
			Name,
			Call,    // a name with its "(" after it: GLSL's vec3( too
			Number,
			String,
			Comment,
			Sign,    // everything else: + == ( , and what isn't of the language
		};
		Kind kind = Kind::Sign;
		int from = 0, to = 0; // its bytes, [from, to): a long string or comment may take lines
	};

	// `code`'s words in order, what's blank left out. Code that isn't finished, or isn't
	// of its language, has them too: it's read as it is being typed.
	std::vector<CodeToken> code_tokens(std::string_view code, CodeLanguage language);
	inline std::vector<CodeToken> lua_tokens(std::string_view code) { return code_tokens(code, CodeLanguage::Lua); }

	// How far in each block goes, in spaces.
	inline constexpr int kCodeIndent = 2;

	// The spaces a new line starts with when the line before it ends at `at`: as many as
	// that one, and a block's more if it opens one.
	int indent_after(std::string_view code, int at);

	// The spaces for the line that starts at `line`, if its first word closes a block or
	// goes on with it (end, else, elseif, until, "}", ")"): those of the line where the
	// block starts. -1 if it doesn't, or if there's no block to close.
	int closing_indent(std::string_view code, int line);

} // namespace editor::ui
