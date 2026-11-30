#include "editor/learn/figures.hpp"
#include "editor/ui/ease.hpp"
#include "editor/ui/rich_text.hpp"
#include "editor/ui/ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {

	namespace {

		ImU32 rgba(const ImVec4& c, float alpha) { return ImGui::GetColorU32(ui::col::alpha(c, c.w * alpha)); }

		ImVec2 add(ImVec2 a, ImVec2 b) { return { a.x + b.x, a.y + b.y }; }
		ImVec2 sub(ImVec2 a, ImVec2 b) { return { a.x - b.x, a.y - b.y }; }
		ImVec2 mul(ImVec2 a, float s) { return { a.x * s, a.y * s }; }
		float dot(ImVec2 a, ImVec2 b) { return a.x * b.x + a.y * b.y; }
		float length(ImVec2 a) { return std::sqrt(dot(a, a)); }

		// The figure's units (y up) on the screen.
		struct Frame {
			ImVec2 centre;
			float scale;
			ImVec2 screen(ImVec2 w) const { return { centre.x + w.x * scale, centre.y - w.y * scale }; }
			ImVec2 world(ImVec2 s) const { return { (s.x - centre.x) / scale, (centre.y - s.y) / scale }; }
		};

		void dashed(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness, float dash) {
			const float len = length(sub(b, a));
			if (len < 1e-3f) return;
			const ImVec2 d = mul(sub(b, a), 1.0f / len);
			for (float s = 0.0f; s < len; s += 2.0f * dash)
				dl->AddLine(add(a, mul(d, s)), add(a, mul(d, std::min(s + dash, len))), col, thickness);
		}

		void arrow(ImDrawList* dl, ImVec2 from, ImVec2 to, ImU32 col, float thickness, float head) {
			const ImVec2 d = sub(to, from);
			const float len = length(d);
			if (len < 1e-3f) return;
			const ImVec2 u = mul(d, 1.0f / len), n{ -u.y, u.x };
			const ImVec2 base = sub(to, mul(u, head));
			dl->AddLine(from, base, col, thickness);
			dl->AddTriangleFilled(to, add(base, mul(n, head * 0.5f)), sub(base, mul(n, head * 0.5f)), col);
		}

		// A label: a formula on a soft backing, so it reads over the lines.
		void label(ImDrawList* dl, ImVec2 at, const char* latex, float size, ImU32 col, float alpha) {
			const ImVec2 s = ui::formula_size(latex, size);
			const ImVec2 pad(size * 0.25f, size * 0.12f);
			const float ascent = size * 0.78f;
			dl->AddRectFilled(ImVec2(at.x - pad.x, at.y - ascent - pad.y), ImVec2(at.x + s.x + pad.x, at.y - ascent + s.y + pad.y),
				rgba(ui::col::chrome, 0.78f * alpha), size * 0.25f);
			ui::formula_at(dl, at, latex, size, col);
		}

		// ray_sphere's sphere, in the figure's units.
		constexpr ImVec2 kCentre{ 1.3f, 0.1f };
		constexpr float kRadius = 1.3f;
		constexpr ImVec2 kOrigin{ -3.0f, -0.55f };

	} // namespace

	void FigureView::reset() {
		*this = FigureView{};
	}

	void FigureView::draw(const lessons::Figure& figure, float width, float height) {
		m_Clock += std::min(ImGui::GetIO().DeltaTime, 0.1f);
		switch (figure.kind) {
		case lessons::Figure::Kind::RaySphere: draw_ray_sphere(figure, width, height); break;
		}
	}

	void FigureView::draw_ray_sphere(const lessons::Figure& figure, float width, float height) {
		using ui::ease_in_out;
		const float s = ui::ui_scale();
		const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
		const bool hits = figure.shows("hits");
		m_PointIn = ui::approach(m_PointIn, figure.shows("point") ? 1.0f : 0.0f, dt);
		m_SphereIn = ui::approach(m_SphereIn, figure.shows("sphere") ? 1.0f : 0.0f, dt, 5.0f);
		m_HitsIn = ui::approach(m_HitsIn, hits ? 1.0f : 0.0f, dt);

		const ImVec2 p0 = ImGui::GetCursorScreenPos();
		const ImVec2 p1(p0.x + width, p0.y + height);
		ImGui::InvisibleButton("##Figure", ImVec2(width, height));
		const bool hovered = ImGui::IsItemHovered();
		const bool active = ImGui::IsItemActive();
		ImDrawList* dl = ImGui::GetWindowDrawList();
		// 8.4 units across and 4.7 up and down fit, however wide the page is.
		const Frame f{ ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), std::min(width / 8.4f, height / 4.7f) };
		const float fs = ImGui::GetFontSize();

		// The ray: dragged by its origin or by its direction's tip; else, with the
		// hits showing, swept to and fro across the sphere.
		const ImVec2 mouse = ImGui::GetMousePos();
		ImVec2 dir{ std::cos(m_Angle), std::sin(m_Angle) };
		const ImVec2 o_screen = f.screen(m_Origin), tip_screen = f.screen(add(m_Origin, dir));
		const float grab = 12.0f * s;
		const bool over_origin = length(sub(mouse, o_screen)) < grab;
		const bool over_tip = !over_origin && length(sub(mouse, tip_screen)) < grab;
		if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_Drag = over_origin ? 1 : over_tip ? 2 : 0;
		if (!active) m_Drag = 0;
		if (m_Drag == 1) {
			const ImVec2 w = f.world(mouse);
			const float half_h = height / f.scale * 0.5f - 0.1f;
			m_Origin = { std::clamp(w.x, -4.0f, 4.0f), std::clamp(w.y, -half_h, half_h) };
			m_Aimed = true;
		} else if (m_Drag == 2) {
			const ImVec2 d = sub(f.world(mouse), m_Origin);
			if (length(d) > 0.05f) m_Angle = std::atan2(d.y, d.x);
			m_Aimed = true;
		} else if (!m_Aimed) {
			const float target = hits ? 0.1f + 0.5f * std::sin(m_Clock * 0.55f) : 0.12f;
			m_Angle = ui::approach(m_Angle, target, dt, 3.0f);
		}
		if (m_Drag || over_origin || over_tip) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		dir = { std::cos(m_Angle), std::sin(m_Angle) };

		dl->PushClipRect(p0, p1, true);
		dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ui::col::chrome), 8.0f * s);
		// A faint grid, a line every unit.
		const ImU32 grid = ImGui::GetColorU32(ui::col::alpha(ui::col::border, 0.55f));
		for (int x = -14; x <= 14; ++x) dl->AddLine(f.screen({ (float)x, -6.0f }), f.screen({ (float)x, 6.0f }), grid);
		for (int y = -6; y <= 6; ++y) dl->AddLine(f.screen({ -14.0f, (float)y }), f.screen({ 14.0f, (float)y }), grid);

		// The sphere, growing in.
		const float radius = kRadius * ease_in_out(m_SphereIn);
		const ImVec2 c_screen = f.screen(kCentre);
		if (m_SphereIn > 0.01f) {
			dl->AddCircleFilled(c_screen, radius * f.scale, rgba(ui::col::info, 0.12f * m_SphereIn), 96);
			dl->AddCircle(c_screen, radius * f.scale, rgba(ui::col::info, 0.85f * m_SphereIn), 96, 2.0f * s);
			dl->AddCircleFilled(c_screen, 3.5f * s, rgba(ui::col::info, m_SphereIn));
			label(dl, ImVec2(c_screen.x + 7.0f * s, c_screen.y + 4.0f * s), "\\mathbf{C}", fs, rgba(ui::col::info, m_SphereIn), m_SphereIn);
			// The radius, straight down.
			const ImVec2 bottom = f.screen({ kCentre.x, kCentre.y - radius });
			dl->AddLine(c_screen, bottom, rgba(ui::col::info, 0.6f * m_SphereIn), 1.5f * s);
			label(dl, ImVec2(c_screen.x - 18.0f * s, (c_screen.y + bottom.y) * 0.5f + 6.0f * s), "r", fs, rgba(ui::col::info, m_SphereIn), m_SphereIn);
		}

		// Where the ray meets it: a = 1, b = 2 D.(O - C), c = |O - C|^2 - r^2.
		const ImVec2 oc = sub(m_Origin, kCentre);
		const float b = 2.0f * dot(dir, oc);
		const float c = dot(oc, oc) - kRadius * kRadius;
		const float disc = b * b - 4.0f * c;
		float t1 = -1.0f, t2 = -1.0f;
		if (disc >= 0.0f) {
			t1 = (-b - std::sqrt(disc)) * 0.5f;
			t2 = (-b + std::sqrt(disc)) * 0.5f;
		}

		// The ray: faint all the way, bright inside the sphere once the hits show.
		const float far = 14.0f;
		dl->AddLine(o_screen, f.screen(add(m_Origin, mul(dir, far))), rgba(ui::col::text_dim, 0.55f), 1.5f * s);
		if (m_HitsIn > 0.01f && disc >= 0.0f && t2 > 0.0f) {
			const ImVec2 in = f.screen(add(m_Origin, mul(dir, std::max(t1, 0.0f))));
			const ImVec2 out = f.screen(add(m_Origin, mul(dir, t2)));
			dl->AddLine(in, out, rgba(ui::col::success, m_HitsIn), 3.0f * s);
		}

		// P(t), sliding to and fro along the ray.
		if (m_PointIn > 0.01f) {
			const float t = 0.4f + 5.6f * (0.5f - 0.5f * std::cos(m_Clock * 0.7f));
			const ImVec2 p = add(m_Origin, mul(dir, t));
			const ImVec2 ps = f.screen(p);
			const float dist = length(sub(p, kCentre));
			const bool on_sphere = m_SphereIn > 0.5f && std::abs(dist - kRadius) < 0.09f;
			if (m_SphereIn > 0.01f) {
				const float a = m_SphereIn * m_PointIn;
				dashed(dl, c_screen, ps, rgba(on_sphere ? ui::col::success : ui::col::text_dim, a), 1.5f * s, 5.0f * s);
				char d[96];
				std::snprintf(d, sizeof(d), "\\lVert \\mathbf{P} - \\mathbf{C} \\rVert = %.2f", dist);
				const ImVec2 mid = mul(add(c_screen, ps), 0.5f);
				label(dl, ImVec2(mid.x + 8.0f * s, mid.y - 8.0f * s), d, fs * 0.85f, rgba(on_sphere ? ui::col::success : ui::col::text, a), a);
			}
			if (on_sphere) dl->AddCircle(ps, 11.0f * s, rgba(ui::col::success, 0.8f * m_PointIn), 32, 2.0f * s);
			dl->AddCircleFilled(ps, 5.0f * s, rgba(ui::col::warning, m_PointIn));
			char tl[48];
			std::snprintf(tl, sizeof(tl), "\\mathbf{P}(t),\\; t = %.2f", t);
			// Under the ray, clear of the direction's label above it.
			label(dl, ImVec2(ps.x + 9.0f * s, ps.y + 24.0f * s), tl, fs * 0.9f, rgba(ui::col::warning, m_PointIn), m_PointIn);
		}

		// The hits, and what the discriminant says.
		if (m_HitsIn > 0.01f) {
			if (disc >= 0.0f) {
				const struct { float t; const char* name; bool first; } points[] = { { t1, "t_1", true }, { t2, "t_2", false } };
				for (const auto& h : points) {
					if (h.t < 0.0f) continue;
					const ImVec2 hs = f.screen(add(m_Origin, mul(dir, h.t)));
					dl->AddCircleFilled(hs, 5.5f * s, rgba(ui::col::success, m_HitsIn));
					char hl[48];
					std::snprintf(hl, sizeof(hl), "%s = %.2f", h.name, h.t);
					label(dl, ImVec2(hs.x + 8.0f * s, hs.y + (h.first ? 18.0f : -10.0f) * s), hl, fs * 0.85f, rgba(ui::col::success, m_HitsIn), m_HitsIn);
				}
			}
			const ImVec4 verdict_col = disc < -0.05f ? ui::col::danger : disc < 0.05f ? ui::col::warning : ui::col::success;
			char text[64];
			std::snprintf(text, sizeof(text), "b^2 - 4ac = %.2f", disc);
			const ImVec2 at(p0.x + 12.0f * s, p0.y + 12.0f * s + fs);
			label(dl, at, text, fs, rgba(verdict_col, m_HitsIn), m_HitsIn);
			const char* verdict = disc < -0.05f ? "it misses" : disc < 0.05f ? "it grazes the sphere" : "it goes in, and out";
			const ImVec2 size = ui::formula_size(text, fs);
			dl->AddText(ImVec2(at.x + size.x + 10.0f * s, at.y - fs * 0.78f), rgba(verdict_col, m_HitsIn), verdict);
		}

		// The direction, an arrow one unit long, and the origin: both can be dragged.
		const ImVec2 tip = f.screen(add(m_Origin, dir));
		arrow(dl, o_screen, tip, ImGui::GetColorU32(ui::col::accent_text), 2.5f * s, 10.0f * s);
		if (over_tip || m_Drag == 2) dl->AddCircle(tip, grab, ImGui::GetColorU32(ui::col::alpha(ui::col::accent, 0.7f)), 24, 1.5f * s);
		dl->AddCircleFilled(o_screen, 5.5f * s, ImGui::GetColorU32(ui::col::text));
		if (over_origin || m_Drag == 1) dl->AddCircle(o_screen, grab, ImGui::GetColorU32(ui::col::alpha(ui::col::accent, 0.7f)), 24, 1.5f * s);
		label(dl, ImVec2(o_screen.x - 22.0f * s, o_screen.y + 22.0f * s), "\\mathbf{O}", fs, ImGui::GetColorU32(ui::col::text), 1.0f);
		label(dl, ImVec2(tip.x + 6.0f * s, tip.y - 12.0f * s), "\\mathbf{D}", fs, ImGui::GetColorU32(ui::col::accent_text), 1.0f);

		// Back to moving by itself.
		if (m_Aimed) {
			const char* reset = ICON_FA_ROTATE_LEFT;
			const ImVec2 rs = ImGui::CalcTextSize(reset);
			const ImVec2 rp(p1.x - rs.x - 14.0f * s, p0.y + 10.0f * s);
			const float pad = 6.0f * s;
			const bool over = mouse.x >= rp.x - pad && mouse.x <= rp.x + rs.x + pad && mouse.y >= rp.y - pad && mouse.y <= rp.y + rs.y + pad;
			dl->AddRectFilled(ImVec2(rp.x - pad, rp.y - pad), ImVec2(rp.x + rs.x + pad, rp.y + rs.y + pad),
				ImGui::GetColorU32(over ? ui::col::field_hover : ui::col::field), 5.0f * s);
			dl->AddText(rp, ImGui::GetColorU32(ui::col::text), reset);
			if (over) {
				ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
				ImGui::SetTooltip("Let the ray move by itself again");
				if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
					m_Aimed = false;
					m_Origin = kOrigin;
					m_Drag = 0;
				}
			}
		}
		dl->PopClipRect();
	}

} // namespace editor
