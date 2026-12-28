#pragma once

// What the lesson figures (learn/figures.hpp) draw with: a figure's frame on the
// screen, and the pieces of the plane drawn on it: the grid and axes, arrows,
// labels, angles. Internal to learn/figures*.cpp.

#include "editor/learn/figures.hpp"
#include "editor/ui/i18n.hpp"
#include "editor/ui/rich_text.hpp"
#include "editor/ui/ui.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace editor {

	// A figure's frame on the screen: where its units are, and the mouse on it.
	struct FigureCanvas {
		ImDrawList* dl = nullptr;
		ImVec2 p0{}, p1{};  // the figure on the screen
		ImVec2 centre{};    // where the figure's origin is
		float scale = 1.0f; // pixels per unit
		float s = 1.0f;     // the UI's scale
		float fs = 15.0f;   // the font's size
		ImVec2 mouse{};
		bool hovered = false, active = false, pressed = false;
		bool taken = false; // this press went to a handle or to the slider

		ImVec2 screen(ImVec2 w) const { return { centre.x + w.x * scale, centre.y - w.y * scale }; }
		ImVec2 world(ImVec2 p) const { return { (p.x - centre.x) / scale, (centre.y - p.y) / scale }; }
		ImVec2 lo() const { return world({ p0.x, p1.y }); } // the corner at the bottom left, in units
		ImVec2 hi() const { return world({ p1.x, p0.y }); } // and at the top right
	};

	namespace fig {

		namespace col = ui::col;

		constexpr float kPi = 3.14159265358979f;

		inline ImU32 rgba(const ImVec4& c, float alpha) { return ImGui::GetColorU32(col::alpha(c, c.w * alpha)); }

		inline ImVec2 add(ImVec2 a, ImVec2 b) { return { a.x + b.x, a.y + b.y }; }
		inline ImVec2 sub(ImVec2 a, ImVec2 b) { return { a.x - b.x, a.y - b.y }; }
		inline ImVec2 mul(ImVec2 a, float s) { return { a.x * s, a.y * s }; }
		inline float dot(ImVec2 a, ImVec2 b) { return a.x * b.x + a.y * b.y; }
		inline float cross(ImVec2 a, ImVec2 b) { return a.x * b.y - a.y * b.x; }
		inline float length(ImVec2 a) { return std::sqrt(dot(a, a)); }
		inline ImVec2 perp(ImVec2 a) { return { -a.y, a.x }; }
		inline bool same(ImVec2 a, ImVec2 b) { return std::abs(a.x - b.x) < 1e-3f && std::abs(a.y - b.y) < 1e-3f; }
		inline bool zero(ImVec2 a) { return same(a, { 0.0f, 0.0f }); }
		// A point turned about the origin by `a` radians, anticlockwise.
		inline ImVec2 rotate(ImVec2 p, float a) {
			const float c = std::cos(a), s = std::sin(a);
			return { p.x * c - p.y * s, p.x * s + p.y * c };
		}
		// The direction `a` radians from +x, anticlockwise; or from straight up, clockwise; and
		// a vector made one long.
		inline ImVec2 unit(float a) { return { std::cos(a), std::sin(a) }; }
		inline ImVec2 from_up(float a) { return { std::sin(a), std::cos(a) }; }
		inline ImVec2 normalized(ImVec2 v) {
			const float l = length(v);
			return l > 1e-6f ? mul(v, 1.0f / l) : v;
		}
		inline float degrees(float radians) { return radians * 180.0f / kPi; }
		inline float radians(float degrees) { return degrees * kPi / 180.0f; }
		inline float rounded(float v, float step = 0.01f) { return std::round(v / step) * step; }
		inline float mix(float a, float b, float t) { return a + (b - a) * t; }

		// The yellow of light arriving, of a shadow ray that reaches its light, and of
		// whatever a figure marks to be looked at (as the Path Inspector draws it).
		constexpr ImVec4 kLight{ 1.0f, 0.84f, 0.35f, 1.0f };

		// Words in a formula, in the language being shown: \text{...}.
		inline std::string tex_words(const char* english) { return std::string("\\text{") + tr(english) + "}"; }

		// A number as the figures write it: whole, or to two places at most.
		inline std::string num(float v) {
			if (std::abs(v - std::round(v)) < 1e-3f) return std::to_string(static_cast<int>(std::lround(v)));
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%.2f", v);
			std::string s = buf;
			while (s.back() == '0') s.pop_back();
			if (s.back() == '.') s.pop_back();
			return s;
		}
		inline std::string pair(ImVec2 v) { return "(" + num(v.x) + ", " + num(v.y) + ")"; }
		// A number in a formula where it is multiplied or squared: (-3), but 3.
		inline std::string term(float v) { return v < 0.0f ? "(" + num(v) + ")" : num(v); }

		// The plane: a line every unit, and the axes with their numbers.
		inline void grid(const FigureCanvas& c, bool axes) {
			const ImVec2 lo = c.lo(), hi = c.hi();
			const ImU32 line = rgba(col::border, 0.55f);
			for (int x = static_cast<int>(std::ceil(lo.x)); x <= static_cast<int>(std::floor(hi.x)); ++x)
				c.dl->AddLine(c.screen({ (float)x, lo.y }), c.screen({ (float)x, hi.y }), line);
			for (int y = static_cast<int>(std::ceil(lo.y)); y <= static_cast<int>(std::floor(hi.y)); ++y)
				c.dl->AddLine(c.screen({ lo.x, (float)y }), c.screen({ hi.x, (float)y }), line);
			if (!axes) return;

			const ImU32 axis = rgba(col::text_faint, 1.0f);
			c.dl->AddLine(c.screen({ lo.x, 0.0f }), c.screen({ hi.x, 0.0f }), axis, 1.5f * c.s);
			c.dl->AddLine(c.screen({ 0.0f, lo.y }), c.screen({ 0.0f, hi.y }), axis, 1.5f * c.s);
			// The numbers along them: every unit, or every other one when they're close.
			const float small = c.fs * 0.78f;
			ImFont* font = ImGui::GetFont();
			const int step = c.scale >= 30.0f * c.s ? 1 : 2;
			const ImU32 text = rgba(col::text_faint, 1.0f);
			for (int x = static_cast<int>(std::ceil(lo.x + 0.2f)); x <= static_cast<int>(std::floor(hi.x - 0.2f)); ++x) {
				if (x == 0 || x % step != 0) continue;
				const std::string t = x < 0 ? "\xE2\x88\x92" + std::to_string(-x) : std::to_string(x);
				const ImVec2 size = font->CalcTextSizeA(small, FLT_MAX, 0.0f, t.c_str());
				const ImVec2 at = c.screen({ (float)x, 0.0f });
				c.dl->AddLine(ImVec2(at.x, at.y - 3.0f * c.s), ImVec2(at.x, at.y + 3.0f * c.s), axis, 1.5f * c.s);
				c.dl->AddText(font, small, ImVec2(at.x - size.x * 0.5f, at.y + 4.0f * c.s), text, t.c_str());
			}
			for (int y = static_cast<int>(std::ceil(lo.y + 0.2f)); y <= static_cast<int>(std::floor(hi.y - 0.2f)); ++y) {
				if (y == 0 || y % step != 0) continue;
				const std::string t = y < 0 ? "\xE2\x88\x92" + std::to_string(-y) : std::to_string(y);
				const ImVec2 size = font->CalcTextSizeA(small, FLT_MAX, 0.0f, t.c_str());
				const ImVec2 at = c.screen({ 0.0f, (float)y });
				c.dl->AddLine(ImVec2(at.x - 3.0f * c.s, at.y), ImVec2(at.x + 3.0f * c.s, at.y), axis, 1.5f * c.s);
				c.dl->AddText(font, small, ImVec2(at.x - size.x - 6.0f * c.s, at.y - size.y * 0.5f), text, t.c_str());
			}
			// The axes' names, at their positive ends.
			const ImVec2 xe = c.screen({ hi.x, 0.0f }), ye = c.screen({ 0.0f, hi.y });
			c.dl->AddText(font, c.fs, ImVec2(xe.x - 14.0f * c.s, xe.y - c.fs - 4.0f * c.s), text, "x");
			c.dl->AddText(font, c.fs, ImVec2(ye.x + 6.0f * c.s, ye.y + 2.0f * c.s), text, "y");
		}

		// Words on the figure, not in a formula: at a point of the screen, or centred on
		// it; and smaller, as notes are.
		inline void words_at(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour) {
			c.dl->AddText(at, colour, text.c_str());
		}
		inline void words_centred(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour) {
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			c.dl->AddText(ImVec2(at.x - size.x * 0.5f, at.y), colour, text.c_str());
		}
		inline void small_words(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour, bool centred = false) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			if (centred) words_centred(c, at, text, colour);
			else words_at(c, at, text, colour);
			ImGui::PopFont();
		}
		// Words that end at `end`, half a line above it and half below: kept inside the
		// figure's left edge.
		inline void small_words_to(const FigureCanvas& c, ImVec2 end, const std::string& text, ImU32 colour) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			words_at(c, ImVec2(std::max(end.x - size.x, c.p0.x + 8.0f * c.s), end.y - size.y * 0.5f), text, colour);
			ImGui::PopFont();
		}

		inline void segment(const FigureCanvas& c, ImVec2 a, ImVec2 b, ImU32 colour, float thickness) {
			c.dl->AddLine(c.screen(a), c.screen(b), colour, thickness * c.s);
		}

		inline void dashed(const FigureCanvas& c, ImVec2 a_w, ImVec2 b_w, ImU32 colour, float thickness = 1.5f) {
			const ImVec2 a = c.screen(a_w), b = c.screen(b_w);
			const float len = length(sub(b, a)), dash = 5.0f * c.s;
			if (len < 1e-3f) return;
			const ImVec2 d = mul(sub(b, a), 1.0f / len);
			for (float t = 0.0f; t < len; t += 2.0f * dash)
				c.dl->AddLine(add(a, mul(d, t)), add(a, mul(d, std::min(t + dash, len))), colour, thickness * c.s);
		}

		inline void arrow(const FigureCanvas& c, ImVec2 from_w, ImVec2 to_w, ImU32 colour, float thickness = 2.5f) {
			const ImVec2 from = c.screen(from_w), to = c.screen(to_w);
			const ImVec2 d = sub(to, from);
			const float len = length(d), head = 11.0f * c.s;
			if (len < 1e-3f) return;
			const ImVec2 u = mul(d, 1.0f / len), n{ -u.y, u.x };
			const float h = std::min(head, len * 0.6f);
			const ImVec2 base = sub(to, mul(u, h));
			c.dl->AddLine(from, base, colour, thickness * c.s);
			c.dl->AddTriangleFilled(to, add(base, mul(n, h * 0.5f)), sub(base, mul(n, h * 0.5f)), colour);
		}

		inline void dot_at(const FigureCanvas& c, ImVec2 w, ImU32 colour, float r = 4.0f) {
			c.dl->AddCircleFilled(c.screen(w), r * c.s, colour, 16);
		}

		// A point that can be dragged: a ring around it while it's under the mouse.
		inline void handle(const FigureCanvas& c, ImVec2 w, ImU32 colour, bool hot) {
			const ImVec2 at = c.screen(w);
			c.dl->AddCircleFilled(at, 6.0f * c.s, colour, 20);
			c.dl->AddCircle(at, 6.0f * c.s, ImGui::GetColorU32(col::chrome), 20, 1.5f * c.s);
			if (hot) c.dl->AddCircle(at, 13.0f * c.s, ImGui::GetColorU32(col::alpha(col::accent, 0.75f)), 24, 1.5f * c.s);
		}

		// A label: a formula on a soft backing, so it reads over the lines. `at` is
		// its baseline's left end, on the screen.
		inline void label(const FigureCanvas& c, ImVec2 at, const std::string& latex, float size, ImU32 colour, float alpha = 1.0f) {
			if (alpha <= 0.01f) return;
			const ui::FormulaBox box = ui::formula_box(latex.c_str(), size);
			const ImVec2 pad(size * 0.25f, size * 0.12f);
			// As high as a line of text at least; a matrix reaches higher.
			const float ascent = std::max(box.ascent, size * 0.78f), descent = box.descent;
			// Kept inside the figure: pushed back in from an edge it would cross.
			const float margin = 4.0f * c.s;
			const float right = at.x + box.width + pad.x, bottom = at.y + descent + pad.y;
			if (right > c.p1.x - margin) at.x -= right - (c.p1.x - margin);
			if (at.x - pad.x < c.p0.x + margin) at.x = c.p0.x + margin + pad.x;
			if (bottom > c.p1.y - margin) at.y -= bottom - (c.p1.y - margin);
			if (at.y - ascent - pad.y < c.p0.y + margin) at.y = c.p0.y + margin + ascent + pad.y;
			c.dl->AddRectFilled(ImVec2(at.x - pad.x, at.y - ascent - pad.y), ImVec2(at.x + box.width + pad.x, at.y + descent + pad.y),
				rgba(col::chrome, 0.8f * alpha), size * 0.25f);
			ui::formula_at(c.dl, at, latex.c_str(), size, colour);
		}
		// A label beside a point of the figure, pushed `dx`, `dy` pixels (y down).
		inline void label_at(const FigureCanvas& c, ImVec2 w, float dx, float dy, const std::string& latex, ImU32 colour, float alpha = 1.0f, float scale = 1.0f) {
			const ImVec2 p = c.screen(w);
			label(c, ImVec2(p.x + dx * c.s, p.y + dy * c.s), latex, c.fs * scale, colour, alpha);
		}
		// A label in a corner of the figure, its first line `line` lines down.
		inline void corner_label(const FigureCanvas& c, int line, const std::string& latex, ImU32 colour, float alpha = 1.0f) {
			label(c, ImVec2(c.p0.x + 14.0f * c.s, c.p0.y + 12.0f * c.s + c.fs * (1.0f + 1.6f * line)), latex, c.fs, colour, alpha);
		}

		// A sentence at the figure's top left, `line` lines down, or on its last line (-1), as
		// big as fits in one.
		inline void sentence(const FigureCanvas& c, int line, const std::string& text, ImU32 colour) {
			const float room = c.p1.x - c.p0.x - 28.0f * c.s;
			const float full = ImGui::GetFont()->CalcTextSizeA(c.fs, FLT_MAX, 0.0f, text.c_str()).x;
			const float size = c.fs * std::min(1.0f, room / std::max(full, 1.0f)), pad = 4.0f * c.s;
			const ImVec2 at(c.p0.x + 14.0f * c.s, line < 0 ? c.p1.y - 11.0f * c.s - c.fs : c.p0.y + 11.0f * c.s + c.fs * 1.45f * static_cast<float>(line));
			c.dl->AddRectFilled(ImVec2(at.x - pad, at.y - pad * 0.5f), ImVec2(at.x + full * size / c.fs + pad, at.y + size + pad * 0.5f),
				rgba(col::chrome, 0.8f), pad);
			c.dl->AddText(ImGui::GetFont(), size, at, colour, text.c_str());
		}
		// A formula, centred on a point of the screen up and down, and across too, or from it
		// (`along` 0: it starts there, 0.5: centred, 1: it ends there).
		inline void formula(const FigureCanvas& c, ImVec2 at, const std::string& latex, float size, ImU32 colour, float along = 0.5f) {
			const ui::FormulaBox box = ui::formula_box(latex.c_str(), size);
			ui::formula_at(c.dl, ImVec2(at.x - box.width * along, at.y + (box.ascent - box.descent) * 0.5f), latex.c_str(), size, colour);
		}
		// The same in pieces, each in its own colour, at the figure's top left.
		struct Piece {
			std::string latex;
			ImVec4 colour;
		};
		inline void pieces(const FigureCanvas& c, const std::vector<Piece>& list, float alpha) {
			ImVec2 at(c.p0.x + 14.0f * c.s, c.p0.y + 12.0f * c.s + c.fs);
			for (const Piece& p : list) {
				ui::formula_at(c.dl, at, p.latex.c_str(), c.fs, rgba(p.colour, alpha));
				at.x += ui::formula_size(p.latex.c_str(), c.fs).x;
			}
		}
		// Small words over a plate, from a point of the screen.
		inline void plate_words(const FigureCanvas& c, ImVec2 at, const char* text, ImU32 colour, float alpha) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const ImVec2 size = ImGui::CalcTextSize(text);
			ImGui::PopFont();
			c.dl->AddRectFilled(ImVec2(at.x - 4.0f * c.s, at.y - 1.0f * c.s), ImVec2(at.x + size.x + 4.0f * c.s, at.y + size.y + 1.0f * c.s), rgba(col::chrome, alpha));
			small_words(c, at, text, colour);
		}
		// A number to three places, for a direction: two aren't enough to divide by.
		inline std::string fine(float v) {
			std::string t = fmt("%.3f", v);
			while (t.back() == '0') t.pop_back();
			if (t.back() == '.') t.pop_back();
			return t == "-0" ? "0" : t;
		}
		// A part of the figure with units of its own, on a panel with its name: the plane, with
		// its axes, or nothing on it yet.
		inline FigureCanvas panel(const FigureCanvas& c, ImVec2 lo, ImVec2 hi, float unit, const char* name, bool axes = true) {
			FigureCanvas p = c;
			p.p0 = c.screen({ lo.x, hi.y });
			p.p1 = c.screen({ hi.x, lo.y });
			p.centre = mul(add(p.p0, p.p1), 0.5f);
			p.scale = c.scale * unit;
			const bool over = c.mouse.x >= p.p0.x && c.mouse.x <= p.p1.x && c.mouse.y >= p.p0.y && c.mouse.y <= p.p1.y;
			p.hovered = c.hovered && over;
			p.pressed = c.pressed && over;
			c.dl->PushClipRect(p.p0, p.p1, true);
			c.dl->AddRectFilled(p.p0, p.p1, rgba(col::field, 0.45f), 6.0f * c.s);
			if (axes) grid(p, true);
			c.dl->PopClipRect();
			c.dl->AddRect(p.p0, p.p1, rgba(col::border, 1.0f), 6.0f * c.s);
			plate_words(c, add(p.p0, ImVec2(9.0f * c.s, 5.0f * c.s)), name, rgba(col::text_dim, 1.0f), 0.8f);
			return p;
		}

		// The surface a figure stands on: a line across, its inside hatched below it.
		inline void ground_line(const FigureCanvas& c, float y, float alpha = 1.0f) {
			const float s = c.s;
			const float ys = c.screen({ 0.0f, y }).y;
			c.dl->AddRectFilled(ImVec2(c.p0.x, ys), c.p1, rgba(col::text_faint, 0.14f * alpha));
			for (float x = c.p0.x - 20.0f * s; x < c.p1.x; x += 14.0f * s)
				c.dl->AddLine(ImVec2(x + 10.0f * s, ys + 1.0f * s), ImVec2(x, ys + 11.0f * s), rgba(col::text_faint, 0.6f * alpha), 1.0f * s);
			c.dl->AddLine(ImVec2(c.p0.x, ys), ImVec2(c.p1.x, ys), rgba(col::text_dim, alpha), 2.5f * s);
		}

		// The sun, or a lamp as far as it: a disc and its rays, a ring round it while it's
		// under the mouse.
		inline void sun(const FigureCanvas& c, ImVec2 at, bool hot) {
			const ImVec2 p = c.screen(at);
			for (int k = 0; k < 8; ++k) {
				const ImVec2 u = unit(static_cast<float>(k) * kPi / 4.0f);
				c.dl->AddLine(add(p, mul(u, 15.0f * c.s)), add(p, mul(u, 21.0f * c.s)), rgba(kLight, 1.0f), 2.0f * c.s);
			}
			c.dl->AddCircleFilled(p, 11.0f * c.s, rgba(kLight, 1.0f), 24);
			if (hot) c.dl->AddCircle(p, 26.0f * c.s, rgba(col::accent, 0.75f), 32, 1.5f * c.s);
		}

		// An arc around `at` from direction `a` to direction `b` (the smaller way round), `r` pixels out.
		inline void angle_arc(const FigureCanvas& c, ImVec2 at_w, ImVec2 a, ImVec2 b, float r, ImU32 colour) {
			float a0 = -std::atan2(a.y, a.x), a1 = -std::atan2(b.y, b.x); // on the screen, y down
			float d = a1 - a0;
			while (d > kPi) d -= 2.0f * kPi;
			while (d < -kPi) d += 2.0f * kPi;
			const ImVec2 at = c.screen(at_w);
			c.dl->PathArcTo(at, r * c.s, std::min(a0, a0 + d), std::max(a0, a0 + d), 32);
			c.dl->PathStroke(colour, 0, 2.0f * c.s);
		}

		// The little square that marks a right angle at `at`, between directions `u` and `v`.
		inline void right_angle(const FigureCanvas& c, ImVec2 at_w, ImVec2 u, ImVec2 v, ImU32 colour) {
			const float k = 10.0f * c.s;
			const ImVec2 at = c.screen(at_w);
			const auto dir = [](ImVec2 w) {
				const ImVec2 sdir{ w.x, -w.y };
				const float l = length(sdir);
				return l > 1e-5f ? mul(sdir, 1.0f / l) : ImVec2(0.0f, 0.0f);
			};
			const ImVec2 su = mul(dir(u), k), sv = mul(dir(v), k);
			c.dl->AddLine(add(at, su), add(add(at, su), sv), colour, 1.5f * c.s);
			c.dl->AddLine(add(add(at, su), sv), add(at, sv), colour, 1.5f * c.s);
		}

		// A minus sign: the true one when the font has it, a hyphen otherwise.
		inline const char* minus_sign() { return ImGui::GetFont()->IsGlyphInFont(0x2212) ? "\xE2\x88\x92" : "-"; }

		// The projection figure's camera, seen from the side: the eye on the camera's
		// axis, and the image, so tall, cut into so many pixels, counted from the top.
		constexpr float kEyeX = -5.5f, kImageHalf = 1.2f;
		constexpr int kPixels = 8;

		// The pixel a point's image lands on, with the image `focal` in front of the eye;
		// -1 when the image misses it, or the point is behind the eye.
		inline int pixel_hit(ImVec2 q, float focal) {
			const float z = q.x - kEyeX;
			if (z <= 0.05f) return -1;
			const float y = focal * q.y / z;
			if (std::abs(y) >= kImageHalf) return -1;
			return static_cast<int>((kImageHalf - y) / (2.0f * kImageHalf / static_cast<float>(kPixels))) + 1;
		}

		// An F, as three strokes: the shape that shows how the plane was moved, turned,
		// mirrored or stretched (it looks different every way round).
		inline const ImVec2 kFStrokes[3][2] = {
			{ { 0.0f, 0.0f }, { 0.0f, 2.0f } },
			{ { 0.0f, 2.0f }, { 1.2f, 2.0f } },
			{ { 0.0f, 1.1f }, { 0.85f, 1.1f } },
		};

		// The frames figure's point P, two along and one up on its object's own axes, and
		// where that is in the world, the object at `origin` turned by `degrees`.
		constexpr float kFramesPx = 2.0f, kFramesPy = 1.0f;
		inline ImVec2 frames_point(ImVec2 origin, float degrees) {
			return add(origin, rotate({ kFramesPx, kFramesPy }, degrees * kPi / 180.0f));
		}

		// The matrices a random "matrix" goal picks from, each with what it does.
		inline const std::vector<std::pair<std::string, std::vector<float>>>& named_matrices() {
			static const std::vector<std::pair<std::string, std::vector<float>>> list = {
				{ N_("turns the plane a quarter turn anticlockwise"), { 0.0f, -1.0f, 1.0f, 0.0f } },
				{ N_("turns the plane a quarter turn clockwise"), { 0.0f, 1.0f, -1.0f, 0.0f } },
				{ N_("turns the plane half a turn"), { -1.0f, 0.0f, 0.0f, -1.0f } },
				{ N_("mirrors the plane in the y axis"), { -1.0f, 0.0f, 0.0f, 1.0f } },
				{ N_("mirrors the plane in the x axis"), { 1.0f, 0.0f, 0.0f, -1.0f } },
				{ N_("makes everything twice as wide"), { 2.0f, 0.0f, 0.0f, 1.0f } },
				{ N_("makes everything half as tall"), { 1.0f, 0.0f, 0.0f, 0.5f } },
				{ N_("makes everything twice as big"), { 2.0f, 0.0f, 0.0f, 2.0f } },
				{ N_("shears the plane to the right, more the higher up"), { 1.0f, 1.0f, 0.0f, 1.0f } },
			};
			return list;
		}

		// =================================================================
		// 3D: space seen from a view that turns (the figures of space, and the camera)
		// =================================================================

		struct V3 {
			float x = 0.0f, y = 0.0f, z = 0.0f;
		};
		inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
		inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		inline V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
		inline float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
		inline V3 cross3(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
		inline float length3(V3 a) { return std::sqrt(dot3(a, a)); }
		inline V3 normalize3(V3 a) {
			const float l = length3(a);
			return l > 1e-6f ? a * (1.0f / l) : a;
		}
		inline std::string triple(V3 v) { return "(" + num(v.x) + ", " + num(v.y) + ", " + num(v.z) + ")"; }

		// Space on the figure, as seen from a direction turned by yaw and pitch, looking
		// at `target`: drawn flat (orthographic), so lengths across the view stay true.
		struct View3 {
			ImVec2 centre{};
			float scale = 1.0f;
			V3 target, right, up, fwd;
			ImVec2 screen(V3 p) const {
				const V3 d = p - target;
				return { centre.x + dot3(d, right) * scale, centre.y - dot3(d, up) * scale };
			}
			// The point of the ground (y = 0) under a point of the screen; false when the
			// ground is seen edge on.
			bool ground(ImVec2 s, V3& out) const {
				if (std::abs(fwd.y) < 0.12f) return false;
				const V3 q = target + right * ((s.x - centre.x) / scale) + up * ((centre.y - s.y) / scale);
				out = q + fwd * (-q.y / fwd.y);
				out.y = 0.0f;
				return true;
			}
		};

		inline View3 make_view(const FigureCanvas& c, float yaw, float pitch, V3 target, float units) {
			View3 v;
			v.centre = c.centre;
			v.scale = std::min(c.p1.x - c.p0.x, c.p1.y - c.p0.y) / units;
			v.target = target;
			// y up, x to the right and z towards the viewer when yaw and pitch are 0: the
			// right-handed axes Raytrail (and OpenGL) use.
			const V3 to_eye{ std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw) };
			v.fwd = to_eye * -1.0f;
			v.right = normalize3(cross3(v.fwd, { 0.0f, 1.0f, 0.0f }));
			v.up = cross3(v.right, v.fwd);
			return v;
		}

		inline void dashed_s(const FigureCanvas& c, ImVec2 a, ImVec2 b, ImU32 colour, float thickness = 1.5f) {
			const float len = length(sub(b, a)), dash = 5.0f * c.s;
			if (len < 1e-3f) return;
			const ImVec2 d = mul(sub(b, a), 1.0f / len);
			for (float t = 0.0f; t < len; t += 2.0f * dash)
				c.dl->AddLine(add(a, mul(d, t)), add(a, mul(d, std::min(t + dash, len))), colour, thickness * c.s);
		}

		inline void arrow_s(const FigureCanvas& c, ImVec2 from, ImVec2 to, ImU32 colour, float thickness = 2.5f) {
			const ImVec2 d = sub(to, from);
			const float len = length(d), head = 11.0f * c.s;
			if (len < 1e-3f) return;
			const ImVec2 u = mul(d, 1.0f / len), n{ -u.y, u.x };
			const float h = std::min(head, len * 0.6f);
			const ImVec2 base = sub(to, mul(u, h));
			c.dl->AddLine(from, base, colour, thickness * c.s);
			c.dl->AddTriangleFilled(to, add(base, mul(n, h * 0.5f)), sub(base, mul(n, h * 0.5f)), colour);
		}

		// The ground's grid (y = 0) and the three axes, x red, y green and z blue, each
		// with its whole units marked and its name at its end; fainter with `alpha` under 1.
		inline void axes3(const FigureCanvas& c, const View3& v, int extent, float alpha = 1.0f) {
			const ImU32 grid_col = rgba(col::border, 0.6f * alpha);
			const float e = static_cast<float>(extent);
			for (int i = -extent; i <= extent; ++i) {
				const float k = static_cast<float>(i);
				c.dl->AddLine(v.screen({ k, 0.0f, -e }), v.screen({ k, 0.0f, e }), grid_col, 1.0f);
				c.dl->AddLine(v.screen({ -e, 0.0f, k }), v.screen({ e, 0.0f, k }), grid_col, 1.0f);
			}
			const struct { V3 dir; ImVec4 colour; const char* name; bool down; } axes[] = {
				{ { 1.0f, 0.0f, 0.0f }, col::axis_x, "x", true },
				{ { 0.0f, 1.0f, 0.0f }, col::axis_y, "y", false },
				{ { 0.0f, 0.0f, 1.0f }, col::axis_z, "z", true },
			};
			const float small = c.fs * 0.75f;
			ImFont* font = ImGui::GetFont();
			for (const auto& a : axes) {
				if (a.down) c.dl->AddLine(v.screen(a.dir * -e), v.screen({}), rgba(a.colour, 0.35f * alpha), 1.5f * c.s);
				arrow_s(c, v.screen({}), v.screen(a.dir * (e + 0.7f)), rgba(a.colour, 0.9f * alpha), 2.0f);
				for (int i = 1; i <= extent; ++i) {
					const ImVec2 at = v.screen(a.dir * static_cast<float>(i));
					c.dl->AddCircleFilled(at, 2.5f * c.s, rgba(a.colour, 0.9f * alpha), 8);
					const std::string t = std::to_string(i);
					c.dl->AddText(font, small, ImVec2(at.x + 4.0f * c.s, at.y + 2.0f * c.s), rgba(col::text_faint, alpha), t.c_str());
				}
				const ImVec2 end = v.screen(a.dir * (e + 1.0f));
				c.dl->AddText(font, c.fs, ImVec2(end.x - c.fs * 0.3f, end.y - c.fs * 0.5f), rgba(a.colour, alpha), a.name);
			}
		}

		// The words that say a 3D figure turns.
		inline void turn_hint(const FigureCanvas& c) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			c.dl->AddText(ImVec2(c.p0.x + 12.0f * c.s, c.p1.y - ImGui::GetFontSize() - 10.0f * c.s), rgba(col::text_faint, 1.0f),
				tr(ICON_FA_ROTATE, "Drag the figure to turn the view"));
			ImGui::PopFont();
		}

	} // namespace fig

} // namespace editor
