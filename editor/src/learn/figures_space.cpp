// Space and transforms: the figures of the course's second part (learn/figures.hpp).
// 3D axes seen from a view that turns, the cross product, a matrix and what it does
// to the plane, an F turned, stretched and moved, an object with axes of its own,
// and a camera's view from the side.

#include "figure_canvas.hpp"
#include "editor/ui/ease.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace editor {

	using lessons::Figure;
	using Kind = lessons::Figure::Kind;
	using namespace fig;

	namespace {

		// =================================================================
		// 3D
		// =================================================================

		struct V3 {
			float x = 0.0f, y = 0.0f, z = 0.0f;
		};
		V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
		V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
		float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
		V3 cross3(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
		float length3(V3 a) { return std::sqrt(dot3(a, a)); }
		V3 normalize3(V3 a) {
			const float l = length3(a);
			return l > 1e-6f ? a * (1.0f / l) : a;
		}
		std::string triple(V3 v) { return "(" + num(v.x) + ", " + num(v.y) + ", " + num(v.z) + ")"; }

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

		View3 make_view(const FigureCanvas& c, float yaw, float pitch, V3 target, float units) {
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

		void dashed_s(const FigureCanvas& c, ImVec2 a, ImVec2 b, ImU32 colour, float thickness = 1.5f) {
			const float len = length(sub(b, a)), dash = 5.0f * c.s;
			if (len < 1e-3f) return;
			const ImVec2 d = mul(sub(b, a), 1.0f / len);
			for (float t = 0.0f; t < len; t += 2.0f * dash)
				c.dl->AddLine(add(a, mul(d, t)), add(a, mul(d, std::min(t + dash, len))), colour, thickness * c.s);
		}

		void arrow_s(const FigureCanvas& c, ImVec2 from, ImVec2 to, ImU32 colour, float thickness = 2.5f) {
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
		// with its whole units marked and its name at its end.
		void axes3(const FigureCanvas& c, const View3& v, int extent) {
			const ImU32 grid_col = rgba(col::border, 0.6f);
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
				if (a.down) c.dl->AddLine(v.screen(a.dir * -e), v.screen({}), rgba(a.colour, 0.35f), 1.5f * c.s);
				arrow_s(c, v.screen({}), v.screen(a.dir * (e + 0.7f)), rgba(a.colour, 0.9f), 2.0f);
				for (int i = 1; i <= extent; ++i) {
					const ImVec2 at = v.screen(a.dir * static_cast<float>(i));
					c.dl->AddCircleFilled(at, 2.5f * c.s, rgba(a.colour, 0.9f), 8);
					const std::string t = std::to_string(i);
					c.dl->AddText(font, small, ImVec2(at.x + 4.0f * c.s, at.y + 2.0f * c.s), rgba(col::text_faint, 1.0f), t.c_str());
				}
				const ImVec2 end = v.screen(a.dir * (e + 1.0f));
				c.dl->AddText(font, c.fs, ImVec2(end.x - c.fs * 0.3f, end.y - c.fs * 0.5f), rgba(a.colour, 1.0f), a.name);
			}
		}

		// The words that say a 3D figure turns.
		void turn_hint(const FigureCanvas& c) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			c.dl->AddText(ImVec2(c.p0.x + 12.0f * c.s, c.p1.y - ImGui::GetFontSize() - 10.0f * c.s), rgba(col::text_faint, 1.0f),
				tr(ICON_FA_ROTATE, "Drag the figure to turn the view"));
			ImGui::PopFont();
		}

		// =================================================================
		// THE PLANE, MOVED
		// =================================================================

		ImVec2 snapped(ImVec2 p, float step) { return { std::round(p.x / step) * step, std::round(p.y / step) * step }; }

		// The F (kFStrokes), wherever `map` takes it: whole, or dashed as a ghost.
		template <typename Map>
		void draw_f(const FigureCanvas& c, Map map, ImU32 colour, float thickness, bool ghost = false) {
			for (const auto& s : kFStrokes) {
				if (ghost) dashed(c, map(s[0]), map(s[1]), colour, thickness);
				else segment(c, map(s[0]), map(s[1]), colour, thickness);
			}
		}

		std::string bmatrix2(float a, float b, float cc, float d) {
			return "\\begin{bmatrix} " + num(a) + " & " + num(b) + " \\\\ " + num(cc) + " & " + num(d) + " \\end{bmatrix}";
		}

		float rounded(float v) { return std::round(v * 100.0f) / 100.0f; }

		// Two angles the same, in degrees, whichever turn they are on.
		bool same_angle(float a, float b) { return std::abs(std::fmod(a - b + 540.0f, 360.0f) - 180.0f) < 0.5f; }

	} // namespace

	// ====================================================================
	// THE VIEW, TURNED
	// ====================================================================

	void FigureView::orbit(FigureCanvas& c) {
		if (c.pressed && !c.taken) {
			m_Orbit = true;
			c.taken = true;
		}
		if (m_Orbit && c.active) {
			const ImVec2 d = ImGui::GetIO().MouseDelta;
			m_Yaw -= d.x * 0.01f;
			m_Pitch = std::clamp(m_Pitch + d.y * 0.01f, 0.12f, 1.45f);
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
		}
	}

	// ====================================================================
	// SPACE: a point in three dimensions
	// ====================================================================

	void FigureView::draw_space(FigureCanvas& c, const Figure& f) {
		const float coords = part("coordinates", f.shows("coordinates"));
		const float box = part("box", f.shows("box"));
		const float len = part("length", f.shows("length"));
		// The sliders first: they take a press before the view does.
		slider(c, 2, "x", m_P3[0], -4.0f, 4.0f, 0.5f, rgba(col::axis_x, 1.0f));
		slider(c, 1, "y", m_P3[1], -1.0f, 4.0f, 0.5f, rgba(col::axis_y, 1.0f));
		slider(c, 0, "z", m_P3[2], -4.0f, 4.0f, 0.5f, rgba(col::axis_z, 1.0f));
		orbit(c);
		const View3 v = make_view(c, m_Yaw, m_Pitch, { 0.0f, 1.0f, 0.0f }, 11.0f);
		axes3(c, v, 4);

		const V3 O{}, P{ m_P3[0], m_P3[1], m_P3[2] }, foot{ P.x, 0.0f, P.z };
		// Its feet: straight down to the ground, then along the ground to each axis.
		if (box > 0.0f) {
			dashed_s(c, v.screen(P), v.screen(foot), rgba(col::axis_y, box));
			dashed_s(c, v.screen(foot), v.screen({ P.x, 0.0f, 0.0f }), rgba(col::axis_z, box));
			dashed_s(c, v.screen(foot), v.screen({ 0.0f, 0.0f, P.z }), rgba(col::axis_x, box));
			dot_at(c, c.world(v.screen(foot)), rgba(col::text_dim, box), 3.5f);
			const ImVec2 xs = v.screen({ P.x, 0.0f, 0.0f }), zs = v.screen({ 0.0f, 0.0f, P.z });
			c.dl->AddCircleFilled(xs, 4.0f * c.s, rgba(col::axis_x, box), 12);
			c.dl->AddCircleFilled(zs, 4.0f * c.s, rgba(col::axis_z, box), 12);
			// Each move named, when there is one (a 0 has no line to name).
			if (P.x != 0.0f) label(c, ImVec2(xs.x + 6.0f * c.s, xs.y + 22.0f * c.s), "x = " + num(P.x), c.fs * 0.85f, rgba(col::axis_x, box), box);
			if (P.z != 0.0f) label(c, ImVec2(zs.x + 6.0f * c.s, zs.y + 22.0f * c.s), "z = " + num(P.z), c.fs * 0.85f, rgba(col::axis_z, box), box);
			const ImVec2 mid = mul(add(v.screen(P), v.screen(foot)), 0.5f);
			if (P.y != 0.0f) label(c, ImVec2(mid.x + 8.0f * c.s, mid.y), "y = " + num(P.y), c.fs * 0.85f, rgba(col::axis_y, box), box);
		}
		// Its distance from the origin: Pythagoras on the ground, then again up to P.
		if (len > 0.0f) {
			dashed_s(c, v.screen(O), v.screen(foot), rgba(col::text_dim, len));
			c.dl->AddLine(v.screen(O), v.screen(P), rgba(col::accent_text, len), 2.5f * c.s);
			const float l2 = dot3(P, P), l = std::sqrt(l2);
			std::string text = "\\lVert \\mathbf{P} \\rVert = \\sqrt{" + term(P.x) + "^2 + " + term(P.y) + "^2 + " + term(P.z) + "^2} = ";
			text += std::abs(l - std::round(l)) < 1e-3f ? num(std::round(l)) : "\\sqrt{" + num(l2) + "} \\approx " + num(rounded(l));
			corner_label(c, 0, text, rgba(col::text, len), len);
		}

		const ImVec2 ps = v.screen(P);
		c.dl->AddCircleFilled(ps, 6.0f * c.s, rgba(col::warning, 1.0f), 20);
		c.dl->AddCircle(ps, 6.0f * c.s, ImGui::GetColorU32(col::chrome), 20, 1.5f * c.s);
		label(c, ImVec2(ps.x + 12.0f * c.s, ps.y - 12.0f * c.s), coords > 0.0f ? "\\mathbf{P} = " + triple(P) : "\\mathbf{P}", c.fs,
			rgba(col::warning, 1.0f));
		turn_hint(c);

		if (m_Goal == "place" && m_Target.size() == 3) {
			m_Exercise.solved = std::abs(P.x - m_Target[0]) < 1e-3f && std::abs(P.y - m_Target[1]) < 1e-3f && std::abs(P.z - m_Target[2]) < 1e-3f;
			m_FlashAt = c.world(ps);
		}
	}

	// ====================================================================
	// CROSS: the cross product of two vectors on the ground
	// ====================================================================

	void FigureView::draw_cross(FigureCanvas& c, const Figure& f) {
		const float par = part("parallelogram", f.shows("parallelogram"));
		const float cr = part("cross", f.shows("cross"));
		const float area = part("area", f.shows("area"));
		const float swap = part("swap", f.shows("swap"));
		const auto at3 = [](ImVec2 g) { return V3{ g.x, 0.0f, g.y }; };
		// Units across the view: enough to hold a × b up or down, however long, eased so
		// that the view doesn't jump as the vectors snap.
		const float tall = std::abs(cross3(at3(m_Handles[0]), at3(m_Handles[1])).y);
		m_Fit = ui::approach(m_Fit, std::max(12.0f, 2.0f * (tall + 1.5f)), m_Dt);
		const View3 v = make_view(c, m_Yaw, m_Pitch, { 0.0f, 0.0f, 0.0f }, m_Fit);

		// a and b, dragged across the ground, half a unit at a time.
		m_Hot = -1;
		float best = 14.0f * c.s;
		for (int i = 0; i < 2; ++i) {
			const float d = length(sub(c.mouse, v.screen(at3(m_Handles[i]))));
			if (c.hovered && d < best) {
				best = d;
				m_Hot = i;
			}
		}
		if (c.pressed && !c.taken && m_Hot >= 0) {
			m_Drag = m_Hot;
			c.taken = true;
		}
		if (m_Drag >= 0 && c.active) {
			V3 g;
			if (v.ground(c.mouse, g)) {
				const ImVec2 s = snapped({ g.x, g.z }, 0.5f);
				m_Handles[m_Drag] = { std::clamp(s.x, -3.0f, 3.0f), std::clamp(s.y, -3.0f, 3.0f) };
			}
			m_Hot = m_Drag;
		}
		if (m_Hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		orbit(c);
		axes3(c, v, 4);

		const V3 O{}, a = at3(m_Handles[0]), b = at3(m_Handles[1]);
		const V3 n = cross3(a, b); // straight up or down: a and b lie on the ground
		// Colours apart from the axes': a × b stands on the y axis, and b often lies along z.
		const ImU32 acol = rgba(col::accent_text, 1.0f), bcol = rgba(col::warning, 1.0f);
		if (par > 0.0f) {
			c.dl->AddQuadFilled(v.screen(O), v.screen(a), v.screen(a + b), v.screen(b), rgba(col::text, 0.18f * par));
			dashed_s(c, v.screen(a), v.screen(a + b), rgba(col::warning, 0.6f * par));
			dashed_s(c, v.screen(b), v.screen(a + b), rgba(col::accent_text, 0.6f * par));
		}
		arrow_s(c, v.screen(O), v.screen(a), acol, 3.0f);
		arrow_s(c, v.screen(O), v.screen(b), bcol, 3.0f);
		if (cr > 0.0f && length3(n) > 1e-3f) {
			arrow_s(c, v.screen(O), v.screen(n), rgba(col::text, cr), 3.5f);
			const ImVec2 tip = v.screen(n);
			label(c, ImVec2(tip.x + 10.0f * c.s, tip.y + 6.0f * c.s), "\\mathbf{a} \\times \\mathbf{b} = " + triple(n), c.fs,
				rgba(col::text, cr), cr);
		}
		if (swap > 0.0f && length3(n) > 1e-3f) {
			const V3 m = n * -1.0f;
			// Over the y axis it lies along: the axis hidden between its dashes.
			c.dl->AddLine(v.screen(O), v.screen(m), rgba(col::chrome, swap), 7.0f * c.s);
			dashed_s(c, v.screen(O), v.screen(m), rgba(col::danger, swap), 2.5f);
			const ImVec2 tip = v.screen(m);
			c.dl->AddCircleFilled(tip, 4.0f * c.s, rgba(col::danger, swap), 12);
			label(c, ImVec2(tip.x + 10.0f * c.s, tip.y + 6.0f * c.s), "\\mathbf{b} \\times \\mathbf{a} = " + triple(m), c.fs,
				rgba(col::danger, swap), swap);
		}
		for (int i = 0; i < 2; ++i) {
			const ImVec2 at = v.screen(i == 0 ? a : b);
			const ImU32 colour = i == 0 ? acol : bcol;
			c.dl->AddCircleFilled(at, 6.0f * c.s, colour, 20);
			c.dl->AddCircle(at, 6.0f * c.s, ImGui::GetColorU32(col::chrome), 20, 1.5f * c.s);
			if (m_Hot == i) c.dl->AddCircle(at, 13.0f * c.s, ImGui::GetColorU32(col::alpha(col::accent, 0.75f)), 24, 1.5f * c.s);
			label(c, ImVec2(at.x + 12.0f * c.s, at.y + 22.0f * c.s), (i == 0 ? "\\mathbf{a} = " : "\\mathbf{b} = ") + triple(i == 0 ? a : b),
				c.fs * 0.9f, colour);
		}
		if (area > 0.0f) {
			corner_label(c, 0, "\\lVert \\mathbf{a} \\times \\mathbf{b} \\rVert = " + num(std::abs(n.y)), rgba(col::text, area), area);
			const ImVec2 at(c.p0.x + 14.0f * c.s, c.p0.y + 12.0f * c.s + c.fs * 2.6f);
			c.dl->AddText(ImVec2(at.x, at.y - c.fs * 0.78f), rgba(col::text_dim, area), tr("the area of the parallelogram"));
		}
		turn_hint(c);

		if (m_Goal == "area" && !m_Target.empty()) {
			m_Exercise.solved = std::abs(std::abs(n.y) - m_Target[0]) < 1e-3f;
			m_FlashAt = c.world(v.screen(n));
		}
	}

	// ====================================================================
	// MATRIX: where a 2x2 matrix takes the axes, and the plane with them
	// ====================================================================

	void FigureView::draw_matrix(FigureCanvas& c, const Figure& f) {
		const float grid_in = part("grid", f.shows("grid"));
		const float shape = part("shape", f.shows("shape"));
		const float point = part("point", f.shows("point"));
		const float written = part("matrix", f.shows("matrix"));
		drag_handles(c, 0.5f, 2);
		grid(c, true);
		const ImVec2 O{ 0.0f, 0.0f }, i2 = m_Handles[0], j2 = m_Handles[1];
		const auto M = [&](ImVec2 p) { return add(mul(i2, p.x), mul(j2, p.y)); };

		// The plane's grid, where the matrix takes it.
		if (grid_in > 0.0f) {
			for (int k = -10; k <= 10; ++k) {
				const float t = static_cast<float>(k);
				segment(c, M({ t, -10.0f }), M({ t, 10.0f }), rgba(col::accent, 0.28f * grid_in), 1.2f);
				segment(c, M({ -10.0f, t }), M({ 10.0f, t }), rgba(col::accent, 0.28f * grid_in), 1.2f);
			}
		}
		// The unit square, moved: the parallelogram the columns span.
		{
			const ImVec2 q[] = { c.screen(O), c.screen(i2), c.screen(add(i2, j2)), c.screen(j2) };
			c.dl->AddQuadFilled(q[0], q[1], q[2], q[3], rgba(col::accent, 0.16f));
		}
		if (shape > 0.0f) {
			draw_f(c, [](ImVec2 p) { return p; }, rgba(col::text_dim, 0.6f * shape), 2.0f, true);
			draw_f(c, M, rgba(col::warning, shape), 4.0f);
		}
		// i and j as they were, faint, and where they land.
		arrow(c, O, { 1.0f, 0.0f }, rgba(col::axis_x, 0.35f), 2.0f);
		arrow(c, O, { 0.0f, 1.0f }, rgba(col::axis_y, 0.35f), 2.0f);
		if (point > 0.0f) {
			// p = (2, 1) lands at 2 Mi + 1 Mj: two of the first column, then one of the second.
			const ImVec2 p{ 2.0f, 1.0f }, mp = M(p);
			dot_at(c, p, rgba(col::text_dim, point), 4.0f);
			dashed(c, O, mul(i2, 2.0f), rgba(col::axis_x, point), 2.0f);
			dashed(c, mul(i2, 2.0f), mp, rgba(col::axis_y, point), 2.0f);
			dot_at(c, mp, rgba(col::warning, point), 6.0f);
			label_at(c, mp, 10.0f, 26.0f, "M\\mathbf{p} = 2\\,M\\mathbf{i} + 1\\,M\\mathbf{j} = " + pair(mp), rgba(col::warning, point), point, 0.9f);
			label_at(c, p, 8.0f, -8.0f, "\\mathbf{p} = (2, 1)", rgba(col::text_dim, point), point, 0.85f);
		}
		arrow(c, O, i2, rgba(col::axis_x, 1.0f), 3.0f);
		arrow(c, O, j2, rgba(col::axis_y, 1.0f), 3.0f);
		handle(c, i2, rgba(col::axis_x, 1.0f), m_Hot == 0);
		handle(c, j2, rgba(col::axis_y, 1.0f), m_Hot == 1);
		label_at(c, i2, 12.0f, i2.y >= j2.y ? -12.0f : 26.0f, "M\\mathbf{i} = " + pair(i2), rgba(col::axis_x, 1.0f));
		label_at(c, j2, 12.0f, j2.y > i2.y ? -12.0f : 26.0f, "M\\mathbf{j} = " + pair(j2), rgba(col::axis_y, 1.0f));
		if (written > 0.0f) corner_label(c, 0, "M = " + bmatrix2(i2.x, j2.x, i2.y, j2.y), rgba(col::text, written), written);

		if (m_Goal == "matrix" && m_Target.size() == 4) {
			m_Exercise.solved = same(i2, { m_Target[0], m_Target[2] }) && same(j2, { m_Target[1], m_Target[3] });
			m_FlashAt = add(i2, j2);
		}
	}

	// ====================================================================
	// TRANSFORM: an F turned, stretched and moved
	// ====================================================================

	void FigureView::draw_transform(FigureCanvas& c, const Figure& f) {
		const bool turn = f.shows("rotate"), stretch = f.shows("scale"), move = f.shows("translate");
		const float order = part("order", f.shows("order"));
		const float homogeneous = part("homogeneous", f.shows("homogeneous"));
		const float vec = part("vector", f.shows("vector"));
		int index = 0;
		if (turn) slider(c, index++, "\\theta", m_Turn, -180.0f, 180.0f, 15.0f, rgba(col::warning, 1.0f), "\xC2\xB0");
		if (stretch) {
			slider(c, index++, "s_y", m_Sy, -2.0f, 2.0f, 0.25f, rgba(col::axis_y, 1.0f));
			slider(c, index++, "s_x", m_Sx, -2.0f, 2.0f, 0.25f, rgba(col::axis_x, 1.0f));
		}
		drag_handles(c, 0.5f, move ? 1 : 0);
		grid(c, true);

		// Scale, then turn, then move: M p = R (S p) + t. What the figure doesn't let the
		// reader change stays as it was: no turn, no stretch, no move.
		const float th = turn ? m_Turn * kPi / 180.0f : 0.0f;
		const float sx = stretch ? m_Sx : 1.0f, sy = stretch ? m_Sy : 1.0f;
		const ImVec2 t = move ? m_Handles[0] : ImVec2(0.0f, 0.0f);
		const auto RS = [&](ImVec2 p) { return rotate({ p.x * sx, p.y * sy }, th); };
		const auto M = [&](ImVec2 p) { return add(RS(p), t); };
		// The other order: turned, then scaled along the plane's own axes.
		const auto SR = [&](ImVec2 p) {
			const ImVec2 r = rotate(p, th);
			return add(ImVec2(r.x * sx, r.y * sy), t);
		};

		// The ghost to fit, when there's one.
		if (m_Goal == "match" && m_Target.size() == 5) {
			const float gth = m_Target[0] * kPi / 180.0f;
			const ImVec2 gt{ m_Target[3], m_Target[4] };
			draw_f(c, [&](ImVec2 p) { return add(rotate({ p.x * m_Target[1], p.y * m_Target[2] }, gth), gt); },
				rgba(col::success, 0.85f), 4.0f, true);
		}
		draw_f(c, [](ImVec2 p) { return p; }, rgba(col::text_dim, 0.55f), 2.0f, true);
		if (order > 0.0f) {
			draw_f(c, SR, rgba(col::danger, 0.85f * order), 3.0f, true);
			const ImVec2 at = c.screen(SR({ 1.2f, 2.0f }));
			label(c, ImVec2(at.x + 8.0f * c.s, at.y - 8.0f * c.s), "S\\,R\\,\\mathbf{p}", c.fs * 0.9f, rgba(col::danger, order), order);
			const ImVec2 at2 = c.screen(M({ 1.2f, 2.0f }));
			label(c, ImVec2(at2.x + 8.0f * c.s, at2.y - 8.0f * c.s), "R\\,S\\,\\mathbf{p}", c.fs * 0.9f, rgba(col::accent_text, order), order);
		}
		// Its own axes, moved with it.
		arrow(c, t, M({ 1.0f, 0.0f }), rgba(col::axis_x, 0.8f), 2.0f);
		arrow(c, t, M({ 0.0f, 1.0f }), rgba(col::axis_y, 0.8f), 2.0f);
		draw_f(c, M, rgba(col::accent_text, 1.0f), 4.5f);
		if (move) {
			handle(c, t, rgba(col::text, 1.0f), m_Hot == 0);
			label_at(c, t, -14.0f, 28.0f, "\\mathbf{t} = " + pair(t), rgba(col::text, 1.0f), 1.0f, 0.9f);
		}

		// A point moves with the F; a direction only turns and stretches.
		if (vec > 0.0f) {
			const ImVec2 corner{ 1.2f, 2.0f }, d{ 1.0f, 0.0f };
			dot_at(c, M(corner), rgba(col::warning, vec), 6.0f);
			label_at(c, M(corner), 10.0f, -10.0f, tex_words("a point:") + "\\; w = 1", rgba(col::warning, vec), vec, 0.85f);
			arrow(c, { 0.0f, 0.0f }, RS(d), rgba(col::info, vec), 3.0f);
			label_at(c, RS(d), 10.0f, 24.0f, tex_words("a direction:") + "\\; w = 0", rgba(col::info, vec), vec, 0.85f);
		}

		// The matrix, written out.
		const ImVec2 ci = RS({ 1.0f, 0.0f }), cj = RS({ 0.0f, 1.0f });
		if (homogeneous > 0.0f) {
			corner_label(c, 0, "\\begin{bmatrix} " + num(rounded(ci.x)) + " & " + num(rounded(cj.x)) + " & " + num(t.x) + " \\\\ " +
				num(rounded(ci.y)) + " & " + num(rounded(cj.y)) + " & " + num(t.y) + " \\\\ 0 & 0 & 1 \\end{bmatrix}",
				rgba(col::text, homogeneous), homogeneous);
		} else if (turn || stretch) {
			corner_label(c, 0, "M = " + bmatrix2(rounded(ci.x), rounded(cj.x), rounded(ci.y), rounded(cj.y)), rgba(col::text, 1.0f));
		}

		if (m_Goal == "match" && m_Target.size() == 5) {
			// The same placing, however it was reached (a half turn is a mirror both ways).
			const float gth = m_Target[0] * kPi / 180.0f;
			const ImVec2 gi = rotate({ m_Target[1], 0.0f }, gth), gj = rotate({ 0.0f, m_Target[2] }, gth);
			m_Exercise.solved = std::abs(gi.x - ci.x) < 1e-2f && std::abs(gi.y - ci.y) < 1e-2f && std::abs(gj.x - cj.x) < 1e-2f &&
				std::abs(gj.y - cj.y) < 1e-2f && same(t, { m_Target[3], m_Target[4] });
			m_FlashAt = M({ 0.6f, 1.0f });
		}
	}

	// ====================================================================
	// FRAMES: an object's own axes, and the world's
	// ====================================================================

	void FigureView::draw_frames(FigureCanvas& c, const Figure& f) {
		const float local = part("local", f.shows("local"));
		const float world = part("world", f.shows("world"));
		const float child = part("child", f.shows("child"));
		const float inverse = part("inverse", f.shows("inverse"));
		if (f.shows("child")) slider(c, 0, "\\phi", m_ChildTurn, -180.0f, 180.0f, 15.0f, rgba(col::info, 1.0f), "\xC2\xB0");

		// Its origin and Q dragged by half units; the tip of its x axis turns it, by
		// fifteen degrees at a time.
		const float arm = 1.6f;
		m_Handles[1] = add(m_Handles[0], rotate({ arm, 0.0f }, m_Turn * kPi / 180.0f));
		drag_handles(c, 0.0f, f.shows("inverse") ? 3 : 2);
		if (m_Drag == 0 || m_Drag == 2) m_Handles[m_Drag] = snapped(m_Handles[m_Drag], 0.5f);
		if (m_Drag == 1) {
			const ImVec2 d = sub(m_Handles[1], m_Handles[0]);
			if (length(d) > 0.2f) m_Turn = std::round(std::atan2(d.y, d.x) * 180.0f / kPi / 15.0f) * 15.0f;
		}
		m_Handles[1] = add(m_Handles[0], rotate({ arm, 0.0f }, m_Turn * kPi / 180.0f));
		grid(c, true);

		const ImVec2 O2 = m_Handles[0];
		const float th = m_Turn * kPi / 180.0f;
		const auto to_world = [&](ImVec2 l) { return add(O2, rotate(l, th)); };

		// The object's own grid, which its coordinates are read on.
		if (local > 0.0f) {
			for (int k = -8; k <= 8; ++k) {
				const float u = static_cast<float>(k);
				segment(c, to_world({ u, -8.0f }), to_world({ u, 8.0f }), rgba(col::accent, 0.2f * local), 1.0f);
				segment(c, to_world({ -8.0f, u }), to_world({ 8.0f, u }), rgba(col::accent, 0.2f * local), 1.0f);
			}
		}
		// The goal: where P has to land.
		if (m_Goal == "land" && m_Target.size() == 2) {
			const ImVec2 X{ m_Target[0], m_Target[1] };
			c.dl->AddCircle(c.screen(X), 11.0f * c.s, rgba(col::success, 0.9f), 24, 2.0f * c.s);
			label_at(c, X, 12.0f, 24.0f, "\\mathbf{X} = " + pair(X), rgba(col::success, 1.0f), 1.0f, 0.9f);
		}

		draw_f(c, to_world, rgba(col::accent_text, 1.0f), 4.0f);
		arrow(c, O2, to_world({ arm, 0.0f }), rgba(col::axis_x, 1.0f), 2.5f);
		arrow(c, O2, to_world({ 0.0f, arm }), rgba(col::axis_y, 1.0f), 2.5f);
		// Their names, on the side away from P and its walk along them.
		label_at(c, to_world({ arm - 0.15f, -0.4f }), -6.0f, 7.0f, "x'", rgba(col::axis_x, 1.0f), 1.0f, 0.9f);
		label_at(c, to_world({ -0.4f, arm - 0.15f }), -6.0f, 7.0f, "y'", rgba(col::axis_y, 1.0f), 1.0f, 0.9f);

		// A child: another object on the first one's axes, turned on them by phi (drawn
		// before P, so that P's label reads over it).
		if (child > 0.0f) {
			const ImVec2 co = to_world({ 3.5f, 0.0f });
			const float cth = th + m_ChildTurn * kPi / 180.0f;
			const auto child_to_world = [&](ImVec2 l) { return add(co, rotate(mul(l, 0.6f), cth)); };
			dashed(c, O2, co, rgba(col::info, 0.6f * child));
			draw_f(c, child_to_world, rgba(col::info, child), 3.0f);
			arrow(c, co, child_to_world({ arm, 0.0f }), rgba(col::axis_x, 0.8f * child), 2.0f);
			arrow(c, co, child_to_world({ 0.0f, arm }), rgba(col::axis_y, 0.8f * child), 2.0f);
			const ImVec2 cw = child_to_world({ 1.2f, 2.0f });
			dot_at(c, cw, rgba(col::info, child), 5.0f);
			label_at(c, cw, 10.0f, -10.0f, "\\mathbf{C} = " + pair({ rounded(cw.x), rounded(cw.y) }), rgba(col::info, child), child, 0.9f);
		}

		// P, two along and one up on the object's own axes.
		const ImVec2 pl{ kFramesPx, kFramesPy }, pw = frames_point(O2, m_Turn);
		if (local > 0.0f) {
			dashed(c, O2, to_world({ pl.x, 0.0f }), rgba(col::axis_x, local), 2.0f);
			dashed(c, to_world({ pl.x, 0.0f }), pw, rgba(col::axis_y, local), 2.0f);
		}
		if (world > 0.0f) {
			dashed(c, pw, { pw.x, 0.0f }, rgba(col::axis_x, 0.6f * world));
			dashed(c, pw, { 0.0f, pw.y }, rgba(col::axis_y, 0.6f * world));
		}
		dot_at(c, pw, rgba(col::warning, 1.0f), 6.0f);
		std::string pt = "\\mathbf{P}";
		if (local > 0.0f) pt += " = (2, 1)\\;" + tex_words("on its axes");
		label_at(c, pw, 12.0f, -12.0f, pt, rgba(col::warning, 1.0f));
		if (world > 0.0f) {
			label_at(c, pw, 12.0f, 26.0f, "= " + pair({ rounded(pw.x), rounded(pw.y) }) + "\\;" + tex_words("in the world"), rgba(col::warning, world), world, 0.9f);
		}

		// Q, a point of the world, read on the object's axes: the way back.
		if (inverse > 0.0f) {
			const ImVec2 Q = m_Handles[2];
			const ImVec2 ql = rotate(sub(Q, O2), -th);
			dashed(c, O2, to_world({ ql.x, 0.0f }), rgba(col::axis_x, inverse), 2.0f);
			dashed(c, to_world({ ql.x, 0.0f }), Q, rgba(col::axis_y, inverse), 2.0f);
			handle(c, Q, rgba(col::danger, inverse), m_Hot == 2);
			label_at(c, Q, 12.0f, -12.0f, "\\mathbf{Q} = " + pair(Q) + ",\\; " + pair({ rounded(ql.x), rounded(ql.y) }) + "\\;" + tex_words("on its axes"),
				rgba(col::danger, inverse), inverse, 0.9f);
		}
		handle(c, O2, rgba(col::text, 1.0f), m_Hot == 0);
		handle(c, m_Handles[1], rgba(col::axis_x, 1.0f), m_Hot == 1);

		if (m_Goal == "land" && m_Target.size() == 2) {
			m_Exercise.solved = length(sub(pw, { m_Target[0], m_Target[1] })) < 1e-2f;
			m_FlashAt = pw;
		}
	}

	// ====================================================================
	// PROJECTION: a camera from the side, and where a point lands on its image
	// ====================================================================

	void FigureView::draw_projection(FigureCanvas& c, const Figure& f) {
		const float ray = part("ray", f.shows("ray"));
		const float similar = part("similar", f.shows("similar"));
		const float pixels = part("pixels", f.shows("pixels"));
		const float depth = part("depth", f.shows("depth"));
		if (f.shows("focal")) slider(c, 0, "f", m_Focal, 0.5f, 3.0f, 0.25f, rgba(col::info, 1.0f));
		drag_handles(c, 0.25f, 1);
		grid(c, false);

		const ImVec2 E{ kEyeX, 0.0f };     // the eye
		const float half = kImageHalf;     // the image's half height
		const float xi = E.x + m_Focal;    // where the image is
		const ImVec2 Q = m_Handles[0];
		const float z = Q.x - E.x;         // Q's depth, along the camera's axis
		const bool front = z > 0.05f;
		const float yi = front ? m_Focal * Q.y / z : 0.0f;
		const float pix_h = 2.0f * half / static_cast<float>(kPixels);
		const int hit = pixel_hit(Q, m_Focal);

		// The camera's axis, the eye and the image.
		dashed(c, E, { c.hi().x, 0.0f }, rgba(col::text_faint, 0.9f));
		label_at(c, { c.hi().x, 0.0f }, -62.0f, 22.0f, tex_words("depth") + "\\; z", rgba(col::text_faint, 1.0f), 1.0f, 0.85f);
		{
			const ImVec2 e = c.screen(E);
			const float b = 14.0f * c.s;
			c.dl->AddTriangleFilled(e, ImVec2(e.x - b * 1.6f, e.y - b), ImVec2(e.x - b * 1.6f, e.y + b), rgba(col::text_dim, 0.6f));
			c.dl->AddCircleFilled(e, 5.0f * c.s, rgba(col::text, 1.0f), 16);
			label_at(c, E, -36.0f, 30.0f, tex_words("eye"), rgba(col::text, 1.0f), 1.0f, 0.85f);
		}
		segment(c, { xi, -half }, { xi, half }, rgba(col::text, 0.9f), 3.0f);
		label_at(c, { xi, half }, -10.0f, -10.0f, tex_words("image"), rgba(col::text_dim, 1.0f), 1.0f, 0.85f);
		if (pixels > 0.0f) {
			for (int k = 0; k <= kPixels; ++k) {
				const ImVec2 a = c.screen({ xi, half - k * pix_h });
				c.dl->AddLine(ImVec2(a.x - 6.0f * c.s, a.y), ImVec2(a.x + 6.0f * c.s, a.y), rgba(col::text_dim, pixels), 1.0f * c.s);
				if (k < kPixels) {
					const ImVec2 m = c.screen({ xi, half - (k + 0.5f) * pix_h });
					const std::string n = std::to_string(k + 1);
					ImGui::PushFont(nullptr, ui::kFontSizeSmall);
					c.dl->AddText(ImVec2(m.x + 10.0f * c.s, m.y - ImGui::GetFontSize() * 0.5f), rgba(col::text_faint, pixels), n.c_str());
					ImGui::PopFont();
				}
			}
			if (hit > 0) {
				const ImVec2 a = c.screen({ xi, half - (hit - 1) * pix_h }), b = c.screen({ xi, half - hit * pix_h });
				c.dl->AddRectFilled(ImVec2(a.x - 7.0f * c.s, a.y), ImVec2(b.x + 7.0f * c.s, b.y), rgba(col::success, 0.45f * pixels), 2.0f * c.s);
			}
		}
		// The two triangles: Q's, out to its depth, and its image's, out to the image.
		if (similar > 0.0f && front) {
			c.dl->AddTriangleFilled(c.screen(E), c.screen({ Q.x, 0.0f }), c.screen(Q), rgba(col::warning, 0.10f * similar));
			c.dl->AddTriangleFilled(c.screen(E), c.screen({ xi, 0.0f }), c.screen({ xi, yi }), rgba(col::info, 0.35f * similar));
			dashed(c, { Q.x, 0.0f }, Q, rgba(col::warning, similar), 2.0f);
			label_at(c, { Q.x, Q.y * 0.5f }, 8.0f, 6.0f, "y = " + num(Q.y), rgba(col::warning, similar), similar, 0.85f);
			label_at(c, { (E.x + Q.x) * 0.5f, 0.0f }, -10.0f, Q.y >= 0.0f ? 24.0f : -10.0f, "z = " + num(z), rgba(col::warning, similar), similar, 0.85f);
			label_at(c, { (E.x + xi) * 0.5f, 0.0f }, -6.0f, Q.y >= 0.0f ? 44.0f : -30.0f, "f", rgba(col::info, similar), similar, 0.9f);
			label_at(c, { xi, yi }, -26.0f, Q.y >= 0.0f ? -6.0f : 22.0f, "y'", rgba(col::info, similar), similar, 0.9f);
		}
		// The ray from Q to the eye, and where it crosses the image; its height there
		// worked out once the triangles have shown why.
		if (ray > 0.0f && front) {
			segment(c, Q, E, rgba(col::warning, 0.9f * ray), 2.0f);
			dot_at(c, { xi, yi }, rgba(col::warning, ray), 5.0f);
			const float worked = ray * std::max(similar, pixels);
			corner_label(c, 0, "y' = \\frac{f\\,y}{z} = \\frac{" + num(m_Focal) + " \\cdot " + term(Q.y) + "}{" + num(z) + "} = " + num(rounded(yi)),
				rgba(col::warning, worked), worked);
		}
		// A second point as high, twice as far: half the height on the image.
		if (depth > 0.0f && front) {
			const ImVec2 Q2{ E.x + 2.0f * z, Q.y };
			if (Q2.x < c.hi().x - 0.2f) {
				dashed(c, Q2, E, rgba(col::info, 0.8f * depth), 1.5f);
				dot_at(c, Q2, rgba(col::info, depth), 5.0f);
				dot_at(c, { xi, yi * 0.5f }, rgba(col::info, depth), 4.0f);
				label_at(c, Q2, 10.0f, -10.0f, tex_words("twice as far: half as high"), rgba(col::info, depth), depth, 0.85f);
			}
		}
		if (!front) label_at(c, Q, 12.0f, 26.0f, tex_words("behind the eye: no image"), rgba(col::danger, 1.0f), 1.0f, 0.9f);
		handle(c, Q, rgba(col::warning, 1.0f), m_Hot == 0);
		label_at(c, Q, 12.0f, -12.0f, "\\mathbf{Q}", rgba(col::warning, 1.0f));

		if (m_Goal == "pixel" && !m_Target.empty()) {
			m_Exercise.solved = hit == static_cast<int>(m_Target[0]);
			m_FlashAt = { xi, yi };
		}
	}

} // namespace editor
