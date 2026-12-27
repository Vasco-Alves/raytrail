#pragma once

// A link in rich text (ui/rich_text.hpp), [words](address): where its address ends.
// Shared by the page that draws the link and by the lessons' parser and test, which
// read its address too, so that all three take the same one.

#include <cstddef>
#include <string_view>

namespace editor::ui {

	// The ")" that closes the address starting at `from` (just past "]("), counting the
	// parentheses inside it in pairs, so that an address with its own is whole:
	// Wikipedia's Normal_(geometry). npos when the link doesn't close.
	inline size_t link_address_end(std::string_view text, size_t from) {
		int depth = 0;
		for (size_t i = from; i < text.size(); ++i) {
			if (text[i] == '(') ++depth;
			else if (text[i] == ')' && depth-- == 0) return i;
		}
		return std::string_view::npos;
	}

} // namespace editor::ui
