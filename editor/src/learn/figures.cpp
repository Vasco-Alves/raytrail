#include "editor/learn/figures.hpp"
#include "editor/ui/ease.hpp"
#include "editor/ui/rich_text.hpp"
#include "editor/ui/ui.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>

namespace editor {

	using lessons::Figure;
	using Kind = lessons::Figure::Kind;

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

	namespace {

		namespace col = ui::col;

		constexpr float kPi = 3.14159265358979f;

		ImU32 rgba(const ImVec4& c, float alpha) { return ImGui::GetColorU32(col::alpha(c, c.w * alpha)); }

		ImVec2 add(ImVec2 a, ImVec2 b) { return { a.x + b.x, a.y + b.y }; }
		ImVec2 sub(ImVec2 a, ImVec2 b) { return { a.x - b.x, a.y - b.y }; }
		ImVec2 mul(ImVec2 a, float s) { return { a.x * s, a.y * s }; }
		float dot(ImVec2 a, ImVec2 b) { return a.x * b.x + a.y * b.y; }
		float cross(ImVec2 a, ImVec2 b) { return a.x * b.y - a.y * b.x; }
		float length(ImVec2 a) { return std::sqrt(dot(a, a)); }
		ImVec2 perp(ImVec2 a) { return { -a.y, a.x }; }
		bool same(ImVec2 a, ImVec2 b) { return std::abs(a.x - b.x) < 1e-3f && std::abs(a.y - b.y) < 1e-3f; }
		bool zero(ImVec2 a) { return same(a, { 0.0f, 0.0f }); }

		// A number as the figures write it: whole, or to two places at most.
		std::string num(float v) {
			if (std::abs(v - std::round(v)) < 1e-3f) return std::to_string(static_cast<int>(std::lround(v)));
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%.2f", v);
			std::string s = buf;
			while (s.back() == '0') s.pop_back();
			if (s.back() == '.') s.pop_back();
			return s;
		}
		std::string pair(ImVec2 v) { return "(" + num(v.x) + ", " + num(v.y) + ")"; }
		// A number in a formula where it is multiplied or squared: (-3), but 3.
		std::string term(float v) { return v < 0.0f ? "(" + num(v) + ")" : num(v); }

