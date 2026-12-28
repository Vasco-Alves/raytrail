#include "editor/ui/rich_text.hpp"
#include "editor/ui/link_address.hpp"
#include "editor/ui/ui.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace editor::ui {

	namespace {

		// =================================================================
		// TEXT IN A FACE
		// =================================================================

		struct Face {
			bool bold = false;
			bool italic = false;
		};

		constexpr float kSlant = 0.21f; // italic: how far a glyph leans, per unit of height above the baseline

		// Whole pixels: text starts on a whole pixel (ImGui truncates where it
		// starts), so a fraction would make the second copy land 0, 1 or 2 pixels
		// over depending on where the word falls, and the words of a line look of
		// different weights.
		float bold_offset(float size) { return std::max(1.0f, std::round(size * 0.05f)); }

		ImU32 faded(ImU32 c, float alpha) {
			ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
			v.w *= alpha;
			return ImGui::ColorConvertFloat4ToU32(v);
		}

		// The font's own ascent, to place text by its baseline.
		float font_ascent(float size) { return ImGui::GetFont()->GetFontBaked(size)->Ascent; }

		float text_width(const char* begin, const char* end, float size, Face face) {
			float w = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, begin, end).x;
			if (face.bold) w += bold_offset(size);
			if (face.italic) w += size * 0.04f; // the slant leans past the advance
			return w;
		}

		// Text with its baseline at `baseline`: bold drawn twice, a whole pixel or two
		// apart from a whole pixel; italic slanted by moving its vertices.
		void draw_text(ImDrawList* dl, float x, float baseline, const char* begin, const char* end, float size, ImU32 col, Face face) {
			ImFont* font = ImGui::GetFont();
			const ImVec2 pos(std::floor(x), baseline - font_ascent(size));
			const int first = dl->VtxBuffer.Size;
			dl->AddText(font, size, pos, col, begin, end);
			if (face.bold) dl->AddText(font, size, ImVec2(pos.x + bold_offset(size), pos.y), col, begin, end);
			if (face.italic) {
				for (int i = first; i < dl->VtxBuffer.Size; ++i) {
					ImDrawVert& v = dl->VtxBuffer[i];
					v.pos.x += (baseline - v.pos.y) * kSlant;
				}
			}
		}

		// The height of capitals and of the parts below the baseline, as a
		// formula lays out its pieces (the font's own ascent leaves too much room).
		float cap_ascent(float size) { return size * 0.74f; }
		float text_descent(float size) { return size * 0.22f; }

		// =================================================================
		// FORMULAS: parsed into a tree of boxes, measured, then drawn
		// =================================================================

		struct Box {
			float width = 0.0f, ascent = 0.0f, descent = 0.0f;
		};

		struct Node {
			enum class Kind { Row, Text, Frac, Sqrt, Scripts, Space, Bars, Matrix };
			Kind kind = Kind::Row;
			std::string text;   // Text: UTF-8
			Face face;          // Text
			float gap = 0.0f;   // Text: space each side, in ems (an operator); Space: its width, in ems
			float after = 0.0f; // Text and Scripts: space after it, in ems (a comma)
			float before = 0.0f; // Text and Scripts: space before it, in ems (an operator's name, such as sin, after a symbol)
			bool twice = false; // Bars: a double bar (a norm)
			int cols = 0;       // Matrix: its columns (its kids are its cells, row by row; its text, "pmatrix" or "bmatrix")
			std::vector<std::unique_ptr<Node>> kids; // Row: items; Frac: num, den; Sqrt: body; Scripts: base, sup, sub (null when absent)
			// Measured:
			float size = 0.0f;
			Box box;
			float sup_shift = 0.0f, sub_shift = 0.0f; // Scripts
			std::vector<float> col_w, row_a, row_d;   // Matrix: each column's width, each row's ascent and descent
		};
		using NodePtr = std::unique_ptr<Node>;

		NodePtr make(Node::Kind kind) {
			auto n = std::make_unique<Node>();
			n->kind = kind;
			return n;
		}

		NodePtr text_node(std::string text, Face face, float gap = 0.0f) {
			auto n = make(Node::Kind::Text);
			n->text = std::move(text);
			n->face = face;
			n->gap = gap;
			return n;
		}

		// The minus sign, if the font has it.
		const char* minus_sign() {
			return ImGui::GetFont()->IsGlyphInFont(0x2212) ? "\xE2\x88\x92" : "-";
		}

		struct Command {
			const char* name;
			const char* glyph; // UTF-8
			float gap;         // space each side, in ems: 0 none, 0.17 a binary operator, 0.22 a relation
			bool italic;
		};

		// What a backslash command draws, when it is a symbol.
		const Command* find_command(const std::string& name) {
			static const Command commands[] = {
				{ "alpha", "\xCE\xB1", 0, true }, { "beta", "\xCE\xB2", 0, true }, { "gamma", "\xCE\xB3", 0, true },
				{ "delta", "\xCE\xB4", 0, true }, { "epsilon", "\xCE\xB5", 0, true }, { "theta", "\xCE\xB8", 0, true },
				{ "lambda", "\xCE\xBB", 0, true }, { "mu", "\xCE\xBC", 0, true }, { "pi", "\xCF\x80", 0, true },
				{ "rho", "\xCF\x81", 0, true }, { "sigma", "\xCF\x83", 0, true }, { "tau", "\xCF\x84", 0, true },
				{ "phi", "\xCF\x86", 0, true }, { "omega", "\xCF\x89", 0, true },
				{ "Gamma", "\xCE\x93", 0, false }, { "Delta", "\xCE\x94", 0, false }, { "Theta", "\xCE\x98", 0, false },
				{ "Lambda", "\xCE\x9B", 0, false }, { "Pi", "\xCE\xA0", 0, false }, { "Sigma", "\xCE\xA3", 0, false },
				{ "Phi", "\xCE\xA6", 0, false }, { "Omega", "\xCE\xA9", 0, false },
				{ "cdot", "\xC2\xB7", 0.17f, false }, { "times", "\xC3\x97", 0.17f, false }, { "pm", "\xC2\xB1", 0.17f, false },
				{ "leq", "\xE2\x89\xA4", 0.22f, false }, { "geq", "\xE2\x89\xA5", 0.22f, false }, { "neq", "\xE2\x89\xA0", 0.22f, false },
				{ "approx", "\xE2\x89\x88", 0.22f, false }, { "to", "\xE2\x86\x92", 0.22f, false }, { "infty", "\xE2\x88\x9E", 0, false },
				{ "ldots", "\xE2\x80\xA6", 0, false }, { "partial", "\xE2\x88\x82", 0, true },
				{ "int", "\xE2\x88\xAB", 0.08f, false }, { "sum", "\xE2\x88\x91", 0.08f, false },
			};
			for (const Command& c : commands)
				if (name == c.name) return &c;
			return nullptr;
		}

		// A recursive-descent parser for the LaTeX subset.
		struct Parser {
			const char* p;
			const char* end;

			bool at_end() const { return p >= end; }

			// Items up to `stop` ('}', or 0 for the end), as one row.
			NodePtr row(char stop) {
				auto r = make(Node::Kind::Row);
				while (!at_end() && *p != stop) append(*r);
				if (!at_end() && *p == stop) ++p;
				return r;
			}

			// The next item onto row `r`, or a script onto its last item.
			void append(Node& r) {
				if (*p == '^' || *p == '_') {
					const bool sup = *p == '^';
					++p;
					NodePtr script = item();
					if (!script) return;
					// The script hangs on the item before it (an empty one if none).
					if (r.kids.empty() || r.kids.back()->kind != Node::Kind::Scripts) {
						auto s = make(Node::Kind::Scripts);
						s->kids.resize(3);
						s->kids[0] = r.kids.empty() ? make(Node::Kind::Row) : std::move(r.kids.back());
						if (!r.kids.empty()) r.kids.pop_back();
						// The spaces round an operator's name go round its scripts too: log_2 N.
						std::swap(s->before, s->kids[0]->before);
						std::swap(s->after, s->kids[0]->after);
						r.kids.push_back(std::move(s));
					}
					r.kids.back()->kids[sup ? 1 : 2] = std::move(script);
					return;
				}
				if (NodePtr n = item()) r.kids.push_back(std::move(n));
			}

			// {word}: what's in the braces (an environment's name).
			std::string braced() {
				std::string word;
				while (!at_end() && *p == ' ') ++p;
				if (at_end() || *p != '{') return word;
				++p;
				while (!at_end() && *p != '}') word += *p++;
				if (!at_end()) ++p;
				return word;
			}

			// A matrix's cells, & between them and \\ between rows, up to \end{...}.
			NodePtr matrix(const std::string& env) {
				auto m = make(Node::Kind::Matrix);
				m->text = env;
				std::vector<std::vector<NodePtr>> rows(1);
				rows.back().push_back(make(Node::Kind::Row));
				while (!at_end()) {
					while (!at_end() && *p == ' ') ++p;
					if (at_end()) break;
					if (*p == '&') {
						++p;
						rows.back().push_back(make(Node::Kind::Row));
					} else if (p[0] == '\\' && p + 1 < end && p[1] == '\\') {
						p += 2;
						rows.emplace_back();
						rows.back().push_back(make(Node::Kind::Row));
					} else if (end - p >= 4 && std::strncmp(p, "\\end", 4) == 0) {
						p += 4;
						braced();
						break;
					} else {
						append(*rows.back().back());
					}
				}
				// A last row left empty (a \\ before \end) is no row.
				if (rows.size() > 1 && rows.back().size() == 1 && rows.back().back()->kids.empty()) rows.pop_back();
				for (const auto& r : rows) m->cols = std::max(m->cols, static_cast<int>(r.size()));
				for (auto& r : rows) {
					while (static_cast<int>(r.size()) < m->cols) r.push_back(make(Node::Kind::Row));
					for (auto& cell : r) m->kids.push_back(std::move(cell));
				}
				return m;
			}

			// One item: a group, a command, a run of letters or digits, a symbol.
			NodePtr item() {
				while (!at_end() && *p == ' ') ++p;
				if (at_end()) return nullptr;
				const char c = *p;
				if (c == '{') {
					++p;
					return row('}');
				}
				if (c == '\\') {
					++p;
					std::string name;
					while (!at_end() && std::isalpha(static_cast<unsigned char>(*p))) name += *p++;
					if (name.empty() && !at_end()) name = *p++; // \, \; \!
					return command(name);
				}
				if (std::isalpha(static_cast<unsigned char>(c))) {
					// Letter by letter, as TeX sets them: each its own italic symbol.
					return text_node(std::string(1, *p++), { false, true });
				}
				if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
					const char* start = p;
					while (!at_end() && (std::isdigit(static_cast<unsigned char>(*p)) || *p == '.')) ++p;
					return text_node(std::string(start, p), {});
				}
				++p;
				switch (c) {
				case '+': return text_node("+", {}, 0.17f);
				case '-': return text_node(minus_sign(), {}, 0.17f);
				case '=': case '<': case '>': return text_node(std::string(1, c), {}, 0.22f);
				case ',': {
					// Punctuation: a thin space after it, as TeX sets it.
					NodePtr comma = text_node(",", {}, 0.0f);
					comma->after = 0.17f;
					return comma;
				}
				case '|': {
					auto b = make(Node::Kind::Bars);
					b->twice = false;
					return b;
				}
				default:
					if (static_cast<unsigned char>(c) >= 0x80) {
						// A UTF-8 character written as is: keep it whole.
						const char* start = p - 1;
						while (!at_end() && (static_cast<unsigned char>(*p) & 0xC0) == 0x80) ++p;
						return text_node(std::string(start, p), {});
					}
					return text_node(std::string(1, c), {});
				}
			}

			NodePtr command(const std::string& name) {
				if (name == "frac") {
					auto f = make(Node::Kind::Frac);
					f->kids.push_back(item_or_empty());
					f->kids.push_back(item_or_empty());
					return f;
				}
				if (name == "sqrt") {
					auto s = make(Node::Kind::Sqrt);
					s->kids.push_back(item_or_empty());
					return s;
				}
				if (name == "mathbf") {
					NodePtr body = item_or_empty();
					embolden(*body);
					return body;
				}
				if (name == "text") {
					// Words as written, spaces and all.
					std::string words;
					while (!at_end() && *p == ' ') ++p;
					if (!at_end() && *p == '{') {
						++p;
						while (!at_end() && *p != '}') words += *p++;
						if (!at_end()) ++p;
					}
					return text_node(words, {});
				}
				if (name == "lVert" || name == "rVert" || name == "Vert") {
					auto b = make(Node::Kind::Bars);
					b->twice = true;
					return b;
				}
				if (name == "left" || name == "right") return item(); // the delimiter after it, as is
				if (name == "begin") {
					const std::string env = braced();
					if (env == "pmatrix" || env == "bmatrix" || env == "matrix") return matrix(env);
					return text_node(env, {});
				}
				if (name == "end") {
					braced();
					return nullptr;
				}
				if (name == "sin" || name == "cos" || name == "tan" || name == "log" || name == "exp" || name == "arccos" || name == "arcsin" ||
					name == "max" || name == "min") {
					NodePtr fn = text_node(name, {});
					fn->before = 0.17f; // kept only after a symbol (see unary_signs)
					fn->after = 0.17f;
					return fn;
				}
				if (name == ",") return space(0.17f);
				if (name == ";") return space(0.28f);
				if (name == "quad") return space(1.0f);
				if (name == "!") return space(-0.17f);
				if (const Command* c = find_command(name)) return text_node(c->glyph, { false, c->italic }, c->gap);
				return text_node(name, {}); // unknown: shown as written, to be seen
			}

			NodePtr item_or_empty() {
				NodePtr n = item();
				return n ? std::move(n) : make(Node::Kind::Row);
			}

			static NodePtr space(float ems) {
				auto s = make(Node::Kind::Space);
				s->gap = ems;
				return s;
			}

			static void embolden(Node& n) {
				if (n.kind == Node::Kind::Text) n.face = { true, false };
				for (auto& k : n.kids)
					if (k) embolden(*k);
			}
		};

		// A binary operator with nothing before it (a sign: -x) takes no space; nor does
		// an operator's name (sin) at the start, or after an operator, a bracket or a space.
		void unary_signs(Node& n) {
			if (n.kind == Node::Kind::Row) {
				for (size_t i = 0; i < n.kids.size(); ++i) {
					Node& k = *n.kids[i];
					if (k.kind != Node::Kind::Text && k.kind != Node::Kind::Scripts) continue;
					const bool after_nothing = i == 0 ||
						(n.kids[i - 1]->kind == Node::Kind::Text && (n.kids[i - 1]->gap > 0.0f || n.kids[i - 1]->text == "(" ||
						n.kids[i - 1]->text == ","));
					if (after_nothing && k.gap > 0.0f && k.gap < 0.2f) k.gap = 0.0f;
					if (k.before > 0.0f && (after_nothing || n.kids[i - 1]->kind == Node::Kind::Space)) k.before = 0.0f;
				}
			}
			for (auto& k : n.kids)
				if (k) unary_signs(*k);
		}

		NodePtr parse(const char* latex) {
			Parser parser{ latex, latex + std::strlen(latex) };
			NodePtr root = parser.row(0);
			unary_signs(*root);
			return root;
		}

		// The size scripts and fractions take, from their parent's.
		float smaller(float size, float base) { return std::max(size * 0.72f, base * 0.5f); }

		void measure(Node& n, float size, float base) {
			n.size = size;
			Box& b = n.box;
			switch (n.kind) {
			case Node::Kind::Text:
				b.width = text_width(n.text.data(), n.text.data() + n.text.size(), size, n.face) + 2.0f * n.gap * size + (n.before + n.after) * size;
				b.ascent = cap_ascent(size);
				b.descent = text_descent(size);
				break;
			case Node::Kind::Space:
				b = { n.gap * size, 0.0f, 0.0f };
				break;
			case Node::Kind::Bars:
				b = { size * (n.twice ? 0.42f : 0.26f), cap_ascent(size) + size * 0.06f, text_descent(size) + size * 0.04f };
				break;
			case Node::Kind::Row:
				b = {};
				for (auto& k : n.kids) {
					measure(*k, size, base);
					b.width += k->box.width;
					b.ascent = std::max(b.ascent, k->box.ascent);
					b.descent = std::max(b.descent, k->box.descent);
				}
				if (n.kids.empty()) b = { 0.0f, cap_ascent(size), text_descent(size) };
				break;
			case Node::Kind::Frac: {
				const float s = smaller(size, base) * 1.08f;
				Node& num = *n.kids[0];
				Node& den = *n.kids[1];
				measure(num, s, base);
				measure(den, s, base);
				const float axis = size * 0.27f, gap = size * 0.14f, bar = std::max(1.0f, size * 0.055f);
				b.width = std::max(num.box.width, den.box.width) + size * 0.24f;
				b.ascent = axis + bar * 0.5f + gap + num.box.descent + num.box.ascent;
				b.descent = den.box.ascent + gap + bar * 0.5f - axis + den.box.descent;
				break;
			}
			case Node::Kind::Sqrt: {
				Node& body = *n.kids[0];
				measure(body, size, base);
				const float bar = std::max(1.0f, size * 0.055f);
				b.width = size * 0.62f + body.box.width + size * 0.1f;
				b.ascent = body.box.ascent + size * 0.16f + bar;
				b.descent = body.box.descent + size * 0.06f;
				break;
			}
			case Node::Kind::Matrix: {
				const int cols = std::max(1, n.cols);
				const int rows = static_cast<int>(n.kids.size()) / cols;
				n.col_w.assign(cols, 0.0f);
				n.row_a.assign(rows, cap_ascent(size));
				n.row_d.assign(rows, text_descent(size));
				for (int i = 0; i < static_cast<int>(n.kids.size()); ++i) {
					Node& cell = *n.kids[i];
					measure(cell, size, base);
					n.col_w[i % cols] = std::max(n.col_w[i % cols], cell.box.width);
					n.row_a[i / cols] = std::max(n.row_a[i / cols], cell.box.ascent);
					n.row_d[i / cols] = std::max(n.row_d[i / cols], cell.box.descent);
				}
				const float col_gap = size * 0.8f, row_gap = size * 0.3f, bracket = size * 0.45f;
				float w = 2.0f * bracket, h = 0.0f;
				for (int c = 0; c < cols; ++c) w += n.col_w[c] + (c > 0 ? col_gap : 0.0f);
				for (int r = 0; r < rows; ++r) h += n.row_a[r] + n.row_d[r] + (r > 0 ? row_gap : 0.0f);
				// Centred on the math axis, a little above the baseline.
				const float axis = size * 0.27f;
				b.width = w;
				b.ascent = h * 0.5f + axis + size * 0.12f;
				b.descent = h * 0.5f - axis + size * 0.12f;
				break;
			}
			case Node::Kind::Scripts: {
				Node& base_node = *n.kids[0];
				measure(base_node, size, base);
				b = base_node.box;
				float scripts_w = 0.0f;
				const float s = smaller(size, base);
				if (n.kids[1]) {
					Node& sup = *n.kids[1];
					measure(sup, s, base);
					n.sup_shift = std::max(size * 0.42f, base_node.box.ascent - sup.box.ascent * 0.5f);
					b.ascent = std::max(b.ascent, n.sup_shift + sup.box.ascent);
					scripts_w = std::max(scripts_w, sup.box.width);
				}
				if (n.kids[2]) {
					Node& sub = *n.kids[2];
					measure(sub, s, base);
					// Beside letters, as low as a letter's tail reaches: any lower, and a comma
					// after it looks like an apostrophe. Beside something taller, at its foot.
					n.sub_shift = std::max(size * 0.2f, base_node.box.descent - size * 0.02f);
					b.descent = std::max(b.descent, n.sub_shift + sub.box.descent);
					scripts_w = std::max(scripts_w, sub.box.width);
				}
				b.width = (n.before + n.after) * size + base_node.box.width + scripts_w + size * 0.08f;
				break;
			}
			}
		}

		void draw(const Node& n, ImDrawList* dl, float x, float baseline, ImU32 col) {
			const float size = n.size;
			switch (n.kind) {
			case Node::Kind::Text:
				draw_text(dl, x + (n.gap + n.before) * size, baseline, n.text.data(), n.text.data() + n.text.size(), size, col, n.face);
				break;
			case Node::Kind::Space:
				break;
			case Node::Kind::Bars: {
				const float t = std::max(1.0f, size * 0.06f);
				const float top = baseline - n.box.ascent, bottom = baseline + n.box.descent;
				const float mid = x + n.box.width * 0.5f;
				if (n.twice) {
					dl->AddLine(ImVec2(mid - size * 0.07f, top), ImVec2(mid - size * 0.07f, bottom), col, t);
					dl->AddLine(ImVec2(mid + size * 0.07f, top), ImVec2(mid + size * 0.07f, bottom), col, t);
				} else {
					dl->AddLine(ImVec2(mid, top), ImVec2(mid, bottom), col, t);
				}
				break;
			}
			case Node::Kind::Row: {
				float cx = x;
				for (const auto& k : n.kids) {
					draw(*k, dl, cx, baseline, col);
					cx += k->box.width;
				}
				break;
			}
			case Node::Kind::Frac: {
				const Node& num = *n.kids[0];
				const Node& den = *n.kids[1];
				const float axis = size * 0.27f, gap = size * 0.14f, bar = std::max(1.0f, size * 0.055f);
				const float bar_y = baseline - axis;
				dl->AddLine(ImVec2(x + size * 0.06f, bar_y), ImVec2(x + n.box.width - size * 0.06f, bar_y), col, bar);
				draw(num, dl, x + (n.box.width - num.box.width) * 0.5f, bar_y - bar * 0.5f - gap - num.box.descent, col);
				draw(den, dl, x + (n.box.width - den.box.width) * 0.5f, bar_y + bar * 0.5f + gap + den.box.ascent, col);
				break;
			}
			case Node::Kind::Sqrt: {
				const Node& body = *n.kids[0];
				const float bar = std::max(1.0f, size * 0.055f);
				const float rw = size * 0.62f;
				const float top = baseline - body.box.ascent - size * 0.16f - bar * 0.5f;
				const float bottom = baseline + body.box.descent + size * 0.02f;
				const float mid = baseline - body.box.ascent * 0.38f;
				// The radical: a little rise, a long fall to the bottom, a long climb to the bar.
				dl->AddLine(ImVec2(x + size * 0.04f, mid + size * 0.04f), ImVec2(x + rw * 0.28f, mid - size * 0.04f), col, bar);
				dl->AddLine(ImVec2(x + rw * 0.28f, mid - size * 0.04f), ImVec2(x + rw * 0.55f, bottom), col, bar * 1.7f);
				dl->AddLine(ImVec2(x + rw * 0.55f, bottom), ImVec2(x + rw, top), col, bar);
				dl->AddLine(ImVec2(x + rw, top), ImVec2(x + n.box.width, top), col, bar);
				draw(body, dl, x + rw + size * 0.05f, baseline, col);
				break;
			}
			case Node::Kind::Matrix: {
				const int cols = std::max(1, n.cols);
				const int rows = static_cast<int>(n.kids.size()) / cols;
				const float col_gap = size * 0.8f, row_gap = size * 0.3f, bracket = size * 0.45f;
				const float top = baseline - n.box.ascent, bottom = baseline + n.box.descent;
				float y = top + size * 0.12f;
				for (int r = 0; r < rows; ++r) {
					const float row_baseline = y + n.row_a[r];
					float cx = x + bracket;
					for (int c = 0; c < cols; ++c) {
						const Node& cell = *n.kids[r * cols + c];
						draw(cell, dl, cx + (n.col_w[c] - cell.box.width) * 0.5f, row_baseline, col);
						cx += n.col_w[c] + col_gap;
					}
					y = row_baseline + n.row_d[r] + row_gap;
				}
				const float t = std::max(1.0f, size * 0.06f);
				const float l = x + bracket * 0.35f, r = x + n.box.width - bracket * 0.35f;
				if (n.text == "bmatrix") {
					const float serif = bracket * 0.4f;
					dl->AddLine(ImVec2(l, top), ImVec2(l, bottom), col, t);
					dl->AddLine(ImVec2(l, top), ImVec2(l + serif, top), col, t);
					dl->AddLine(ImVec2(l, bottom), ImVec2(l + serif, bottom), col, t);
					dl->AddLine(ImVec2(r, top), ImVec2(r, bottom), col, t);
					dl->AddLine(ImVec2(r, top), ImVec2(r - serif, top), col, t);
					dl->AddLine(ImVec2(r, bottom), ImVec2(r - serif, bottom), col, t);
				} else if (n.text == "pmatrix") {
					const float bow = bracket * 0.45f, mid = (top + bottom) * 0.5f;
					dl->AddBezierQuadratic(ImVec2(l + bow, top), ImVec2(l - bow, mid), ImVec2(l + bow, bottom), col, t);
					dl->AddBezierQuadratic(ImVec2(r - bow, top), ImVec2(r + bow, mid), ImVec2(r - bow, bottom), col, t);
				}
				break;
			}
			case Node::Kind::Scripts: {
				const Node& base_node = *n.kids[0];
				x += n.before * size;
				draw(base_node, dl, x, baseline, col);
				const float sx = x + base_node.box.width + size * 0.03f;
				if (n.kids[1]) draw(*n.kids[1], dl, sx, baseline - n.sup_shift, col);
				if (n.kids[2]) draw(*n.kids[2], dl, sx, baseline + n.sub_shift, col);
				break;
			}
			}
		}

		// =================================================================
		// PARAGRAPHS
		// =================================================================

		struct Piece {
			enum class Kind { Word, Space, Formula, Display };
			Kind kind = Kind::Word;
			std::string text; // a word, or a formula's LaTeX
			Face face;
			bool code = false;         // of a code span, its spaces too
			bool opens = false, closes = false; // the span's first word, its last
			int link = -1;    // the link it is part of (an index into the paragraph's addresses), or -1
			NodePtr formula;  // Formula, Display: laid out
			float width = 0.0f, ascent = 0.0f, descent = 0.0f;
		};

		// A link's address, if it is one a link may open: a web page.
		bool web_address(const std::string& url) {
			return url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0;
		}

		// Splits a paragraph into words, spaces and formulas, in their faces; a
		// link's words are marked with its address, kept in `urls`.
		std::vector<Piece> tokenize(const char* text, std::vector<std::string>& urls) {
			std::vector<Piece> pieces;
			Face face;
			std::string word;
			bool word_code = false;
			int link = -1;
			const char* link_end = nullptr; // where the link's words end, at "]("
			const char* after_link = nullptr; // past its ")"
			const auto flush = [&]() {
				if (word.empty()) return;
				Piece w;
				w.text = word;
				w.face = face;
				w.code = word_code;
				w.link = link;
				pieces.push_back(std::move(w));
				word.clear();
			};
			for (const char* p = text; *p;) {
				if (link >= 0 && p == link_end) {
					flush();
					link = -1;
					p = after_link;
					continue;
				}
				if (p[0] == '[' && link < 0) {
					// [words](address): a link, if it closes on the same paragraph.
					const char* mid = std::strstr(p + 1, "](");
					const size_t end = mid ? link_address_end(mid + 2, 0) : std::string_view::npos;
					const char* close = end != std::string_view::npos ? mid + 2 + end : nullptr;
					if (close) {
						flush();
						link = static_cast<int>(urls.size());
						urls.emplace_back(mid + 2, close);
						link_end = mid;
						after_link = close + 1;
						++p;
						continue;
					}
				}
				if (p[0] == '\\' && p[1] == '$') {
					word += '$';
					p += 2;
				} else if (p[0] == '$') {
					flush();
					const bool display = p[1] == '$';
					const char* start = p + (display ? 2 : 1);
					const char* close = std::strstr(start, display ? "$$" : "$");
					if (!close) close = start + std::strlen(start);
					Piece f;
					f.kind = display ? Piece::Kind::Display : Piece::Kind::Formula;
					f.text.assign(start, close);
					pieces.push_back(std::move(f));
					p = *close ? close + (display ? 2 : 1) : close;
				} else if (p[0] == '`') {
					flush();
					const char* close = std::strchr(p + 1, '`');
					if (!close) close = p + std::strlen(p);
					// A code span breaks at its spaces like the rest, what's on a line in one box.
					std::string code(p + 1, close);
					size_t i = 0;
					const size_t first = pieces.size();
					while (i < code.size()) {
						const size_t sp = code.find(' ', i);
						const std::string w = code.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
						if (!w.empty()) {
							Piece c;
							c.text = w;
							c.code = true;
							pieces.push_back(std::move(c));
						}
						if (sp == std::string::npos) break;
						pieces.push_back({ Piece::Kind::Space });
						pieces.back().code = true;
						i = sp + 1;
					}
					for (size_t k = first; k < pieces.size(); ++k)
						if (pieces[k].kind == Piece::Kind::Word) {
							pieces[k].opens = true;
							break;
						}
					for (size_t k = pieces.size(); k > first; --k)
						if (pieces[k - 1].kind == Piece::Kind::Word) {
							pieces[k - 1].closes = true;
							break;
						}
					p = *close ? close + 1 : close;
				} else if (p[0] == '*' && p[1] == '*') {
					flush();
					face.bold = !face.bold;
					p += 2;
				} else if (p[0] == '*' && p[1] == ' ' && word.empty() && !pieces.empty() && pieces.back().kind == Piece::Kind::Space) {
					word += *p++; // on its own, it multiplies: 2 * a
				} else if (p[0] == '*') {
					flush();
					face.italic = !face.italic;
					p += 1;
				} else if (p[0] == ' ' || p[0] == '\n') {
					flush();
					if (pieces.empty() || pieces.back().kind != Piece::Kind::Space) {
						Piece space{ Piece::Kind::Space };
						space.link = link; // underlined with the link's words
						pieces.push_back(std::move(space));
					}
					++p;
				} else {
					word += *p++;
				}
			}
			flush();
			return pieces;
		}

		struct Line {
			size_t first = 0, last = 0; // pieces [first, last)
			float width = 0.0f, ascent = 0.0f, descent = 0.0f;
			bool display = false;
		};

	} // namespace

	ImVec2 formula_size(const char* latex, float size) {
		NodePtr root = parse(latex);
		measure(*root, size, size);
		return ImVec2(root->box.width, root->box.ascent + root->box.descent);
	}

	FormulaBox formula_box(const char* latex, float size) {
		NodePtr root = parse(latex);
		measure(*root, size, size);
		return { root->box.width, root->box.ascent, root->box.descent };
	}

	ImVec2 formula_at(ImDrawList* dl, ImVec2 pos, const char* latex, float size, ImU32 color) {
		NodePtr root = parse(latex);
		measure(*root, size, size);
		draw(*root, dl, pos.x, pos.y, color);
		return ImVec2(root->box.width, root->box.ascent + root->box.descent);
	}

	float rich_text(const char* text, float width, const RichStyle& style) {
		const float size = style.size > 0.0f ? style.size : ImGui::GetFontSize();
		if (width <= 0.0f) width = ImGui::GetContentRegionAvail().x;
		const ImU32 base_col = faded(style.color ? style.color : ImGui::GetColorU32(ImGuiCol_Text), style.alpha);
		const ImU32 code_col = faded(ImGui::GetColorU32(col::accent_text), style.alpha);
		const ImU32 code_bg = faded(ImGui::GetColorU32(col::field), style.alpha);
		const float code_pad = size * 0.22f;
		const float space_w = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, " ").x;

		// Measure.
		std::vector<std::string> urls;
		std::vector<Piece> pieces = tokenize(text, urls);
		for (Piece& p : pieces) {
			switch (p.kind) {
			case Piece::Kind::Word:
				p.width = text_width(p.text.data(), p.text.data() + p.text.size(), size, p.face) + (p.opens ? code_pad : 0.0f) + (p.closes ? code_pad : 0.0f);
				p.ascent = cap_ascent(size);
				p.descent = text_descent(size);
				break;
			case Piece::Kind::Space:
				p.width = space_w;
				break;
			case Piece::Kind::Formula:
			case Piece::Kind::Display: {
				float fs = p.kind == Piece::Kind::Display ? size * 1.15f : size;
				p.formula = parse(p.text.c_str());
				measure(*p.formula, fs, fs);
				// A displayed formula wider than the column is set smaller to fit, down to
				// two thirds of its size (past that it would be too small to read: it runs over).
				if (p.kind == Piece::Kind::Display && p.formula->box.width > width) {
					fs *= std::max(0.66f, 0.98f * width / p.formula->box.width);
					p.formula = parse(p.text.c_str());
					measure(*p.formula, fs, fs);
				}
				p.width = p.formula->box.width;
				p.ascent = p.formula->box.ascent;
				p.descent = p.formula->box.descent;
				break;
			}
			}
		}

		// Break into lines: words and inline formulas flow; a displayed formula
		// takes a line of its own.
		std::vector<Line> lines;
		Line line;
		const auto close_line = [&](size_t end) {
			line.last = end;
			// No space at either end of a line.
			while (line.last > line.first && pieces[line.last - 1].kind == Piece::Kind::Space) line.width -= pieces[--line.last].width;
			if (line.last > line.first || line.display) lines.push_back(line);
			line = Line{};
			line.first = end;
		};
		for (size_t i = 0; i < pieces.size(); ++i) {
			const Piece& p = pieces[i];
			if (p.kind == Piece::Kind::Display) {
				close_line(i);
				line.display = true;
				line.width = p.width;
				line.ascent = p.ascent;
				line.descent = p.descent;
				close_line(i + 1);
				continue;
			}
			if (p.kind == Piece::Kind::Space && line.first == i) {
				++line.first; // nothing starts with a space
				continue;
			}
			// Pieces with no space between them (a bracket and the italics it opens on, a
			// formula and its comma) are one word: it goes on the line whole, or on the next.
			const bool has_content = line.last > line.first;
			const bool glued = i > 0 && pieces[i - 1].kind != Piece::Kind::Space;
			if (p.kind != Piece::Kind::Space && has_content && !glued) {
				float word = 0.0f;
				size_t k = i;
				for (; k < pieces.size() && pieces[k].kind != Piece::Kind::Space && pieces[k].kind != Piece::Kind::Display; ++k)
					word += pieces[k].width;
				// The box of a code span the line may break goes on a little past its last word.
				if (pieces[k - 1].code && !pieces[k - 1].closes) word += code_pad;
				if (line.width + word > width) close_line(i);
			}
			line.width += p.width;
			line.ascent = std::max(line.ascent, p.ascent);
			line.descent = std::max(line.descent, p.descent);
			line.last = i + 1;
		}
		close_line(pieces.size());

		// Where each piece goes: the lines, one under the other.
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float leading = size * 0.42f;
		struct Placed {
			float x, baseline;
		};
		std::vector<Placed> placed(pieces.size(), Placed{ 0.0f, 0.0f });
		float y = origin.y;
		for (const Line& l : lines) {
			const float ascent = std::max(l.ascent, cap_ascent(size));
			const float descent = std::max(l.descent, text_descent(size));
			const float gap = l.display ? size * 0.5f : 0.0f;
			const float baseline = y + gap + ascent;
			// A displayed formula centred; one still too wide starts where the text does.
			float x = origin.x + (l.display ? std::max(0.0f, (width - l.width) * 0.5f) : 0.0f);
			for (size_t i = l.first; i < l.last; ++i) {
				placed[i] = { x, baseline };
				x += pieces[i].width;
			}
			y = baseline + descent + gap + leading;
		}
		const float height = std::max(0.0f, y - origin.y - leading);

		// The link under the mouse: underlined, the hand, its address, and a click opens it.
		int hovered_link = -1;
		if (!urls.empty() && style.alpha > 0.5f && ImGui::IsWindowHovered()) {
			for (size_t i = 0; i < pieces.size() && hovered_link < 0; ++i) {
				const Piece& p = pieces[i];
				if (p.link < 0 || p.kind == Piece::Kind::Space) continue;
				const ImVec2 a(placed[i].x, placed[i].baseline - cap_ascent(size) - size * 0.15f);
				const ImVec2 b(placed[i].x + p.width, placed[i].baseline + text_descent(size) + size * 0.1f);
				if (ImGui::IsMouseHoveringRect(a, b)) hovered_link = p.link;
			}
		}
		if (hovered_link >= 0) {
			const std::string& url = urls[hovered_link];
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			ImGui::SetTooltip("%s", url.c_str());
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && web_address(url)) {
				if (ImGuiPlatformIO& io = ImGui::GetPlatformIO(); io.Platform_OpenInShellFn)
					io.Platform_OpenInShellFn(ImGui::GetCurrentContext(), url.c_str());
			}
		}

		// Draw.
		const ImU32 link_col = faded(ImGui::GetColorU32(col::accent_text), style.alpha);
		for (size_t i = 0; i < pieces.size(); ++i) {
			const Piece& p = pieces[i];
			const float x = placed[i].x, baseline = placed[i].baseline;
			const ImU32 colour = p.link >= 0 ? link_col : base_col;
			switch (p.kind) {
			case Piece::Kind::Word:
				if (p.code) {
					// The box of all the span's words on this line, drawn with the first of them.
					const auto with = [&](size_t a, size_t b) { return a < b && pieces[b].code && placed[b].baseline == baseline; };
					size_t before = i, last = i;
					while (before > 0 && pieces[before - 1].kind == Piece::Kind::Space && pieces[before - 1].code) --before;
					if (p.opens || before == i || before == 0 || placed[before - 1].baseline != baseline) {
						for (size_t k = i; !pieces[last].closes && ++k < pieces.size() && pieces[k].code;)
							if (pieces[k].kind == Piece::Kind::Word) {
								if (!with(last, k)) break;
								last = k;
							}
						const float left = x - (p.opens ? 0.0f : code_pad), right = placed[last].x + pieces[last].width + (pieces[last].closes ? 0.0f : code_pad);
						dl->AddRectFilled(ImVec2(left, baseline - cap_ascent(size) - size * 0.12f),
							ImVec2(right, baseline + text_descent(size) + size * 0.06f), code_bg, size * 0.18f);
					}
					draw_text(dl, x + (p.opens ? code_pad : 0.0f), baseline, p.text.data(), p.text.data() + p.text.size(), size, code_col, {});
				} else {
					draw_text(dl, x, baseline, p.text.data(), p.text.data() + p.text.size(), size, colour, p.face);
				}
				break;
			case Piece::Kind::Formula:
			case Piece::Kind::Display:
				draw(*p.formula, dl, x, baseline, colour);
				break;
			case Piece::Kind::Space:
				break;
			}
			// A link is underlined while the mouse is on it, its spaces too (not
			// one that ends a line).
			if (p.link >= 0 && p.link == hovered_link && (p.kind != Piece::Kind::Space ||
				(i + 1 < pieces.size() && pieces[i + 1].link == p.link && placed[i + 1].baseline == baseline))) {
				const float u = baseline + std::max(1.0f, size * 0.09f);
				dl->AddLine(ImVec2(x, u), ImVec2(x + p.width, u), link_col, std::max(1.0f, size * 0.06f));
			}
		}
		ImGui::Dummy(ImVec2(width, height));
		return height;
	}

} // namespace editor::ui
