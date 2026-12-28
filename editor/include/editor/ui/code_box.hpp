#pragma once

// A box to write Lua code in: ImGui's text field (its caret, its selection, copy and
// paste, undo), with the code's words coloured, its lines numbered and one of them
// marked, and typed as code is:
//   Enter      starts the line as far in as it goes (ui/code_text.hpp)
//   Tab        goes on to the next block's column; with lines selected, takes them all
//              a block further in, and Shift+Tab a block back out
//   Backspace  before a line's first word, goes back a block
//   Home       goes to the line's first word, and then to its start
//   end, else  as they're typed at the start of a line, go where their block starts
//   Esc        leaves the box, what was written kept

#include "editor/ui/code_text.hpp"

#include <imgui.h>

#include <string>

namespace editor::ui {

	struct CodeBox {
		int marked = 0;         // a line shown as wrong, from 1 (0: none)
		bool read_only = false; // to look at, to select and to copy
	};

	// The box, `size` big, at the cursor. True if the code changed.
	bool code_box(const char* id, std::string& code, const ImVec2& size, const CodeBox& options = {});
	// How high a box is that shows `lines` of code.
	float code_box_height(int lines);

	// A few lines of code to read, at the cursor, in the same colours.
	void code_text(const std::string& code);
	// The same in a box of its own, `width` wide, for a page of words: over them, the
	// language's name and where they're from, if that's said. Lines too long for it make
	// the letters smaller.
	void code_block(const std::string& code, CodeLanguage language, const std::string& from, float width);

} // namespace editor::ui