		// The plane: a line every unit, and the axes with their numbers.
		void grid(const FigureCanvas& c, bool axes) {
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

		void segment(const FigureCanvas& c, ImVec2 a, ImVec2 b, ImU32 colour, float thickness) {
			c.dl->AddLine(c.screen(a), c.screen(b), colour, thickness * c.s);
		}

		void dashed(const FigureCanvas& c, ImVec2 a_w, ImVec2 b_w, ImU32 colour, float thickness = 1.5f) {
			const ImVec2 a = c.screen(a_w), b = c.screen(b_w);
			const float len = length(sub(b, a)), dash = 5.0f * c.s;
			if (len < 1e-3f) return;
			const ImVec2 d = mul(sub(b, a), 1.0f / len);
			for (float t = 0.0f; t < len; t += 2.0f * dash)
				c.dl->AddLine(add(a, mul(d, t)), add(a, mul(d, std::min(t + dash, len))), colour, thickness * c.s);
		}

		void arrow(const FigureCanvas& c, ImVec2 from_w, ImVec2 to_w, ImU32 colour, float thickness = 2.5f) {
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

		void dot_at(const FigureCanvas& c, ImVec2 w, ImU32 colour, float r = 4.0f) {
			c.dl->AddCircleFilled(c.screen(w), r * c.s, colour, 16);
		}

		// A point that can be dragged: a ring around it while it's under the mouse.
		void handle(const FigureCanvas& c, ImVec2 w, ImU32 colour, bool hot) {
			const ImVec2 at = c.screen(w);
			c.dl->AddCircleFilled(at, 6.0f * c.s, colour, 20);
			c.dl->AddCircle(at, 6.0f * c.s, ImGui::GetColorU32(col::chrome), 20, 1.5f * c.s);
			if (hot) c.dl->AddCircle(at, 13.0f * c.s, ImGui::GetColorU32(col::alpha(col::accent, 0.75f)), 24, 1.5f * c.s);
		}

		// A label: a formula on a soft backing, so it reads over the lines. `at` is
		// its baseline's left end, on the screen.
		void label(const FigureCanvas& c, ImVec2 at, const std::string& latex, float size, ImU32 colour, float alpha = 1.0f) {
			if (alpha <= 0.01f) return;
			const ImVec2 s = ui::formula_size(latex.c_str(), size);
			const ImVec2 pad(size * 0.25f, size * 0.12f);
			const float ascent = size * 0.78f;
			// Kept inside the figure: pushed back in from an edge it would cross.
			const float margin = 4.0f * c.s;
			const float right = at.x + s.x + pad.x, bottom = at.y - ascent + s.y + pad.y;
			if (right > c.p1.x - margin) at.x -= right - (c.p1.x - margin);
			if (at.x - pad.x < c.p0.x + margin) at.x = c.p0.x + margin + pad.x;
			if (bottom > c.p1.y - margin) at.y -= bottom - (c.p1.y - margin);
			if (at.y - ascent - pad.y < c.p0.y + margin) at.y = c.p0.y + margin + ascent + pad.y;
			c.dl->AddRectFilled(ImVec2(at.x - pad.x, at.y - ascent - pad.y), ImVec2(at.x + s.x + pad.x, at.y - ascent + s.y + pad.y),
				rgba(col::chrome, 0.8f * alpha), size * 0.25f);
			ui::formula_at(c.dl, at, latex.c_str(), size, colour);
		}
		// A label beside a point of the figure, pushed `dx`, `dy` pixels (y down).
		void label_at(const FigureCanvas& c, ImVec2 w, float dx, float dy, const std::string& latex, ImU32 colour, float alpha = 1.0f, float scale = 1.0f) {
			const ImVec2 p = c.screen(w);
			label(c, ImVec2(p.x + dx * c.s, p.y + dy * c.s), latex, c.fs * scale, colour, alpha);
		}
		// A label in a corner of the figure, its first line `line` lines down.
		void corner_label(const FigureCanvas& c, int line, const std::string& latex, ImU32 colour, float alpha = 1.0f) {
			label(c, ImVec2(c.p0.x + 14.0f * c.s, c.p0.y + 12.0f * c.s + c.fs * (1.0f + 1.6f * line)), latex, c.fs, colour, alpha);
		}

		// An arc around `at` from direction `a` to direction `b` (the smaller way round), `r` pixels out.
		void angle_arc(const FigureCanvas& c, ImVec2 at_w, ImVec2 a, ImVec2 b, float r, ImU32 colour) {
			float a0 = -std::atan2(a.y, a.x), a1 = -std::atan2(b.y, b.x); // on the screen, y down
			float d = a1 - a0;
			while (d > kPi) d -= 2.0f * kPi;
			while (d < -kPi) d += 2.0f * kPi;
			const ImVec2 at = c.screen(at_w);
			c.dl->PathArcTo(at, r * c.s, std::min(a0, a0 + d), std::max(a0, a0 + d), 32);
			c.dl->PathStroke(colour, 0, 2.0f * c.s);
		}

		// The little square that marks a right angle at `at`, between directions `u` and `v`.
		void right_angle(const FigureCanvas& c, ImVec2 at_w, ImVec2 u, ImVec2 v, ImU32 colour) {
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

		// The figure's word for a side of a test: on it, inside or outside.
		const char* minus_sign() { return ImGui::GetFont()->IsGlyphInFont(0x2212) ? "\xE2\x88\x92" : "-"; }

	} // namespace

	// ====================================================================
	// THE FIGURE AND ITS EXERCISE
	// ====================================================================

	void FigureView::reset() {
		*this = FigureView{};
	}

	void FigureView::start(Kind kind) {
		m_Started = true;
		m_Kind = kind;
		m_Parts.clear();
		m_Drag = m_Hot = -1;
		m_SliderDrag = false;
		switch (kind) {
		case Kind::Point: m_Handles = { { 3.0f, 2.0f } }; break;
		case Kind::Vector: m_Handles = { { -3.0f, -1.0f }, { 2.0f, 2.0f } }; break;
		case Kind::VectorSum: m_Handles = { { 3.0f, 1.0f }, { 1.0f, 2.0f } }; m_K = 1.5f; break;
		case Kind::Length: m_Handles = { { 4.0f, 2.0f } }; break;
		case Kind::Dot: m_Handles = { { 4.0f, 1.0f }, { 1.0f, 3.0f } }; break;
		case Kind::Line: m_Handles = { { -3.0f, -1.0f }, { -1.0f, 0.0f }, { 2.0f, 2.0f } }; m_T = 1.5f; break;
		case Kind::Circle: m_Handles = { { 0.0f, 0.0f }, { 2.5f, 0.0f }, { 3.5f, 2.0f } }; break;
		case Kind::RayCircle:
		case Kind::RaySphere:
			m_Handles.clear();
			m_Origin = { -3.0f, -0.55f };
			m_Angle = 0.12f;
			m_Aimed = false;
			break;
		}
	}

	void FigureView::set_goal(const Figure& f) {
		std::vector<float> target = f.target;
		if (f.goal == "length" && !target.empty()) target = { target[0] * target[0] }; // kept squared
		if (f.goal == m_Goal && f.random == m_Random && (f.random || target == m_Target)) return;
		m_Goal = f.goal;
		m_Random = f.random;
		m_Target = target;
		m_Exercise.done = false;
		if (m_Random) pick_target();
	}

	void FigureView::pick_target() {
		const auto rnd = [&](int lo, int hi) { return static_cast<float>(std::uniform_int_distribution<int>(lo, hi)(m_Rng)); };
		const auto h = [&](size_t i) { return i < m_Handles.size() ? m_Handles[i] : ImVec2(0.0f, 0.0f); };
		// What the figure already is: a target it already meets would teach nothing.
		std::vector<float> now;
		if (m_Goal == "place") now = { h(0).x, h(0).y };
		else if (m_Goal == "make") now = { h(1).x - h(0).x, h(1).y - h(0).y };
		else if (m_Goal == "sum") now = { h(0).x + h(1).x, h(0).y + h(1).y };
		else if (m_Goal == "length") now = { dot(h(0), h(0)) };
		else if (m_Goal == "dot") now = { dot(h(0), h(1)) };
		const std::vector<float> old = m_Target;
		for (int tries = 0; tries < 50; ++tries) {
			if (m_Goal == "place") {
				m_Target = { rnd(-6, 6), rnd(-3, 3) };
			} else if (m_Goal == "make") {
				do m_Target = { rnd(-5, 5), rnd(-3, 3) };
				while (std::abs(m_Target[0]) + std::abs(m_Target[1]) < 2.0f);
			} else if (m_Goal == "sum") {
				do m_Target = { rnd(-6, 6), rnd(-3, 3) };
				while (m_Target[0] == 0.0f && m_Target[1] == 0.0f);
			} else if (m_Goal == "length") {
				const float x = rnd(1, 5), y = rnd(1, 3);
				m_Target = { x * x + y * y }; // the length's square: a whole number
			} else if (m_Goal == "dot") {
				do m_Target = { rnd(-12, 12) };
				while (m_Target[0] == 0.0f);
			}
			if (m_Target != old && m_Target != now) break;
		}
	}

	void FigureView::another() {
		if (!m_Random) return;
		pick_target();
		m_Exercise.done = false;
	}

	std::string FigureView::task_words(const std::string& task) const {
		std::string out = task;
		const auto replace = [&](const std::string& name, const std::string& value) {
			for (size_t at = out.find(name); at != std::string::npos; at = out.find(name, at + value.size()))
				out.replace(at, name.size(), value);
		};
		if (m_Target.size() >= 2) {
			replace("{x}", num(m_Target[0]));
			replace("{y}", num(m_Target[1]));
		}
		if (!m_Target.empty()) {
			replace("{k}", num(m_Target[0]));
			// A length kept squared: its root, written as a root unless it's whole.
			const float root = std::sqrt(m_Target[0]);
			replace("{length}", std::abs(root - std::round(root)) < 1e-3f ? num(root) : "\\sqrt{" + num(m_Target[0]) + "}");
		}
		return out;
	}

	float FigureView::part(const char* name, bool on) {
		float& v = m_Parts[name];
		v = ui::approach(v, on ? 1.0f : 0.0f, m_Dt);
		return v < 0.005f ? 0.0f : v;
	}

	void FigureView::drag_handles(FigureCanvas& c, float snap, int count) {
		const float grab = 14.0f * c.s;
		m_Hot = -1;
		float best = grab;
		for (int i = 0; i < std::min(count, static_cast<int>(m_Handles.size())); ++i) {
			const float d = length(sub(c.mouse, c.screen(m_Handles[i])));
			if (d < best && c.hovered) {
				best = d;
				m_Hot = i;
			}
		}
		if (c.pressed && !c.taken && m_Hot >= 0) {
			m_Drag = m_Hot;
			c.taken = true;
		}
		if (m_Drag >= count) m_Drag = -1;
		if (m_Drag >= 0 && c.active) {
			const ImVec2 lo = c.lo(), hi = c.hi();
			const float margin = 0.25f;
			ImVec2 w = c.world(c.mouse);
			w.x = std::clamp(w.x, lo.x + margin, hi.x - margin);
			w.y = std::clamp(w.y, lo.y + margin, hi.y - margin);
			if (snap > 0.0f) {
				w = { std::round(w.x / snap) * snap, std::round(w.y / snap) * snap };
				// Snapping may have stepped past the edge: one step back in.
				if (w.x > hi.x - margin) w.x -= snap;
				if (w.x < lo.x + margin) w.x += snap;
				if (w.y > hi.y - margin) w.y -= snap;
				if (w.y < lo.y + margin) w.y += snap;
			}
			m_Handles[m_Drag] = w;
			m_Hot = m_Drag;
		}
		if (m_Hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	}

	void FigureView::slider(FigureCanvas& c, const char* name, float& value, float lo, float hi, float step, ImU32 colour) {
		const float s = c.s;
		const float w = 190.0f * s;
		const float x1 = c.p1.x - 20.0f * s, x0 = x1 - w;
		const float y = c.p1.y - 20.0f * s;
		const ImVec2 hit0(x0 - 10.0f * s, y - 12.0f * s), hit1(x1 + 10.0f * s, y + 12.0f * s);
		const bool over = c.hovered && c.mouse.x >= hit0.x && c.mouse.x <= hit1.x && c.mouse.y >= hit0.y && c.mouse.y <= hit1.y;
		if (c.pressed && !c.taken && over) {
			m_SliderDrag = true;
			c.taken = true;
		}
		if (m_SliderDrag && c.active) {
			const float f = std::clamp((c.mouse.x - x0) / w, 0.0f, 1.0f);
			value = lo + f * (hi - lo);
			if (step > 0.0f) value = std::round(value / step) * step;
			value = std::clamp(value, lo, hi);
		}
		if (over || m_SliderDrag) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

		// A backing, the track with a mark at each whole number, the knob, and its value.
		const std::string text = std::string(name) + " = " + num(value);
		const float text_w = ui::formula_size(text.c_str(), c.fs).x;
		c.dl->AddRectFilled(ImVec2(x0 - text_w - 30.0f * s, y - 15.0f * s), ImVec2(x1 + 12.0f * s, y + 14.0f * s),
			rgba(col::chrome, 0.85f), 8.0f * s);
		c.dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), ImGui::GetColorU32(col::field_active), 4.0f * s);
		for (int i = static_cast<int>(std::ceil(lo)); i <= static_cast<int>(std::floor(hi)); ++i) {
			const float x = x0 + (i - lo) / (hi - lo) * w;
			c.dl->AddLine(ImVec2(x, y - (i == 0 ? 7.0f : 4.0f) * s), ImVec2(x, y + (i == 0 ? 7.0f : 4.0f) * s),
				ImGui::GetColorU32(col::text_faint), 1.0f * s);
		}
		const float kx = x0 + (value - lo) / (hi - lo) * w;
		const float zx = x0 + (std::clamp(0.0f, lo, hi) - lo) / (hi - lo) * w;
		c.dl->AddLine(ImVec2(zx, y), ImVec2(kx, y), colour, 4.0f * s);
		c.dl->AddCircleFilled(ImVec2(kx, y), 8.0f * s, colour, 20);
		if (over || m_SliderDrag) c.dl->AddCircle(ImVec2(kx, y), 12.0f * s, ImGui::GetColorU32(col::alpha(col::accent, 0.75f)), 24, 1.5f * s);
		ui::formula_at(c.dl, ImVec2(x0 - text_w - 20.0f * s, y + c.fs * 0.35f), text.c_str(), c.fs, colour);
	}

	void FigureView::draw(const Figure& f, float width, float height) {
		m_Dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
		m_Clock += m_Dt;
		if (!m_Started || f.kind != m_Kind) start(f.kind);
		set_goal(f);
		m_Exercise.active = !f.goal.empty();
		m_Exercise.random = f.random;
		m_Exercise.solved = false;

		// How much of the plane the figure shows, each side of its centre.
		ImVec2 half{ 7.5f, 4.25f };
		if (f.kind == Kind::Circle) half = { 6.0f, 3.75f };
		if (f.kind == Kind::RayCircle || f.kind == Kind::RaySphere) half = { 4.2f, 2.35f };

		FigureCanvas c;
		c.s = ui::ui_scale();
		c.fs = ImGui::GetFontSize();
		c.p0 = ImGui::GetCursorScreenPos();
		c.p1 = ImVec2(c.p0.x + width, c.p0.y + height);
		ImGui::InvisibleButton("##Figure", ImVec2(width, height));
		c.hovered = ImGui::IsItemHovered();
		c.active = ImGui::IsItemActive();
		c.pressed = c.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
		c.mouse = ImGui::GetMousePos();
		c.dl = ImGui::GetWindowDrawList();
		c.centre = ImVec2((c.p0.x + c.p1.x) * 0.5f, (c.p0.y + c.p1.y) * 0.5f);
		c.scale = std::min(width / (2.0f * half.x), height / (2.0f * half.y));
		if (!c.active) {
			m_Drag = -1;
			m_SliderDrag = false;
		}

		c.dl->PushClipRect(c.p0, c.p1, true);
		c.dl->AddRectFilled(c.p0, c.p1, ImGui::GetColorU32(col::chrome), 8.0f * c.s);
		switch (f.kind) {
		case Kind::Point: draw_point(c, f); break;
		case Kind::Vector: draw_vector(c, f); break;
		case Kind::VectorSum: draw_vector_sum(c, f); break;
		case Kind::Length: draw_length(c, f); break;
		case Kind::Dot: draw_dot(c, f); break;
		case Kind::Line: draw_line(c, f); break;
		case Kind::Circle: draw_circle(c, f); break;
		case Kind::RayCircle: draw_ray(c, f, false); break;
		case Kind::RaySphere: draw_ray(c, f, true); break;
		}

		// The goal met as the reader lets go: counted once, a ring growing where it was met.
		if (m_Exercise.active && m_Exercise.solved && m_Drag < 0 && !m_SliderDrag && !m_Exercise.done) {
			m_Exercise.done = true;
			++m_Exercise.solved_count;
			m_Flash = 1.0f;
		}
		if (m_Flash > 0.0f) {
			const float t = 1.0f - m_Flash;
			c.dl->AddCircle(c.screen(m_FlashAt), (10.0f + 36.0f * ui::ease_in_out(t)) * c.s, rgba(col::success, m_Flash), 40, 3.0f * c.s);
			m_Flash = std::max(0.0f, m_Flash - m_Dt * 1.4f);
		}
		c.dl->PopClipRect();
	}

	// ====================================================================
	// POINT: the plane and its coordinates
	// ====================================================================

	void FigureView::draw_point(FigureCanvas& c, const Figure& f) {
		const float coords = part("coordinates", f.shows("coordinates"));
		const float feet = part("projections", f.shows("projections"));
		const float quads = part("quadrants", f.shows("quadrants"));
		drag_handles(c, 1.0f, 1);
		grid(c, true);
		const ImVec2 P = m_Handles[0];

		// The quadrants: the signs of x and y in each, the one P is in lit.
		if (quads > 0.0f) {
			const ImVec2 lo = c.lo(), hi = c.hi();
			const std::string m = minus_sign();
			const struct { ImVec2 at; std::string text; int sx, sy; } q[] = {
				{ { hi.x * 0.55f, hi.y * 0.72f }, "(+, +)", 1, 1 },
				{ { lo.x * 0.55f, hi.y * 0.72f }, "(" + m + ", +)", -1, 1 },
				{ { lo.x * 0.55f, lo.y * 0.72f }, "(" + m + ", " + m + ")", -1, -1 },
				{ { hi.x * 0.55f, lo.y * 0.72f }, "(+, " + m + ")", 1, -1 },
			};
			const int sx = P.x > 0.0f ? 1 : P.x < 0.0f ? -1 : 0, sy = P.y > 0.0f ? 1 : P.y < 0.0f ? -1 : 0;
			ImGui::PushFont(nullptr, ui::kFontSizeLarge);
			for (const auto& one : q) {
				const bool in = one.sx == sx && one.sy == sy;
				const ImVec2 size = ImGui::CalcTextSize(one.text.c_str());
				const ImVec2 at = c.screen(one.at);
				c.dl->AddText(ImVec2(at.x - size.x * 0.5f, at.y - size.y * 0.5f),
					rgba(in ? col::accent_text : col::text_faint, quads * (in ? 1.0f : 0.55f)), one.text.c_str());
			}
			ImGui::PopFont();
		}

		// P's feet on the axes: its x across, its y up.
		if (feet > 0.0f) {
			dashed(c, P, { P.x, 0.0f }, rgba(col::axis_x, feet));
			dashed(c, P, { 0.0f, P.y }, rgba(col::axis_y, feet));
			dot_at(c, { P.x, 0.0f }, rgba(col::axis_x, feet));
			dot_at(c, { 0.0f, P.y }, rgba(col::axis_y, feet));
			label_at(c, { P.x, 0.0f }, 6.0f, P.y > 0.0f ? 34.0f : -10.0f, "x = " + num(P.x), rgba(col::axis_x, feet), feet, 0.9f);
			label_at(c, { 0.0f, P.y }, P.x > 0.0f ? -58.0f : 10.0f, -6.0f, "y = " + num(P.y), rgba(col::axis_y, feet), feet, 0.9f);
		}

		handle(c, P, rgba(col::warning, 1.0f), m_Hot == 0);
		label_at(c, P, 12.0f, -12.0f, coords > 0.0f ? "\\mathbf{P} = " + pair(P) : "\\mathbf{P}", rgba(col::warning, 1.0f));

		if (m_Goal == "place" && m_Target.size() == 2) {
			m_Exercise.solved = same(P, { m_Target[0], m_Target[1] });
			m_FlashAt = P;
		}
	}

	// ====================================================================
	// VECTOR: from one point to another
	// ====================================================================

	void FigureView::draw_vector(FigureCanvas& c, const Figure& f) {
		const float comps = part("components", f.shows("components"));
		const float words = part("label", f.shows("label"));
		const float copies = part("copies", f.shows("copies"));
		const float origin = part("origin", f.shows("origin"));
		drag_handles(c, 1.0f, 2);
		grid(c, true);
		const ImVec2 A = m_Handles[0], B = m_Handles[1], v = sub(B, A);
		const ImU32 colour = rgba(col::accent_text, 1.0f);

		// The same move from other places: the same vector.
		if (copies > 0.0f && !zero(v)) {
			const ImVec2 lo = c.lo(), hi = c.hi();
			const ImVec2 spots[] = { { -6.0f, 2.0f }, { 3.0f, -3.0f }, { -6.0f, -3.0f }, { 3.0f, 2.0f }, { -1.0f, -3.0f }, { -2.0f, 2.0f } };
			int drawn = 0;
			for (const ImVec2& at : spots) {
				const ImVec2 to = add(at, v);
				const bool inside = std::min(at.x, to.x) > lo.x + 0.3f && std::max(at.x, to.x) < hi.x - 0.3f &&
					std::min(at.y, to.y) > lo.y + 0.3f && std::max(at.y, to.y) < hi.y - 0.3f;
				if (!inside || length(sub(at, A)) < 1.5f || drawn >= 3) continue;
				arrow(c, at, to, rgba(col::accent_text, 0.4f * copies), 2.0f);
				++drawn;
			}
		}
		// The same vector from the origin: the point it takes the origin to.
		if (origin > 0.0f && !zero(v)) {
			arrow(c, { 0.0f, 0.0f }, v, rgba(col::info, origin), 2.5f);
			dot_at(c, { 0.0f, 0.0f }, rgba(col::info, origin));
			label_at(c, v, 10.0f, 22.0f, pair(v), rgba(col::info, origin), origin, 0.9f);
		}
		// Its legs: across, then up.
		if (comps > 0.0f) {
			const ImVec2 corner{ B.x, A.y };
			segment(c, A, corner, rgba(col::axis_x, comps), 2.0f);
			segment(c, corner, B, rgba(col::axis_y, comps), 2.0f);
			if (!zero(sub(corner, A)) && !zero(sub(B, corner))) right_angle(c, corner, sub(A, corner), sub(B, corner), rgba(col::text_dim, comps));
			const ImVec2 mid_x = mul(add(A, corner), 0.5f), mid_y = mul(add(corner, B), 0.5f);
			label_at(c, mid_x, -26.0f, v.y >= 0.0f ? 26.0f : -12.0f, "\\Delta x = " + num(v.x), rgba(col::axis_x, comps), comps, 0.9f);
			label_at(c, mid_y, v.x >= 0.0f ? 10.0f : -86.0f, 5.0f, "\\Delta y = " + num(v.y), rgba(col::axis_y, comps), comps, 0.9f);
		}

		arrow(c, A, B, colour, 3.0f);
		handle(c, A, rgba(col::text, 1.0f), m_Hot == 0);
		handle(c, B, colour, m_Hot == 1);
		label_at(c, A, -24.0f, 22.0f, "\\mathbf{A}", rgba(col::text, 1.0f));
		label_at(c, B, 12.0f, -12.0f, "\\mathbf{B}", colour);
		if (words > 0.0f) {
			const ImVec2 mid = mul(add(A, B), 0.5f);
			const ImVec2 n = perp(v);
			const float side = n.y >= 0.0f ? 1.0f : -1.0f; // above the arrow
			const ImVec2 at = c.screen(add(mid, mul(n, side * 0.35f / std::max(length(n), 1e-3f))));
			const std::string text = "\\mathbf{v} = \\mathbf{B} - \\mathbf{A} = " + pair(v);
			label(c, ImVec2(at.x - ui::formula_size(text.c_str(), c.fs).x * 0.5f, at.y), text, c.fs, colour, words);
		}

		if (m_Goal == "make" && m_Target.size() == 2) {
			m_Exercise.solved = same(v, { m_Target[0], m_Target[1] });
			m_FlashAt = B;
		}
	}

	// ====================================================================
	// VECTOR SUM: adding, scaling and subtracting
	// ====================================================================

	void FigureView::draw_vector_sum(FigureCanvas& c, const Figure& f) {
		const float sum = part("sum", f.shows("sum"));
		const float par = part("parallelogram", f.shows("parallelogram"));
		const float scale = part("scale", f.shows("scale"));
		const float diff = part("difference", f.shows("difference"));
		drag_handles(c, 1.0f, 2);
		grid(c, true);
		const ImVec2 O{ 0.0f, 0.0f }, u = m_Handles[0], v = m_Handles[1], w = add(u, v);
		const ImU32 ucol = rgba(col::accent_text, 1.0f), vcol = rgba(col::info, 1.0f);

		if (par > 0.0f) {
			const ImVec2 q[] = { c.screen(O), c.screen(u), c.screen(w), c.screen(v) };
			c.dl->AddQuadFilled(q[0], q[1], q[2], q[3], rgba(col::success, 0.08f * par));
			arrow(c, v, w, rgba(col::accent_text, 0.5f * par), 2.0f);
		}
		if (sum > 0.0f) {
			arrow(c, u, w, rgba(col::info, 0.6f * sum), 2.0f);
			arrow(c, O, w, rgba(col::success, sum), 3.0f);
			label_at(c, w, 12.0f, w.y >= 0.0f ? -12.0f : 26.0f, "\\mathbf{u} + \\mathbf{v} = " + pair(w), rgba(col::success, sum), sum);
		}
		if (diff > 0.0f) {
			const ImVec2 d = sub(u, v);
			arrow(c, v, u, rgba(col::danger, diff), 2.5f);
			const ImVec2 mid = mul(add(u, v), 0.5f);
			label_at(c, mid, 10.0f, 22.0f, "\\mathbf{u} - \\mathbf{v} = " + pair(d), rgba(col::danger, diff), diff);
		}
		if (scale > 0.0f) {
			const ImVec2 ku = mul(u, m_K);
			arrow(c, O, ku, rgba(col::warning, scale), 3.0f);
			if (!zero(ku)) label_at(c, ku, 12.0f, ku.y >= 0.0f ? 24.0f : -10.0f, "k\\,\\mathbf{u} = " + pair(ku), rgba(col::warning, scale), scale);
		}

		arrow(c, O, u, ucol, 3.0f);
		arrow(c, O, v, vcol, 3.0f);
		dot_at(c, O, rgba(col::text, 1.0f));
		handle(c, u, ucol, m_Hot == 0);
		handle(c, v, vcol, m_Hot == 1);
		label_at(c, u, 12.0f, u.y >= v.y ? -12.0f : 26.0f, "\\mathbf{u} = " + pair(u), ucol);
		label_at(c, v, 12.0f, v.y > u.y ? -12.0f : 26.0f, "\\mathbf{v} = " + pair(v), vcol);
		if (f.shows("scale")) slider(c, "k", m_K, -2.0f, 3.0f, 0.25f, rgba(col::warning, 1.0f));

		if (m_Goal == "sum" && m_Target.size() == 2) {
			m_Exercise.solved = same(w, { m_Target[0], m_Target[1] }) && !zero(u) && !zero(v);
			m_FlashAt = w;
		}
	}

	// ====================================================================
	// LENGTH: Pythagoras, and the unit vector
	// ====================================================================

	void FigureView::draw_length(FigureCanvas& c, const Figure& f) {
		const float tri = part("triangle", f.shows("triangle"));
		const float len = part("length", f.shows("length"));
		const float unit = part("unit", f.shows("unit"));
		drag_handles(c, 1.0f, 1);
		grid(c, true);
		const ImVec2 O{ 0.0f, 0.0f }, v = m_Handles[0];
		const float l2 = dot(v, v), l = std::sqrt(l2);
		const ImU32 colour = rgba(col::accent_text, 1.0f);

		if (unit > 0.0f) c.dl->AddCircle(c.screen(O), c.scale, rgba(col::info, 0.6f * unit), 64, 1.5f * c.s);
		if (tri > 0.0f) {
			const ImVec2 corner{ v.x, 0.0f };
			segment(c, O, corner, rgba(col::axis_x, tri), 2.0f);
			segment(c, corner, v, rgba(col::axis_y, tri), 2.0f);
			if (std::abs(v.x) > 1e-3f && std::abs(v.y) > 1e-3f) right_angle(c, corner, sub(O, corner), sub(v, corner), rgba(col::text_dim, tri));
			label_at(c, mul(corner, 0.5f), -10.0f, v.y >= 0.0f ? 26.0f : -12.0f, "x = " + num(v.x), rgba(col::axis_x, tri), tri, 0.9f);
			label_at(c, mul(add(corner, v), 0.5f), v.x >= 0.0f ? 10.0f : -60.0f, 5.0f, "y = " + num(v.y), rgba(col::axis_y, tri), tri, 0.9f);
		}

		arrow(c, O, v, colour, 3.0f);
		// The unit vector over v, which it lies along.
		if (unit > 0.0f && l > 1e-3f) {
			const ImVec2 hat = mul(v, 1.0f / l);
			arrow(c, O, hat, rgba(col::info, unit), 4.5f);
			label_at(c, hat, hat.x >= 0.0f ? -6.0f : -40.0f, hat.y >= 0.0f ? -30.0f : 44.0f,
				"\\frac{\\mathbf{v}}{\\lVert \\mathbf{v} \\rVert}", rgba(col::info, unit), unit, 0.9f);
		}
		dot_at(c, O, rgba(col::text, 1.0f));
		handle(c, v, colour, m_Hot == 0);
		label_at(c, v, 12.0f, -12.0f, "\\mathbf{v} = " + pair(v), colour);
		if (len > 0.0f) {
			const float root = std::round(l);
			std::string text = "\\lVert \\mathbf{v} \\rVert = \\sqrt{" + term(v.x) + "^2 + " + term(v.y) + "^2} = ";
			if (std::abs(root - l) < 1e-3f) text += num(root);
			else text += "\\sqrt{" + num(l2) + "} \\approx " + num(std::round(l * 100.0f) / 100.0f);
			corner_label(c, 0, text, rgba(col::text, len), len);
		}

		if (m_Goal == "length" && !m_Target.empty()) {
			m_Exercise.solved = std::abs(l2 - m_Target[0]) < 1e-3f;
			m_FlashAt = v;
		}
	}

	// ====================================================================
	// DOT: the dot product, the angle and the shadow
	// ====================================================================

	void FigureView::draw_dot(FigureCanvas& c, const Figure& f) {
		const float value = part("value", f.shows("value"));
		const float angle = part("angle", f.shows("angle"));
		const float proj = part("projection", f.shows("projection"));
		drag_handles(c, 1.0f, 2);
		grid(c, true);
		const ImVec2 O{ 0.0f, 0.0f }, a = m_Handles[0], b = m_Handles[1];
		const float d = dot(a, b), la = length(a), lb = length(b);
		const ImU32 acol = rgba(col::accent_text, 1.0f), bcol = rgba(col::info, 1.0f);
		const ImVec4 sign_col = std::abs(d) < 1e-3f ? col::warning : d > 0.0f ? col::success : col::danger;

		// a's shadow on b's line.
		if (proj > 0.0f && lb > 1e-3f) {
			const ImVec2 dir = mul(b, 1.0f / lb);
			const ImVec2 lo = c.lo(), hi = c.hi();
			const float far = length(sub(hi, lo));
			dashed(c, mul(dir, -far), mul(dir, far), rgba(col::info, 0.35f * proj), 1.0f);
			const ImVec2 p = mul(dir, d / lb);
			dashed(c, a, p, rgba(col::text_dim, proj));
			segment(c, O, p, rgba(col::warning, proj), 4.0f);
			dot_at(c, p, rgba(col::warning, proj));
			if (!same(a, p) && !zero(p)) right_angle(c, p, sub(a, p), sub(O, p), rgba(col::text_dim, proj));
			label_at(c, p, 10.0f, 26.0f, "\\frac{\\mathbf{a} \\cdot \\mathbf{b}}{\\lVert \\mathbf{b} \\rVert} = " + num(std::round(d / lb * 100.0f) / 100.0f),
				rgba(col::warning, proj), proj, 0.9f);
		}
		// The angle between them, or the square of a right angle.
		if (angle > 0.0f && la > 1e-3f && lb > 1e-3f) {
			const float theta = std::acos(std::clamp(d / (la * lb), -1.0f, 1.0f)) * 180.0f / kPi;
			if (std::abs(d) < 1e-3f) right_angle(c, O, a, b, rgba(col::warning, angle));
			else angle_arc(c, O, a, b, 34.0f, rgba(col::warning, angle));
			const ImVec2 mid = add(mul(a, 1.0f / la), mul(b, 1.0f / lb));
			const ImVec2 dir = length(mid) > 1e-3f ? mul(mid, 1.0f / length(mid)) : perp(mul(a, 1.0f / la));
			const ImVec2 at = c.screen(mul(dir, 58.0f / c.scale * c.s));
			label(c, ImVec2(at.x - 18.0f * c.s, at.y + 6.0f * c.s), "\\theta = " + num(std::round(theta)) + "\xC2\xB0", c.fs * 0.9f,
				rgba(col::warning, angle), angle);
		}

		arrow(c, O, a, acol, 3.0f);
		arrow(c, O, b, bcol, 3.0f);
		dot_at(c, O, rgba(col::text, 1.0f));
		handle(c, a, acol, m_Hot == 0);
		handle(c, b, bcol, m_Hot == 1);
		label_at(c, a, 12.0f, a.y >= b.y ? -12.0f : 26.0f, "\\mathbf{a} = " + pair(a), acol);
		label_at(c, b, 12.0f, b.y > a.y ? -12.0f : 26.0f, "\\mathbf{b} = " + pair(b), bcol);
		if (value > 0.0f) {
			corner_label(c, 0, "\\mathbf{a} \\cdot \\mathbf{b} = " + term(a.x) + " \\cdot " + term(b.x) + " + " + term(a.y) + " \\cdot " + term(b.y) +
				" = " + num(d), rgba(sign_col, value), value);
			const char* says = std::abs(d) < 1e-3f ? "at right angles" : d > 0.0f ? "less than 90\xC2\xB0 apart" : "more than 90\xC2\xB0 apart";
			const ImVec2 at(c.p0.x + 14.0f * c.s, c.p0.y + 12.0f * c.s + c.fs * 2.6f);
			c.dl->AddText(ImVec2(at.x, at.y - c.fs * 0.78f), rgba(sign_col, value), says);
		}

		if (m_Goal == "perpendicular") {
			m_Exercise.solved = std::abs(d) < 1e-3f && !zero(a) && !zero(b);
			m_FlashAt = O;
		} else if (m_Goal == "dot" && !m_Target.empty()) {
			m_Exercise.solved = std::abs(d - m_Target[0]) < 1e-3f;
			m_FlashAt = O;
		}
	}

	// ====================================================================
	// LINE: a point and a direction, rays, segments and sides
	// ====================================================================

	void FigureView::draw_line(FigureCanvas& c, const Figure& f) {
		const float pt = part("point", f.shows("point"));
		const float ray = part("ray", f.shows("ray"));
		const float seg = part("segment", f.shows("segment"));
		const float normal = part("normal", f.shows("normal"));
		const bool with_q = f.shows("normal") || m_Goal == "on_line";
		drag_handles(c, 1.0f, with_q ? 3 : 2);
		grid(c, true);
		const ImVec2 O = m_Handles[0], T = m_Handles[1], Q = m_Handles[2];
		ImVec2 D = sub(T, O);
		if (zero(D)) D = { 1.0f, 0.0f };
		const ImU32 dcol = rgba(col::accent_text, 1.0f);

		// The line across the figure: every t. The ray, t >= 0, brighter.
		const float far = length(sub(c.hi(), c.lo())) / length(D) + 1.0f;
		const ImVec2 back = add(O, mul(D, -far)), ahead = add(O, mul(D, far));
		if (ray > 0.0f) {
			dashed(c, back, O, rgba(col::text_dim, 0.6f));
			segment(c, O, ahead, rgba(col::text, 0.35f + 0.5f * ray), 2.0f);
			c.dl->AddCircle(c.screen(O), 9.0f * c.s, rgba(col::text, ray), 20, 1.5f * c.s);
		} else {
			segment(c, back, ahead, rgba(col::text_dim, 0.55f), 1.5f);
		}
		if (seg > 0.0f) {
			segment(c, O, T, rgba(col::success, seg), 5.0f);
			label_at(c, O, -36.0f, -12.0f, "t = 0", rgba(col::success, seg), seg, 0.85f);
			label_at(c, T, 12.0f, 24.0f, "t = 1", rgba(col::success, seg), seg, 0.85f);
		}
		// The normal, and Q's side.
		if (normal > 0.0f) {
			const ImVec2 n = perp(D);
			arrow(c, O, add(O, n), rgba(col::info, normal), 2.5f);
			label_at(c, add(O, n), 8.0f, -8.0f, "\\mathbf{n}", rgba(col::info, normal), normal);
			const float side = dot(n, sub(Q, O));
			const ImVec4 qcol = std::abs(side) < 1e-3f ? col::warning : side > 0.0f ? col::success : col::danger;
			dashed(c, O, Q, rgba(col::text_dim, 0.7f * normal));
			label_at(c, Q, 14.0f, 26.0f, "\\mathbf{n} \\cdot (\\mathbf{Q} - \\mathbf{O}) = " + num(side), rgba(qcol, normal), normal, 0.9f);
		}
		if (with_q) {
			const float side = dot(perp(D), sub(Q, O));
			const ImVec4 qcol = normal > 0.0f ? (std::abs(side) < 1e-3f ? col::warning : side > 0.0f ? col::success : col::danger) : col::warning;
			handle(c, Q, rgba(qcol, 1.0f), m_Hot == 2);
			label_at(c, Q, 12.0f, -12.0f, "\\mathbf{Q}", rgba(qcol, 1.0f));
		}

		arrow(c, O, T, dcol, 3.0f);
		handle(c, O, rgba(col::text, 1.0f), m_Hot == 0);
		handle(c, T, dcol, m_Hot == 1);
		label_at(c, O, -24.0f, 24.0f, "\\mathbf{O}", rgba(col::text, 1.0f));
		label_at(c, T, 10.0f, -12.0f, "\\mathbf{D} = " + pair(D), dcol);

		// P(t), with t on the slider.
		if (pt > 0.0f) {
			const ImVec2 P = add(O, mul(D, m_T));
			const ImVec4 pcol = m_T < 0.0f && ray > 0.5f ? col::text_dim : col::warning;
			dot_at(c, P, rgba(pcol, pt), 6.0f);
			label_at(c, P, 10.0f, 26.0f, "\\mathbf{P}(" + num(m_T) + ") = " + pair(P), rgba(pcol, pt), pt, 0.9f);
			slider(c, "t", m_T, -3.0f, 4.0f, 0.1f, rgba(col::warning, 1.0f));
		}

		if (m_Goal == "on_line") {
			m_Exercise.solved = std::abs(cross(D, sub(Q, O))) < 1e-3f && !same(Q, O) && !same(Q, T);
			m_FlashAt = Q;
		}
	}

	// ====================================================================
	// CIRCLE: every point at one distance from a centre
	// ====================================================================

	void FigureView::draw_circle(FigureCanvas& c, const Figure& f) {
		const float dist = part("distance", f.shows("distance"));
		const float eq = part("equation", f.shows("equation"));
		drag_handles(c, 0.5f, 3);
		grid(c, true);
		const ImVec2 C = m_Handles[0], R = m_Handles[1], Q = m_Handles[2];
		const float r = length(sub(R, C)), d = length(sub(Q, C));
		const ImU32 ccol = rgba(col::info, 1.0f);
		const bool on = std::abs(d - r) < 1e-3f, inside = d < r;
		const ImVec4 qcol = on ? col::success : inside ? col::accent_text : col::warning;

		c.dl->AddCircleFilled(c.screen(C), r * c.scale, rgba(col::info, 0.1f), 96);
		c.dl->AddCircle(c.screen(C), r * c.scale, ccol, 96, 2.0f * c.s);
		segment(c, C, R, rgba(col::info, 0.7f), 1.5f);
		label_at(c, mul(add(C, R), 0.5f), -8.0f, -8.0f, "r = " + num(r), ccol, 1.0f, 0.9f);

		if (dist > 0.0f) {
			dashed(c, C, Q, rgba(qcol, dist));
			const char* where = on ? "on the circle" : inside ? "inside" : "outside";
			label_at(c, mul(add(C, Q), 0.5f), 10.0f, 26.0f, "\\lVert \\mathbf{Q} - \\mathbf{C} \\rVert = " + num(std::round(d * 100.0f) / 100.0f),
				rgba(qcol, dist), dist, 0.9f);
			const ImVec2 at = c.screen(Q);
			c.dl->AddText(ImVec2(at.x + 12.0f * c.s, at.y + 8.0f * c.s), rgba(qcol, dist), where);
		}
		if (eq > 0.0f) {
			const auto sq = [](const char* var, float centre) {
				if (std::abs(centre) < 1e-3f) return std::string(var) + "^2";
				return "(" + std::string(var) + (centre > 0.0f ? " - " : " + ") + num(std::abs(centre)) + ")^2";
			};
			corner_label(c, 0, sq("x", C.x) + " + " + sq("y", C.y) + " = " + term(r) + "^2", ccol, eq);
			const float q2 = d * d;
			corner_label(c, 1, "\\lVert \\mathbf{Q} - \\mathbf{C} \\rVert^2 = " + num(std::round(q2 * 100.0f) / 100.0f) +
				(on ? " = " : q2 < r * r ? " < " : " > ") + num(std::round(r * r * 100.0f) / 100.0f), rgba(qcol, eq), eq);
		}

		dot_at(c, C, ccol, 4.0f);
		handle(c, C, ccol, m_Hot == 0);
		handle(c, R, rgba(col::info, 0.8f), m_Hot == 1);
		handle(c, Q, rgba(qcol, 1.0f), m_Hot == 2);
		label_at(c, C, -24.0f, 24.0f, "\\mathbf{C}", ccol);
		label_at(c, Q, 12.0f, -12.0f, "\\mathbf{Q}", rgba(qcol, 1.0f));

		if (m_Goal == "on_circle") {
			m_Exercise.solved = on && r > 1e-3f && !same(Q, R); // not on the radius's own point
			m_FlashAt = Q;
		}
	}

	// ====================================================================
	// RAY AND CIRCLE (OR SPHERE): where they meet
	// ====================================================================

	void FigureView::draw_ray(FigureCanvas& c, const Figure& f, bool sphere) {
		using ui::ease_in_out;
		constexpr ImVec2 kCentre{ 1.3f, 0.1f };
		constexpr float kRadius = 1.3f;
		const char* body = sphere ? "sphere" : "circle";
		const float s = c.s, fs = c.fs;
		const bool hits = f.shows("hits");
		const float point_in = part("point", f.shows("point"));
		const float body_in = part(body, f.shows(body));
		const float hits_in = part("hits", hits);

		// The ray: dragged by its origin or by its direction's tip; else, with the
		// hits showing and no exercise to do, swept to and fro across the circle.
		ImVec2 dir{ std::cos(m_Angle), std::sin(m_Angle) };
		const ImVec2 o_screen = c.screen(m_Origin), tip_screen = c.screen(add(m_Origin, dir));
		const float grab = 13.0f * s;
		const bool over_origin = c.hovered && length(sub(c.mouse, o_screen)) < grab;
		const bool over_tip = c.hovered && !over_origin && length(sub(c.mouse, tip_screen)) < grab;
		if (c.pressed && !c.taken && (over_origin || over_tip)) {
			m_Drag = over_origin ? 0 : 1;
			c.taken = true;
		}
		if (m_Drag == 0 && c.active) {
			const ImVec2 w = c.world(c.mouse), lo = c.lo(), hi = c.hi();
			m_Origin = { std::clamp(w.x, lo.x + 0.2f, hi.x - 0.2f), std::clamp(w.y, lo.y + 0.2f, hi.y - 0.2f) };
			m_Aimed = true;
		} else if (m_Drag == 1 && c.active) {
			const ImVec2 d = sub(c.world(c.mouse), m_Origin);
			if (length(d) > 0.05f) m_Angle = std::atan2(d.y, d.x);
			m_Aimed = true;
		} else if (!m_Aimed && m_Goal.empty()) {
			const float target = hits ? 0.1f + 0.5f * std::sin(m_Clock * 0.55f) : 0.12f;
			m_Angle = ui::approach(m_Angle, target, m_Dt, 3.0f);
		}
		if (m_Drag >= 0 || over_origin || over_tip) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		dir = { std::cos(m_Angle), std::sin(m_Angle) };

		grid(c, false);

		// The circle, growing in.
		const float radius = kRadius * ease_in_out(body_in);
		const ImVec2 c_screen = c.screen(kCentre);
		if (body_in > 0.0f) {
			c.dl->AddCircleFilled(c_screen, radius * c.scale, rgba(col::info, 0.12f * body_in), 96);
			c.dl->AddCircle(c_screen, radius * c.scale, rgba(col::info, 0.85f * body_in), 96, 2.0f * s);
			c.dl->AddCircleFilled(c_screen, 3.5f * s, rgba(col::info, body_in));
			label(c, ImVec2(c_screen.x + 7.0f * s, c_screen.y + 4.0f * s), "\\mathbf{C}", fs, rgba(col::info, body_in), body_in);
			const ImVec2 bottom = c.screen({ kCentre.x, kCentre.y - radius });
			c.dl->AddLine(c_screen, bottom, rgba(col::info, 0.6f * body_in), 1.5f * s);
			label(c, ImVec2(c_screen.x - 18.0f * s, (c_screen.y + bottom.y) * 0.5f + 6.0f * s), "r", fs, rgba(col::info, body_in), body_in);
		}

		// Where the ray meets it: a = 1, b = 2 D.(O - C), c = |O - C|^2 - r^2.
		const ImVec2 oc = sub(m_Origin, kCentre);
		const float b = 2.0f * dot(dir, oc);
		const float cc = dot(oc, oc) - kRadius * kRadius;
		const float disc = b * b - 4.0f * cc;
		float t1 = -1.0f, t2 = -1.0f;
		if (disc >= 0.0f) {
			t1 = (-b - std::sqrt(disc)) * 0.5f;
			t2 = (-b + std::sqrt(disc)) * 0.5f;
		}
		// Grazing, as the eye and the mouse can tell it: the ray's line passes the
		// centre at the radius, give or take a few pixels (the discriminant is zero
		// for a hair of an angle only), and ahead of the ray's start.
		const float apart = std::abs(cross(dir, sub(kCentre, m_Origin)));
		const bool grazes = std::abs(apart - kRadius) < 0.04f && dot(sub(kCentre, m_Origin), dir) > 0.0f;

		// The ray: faint all the way, bright inside the circle once the hits show.
		c.dl->AddLine(o_screen, c.screen(add(m_Origin, mul(dir, 14.0f))), rgba(col::text_dim, 0.55f), 1.5f * s);
		if (hits_in > 0.0f && disc >= 0.0f && t2 > 0.0f) {
			const ImVec2 in = c.screen(add(m_Origin, mul(dir, std::max(t1, 0.0f))));
			const ImVec2 out = c.screen(add(m_Origin, mul(dir, t2)));
			c.dl->AddLine(in, out, rgba(col::success, hits_in), 3.0f * s);
		}

		// P(t), sliding to and fro along the ray.
		if (point_in > 0.0f) {
			const float t = 0.4f + 5.6f * (0.5f - 0.5f * std::cos(m_Clock * 0.7f));
			const ImVec2 p = add(m_Origin, mul(dir, t));
			const ImVec2 ps = c.screen(p);
			const float dist = length(sub(p, kCentre));
			const bool on_body = body_in > 0.5f && std::abs(dist - kRadius) < 0.09f;
			if (body_in > 0.0f) {
				const float a = body_in * point_in;
				const ImVec2 from = c_screen;
				const ImVec2 dd = sub(ps, from);
				const float len = length(dd);
				if (len > 1e-3f) {
					const ImVec2 u = mul(dd, 1.0f / len);
					for (float k = 0.0f; k < len; k += 10.0f * s)
						c.dl->AddLine(add(from, mul(u, k)), add(from, mul(u, std::min(k + 5.0f * s, len))),
							rgba(on_body ? col::success : col::text_dim, a), 1.5f * s);
				}
				const ImVec2 mid = mul(add(c_screen, ps), 0.5f);
				label(c, ImVec2(mid.x + 8.0f * s, mid.y - 8.0f * s), "\\lVert \\mathbf{P} - \\mathbf{C} \\rVert = " + num(std::round(dist * 100.0f) / 100.0f),
					fs * 0.85f, rgba(on_body ? col::success : col::text, a), a);
			}
			if (on_body) c.dl->AddCircle(ps, 11.0f * s, rgba(col::success, 0.8f * point_in), 32, 2.0f * s);
			c.dl->AddCircleFilled(ps, 5.0f * s, rgba(col::warning, point_in));
			// Under the ray, clear of the direction's label above it.
			label(c, ImVec2(ps.x + 9.0f * s, ps.y + 24.0f * s), "\\mathbf{P}(t),\\; t = " + num(std::round(t * 100.0f) / 100.0f),
				fs * 0.9f, rgba(col::warning, point_in), point_in);
		}

		// The hits, and what the discriminant says.
		if (hits_in > 0.0f) {
			if (disc >= 0.0f) {
				const struct { float t; const char* name; bool first; } points[] = { { t1, "t_1", true }, { t2, "t_2", false } };
				for (const auto& h : points) {
					if (h.t < 0.0f) continue;
					const ImVec2 hs = c.screen(add(m_Origin, mul(dir, h.t)));
					c.dl->AddCircleFilled(hs, 5.5f * s, rgba(col::success, hits_in));
					label(c, ImVec2(hs.x + 8.0f * s, hs.y + (h.first ? 18.0f : -10.0f) * s),
						std::string(h.name) + " = " + num(std::round(h.t * 100.0f) / 100.0f), fs * 0.85f, rgba(col::success, hits_in), hits_in);
				}
			}
			const ImVec4 verdict_col = grazes ? col::warning : disc < 0.0f ? col::danger : col::success;
			const std::string text = "b^2 - 4ac = " + num(std::round(disc * 100.0f) / 100.0f);
			const ImVec2 at(c.p0.x + 12.0f * s, c.p0.y + 12.0f * s + fs);
			label(c, at, text, fs, rgba(verdict_col, hits_in), hits_in);
			const std::string verdict = grazes ? std::string("it grazes the ") + body + ": about zero" : disc < 0.0f ? "it misses" : "it goes in, and out";
			const ImVec2 size = ui::formula_size(text.c_str(), fs);
			c.dl->AddText(ImVec2(at.x + size.x + 10.0f * s, at.y - fs * 0.78f), rgba(verdict_col, hits_in), verdict.c_str());
		}

		// The direction, an arrow one unit long, and the origin: both can be dragged.
		const ImVec2 tip = c.screen(add(m_Origin, dir));
		c.dl->AddLine(o_screen, tip, ImGui::GetColorU32(col::accent_text), 2.5f * s);
		{
			const ImVec2 u = mul(sub(tip, o_screen), 1.0f / std::max(length(sub(tip, o_screen)), 1e-3f)), n{ -u.y, u.x };
			const float head = 10.0f * s;
			const ImVec2 base = sub(tip, mul(u, head));
			c.dl->AddTriangleFilled(tip, add(base, mul(n, head * 0.5f)), sub(base, mul(n, head * 0.5f)), ImGui::GetColorU32(col::accent_text));
		}
		if (over_tip || m_Drag == 1) c.dl->AddCircle(tip, grab, ImGui::GetColorU32(col::alpha(col::accent, 0.7f)), 24, 1.5f * s);
		c.dl->AddCircleFilled(o_screen, 5.5f * s, ImGui::GetColorU32(col::text));
		if (over_origin || m_Drag == 0) c.dl->AddCircle(o_screen, grab, ImGui::GetColorU32(col::alpha(col::accent, 0.7f)), 24, 1.5f * s);
		label(c, ImVec2(o_screen.x - 22.0f * s, o_screen.y + 22.0f * s), "\\mathbf{O}", fs, ImGui::GetColorU32(col::text));
		label(c, ImVec2(tip.x + 6.0f * s, tip.y - 12.0f * s), "\\mathbf{D}", fs, ImGui::GetColorU32(col::accent_text));

		// Back to moving by itself.
		if (m_Aimed && m_Goal.empty()) {
			const char* reset = ICON_FA_ROTATE_LEFT;
			const ImVec2 rs = ImGui::CalcTextSize(reset);
			const ImVec2 rp(c.p1.x - rs.x - 14.0f * s, c.p0.y + 10.0f * s);
			const float pad = 6.0f * s;
			const bool over = c.hovered && c.mouse.x >= rp.x - pad && c.mouse.x <= rp.x + rs.x + pad &&
				c.mouse.y >= rp.y - pad && c.mouse.y <= rp.y + rs.y + pad;
			c.dl->AddRectFilled(ImVec2(rp.x - pad, rp.y - pad), ImVec2(rp.x + rs.x + pad, rp.y + rs.y + pad),
				ImGui::GetColorU32(over ? col::field_hover : col::field), 5.0f * s);
			c.dl->AddText(rp, ImGui::GetColorU32(col::text), reset);
			if (over) {
				ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
				ImGui::SetTooltip("Let the ray move by itself again");
				if (c.pressed && !c.taken) {
					c.taken = true;
					m_Aimed = false;
					m_Origin = { -3.0f, -0.55f };
					m_Drag = -1;
				}
			}
		}

		if (m_Goal == "graze") {
			m_Exercise.solved = m_Aimed && grazes;
			m_FlashAt = add(m_Origin, mul(dir, std::max(0.0f, dot(sub(kCentre, m_Origin), dir))));
		}
	}

} // namespace editor
