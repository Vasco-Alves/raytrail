#pragma once

// Rich text for lesson pages, drawn straight into the window: paragraphs of
// words in their styles, wrapped to a width, and formulas typeset from a small
// part of LaTeX, inline or on a line of their own. Bold and italic are made
// from the one face the editor has (drawn twice a hair apart, and slanted).
//
// The markup of a paragraph:
//   **bold**   *italic*   `code`   $formula$ (inline)   $$formula$$ (on its own line, centred)
//   (a * with a space on each side is no mark: it multiplies, 2 * a)
//   [words](https://address): a link, opened in the browser (web addresses only;
//   parentheses in the address go in pairs, as in Wikipedia's Normal_(geometry))
// A formula: letters in italic, digits and operators upright, spaced as TeX
// spaces them; a^{b} a_{b} \frac{a}{b} \sqrt{x} \mathbf{x} (bold, upright: a
// vector) \text{words} \cdot \pm \times \leq \geq \neq \approx \to \infty \int \sum
// \lVert x \rVert (a norm) \, \; \quad (spaces), \sin \cos \tan \log \exp \arccos \arcsin
// \max \min (upright), matrices (\begin{bmatrix} a & b \\ c & d \end{bmatrix}, in
// square brackets; pmatrix, in round ones), and the Greek letters (\alpha ... \omega,
// \Delta ...). A formula on a line of its own too wide for it is set smaller.

#include <imgui.h>

namespace editor::ui {

	struct RichStyle {
		float size = 0.0f;  // 0: the window's font size
		ImU32 color = 0;    // 0: the text colour
		float alpha = 1.0f; // over every colour, for a page fading in or out
	};

	// A paragraph at the cursor, wrapped to `width` (0: what the window has
	// left); the cursor moves below it. Returns its height.
	float rich_text(const char* text, float width = 0.0f, const RichStyle& style = {});

	// A formula, its baseline's left end at `pos` (a figure's label). Returns its size.
	ImVec2 formula_at(ImDrawList* draw_list, ImVec2 pos, const char* latex, float size, ImU32 color);
	ImVec2 formula_size(const char* latex, float size);

	// A formula's extent: its width, and how far it reaches above and below its
	// baseline (a matrix reaches well above it).
	struct FormulaBox {
		float width = 0.0f, ascent = 0.0f, descent = 0.0f;
	};
	FormulaBox formula_box(const char* latex, float size);

} // namespace editor::ui
