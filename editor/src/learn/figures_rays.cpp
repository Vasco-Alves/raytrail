// Ray tracing: the figures of the course's third part (learn/figures.hpp), in the
// order of Ray Tracing in One Weekend: a surface's normal, the first of many shapes
// a ray meets, a pixel's samples, a matte surface's bounces, gamma, a mirror's
// reflection, glass's refraction, a camera placed in space, and a lens.

#include "figure_canvas.hpp"
#include "editor/ui/ease.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace editor {

	using lessons::Figure;
	using Kind = lessons::Figure::Kind;
	using namespace fig;

	namespace {

		// As Raytrail's path tracer: a hit nearer than this doesn't count.
		constexpr float kTMin = 0.001f;

		ImVec2 snap(ImVec2 p, float step) { return { std::round(p.x / step) * step, std::round(p.y / step) * step }; }
		ImU32 grey(float g, float alpha = 1.0f) {
			g = std::clamp(g, 0.0f, 1.0f);
			return ImGui::GetColorU32(ImVec4(g, g, g, alpha));
		}

		// Where a ray from o along the unit vector d meets a circle: the nearer t at or
		// past kTMin, if any, and both roots of the line.
		struct CircleHit {
			bool hit = false;   // the ray meets it, ahead
			float t = 0.0f;     // where
			bool line = false;  // the ray's line meets it, ahead or behind
			float t1 = 0.0f, t2 = 0.0f;
		};
		CircleHit meet_circle(ImVec2 o, ImVec2 d, ImVec2 centre, float r) {
			CircleHit h;
			const ImVec2 oc = sub(o, centre);
			const float b = 2.0f * dot(d, oc), cc = dot(oc, oc) - r * r;
			const float disc = b * b - 4.0f * cc;
			if (disc < 0.0f) return h;
			h.line = true;
			const float sq = std::sqrt(disc);
			h.t1 = (-b - sq) * 0.5f;
			h.t2 = (-b + sq) * 0.5f;
			if (h.t1 >= kTMin) h.hit = true, h.t = h.t1;
			else if (h.t2 >= kTMin) h.hit = true, h.t = h.t2;
			return h;
		}

		// ---- normal ----
		constexpr ImVec2 kNormalC{ 1.2f, 0.0f };
		constexpr float kNormalR = 1.4f;
		// The ways a random "face" goal asks the circle to face: tidy unit vectors.
		constexpr ImVec2 kFaces[] = { { 0.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, -1.0f }, { -1.0f, 0.0f }, { 0.6f, 0.8f },
			{ -0.6f, 0.8f }, { 0.8f, -0.6f }, { -0.8f, -0.6f }, { 0.8f, 0.6f }, { -0.6f, -0.8f } };
		// The circle's own normal (outward) where the ray lands, if it does, and whether
		// it comes from outside (the normal against it).
		std::optional<ImVec2> normal_hit(ImVec2 o, ImVec2 d, bool& front, ImVec2& at) {
			const CircleHit h = meet_circle(o, d, kNormalC, kNormalR);
			if (!h.hit) return std::nullopt;
			at = add(o, mul(d, h.t));
			const ImVec2 n = mul(sub(at, kNormalC), 1.0f / kNormalR);
			front = dot(d, n) < 0.0f;
			return n;
		}
		// A normal as the Normals view colours it: (n + 1) / 2, z = 0 in the figure's plane.
		ImVec4 normal_colour(ImVec2 n, float alpha = 1.0f) { return ImVec4((n.x + 1.0f) * 0.5f, (n.y + 1.0f) * 0.5f, 0.5f, alpha); }

		// ---- closest ----
		struct Disc {
			ImVec2 c;
			float r;
		};
		constexpr Disc kDiscs[3] = { { { -1.0f, 0.55f }, 0.8f }, { { 1.4f, -0.7f }, 1.05f }, { { 3.35f, 0.85f }, 0.65f } };
		ImVec4 disc_colour(int i) { return i == 0 ? col::axis_x : i == 1 ? col::axis_y : col::axis_z; }
		// The circle a ray meets first, 1 to 3 (0: none), and where.
		int first_disc(ImVec2 o, ImVec2 d, float& t_first) {
			int best = 0;
			t_first = FLT_MAX;
			for (int i = 0; i < 3; ++i) {
				const CircleHit h = meet_circle(o, d, kDiscs[i].c, kDiscs[i].r);
				if (h.hit && h.t < t_first) {
					t_first = h.t;
					best = i + 1;
				}
			}
			return best;
		}

		// ---- pixel_samples ----
		constexpr float kPixel = 0.5f;          // a pixel's side, in the figure's units
		constexpr float kDiscR = 2.6f;          // the circle's radius
		constexpr int kMarkedI = 3, kMarkedJ = 4; // the marked pixel: its column and row
		// A number from 0 to 1, the same every frame for the same three.
		float hash01(uint32_t a, uint32_t b, uint32_t c) {
			uint32_t h = a * 73856093u ^ b * 19349663u ^ c * 83492791u;
			h ^= h >> 16;
			h *= 0x7feb352du;
			h ^= h >> 15;
			h *= 0x846ca68bu;
			h ^= h >> 16;
			return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f;
		}
		float halton(uint32_t index, uint32_t base) {
			float f = 1.0f, r = 0.0f;
			while (index > 0) {
				f /= static_cast<float>(base);
				r += f * static_cast<float>(index % base);
				index /= base;
			}
			return r;
		}
		// Sample k of n in the pixel at column i, row j, as a spot in it (0 to 1 each way):
		// its centre for one sample, else at random, the same every frame.
		ImVec2 sample_in_pixel(int i, int j, int k, int n) {
			if (n <= 1) return { 0.5f, 0.5f };
			const uint32_t ui = static_cast<uint32_t>(i + 4096), uj = static_cast<uint32_t>(j + 4096);
			return { hash01(ui, uj, 2u * static_cast<uint32_t>(k)), hash01(ui, uj, 2u * static_cast<uint32_t>(k) + 1u) };
		}
		// How many of n samples of the pixel at column i, row j see the circle about `centre`.
		int pixel_count(int i, int j, int n, ImVec2 centre) {
			int inside = 0;
			for (int k = 0; k < n; ++k) {
				const ImVec2 s = sample_in_pixel(i, j, k, n);
				const ImVec2 p{ (static_cast<float>(i) + s.x) * kPixel, (static_cast<float>(j) + s.y) * kPixel };
				if (length(sub(p, centre)) < kDiscR) ++inside;
			}
			return inside;
		}

		// ---- scatter ----
		constexpr float kGroundY = -1.6f;
		constexpr int kBins = 9;
		constexpr float kBounceLen = 2.3f;
		// A bounce's angle from the normal, in the figure's plane, from a random number:
		// every direction alike, or as the cosine says (Lambert).
		float bounce_angle(float u, bool lambert) { return lambert ? std::asin(2.0f * u - 1.0f) : (u - 0.5f) * kPi; }
		// The share of the bounces in bin b, as each way says they fall.
		float bin_share(int b, bool lambert) {
			const float a0 = (static_cast<float>(b) / kBins - 0.5f) * kPi, a1 = (static_cast<float>(b + 1) / kBins - 0.5f) * kPi;
			return lambert ? (std::sin(a1) - std::sin(a0)) * 0.5f : 1.0f / kBins;
		}

		// ---- reflect ----
		constexpr float kMirrorY = -1.5f;

		// ---- refract ----
		constexpr float kReach = 2.3f; // how far from where it meets the glass the ray starts
		struct Bend {
			bool from_air = true;
			float n1 = 1.0f, n2 = 1.5f;
			float theta1 = 0.0f, theta2 = 0.0f; // radians, from the normal
			bool tir = false;                   // total internal reflection: no theta2
			ImVec2 d, refracted, reflected;     // the ray's direction, and the two leaving
			float reflectance = 0.0f;           // Schlick's: the share reflected
		};
		Bend bend(float angle, float ior) {
			Bend b;
			const ImVec2 h = unit(angle); // where the ray starts, from the point it meets the glass
			b.from_air = h.y > 0.0f;
			b.n1 = b.from_air ? 1.0f : ior;
			b.n2 = b.from_air ? ior : 1.0f;
			b.d = mul(h, -1.0f);
			const ImVec2 n{ 0.0f, b.from_air ? 1.0f : -1.0f }; // the normal, against the ray
			const float cos1 = std::min(std::abs(h.y), 1.0f), sin1 = std::abs(h.x);
			b.theta1 = std::asin(std::min(sin1, 1.0f));
			const float sin2 = b.n1 / b.n2 * sin1;
			b.tir = sin2 > 1.0f;
			b.theta2 = b.tir ? 0.0f : std::asin(sin2);
			const float sx = b.d.x < 0.0f ? -1.0f : 1.0f;
			b.refracted = { sx * std::sin(b.theta2), -n.y * std::cos(b.theta2) };
			b.reflected = { b.d.x, -b.d.y };
			float r0 = (b.n1 - b.n2) / (b.n1 + b.n2);
			r0 *= r0;
			b.reflectance = b.tir ? 1.0f : r0 + (1.0f - r0) * std::pow(1.0f - cos1, 5.0f);
			return b;
		}
		float critical_angle(float ior) { return std::asin(std::min(1.0f, 1.0f / ior)); }

		// ---- camera ----
		const V3 kLookAt{ 0.0f, 1.0f, 0.0f };
		// The ways a random "look" goal asks the camera to look: tidy unit vectors, each
		// one the eye can be placed for, on the half units of the ground and of its height.
		const V3 kLooks[] = { { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
			{ 0.0f, -0.6f, -0.8f }, { -0.8f, -0.6f, 0.0f }, { 0.6f, 0.0f, -0.8f }, { 0.0f, -0.8f, -0.6f }, { 0.8f, 0.0f, 0.6f },
			{ 0.6f, -0.8f, 0.0f } };
		struct CameraAxes {
			bool ok = false; // false: looking straight along the up vector, no right
			V3 u, v, w, vup;
		};
		CameraAxes camera_axes(V3 eye, float roll_degrees) {
			CameraAxes a;
			const V3 back = eye - kLookAt;
			if (length3(back) < 1e-3f) return a;
			a.w = normalize3(back);
			const V3 up{ 0.0f, 1.0f, 0.0f };
			const V3 side = cross3(up, a.w);
			if (length3(side) < 0.05f) {
				a.vup = up;
				return a;
			}
			const float r = roll_degrees * kPi / 180.0f;
			a.vup = up * std::cos(r) + normalize3(side) * std::sin(r);
			a.u = normalize3(cross3(a.vup, a.w));
			a.v = cross3(a.w, a.u);
			a.ok = true;
			return a;
		}
		// The point at height h under a point of the screen; false when the view looks
		// along that height's plane.
		bool at_height(const View3& v, ImVec2 s, float h, V3& out) {
			if (std::abs(v.fwd.y) < 0.12f) return false;
			const V3 q = v.target + v.right * ((s.x - v.centre.x) / v.scale) + v.up * ((v.centre.y - s.y) / v.scale);
			out = q + v.fwd * ((h - q.y) / v.fwd.y);
			return true;
		}

		// ---- lens ----
		constexpr float kLensX = -6.0f;
		constexpr float kBallR = 0.3f;
		constexpr float kBallZ[3] = { 3.0f, 6.0f, 9.0f }; // the balls' depths, from the lens
		// How blurred a point at depth z comes out, through a lens of radius a focused at
		// F: how wide its pixel's rays spread there, as seen from the lens.
		float blur(float a, float F, float z) { return a * std::abs(1.0f / F - 1.0f / z); }

	} // namespace

	// ====================================================================
	// THE RAY, AIMED
	// ====================================================================

	void FigureView::aim_ray(FigureCanvas& c, bool origin, float rest, float sweep, bool whole) {
		const ImVec2 o_screen = c.screen(m_Origin), tip_screen = c.screen(add(m_Origin, unit(m_Angle)));
		const float grab = 13.0f * c.s;
		const bool over_origin = origin && c.hovered && length(sub(c.mouse, o_screen)) < grab;
		bool over_tip = c.hovered && !over_origin && length(sub(c.mouse, tip_screen)) < grab;
		if (whole && c.hovered && !over_origin) {
			const ImVec2 out = normalized(sub(tip_screen, o_screen)), to = sub(c.mouse, o_screen);
			over_tip = over_tip || (dot(to, out) > 0.0f && std::abs(cross(to, out)) < 0.6f * grab);
		}
		m_RayHot = over_origin ? 0 : over_tip ? 1 : -1;
		if (c.pressed && !c.taken && m_RayHot >= 0) {
			m_Drag = m_RayHot;
			c.taken = true;
		}
		if (m_Drag == 0 && c.active && origin) {
			const ImVec2 w = c.world(c.mouse), lo = c.lo(), hi = c.hi();
			m_Origin = { std::clamp(w.x, lo.x + 0.2f, hi.x - 0.2f), std::clamp(w.y, lo.y + 0.2f, hi.y - 0.2f) };
			m_Aimed = m_Touched = true;
		} else if (m_Drag == 1 && c.active) {
			const ImVec2 d = sub(c.world(c.mouse), m_Origin);
			if (length(d) > 0.05f) m_Angle = std::atan2(d.y, d.x);
			m_Aimed = m_Touched = true;
		} else if (!m_Aimed && m_Goal.empty() && sweep > 0.0f) {
			m_Angle = ui::approach(m_Angle, rest + sweep * std::sin(m_Clock * 0.55f), m_Dt, 3.0f);
		}
		if (m_Drag == 0 || m_Drag == 1) m_RayHot = m_Drag;
		if (m_RayHot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	}

	void FigureView::draw_aim(FigureCanvas& c, bool origin) {
		const float s = c.s;
		const ImVec2 o = c.screen(m_Origin), tip = c.screen(add(m_Origin, unit(m_Angle)));
		const ImU32 dcol = ImGui::GetColorU32(col::accent_text);
		c.dl->AddLine(o, tip, dcol, 2.5f * s);
		const ImVec2 u = mul(sub(tip, o), 1.0f / std::max(length(sub(tip, o)), 1e-3f)), n{ -u.y, u.x };
		const float head = 10.0f * s;
		const ImVec2 base = sub(tip, mul(u, head));
		c.dl->AddTriangleFilled(tip, add(base, mul(n, head * 0.5f)), sub(base, mul(n, head * 0.5f)), dcol);
		const float grab = 13.0f * s;
		if (m_RayHot == 1) c.dl->AddCircle(tip, grab, ImGui::GetColorU32(col::alpha(col::accent, 0.7f)), 24, 1.5f * s);
		c.dl->AddCircleFilled(o, 5.5f * s, ImGui::GetColorU32(origin ? col::text : col::text_dim));
		if (m_RayHot == 0) c.dl->AddCircle(o, grab, ImGui::GetColorU32(col::alpha(col::accent, 0.7f)), 24, 1.5f * s);
		label(c, ImVec2(o.x - 22.0f * s, o.y + 22.0f * s), "\\mathbf{O}", c.fs, ImGui::GetColorU32(col::text));
		label(c, ImVec2(tip.x + 6.0f * s, tip.y - 12.0f * s), "\\mathbf{D}", c.fs, dcol);
	}

	void FigureView::let_go(FigureCanvas& c, ImVec2 home, float home_angle) {
		if (!m_Aimed || !m_Goal.empty()) return;
		const float s = c.s;
		const char* reset = ICON_FA_ROTATE_LEFT;
		const ImVec2 rs = ImGui::CalcTextSize(reset);
		const ImVec2 rp(c.p1.x - rs.x - 14.0f * s, c.p0.y + 10.0f * s);
		const float pad = 6.0f * s;
		const bool over = c.hovered && c.mouse.x >= rp.x - pad && c.mouse.x <= rp.x + rs.x + pad && c.mouse.y >= rp.y - pad &&
			c.mouse.y <= rp.y + rs.y + pad;
		c.dl->AddRectFilled(ImVec2(rp.x - pad, rp.y - pad), ImVec2(rp.x + rs.x + pad, rp.y + rs.y + pad),
			ImGui::GetColorU32(over ? col::field_hover : col::field), 5.0f * s);
		c.dl->AddText(rp, ImGui::GetColorU32(col::text), reset);
		if (!over) return;
		ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		ImGui::SetTooltip("%s", tr("Let the ray move by itself again"));
		if (c.pressed && !c.taken) {
			c.taken = true;
			m_Aimed = false;
			m_Origin = home;
			m_Angle = home_angle;
			m_Drag = -1;
		}
	}

	// ====================================================================
	// RANDOM TARGETS
	// ====================================================================

	bool FigureView::pick_ray_target() {
		const auto rnd = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(m_Rng); };
		const std::vector<float> old = m_Target;
		const auto pick = [&](auto make, auto fine) {
			for (int tries = 0; tries < 60; ++tries) {
				m_Target = make();
				if (m_Target != old && fine()) break;
			}
		};
		if (m_Goal == "face") {
			bool front = false;
			ImVec2 at;
			const auto n = normal_hit(m_Origin, unit(m_Angle), front, at);
			pick([&] {
				const ImVec2 t = kFaces[rnd(0, static_cast<int>(std::size(kFaces)) - 1)];
				return std::vector<float>{ t.x, t.y };
			}, [&] { return !(n && front && length(sub(*n, { m_Target[0], m_Target[1] })) < 0.3f); });
			return true;
		}
		if (m_Goal == "first") {
			float t = 0.0f;
			const int now = first_disc(m_Origin, unit(m_Angle), t);
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(1, 3)) }; }, [&] { return static_cast<int>(m_Target[0]) != now; });
			return true;
		}
		if (m_Goal == "cover") {
			const int now = m_Handles.empty() ? 0 : pixel_count(kMarkedI, kMarkedJ, 16, m_Handles[0]);
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(3, 13)) }; }, [&] { return static_cast<int>(m_Target[0]) != now; });
			return true;
		}
		if (m_Goal == "gamma") {
			pick([&] {
				const float tenths = static_cast<float>(rnd(3, 9)) / 10.0f;
				return std::vector<float>{ rounded(tenths * tenths) };
			}, [&] { return std::abs(std::sqrt(m_Target[0]) - m_GammaV) > 0.02f; });
			return true;
		}
		if (m_Goal == "bank") {
			const ImVec2 d = unit(m_Angle);
			const bool hits = d.y < -1e-3f;
			const float t = hits ? (kMirrorY - m_Origin.y) / d.y : 0.0f;
			const ImVec2 P = add(m_Origin, mul(d, t)), R{ d.x, -d.y };
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(-7, 7)) * 0.5f, static_cast<float>(rnd(-1, 4)) * 0.5f }; },
				[&] {
					const ImVec2 T{ m_Target[0], m_Target[1] };
					if (length(sub(T, m_Origin)) < 1.2f) return false;
					// Not on the reflection there is now.
					return !(hits && t > 0.0f && std::abs(cross(R, sub(T, P))) < 0.4f && dot(R, sub(T, P)) > 0.0f);
				});
			return true;
		}
		if (m_Goal == "bend") {
			const Bend b = bend(m_Angle, m_Ior);
			const float now = b.from_air && !b.tir ? degrees(b.theta2) : -100.0f;
			const float most = degrees(critical_angle(m_Ior)) - 3.0f;
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(2, 8)) * 5.0f }; },
				[&] { return m_Target[0] < most && std::abs(m_Target[0] - now) > 1.5f; });
			return true;
		}
		if (m_Goal == "look") {
			const V3 eye{ m_Handles.empty() ? 0.0f : m_Handles[0].x, m_EyeH, m_Handles.empty() ? 0.0f : m_Handles[0].y };
			const V3 now = normalize3(kLookAt - eye);
			pick([&] {
				const V3 l = kLooks[rnd(0, static_cast<int>(std::size(kLooks)) - 1)];
				return std::vector<float>{ l.x, l.y, l.z };
			}, [&] { return dot3(now, { m_Target[0], m_Target[1], m_Target[2] }) < 0.99f; });
			return true;
		}
		return false;
	}

	// ====================================================================
	// NORMAL: which way a surface faces, where a ray lands on it
	// ====================================================================

	void FigureView::draw_normal(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool inside_ok = f.shows("inside");
		const float nrm = part("normal", f.shows("normal"));
		const float colour = part("colour", f.shows("colour"));
		const float inside = part("inside", inside_ok);
		aim_ray(c, true, 0.07f, 0.28f);
		// Outside the circle, unless the step lets the ray start inside.
		if (!inside_ok) {
			const ImVec2 oc = sub(m_Origin, kNormalC);
			const float d = length(oc), keep = kNormalR + 0.2f;
			if (d < keep && m_Drag == 0) {
				m_Origin = d > 1e-3f ? add(kNormalC, mul(oc, keep / d)) : ImVec2(kNormalC.x - keep, kNormalC.y);
			} else if (d < keep) {
				// Left inside by a step that let it start there: back where it starts.
				m_Origin = { -3.3f, -0.3f };
				m_Angle = 0.07f;
			}
		}
		const ImVec2 D = unit(m_Angle);
		grid(c, false);

		// The circle, and its rim in the colours of its normals.
		const ImVec2 cs = c.screen(kNormalC);
		c.dl->AddCircleFilled(cs, kNormalR * c.scale, rgba(col::info, 0.10f), 96);
		c.dl->AddCircle(cs, kNormalR * c.scale, rgba(col::info, 0.85f * (1.0f - colour)), 96, 2.0f * s);
		if (colour > 0.0f) {
			constexpr int kSegments = 96;
			for (int k = 0; k < kSegments; ++k) {
				const float a0 = 2.0f * kPi * k / kSegments, a1 = 2.0f * kPi * (k + 1) / kSegments;
				const ImVec2 n = unit((a0 + a1) * 0.5f);
				c.dl->AddLine(c.screen(add(kNormalC, mul(unit(a0), kNormalR))), c.screen(add(kNormalC, mul(unit(a1), kNormalR))),
					ImGui::GetColorU32(normal_colour(n, colour)), 6.0f * s);
			}
		}
		c.dl->AddCircleFilled(cs, 3.5f * s, rgba(col::info, 1.0f));
		label(c, ImVec2(cs.x + 7.0f * s, cs.y + 4.0f * s), "\\mathbf{C}", fs, rgba(col::info, 1.0f));

		bool front = true;
		ImVec2 P{};
		const auto n = normal_hit(m_Origin, D, front, P);
		// The ray: to where it lands, and faint past it.
		if (n) {
			segment(c, m_Origin, P, rgba(col::text_dim, 1.0f), 2.0f);
			c.dl->AddLine(c.screen(P), c.screen(add(P, mul(D, 12.0f))), rgba(col::text_dim, 0.25f), 1.5f * s);
		} else {
			c.dl->AddLine(c.screen(m_Origin), c.screen(add(m_Origin, mul(D, 14.0f))), rgba(col::text_dim, 0.55f), 1.5f * s);
		}

		if (n) {
			// The radius out to P, which the normal is, made one unit long.
			if (nrm > 0.0f) {
				dashed(c, kNormalC, P, rgba(col::info, 0.7f * nrm));
				const ImVec2 facing = front ? *n : mul(*n, -1.0f);
				if (!front && inside > 0.0f) {
					// From inside: the circle's normal points away from the ray; turned round, it faces it.
					dashed(c, P, add(P, *n), rgba(col::text_dim, nrm * inside), 2.0f);
					label_at(c, add(P, *n), 8.0f, -8.0f, "\\mathbf{n}", rgba(col::text_dim, nrm * inside), nrm * inside, 0.9f);
					arrow(c, P, add(P, facing), rgba(col::warning, nrm * inside), 3.0f);
					label_at(c, add(P, facing), 8.0f, 20.0f, "-\\mathbf{n}", rgba(col::warning, nrm * inside), nrm * inside);
				} else {
					arrow(c, P, add(P, *n), rgba(col::text, nrm), 3.0f);
					label_at(c, add(P, *n), 8.0f, -8.0f, "\\mathbf{n}", rgba(col::text, nrm), nrm);
				}
				corner_label(c, 0, "\\mathbf{n} = \\frac{\\mathbf{P} - \\mathbf{C}}{r} = " + pair({ rounded(n->x), rounded(n->y) }),
					rgba(col::text, nrm), nrm);
			}
			// The normal as a colour: each part from -1..1 to 0..1, red, green and blue.
			if (colour > 0.0f) {
				const ImVec4 nc = normal_colour(*n);
				const std::string text = "\\frac{\\mathbf{n} + 1}{2} = (" + num(rounded(nc.x)) + ", " + num(rounded(nc.y)) + ", " + num(nc.z) + ")";
				corner_label(c, 1, text, rgba(col::text, colour), colour);
				const ImVec2 at(c.p0.x + 14.0f * s + ui::formula_size(text.c_str(), fs).x + 18.0f * s, c.p0.y + 12.0f * s + fs * 2.6f - fs * 0.9f);
				c.dl->AddRectFilled(at, ImVec2(at.x + 28.0f * s, at.y + 22.0f * s), ImGui::GetColorU32(ImVec4(nc.x, nc.y, nc.z, colour)), 4.0f * s);
				c.dl->AddRect(at, ImVec2(at.x + 28.0f * s, at.y + 22.0f * s), rgba(col::text, 0.6f * colour), 4.0f * s, 0, 1.0f * s);
			}
			// Which side the ray comes from: the sign of D . n.
			if (inside > 0.0f) {
				const float dn = dot(D, *n);
				const ImVec4 sc = front ? col::success : col::warning;
				const std::string text = "\\mathbf{D} \\cdot \\mathbf{n} = " + num(rounded(dn));
				const int line = f.shows("colour") ? 2 : 1;
				corner_label(c, line, text, rgba(sc, inside), inside);
				const ImVec2 at(c.p0.x + 14.0f * s + ui::formula_size(text.c_str(), fs).x + 14.0f * s,
					c.p0.y + 12.0f * s + fs * (1.0f + 1.6f * static_cast<float>(line)) - fs * 0.78f);
				words_at(c, at, front ? tr("below 0: from outside") : tr("above 0: from inside, so turned round"), rgba(sc, inside));
			}
			c.dl->AddCircleFilled(c.screen(P), 5.5f * s, rgba(col::warning, 1.0f));
			label_at(c, P, front ? -26.0f : 10.0f, 24.0f, "\\mathbf{P}", rgba(col::warning, 1.0f));
		}

		draw_aim(c, true);
		let_go(c, { -3.3f, -0.3f }, 0.12f);

		if (m_Goal == "face" && m_Target.size() == 2) {
			m_Exercise.solved = m_Touched && n && front && length(sub(*n, { m_Target[0], m_Target[1] })) < 0.05f;
			m_FlashAt = P;
		}
	}

	// ====================================================================
	// CLOSEST: the first of many shapes a ray meets
	// ====================================================================

	void FigureView::draw_closest(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float hits = part("hits", f.shows("hits"));
		const float search = part("search", f.shows("search"));
		aim_ray(c, true, 0.12f, 0.2f);
		const ImVec2 D = unit(m_Angle);
		grid(c, false);

		CircleHit h[3];
		for (int i = 0; i < 3; ++i) h[i] = meet_circle(m_Origin, D, kDiscs[i].c, kDiscs[i].r);
		float t_first = FLT_MAX;
		const int first = first_disc(m_Origin, D, t_first);

		// The search, a circle at a time: t_max closes in on the nearest hit so far.
		const float period = 1.7f;
		const int stage = static_cast<int>(std::fmod(m_Clock, period * 4.0f) / period); // 0-2: testing circle stage + 1; 3: done
		float t_max = FLT_MAX;
		for (int i = 0; i < std::min(stage, 3); ++i)
			if (h[i].hit && h[i].t < t_max) t_max = h[i].t;

		// The circles, numbered; the one being tested drawn bolder.
		for (int i = 0; i < 3; ++i) {
			const ImVec4 dc = disc_colour(i);
			const ImVec2 at = c.screen(kDiscs[i].c);
			const bool tested = search > 0.5f && stage == i;
			c.dl->AddCircleFilled(at, kDiscs[i].r * c.scale, rgba(dc, first == i + 1 && hits > 0.5f ? 0.22f : 0.12f), 64);
			c.dl->AddCircle(at, kDiscs[i].r * c.scale, rgba(dc, 0.9f), 64, (tested ? 4.0f : 2.0f) * s);
			const std::string k = std::to_string(i + 1);
			ImGui::PushFont(nullptr, ui::kFontSizeLarge);
			const ImVec2 size = ImGui::CalcTextSize(k.c_str());
			c.dl->AddText(ImVec2(at.x - size.x * 0.5f, at.y - size.y * 0.5f), rgba(dc, 1.0f), k.c_str());
			ImGui::PopFont();
		}

		// The ray: bright up to the first hit once the hits show, faint past it (what is
		// behind is hidden), and the interval [t_min, t_max] the search keeps.
		const float far_t = 16.0f;
		const float lit = hits > 0.0f && first > 0 ? t_first : far_t;
		segment(c, m_Origin, add(m_Origin, mul(D, lit)), rgba(col::text, 0.85f), 2.0f);
		if (lit < far_t) c.dl->AddLine(c.screen(add(m_Origin, mul(D, lit))), c.screen(add(m_Origin, mul(D, far_t))), rgba(col::text_dim, 0.3f), 1.5f * s);
		if (search > 0.0f) {
			const float end = std::min(stage == 3 ? t_first : t_max, far_t);
			c.dl->AddLine(c.screen(add(m_Origin, mul(D, kTMin))), c.screen(add(m_Origin, mul(D, end))), rgba(col::accent, 0.35f * search), 9.0f * s);
			const std::string tmax = t_max < FLT_MAX && stage < 3 ? num(rounded(t_max)) : stage == 3 && first > 0 ? num(rounded(t_first)) : "\\infty";
			corner_label(c, 0, "t_{min} = 0.001, \\quad t_{max} = " + tmax, rgba(col::accent_text, search), search);
			std::string say;
			if (stage < 3) {
				const CircleHit& one = h[stage];
				say = fmt(tr("circle %d:"), stage + 1) + " ";
				if (!one.hit) say += tr("missed");
				else if (one.t < t_max) say += fmt(tr("t = %s, nearer than t_max: the nearest so far"), num(rounded(one.t)).c_str());
				else say += fmt(tr("t = %s, past t_max: something nearer hides it"), num(rounded(one.t)).c_str());
			} else {
				say = first > 0 ? fmt(tr("done: circle %d is the first the ray meets"), first) : std::string(tr("done: the ray meets nothing"));
			}
			const ImVec2 at(c.p0.x + 14.0f * s, c.p0.y + 12.0f * s + fs * 2.6f - fs * 0.78f);
			words_at(c, at, say.c_str(), rgba(col::text, search));
		}
		// Where the ray meets each circle: the first bright, with its t; the others faint.
		if (hits > 0.0f) {
			for (int i = 0; i < 3; ++i) {
				if (!h[i].line) continue;
				for (const float t : { h[i].t1, h[i].t2 }) {
					if (t < kTMin) continue;
					const bool is_first = i + 1 == first && std::abs(t - t_first) < 1e-4f;
					const ImVec2 p = add(m_Origin, mul(D, t));
					c.dl->AddCircleFilled(c.screen(p), (is_first ? 6.0f : 4.0f) * s, rgba(disc_colour(i), hits * (is_first ? 1.0f : 0.45f)), 16);
					if (is_first) {
						c.dl->AddCircle(c.screen(p), 10.0f * s, rgba(col::text, hits), 20, 2.0f * s);
						label_at(c, p, -10.0f, -14.0f, "t = " + num(rounded(t)), rgba(col::text, hits), hits, 0.9f);
					}
				}
			}
		}

		draw_aim(c, true);
		let_go(c, { -4.4f, -0.45f }, 0.12f);

		if (m_Goal == "first" && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && first == static_cast<int>(m_Target[0]);
			m_FlashAt = first > 0 ? add(m_Origin, mul(D, t_first)) : m_Origin;
		}
	}

	// ====================================================================
	// PIXEL SAMPLES: an image of coarse pixels, and the samples in each
	// ====================================================================

	void FigureView::draw_pixel_samples(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "cover";
		const float pattern = part("pattern", f.shows("pattern"));
		if (f.shows("samples") && !exercise) slider(c, 0, "n", m_Samples, 1.0f, 64.0f, 1.0f, rgba(col::accent_text, 1.0f));
		const int n = exercise ? 16 : std::clamp(static_cast<int>(std::lround(m_Samples)), 1, 64);
		drag_handles(c, 0.0f, 1);
		const ImVec2 centre = m_Handles[0];
		const ImVec2 lo = c.lo(), hi = c.hi();

		// The image: each pixel the share of its samples that see the circle.
		const int i0 = static_cast<int>(std::floor(lo.x / kPixel)), i1 = static_cast<int>(std::ceil(hi.x / kPixel));
		const int j0 = static_cast<int>(std::floor(lo.y / kPixel)), j1 = static_cast<int>(std::ceil(hi.y / kPixel));
		const ImVec4 bg = col::field, fg = col::info;
		for (int j = j0; j < j1; ++j)
			for (int i = i0; i < i1; ++i) {
				const float v = static_cast<float>(pixel_count(i, j, n, centre)) / static_cast<float>(n);
				const ImVec4 mix(bg.x + (fg.x - bg.x) * v, bg.y + (fg.y - bg.y) * v, bg.z + (fg.z - bg.z) * v, 1.0f);
				const ImVec2 a = c.screen({ i * kPixel, (j + 1) * kPixel }), b = c.screen({ (i + 1) * kPixel, j * kPixel });
				c.dl->AddRectFilled(a, b, ImGui::GetColorU32(mix));
			}
		const ImU32 line = rgba(col::chrome, 0.7f);
		for (int i = i0; i <= i1; ++i) c.dl->AddLine(c.screen({ i * kPixel, lo.y }), c.screen({ i * kPixel, hi.y }), line, 1.0f);
		for (int j = j0; j <= j1; ++j) c.dl->AddLine(c.screen({ lo.x, j * kPixel }), c.screen({ hi.x, j * kPixel }), line, 1.0f);
		// The circle as it is, over its pixels.
		c.dl->AddCircle(c.screen(centre), kDiscR * c.scale, rgba(col::text, 0.55f), 128, 1.5f * s);

		// The marked pixel, and up close, its samples: those that see the circle lit.
		const ImVec2 m0{ kMarkedI * kPixel, kMarkedJ * kPixel };
		const ImVec2 ma = c.screen({ m0.x, m0.y + kPixel }), mb = c.screen({ m0.x + kPixel, m0.y });
		c.dl->AddRect(ma, mb, rgba(col::warning, 1.0f), 0.0f, 0, 2.5f * s);
		const float box = 150.0f * s, gap = 16.0f * s;
		const auto inset = [&](ImVec2 q0, auto spot, const char* title) {
			const ImVec2 q1(q0.x + box, q0.y + box);
			c.dl->AddRectFilled(ImVec2(q0.x - 6.0f * s, q0.y - fs * 1.6f), ImVec2(q1.x + 6.0f * s, q1.y + fs * 1.9f), rgba(col::chrome, 0.92f), 6.0f * s);
			c.dl->AddRectFilled(q0, q1, ImGui::GetColorU32(bg));
			// The circle, magnified as the pixel is.
			const auto to_box = [&](ImVec2 w) {
				return ImVec2(q0.x + (w.x - m0.x) / kPixel * box, q0.y + (1.0f - (w.y - m0.y) / kPixel) * box);
			};
			c.dl->PushClipRect(q0, q1, true);
			c.dl->AddCircleFilled(to_box(centre), kDiscR / kPixel * box, rgba(col::info, 0.45f), 256);
			c.dl->AddCircle(to_box(centre), kDiscR / kPixel * box, rgba(col::text, 0.6f), 256, 1.5f * s);
			c.dl->PopClipRect();
			c.dl->AddRect(q0, q1, rgba(col::warning, 1.0f), 0.0f, 0, 2.0f * s);
			int seen = 0;
			for (int k = 0; k < n; ++k) {
				const ImVec2 sp = spot(k);
				const ImVec2 w{ m0.x + sp.x * kPixel, m0.y + sp.y * kPixel };
				const bool in = length(sub(w, centre)) < kDiscR;
				seen += in ? 1 : 0;
				const ImVec2 at = to_box(w);
				if (in) c.dl->AddCircleFilled(at, 4.0f * s, rgba(col::text, 1.0f), 12);
				else c.dl->AddCircle(at, 4.0f * s, rgba(col::text_dim, 1.0f), 12, 1.5f * s);
			}
			words_at(c, ImVec2(q0.x, q0.y - fs * 1.35f), title, rgba(col::text_dim, 1.0f));
			const std::string share = "\\frac{" + std::to_string(seen) + "}{" + std::to_string(n) + "} = " + num(rounded(static_cast<float>(seen) / n));
			label(c, ImVec2(q0.x, q1.y + fs * 1.3f), share, fs * 0.9f, rgba(col::text, 1.0f));
			return seen;
		};
		const ImVec2 q0(c.p1.x - box - 18.0f * s, c.p0.y + fs * 2.0f + 6.0f * s);
		const ImVec2 qh(q0.x - box - gap - 12.0f * s, q0.y);
		const ImVec2 nearest = pattern > 0.5f ? qh : q0;
		c.dl->AddLine(ImVec2(mb.x, ma.y), ImVec2(nearest.x, nearest.y + box), rgba(col::warning, 0.5f), 1.0f * s);
		const int seen = inset(q0, [&](int k) { return sample_in_pixel(kMarkedI, kMarkedJ, k, n); },
			pattern > 0.5f ? tr("at random") : tr("the marked pixel"));
		// Halton's points beside them: spread more evenly, and Raytrail's.
		if (pattern > 0.5f)
			inset(qh,
				[&](int k) { return n <= 1 ? ImVec2(0.5f, 0.5f) : ImVec2(halton(static_cast<uint32_t>(k + 1), 2), halton(static_cast<uint32_t>(k + 1), 3)); },
				"Halton");

		handle(c, centre, rgba(col::warning, 1.0f), m_Hot == 0);

		if (exercise && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && seen == static_cast<int>(m_Target[0]);
			m_FlashAt = { m0.x + kPixel * 0.5f, m0.y + kPixel * 0.5f };
		}
	}

	// ====================================================================
	// SCATTER: a matte surface, and the ways a ray bounces off it
	// ====================================================================

	void FigureView::draw_scatter(FigureCanvas& c0, const Figure& f) {
		const float uni = part("uniform", f.shows("uniform"));
		const float lam = part("lambert", f.shows("lambert"));
		const float hist = part("histogram", f.shows("histogram"));
		const float acne = part("acne", f.shows("acne"));
		const int mode = f.shows("lambert") ? 2 : f.shows("uniform") ? 1 : 0;

		// The bounces: one more each 1/20 s, the newest drawn, every one counted.
		if (mode != m_CountsMode) {
			m_Bounces.clear();
			m_Counts.assign(kBins, 0);
			m_CountsMode = mode;
		}
		if (mode > 0) {
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += 0.05f;
				const float a = bounce_angle(std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng), mode == 2);
				m_Bounces.push_back(a);
				if (m_Bounces.size() > 70) m_Bounces.erase(m_Bounces.begin());
				++m_Counts[std::clamp(static_cast<int>((a / kPi + 0.5f) * kBins), 0, kBins - 1)];
			}
		}

		// Up close, for acne: the view dives into the point, four hundred times nearer.
		const ImVec2 P{ 0.0f, kGroundY };
		const float e = ui::ease_in_out(acne);
		FigureCanvas c = c0;
		c.scale = c0.scale * std::pow(400.0f, e);
		{
			const ImVec2 from = c0.screen(P), mid = c0.centre;
			const ImVec2 at(from.x + (mid.x - from.x) * e, from.y + (mid.y - from.y) * e);
			c.centre = ImVec2(at.x - P.x * c.scale, at.y + P.y * c.scale);
		}
		const float s = c.s, fs = c.fs;
		const float far_ = 1.0f - e; // what the dive leaves behind

		// The surface, and its inside, hatched.
		const float ys = c.screen(P).y;
		c.dl->AddRectFilled(ImVec2(c.p0.x, ys), c.p1, rgba(col::text_faint, 0.14f));
		for (float x = c.p0.x - 20.0f * s; x < c.p1.x; x += 14.0f * s)
			c.dl->AddLine(ImVec2(x + 10.0f * s, ys + 1.0f * s), ImVec2(x, ys + 11.0f * s), rgba(col::text_faint, 0.6f), 1.0f * s);
		c.dl->AddLine(ImVec2(c.p0.x, ys), ImVec2(c.p1.x, ys), rgba(col::text_dim, 1.0f), 2.5f * s);

		// Lambert's circle: in each direction, as far out as the share of bounces that way.
		if (lam > 0.0f && far_ > 0.0f) {
			const ImVec2 lc = c.screen(add(P, { 0.0f, kBounceLen * 0.5f }));
			c.dl->AddCircleFilled(lc, kBounceLen * 0.5f * c.scale, rgba(col::accent, 0.08f * lam * far_), 96);
			c.dl->AddCircle(lc, kBounceLen * 0.5f * c.scale, rgba(col::accent_text, 0.8f * lam * far_), 96, 1.5f * s);
		}
		// The bounces, the newest brightest.
		const float shown = std::max(uni, lam) * far_;
		if (shown > 0.0f) {
			const ImVec4 bc = mode == 2 ? col::accent_text : col::info;
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const float a = m_Bounces[k];
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				const ImVec2 to = add(P, mul(ImVec2(std::sin(a), std::cos(a)), kBounceLen));
				c.dl->AddLine(c.screen(P), c.screen(to), rgba(bc, (0.12f + 0.6f * age * age) * shown), (k + 1 == m_Bounces.size() ? 2.5f : 1.5f) * s);
			}
		}
		// The ray that lands, and the normal.
		const ImVec2 in = normalized({ 1.0f, -0.85f });
		arrow(c, sub(P, mul(in, 3.6f)), P, rgba(col::text, 0.9f), 2.5f);
		if (far_ > 0.0f) {
			arrow(c, P, add(P, { 0.0f, 1.0f }), rgba(col::text_dim, far_), 2.0f);
			label_at(c, add(P, { 0.0f, 1.0f }), 8.0f, 4.0f, "\\mathbf{n}", rgba(col::text_dim, far_), far_);
		}
		c.dl->AddCircleFilled(c.screen(P), 5.0f * s, rgba(col::warning, 1.0f));

		// The angles counted, against what each way says they should be.
		if (hist > 0.0f && mode > 0 && far_ > 0.0f) {
			const float a = hist * far_;
			const float w = 210.0f * s, h = 96.0f * s;
			const ImVec2 b0(c0.p1.x - w - 20.0f * s, c0.p0.y + 20.0f * s + fs * 1.4f);
			c.dl->AddRectFilled(ImVec2(b0.x - 10.0f * s, b0.y - fs * 1.4f - 6.0f * s), ImVec2(b0.x + w + 10.0f * s, b0.y + h + fs * 1.6f),
				rgba(col::chrome, 0.9f * a), 6.0f * s);
			int total = 0, most = 0;
			for (const int n : m_Counts) total += n, most = std::max(most, n);
			const bool lambert = mode == 2;
			float top = 0.0f;
			for (int b = 0; b < kBins; ++b) top = std::max(top, bin_share(b, lambert));
			const float scale_ = h / std::max(top * 1.25f, total > 0 ? static_cast<float>(most) / total * 1.05f : 0.0f);
			const float bw = w / kBins;
			for (int b = 0; b < kBins; ++b) {
				const float share = total > 0 ? static_cast<float>(m_Counts[b]) / total : 0.0f;
				c.dl->AddRectFilled(ImVec2(b0.x + b * bw + 2.0f * s, b0.y + h - share * scale_), ImVec2(b0.x + (b + 1) * bw - 2.0f * s, b0.y + h),
					rgba(lambert ? col::accent_text : col::info, 0.55f * a));
			}
			// What the way says, as a curve.
			for (int k = 0; k < 40; ++k) {
				const auto y_at = [&](float x01) {
					const float ang = (x01 - 0.5f) * kPi;
					const float density = lambert ? std::cos(ang) * 0.5f * kPi / kBins : 1.0f / kBins; // per bin
					return b0.y + h - density * scale_;
				};
				const float x0 = k / 40.0f, x1 = (k + 1) / 40.0f;
				c.dl->AddLine(ImVec2(b0.x + x0 * w, y_at(x0)), ImVec2(b0.x + x1 * w, y_at(x1)), rgba(col::text, a), 2.0f * s);
			}
			c.dl->AddLine(ImVec2(b0.x, b0.y + h), ImVec2(b0.x + w, b0.y + h), rgba(col::text_faint, a), 1.0f * s);
			words_at(c, ImVec2(b0.x, b0.y - fs * 1.3f), fmt(tr("bounces counted: %d"), total).c_str(), rgba(col::text_dim, a));
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const float sf = ImGui::GetFontSize();
			c.dl->AddText(ImVec2(b0.x, b0.y + h + 3.0f * s), rgba(col::text_faint, a), "-90\xC2\xB0");
			c.dl->AddText(ImVec2(b0.x + w * 0.5f - sf * 0.4f, b0.y + h + 3.0f * s), rgba(col::text_faint, a), "0\xC2\xB0");
			c.dl->AddText(ImVec2(b0.x + w - sf * 1.6f, b0.y + h + 3.0f * s), rgba(col::text_faint, a), "90\xC2\xB0");
			ImGui::PopFont();
		}

		// Shadow acne: P as worked out lands a hair under the surface (here a half of a
		// thousandth, drawn huge), so its bounce meets the surface it leaves, at once.
		if (acne > 0.0f) {
			const float a = std::clamp((e - 0.6f) / 0.4f, 0.0f, 1.0f);
			if (a > 0.0f) {
				const ImVec2 Pc{ 0.0f, kGroundY - 0.0005f };
				const ImVec2 dir = normalized({ 0.42f, 0.9f });
				const float t_self = 0.0005f / dir.y;
				const ImVec2 X = add(Pc, mul(dir, t_self));
				c.dl->AddCircle(c.screen(Pc), kTMin * c.scale, rgba(col::success, a), 64, 2.0f * s);
				dashed(c, Pc, add(Pc, mul(dir, 0.0035f)), rgba(col::text, a), 2.0f);
				c.dl->AddCircleFilled(c.screen(Pc), 6.0f * s, rgba(col::warning, a), 16);
				const ImVec2 xs = c.screen(X);
				const float k = 7.0f * s;
				c.dl->AddLine(ImVec2(xs.x - k, xs.y - k), ImVec2(xs.x + k, xs.y + k), rgba(col::danger, a), 3.0f * s);
				c.dl->AddLine(ImVec2(xs.x - k, xs.y + k), ImVec2(xs.x + k, xs.y - k), rgba(col::danger, a), 3.0f * s);
				// P's words to its left, t_min's to its right, and the hit on its own surface above.
				const std::string pw = tex_words("P, as worked out: a hair under the surface");
				const float pw_w = ui::formula_size(pw.c_str(), fs * 0.9f).x;
				label_at(c, Pc, -(pw_w / s) - 14.0f, 34.0f, pw, rgba(col::warning, a), a, 0.9f);
				char t_text[32];
				std::snprintf(t_text, sizeof(t_text), "%.5f", t_self);
				label_at(c, X, 18.0f, -40.0f, tex_words("it meets its own surface:") + "\\; t \\approx " + t_text, rgba(col::danger, a), a, 0.9f);
				label_at(c, add(Pc, { kTMin, 0.0f }), 10.0f, 34.0f, "t_{min} = 0.001", rgba(col::success, a), a, 0.9f);
			}
		}
	}

	// ====================================================================
	// GAMMA: the light as worked out, and as a screen should be given it
	// ====================================================================

	void FigureView::draw_gamma(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float corr = part("corrected", f.shows("corrected"));
		const bool value_on = f.shows("value") || m_Goal == "gamma";
		const float val = part("value", value_on);
		if (value_on) slider(c, 0, "v", m_GammaV, 0.0f, 1.0f, 0.01f, rgba(col::accent_text, 1.0f));

		// Eleven greys of light, from none to all, each written as the number it is, and
		// below, the same lights square-rooted.
		const auto strip = [&](float y0, bool rooted, float alpha) {
			for (int k = 0; k <= 10; ++k) {
				const float L = static_cast<float>(k) / 10.0f;
				const float x0 = -6.05f + k * 1.1f;
				const ImVec2 a = c.screen({ x0, y0 + 1.0f }), b = c.screen({ x0 + 1.0f, y0 });
				c.dl->AddRectFilled(a, b, grey(rooted ? std::sqrt(L) : L, alpha), 3.0f * s);
				const std::string t = num(L);
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				const ImVec2 ts = ImGui::CalcTextSize(t.c_str());
				c.dl->AddText(ImVec2((a.x + b.x - ts.x) * 0.5f, b.y + 3.0f * s), rgba(col::text_faint, alpha), t.c_str());
				ImGui::PopFont();
			}
		};
		strip(1.3f, false, 1.0f);
		label_at(c, { -6.05f, 2.3f }, 0.0f, -10.0f, tex_words("the light, as the tracer works it out:") + "\\; L", rgba(col::text_dim, 1.0f), 1.0f, 0.9f);
		if (corr > 0.0f) {
			strip(-0.4f, true, corr);
			label_at(c, { -6.05f, 0.6f }, 0.0f, -10.0f, tex_words("the same light, square-rooted for the screen:") + "\\; \\sqrt{L}", rgba(col::accent_text, corr), corr, 0.9f);
		}

		// A value v, stored, and the light the screen shows for it: about v squared.
		if (val > 0.0f) {
			const ImVec2 a = c.screen({ -6.05f, -1.2f }), b = c.screen({ -4.05f, -2.7f });
			c.dl->AddRectFilled(a, b, grey(m_GammaV, val), 4.0f * s);
			c.dl->AddRect(a, b, rgba(col::text_dim, val), 4.0f * s, 0, 1.0f * s);
			const float shows = m_GammaV * m_GammaV;
			label(c, ImVec2(b.x + 16.0f * s, (a.y + b.y) * 0.5f + fs * 0.35f),
				"v = " + num(m_GammaV) + " \\quad\\to\\quad v^2 = " + num(rounded(shows)), fs, rgba(col::accent_text, val), val);
			words_at(c, ImVec2(b.x + 16.0f * s, (a.y + b.y) * 0.5f + fs * 1.1f), tr("about the share of light the screen gives out for it"), rgba(col::text_dim, val));
			if (m_Goal == "gamma" && !m_Target.empty()) {
				m_Exercise.solved = m_Touched && std::abs(m_GammaV - std::sqrt(m_Target[0])) < 0.006f;
				m_FlashAt = c.world(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f));
			}
		}
	}

	// ====================================================================
	// REFLECT: a mirror, and how a ray leaves it
	// ====================================================================

	void FigureView::draw_reflect(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float nrm = part("normal", f.shows("normal"));
		const float formula = part("formula", f.shows("formula"));
		const float fuzz = part("fuzz", f.shows("fuzz"));
		const bool bank = m_Goal == "bank";
		const std::string fuzz_name = tex_words("fuzz");
		if (f.shows("fuzz")) slider(c, 0, fuzz_name.c_str(), m_Fuzz, 0.0f, 1.0f, 0.05f, rgba(col::accent_text, 1.0f));
		aim_ray(c, !bank, -0.6f, 0.25f);
		m_Origin.y = std::max(m_Origin.y, kMirrorY + 0.3f);
		const ImVec2 D = unit(m_Angle);
		grid(c, false);

		// The mirror, a metal's surface, and what's behind it.
		const float ys = c.screen({ 0.0f, kMirrorY }).y;
		c.dl->AddRectFilled(ImVec2(c.p0.x, ys), c.p1, rgba(col::text_faint, 0.16f));
		for (float x = c.p0.x - 20.0f * s; x < c.p1.x; x += 14.0f * s)
			c.dl->AddLine(ImVec2(x + 10.0f * s, ys + 1.0f * s), ImVec2(x, ys + 11.0f * s), rgba(col::text_faint, 0.6f), 1.0f * s);
		c.dl->AddLine(ImVec2(c.p0.x, ys), ImVec2(c.p1.x, ys), rgba(col::text, 0.9f), 3.0f * s);

		const bool hits = D.y < -1e-3f;
		const float t = hits ? (kMirrorY - m_Origin.y) / D.y : 0.0f;
		const ImVec2 P = add(m_Origin, mul(D, t));
		const ImVec2 R{ D.x, -D.y }; // D - 2 (D . n) n, with n straight up
		const ImVec2 n{ 0.0f, 1.0f };
		if (!hits) {
			c.dl->AddLine(c.screen(m_Origin), c.screen(add(m_Origin, mul(D, 14.0f))), rgba(col::text_dim, 0.55f), 1.5f * s);
		} else {
			segment(c, m_Origin, P, rgba(col::text, 0.9f), 2.5f);
			// The fuzz: the reflection nudged by a random arrow as long as the fuzz, its
			// tip anywhere on the circle round R's; one into the metal is absorbed.
			if (fuzz > 0.0f) {
				m_BounceWait -= m_Dt;
				while (m_BounceWait <= 0.0f) {
					m_BounceWait += 0.06f;
					const float a = std::uniform_real_distribution<float>(0.0f, 2.0f * kPi)(m_Rng);
					m_Bounces.push_back(a);
					if (m_Bounces.size() > 40) m_Bounces.erase(m_Bounces.begin());
				}
				const ImVec2 tip = add(P, R);
				dashed(c, P, tip, rgba(col::text_dim, 0.6f * fuzz));
				c.dl->AddCircle(c.screen(tip), m_Fuzz * c.scale, rgba(col::accent_text, 0.8f * fuzz), 48, 1.5f * s);
				for (size_t k = 0; k < m_Bounces.size(); ++k) {
					const ImVec2 off = mul(unit(m_Bounces[k]), m_Fuzz);
					const ImVec2 dir = normalized(add(R, off));
					const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
					if (dot(dir, n) <= 0.0f) {
						const ImVec2 end = add(P, mul(dir, 0.35f));
						c.dl->AddLine(c.screen(P), c.screen(end), rgba(col::danger, (0.2f + 0.6f * age) * fuzz), 2.0f * s);
						continue;
					}
					c.dl->AddLine(c.screen(P), c.screen(add(P, mul(dir, 3.2f))), rgba(col::accent_text, (0.08f + 0.4f * age * age) * fuzz), 1.5f * s);
				}
			}
			// The reflection.
			c.dl->AddLine(c.screen(P), c.screen(add(P, mul(R, 14.0f))), rgba(col::accent_text, 1.0f - 0.6f * fuzz * std::min(m_Fuzz * 3.0f, 1.0f)), 2.5f * s);
			c.dl->AddCircleFilled(c.screen(P), 5.0f * s, rgba(col::warning, 1.0f));
			label_at(c, P, -8.0f, 26.0f, "\\mathbf{P}", rgba(col::warning, 1.0f));

			// The normal, and the angle in and out, the same.
			if (nrm > 0.0f) {
				dashed(c, P, add(P, { 0.0f, 2.2f }), rgba(col::text_dim, nrm));
				arrow(c, P, add(P, n), rgba(col::text, nrm), 2.5f);
				label_at(c, add(P, n), 8.0f, -2.0f, "\\mathbf{n}", rgba(col::text, nrm), nrm);
				const ImVec2 back = mul(D, -1.0f);
				angle_arc(c, P, back, n, 34.0f, rgba(col::warning, nrm));
				angle_arc(c, P, n, R, 42.0f, rgba(col::accent_text, nrm));
				const float th = degrees(std::acos(std::clamp(dot(back, n), -1.0f, 1.0f)));
				const std::string deg = num(std::round(th)) + "\xC2\xB0";
				label_at(c, add(P, mul(normalized(add(back, n)), 0.62f)), -30.0f, 0.0f, deg, rgba(col::warning, nrm), nrm, 0.85f);
				label_at(c, add(P, mul(normalized(add(R, n)), 0.72f)), 6.0f, 0.0f, deg, rgba(col::accent_text, nrm), nrm, 0.85f);
			}
			// D's part along the normal, (D . n) n, turned round: the rest of D stays.
			if (formula > 0.0f) {
				const float k = 1.6f;
				const ImVec2 start = sub(P, mul(D, k));
				const ImVec2 corner{ P.x, start.y };
				dashed(c, start, corner, rgba(col::text_dim, formula), 2.0f);
				arrow(c, corner, P, rgba(col::warning, formula), 2.5f);
				const ImVec2 end = add(P, mul(R, k));
				const ImVec2 corner2{ end.x, P.y };
				dashed(c, P, corner2, rgba(col::text_dim, formula), 2.0f);
				arrow(c, corner2, end, rgba(col::success, formula), 2.5f);
				label_at(c, mul(add(corner, P), 0.5f), -112.0f, 6.0f, "(\\mathbf{D} \\cdot \\mathbf{n})\\,\\mathbf{n}", rgba(col::warning, formula), formula, 0.85f);
				label_at(c, mul(add(corner2, end), 0.5f), 10.0f, 6.0f, "-(\\mathbf{D} \\cdot \\mathbf{n})\\,\\mathbf{n}", rgba(col::success, formula), formula, 0.85f);
				corner_label(c, 0, "\\mathbf{R} = \\mathbf{D} - 2\\,(\\mathbf{D} \\cdot \\mathbf{n})\\,\\mathbf{n} = " + pair({ rounded(R.x), rounded(R.y) }),
					rgba(col::text, formula), formula);
			}
		}

		// The target to bank the ray off the mirror through.
		if (bank && m_Target.size() == 2) {
			const ImVec2 T{ m_Target[0], m_Target[1] };
			c.dl->AddCircle(c.screen(T), 0.2f * c.scale, rgba(col::success, 1.0f), 32, 2.5f * s);
			c.dl->AddCircleFilled(c.screen(T), 3.5f * s, rgba(col::success, 1.0f));
			label_at(c, T, 14.0f, -12.0f, "\\mathbf{T}", rgba(col::success, 1.0f));
			const bool through = hits && t > 0.0f && std::abs(cross(R, sub(T, P))) < 0.07f && dot(R, sub(T, P)) > 0.0f;
			m_Exercise.solved = m_Touched && through;
			m_FlashAt = T;
		}

		draw_aim(c, !bank);
		let_go(c, { -3.4f, 1.6f }, -0.6f);
		(void)fs;
	}

	// ====================================================================
	// REFRACT: a ray into glass, and out of it
	// ====================================================================

	void FigureView::draw_refract(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float angles = part("angles", f.shows("angles"));
		const float inside = part("inside", f.shows("inside"));
		const float sch = part("schlick", f.shows("schlick"));
		const bool inside_ok = f.shows("inside") || m_Goal == "critical";
		if (f.shows("ior")) slider(c, 0, "n", m_Ior, 1.0f, 2.5f, 0.01f, rgba(col::info, 1.0f));

		// Where the ray starts, round the point where it meets the glass: dragged round
		// it (a quarter degree at a time), or swept to and fro until it is.
		const ImVec2 P{ 0.0f, 0.0f };
		const float grab = 14.0f * s;
		const ImVec2 hs = c.screen(mul(unit(m_Angle), kReach));
		const bool over = c.hovered && length(sub(c.mouse, hs)) < grab;
		if (c.pressed && !c.taken && over) {
			m_Drag = 0;
			c.taken = true;
		}
		if (m_Drag == 0 && c.active) {
			const ImVec2 w = c.world(c.mouse);
			if (length(w) > 0.2f) {
				float a = std::atan2(w.y, w.x);
				if (!inside_ok) a = std::clamp(a < -kPi * 0.5f ? a + 2.0f * kPi : a, 0.05f, kPi - 0.05f);
				// A quarter of a degree at a time, from the normal.
				const float from_normal = degrees(a - kPi * 0.5f);
				a = (std::round(from_normal * 4.0f) / 4.0f) * kPi / 180.0f + kPi * 0.5f;
				m_Angle = a;
			}
			m_Aimed = m_Touched = true;
		} else if (!m_Aimed && m_Goal.empty()) {
			m_Angle = ui::approach(m_Angle, kPi * 0.5f + 0.75f + 0.55f * std::sin(m_Clock * 0.5f), m_Dt, 3.0f);
		}
		if (!inside_ok && std::sin(m_Angle) < 0.0f) m_Angle = kPi * 0.5f + 0.75f; // brought back out of the glass
		if (m_Drag == 0 || over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		const Bend b = bend(m_Angle, m_Ior);
		const ImVec2 H = mul(unit(m_Angle), kReach);

		// The air and the glass, and their names.
		const ImVec2 lo = c.lo(), hi = c.hi();
		c.dl->AddRectFilled(c.screen({ lo.x, 0.0f }), c.screen({ hi.x, lo.y }), rgba(col::info, 0.13f));
		segment(c, { lo.x, 0.0f }, { hi.x, 0.0f }, rgba(col::info, 0.8f), 2.0f);
		label_at(c, { hi.x, 0.0f }, -150.0f, -14.0f, tex_words("air") + ",\\; n = 1", rgba(col::text_dim, 1.0f), 1.0f, 0.9f);
		std::string glass = tex_words("glass") + ",\\; n = " + num(m_Ior);
		if (std::abs(m_Ior - 1.33f) < 0.015f) glass = tex_words("water") + ",\\; n = " + num(m_Ior);
		if (std::abs(m_Ior - 2.42f) < 0.015f) glass = tex_words("diamond") + ",\\; n = " + num(m_Ior);
		label_at(c, { hi.x, 0.0f }, -150.0f, 30.0f, glass, rgba(col::info, 1.0f), 1.0f, 0.9f);
		dashed(c, { 0.0f, lo.y + 0.2f }, { 0.0f, hi.y - 0.2f }, rgba(col::text_faint, 0.9f));

		// The critical angle, inside: past it, no ray gets out.
		const float crit = critical_angle(m_Ior);
		if (inside > 0.0f) {
			for (const float side : { -1.0f, 1.0f }) {
				const ImVec2 d{ side * std::sin(crit), -std::cos(crit) };
				dashed(c, P, mul(d, 2.4f), rgba(col::warning, 0.8f * inside), 1.5f);
			}
			// Inside the cone, on the normal, clear of the rays outside it.
			label_at(c, { 0.0f, -1.25f }, 8.0f, 6.0f, "\\theta_c = " + num(rounded(degrees(crit), 0.1f)) + "\xC2\xB0", rgba(col::warning, inside), inside, 0.9f);
		}

		// The ray in, and the two that leave: refracted, and reflected (as much as
		// Schlick says, once that shows; all of it past the critical angle).
		arrow(c, H, P, rgba(col::text, 1.0f), 2.5f);
		const float reflected_alpha = b.tir ? 1.0f : 0.3f * (1.0f - sch) + sch * std::max(0.12f, std::sqrt(b.reflectance));
		segment(c, P, mul(b.reflected, 3.0f), rgba(col::warning, reflected_alpha), b.tir ? 3.0f : 2.0f);
		if (!b.tir) segment(c, P, mul(b.refracted, 3.0f), rgba(col::info, 1.0f - 0.5f * sch * b.reflectance), 3.0f);
		if (b.tir) label_at(c, mul(b.reflected, 1.6f), 10.0f, b.from_air ? -10.0f : 22.0f, tex_words("total internal reflection"), rgba(col::warning, 1.0f), 1.0f, 0.9f);
		c.dl->AddCircleFilled(c.screen(P), 4.5f * s, rgba(col::text, 1.0f));
		handle(c, H, rgba(col::text, 1.0f), over || m_Drag == 0);

		// The angles from the normal, and Snell's law with them.
		if (angles > 0.0f) {
			const ImVec2 n_in{ 0.0f, b.from_air ? 1.0f : -1.0f };
			const ImVec2 back = mul(b.d, -1.0f);
			angle_arc(c, P, n_in, back, 40.0f, rgba(col::text, angles));
			label_at(c, mul(normalized(add(n_in, back)), 0.75f), -12.0f, 6.0f, "\\theta_1", rgba(col::text, angles), angles, 0.9f);
			if (!b.tir) {
				const ImVec2 n_out = mul(n_in, -1.0f);
				angle_arc(c, P, n_out, b.refracted, 52.0f, rgba(col::info, angles));
				label_at(c, mul(normalized(add(n_out, b.refracted)), 0.85f), -6.0f, 10.0f, "\\theta_2", rgba(col::info, angles), angles, 0.9f);
			}
			corner_label(c, 0, "n_1 \\sin\\theta_1 = n_2 \\sin\\theta_2", rgba(col::text, angles), angles);
			const std::string t1 = num(rounded(degrees(b.theta1), 0.1f)) + "\xC2\xB0";
			if (!b.tir) {
				corner_label(c, 1, num(b.n1) + " \\cdot \\sin " + t1 + " = " + num(b.n2) + " \\cdot \\sin " + num(rounded(degrees(b.theta2), 0.1f)) +
					"\xC2\xB0", rgba(col::info, angles), angles);
			} else {
				corner_label(c, 1, "\\sin\\theta_2 = \\frac{" + num(b.n1) + " \\cdot \\sin " + t1 + "}{" + num(b.n2) + "} = " +
					num(rounded(b.n1 / b.n2 * std::sin(b.theta1))) + " > 1", rgba(col::warning, angles), angles);
			}
		}
		// How much is reflected, by Schlick's formula, and its curve against the angle.
		if (sch > 0.0f) {
			float r0 = (b.n1 - b.n2) / (b.n1 + b.n2);
			r0 *= r0;
			corner_label(c, angles > 0.0f ? 2 : 0, "R = R_0 + (1 - R_0)(1 - \\cos\\theta_1)^5 = " + num(rounded(b.reflectance)), rgba(col::warning, sch), sch);
			const float w = 190.0f * s, h = 80.0f * s;
			const ImVec2 b0(c.p0.x + 22.0f * s, c.p1.y - h - fs * 2.2f);
			c.dl->AddRectFilled(ImVec2(b0.x - 10.0f * s, b0.y - 10.0f * s), ImVec2(b0.x + w + 10.0f * s, b0.y + h + fs * 1.7f), rgba(col::chrome, 0.9f * sch), 6.0f * s);
			const auto R_at = [&](float th) {
				if (b.n1 / b.n2 * std::sin(th) > 1.0f) return 1.0f;
				return r0 + (1.0f - r0) * std::pow(1.0f - std::cos(th), 5.0f);
			};
			for (int k = 0; k < 60; ++k) {
				const float a0 = k / 60.0f * kPi * 0.5f, a1 = (k + 1) / 60.0f * kPi * 0.5f;
				c.dl->AddLine(ImVec2(b0.x + k / 60.0f * w, b0.y + h - R_at(a0) * h), ImVec2(b0.x + (k + 1) / 60.0f * w, b0.y + h - R_at(a1) * h),
					rgba(col::warning, sch), 2.0f * s);
			}
			c.dl->AddLine(ImVec2(b0.x, b0.y + h), ImVec2(b0.x + w, b0.y + h), rgba(col::text_faint, sch), 1.0f * s);
			c.dl->AddLine(ImVec2(b0.x, b0.y), ImVec2(b0.x, b0.y + h), rgba(col::text_faint, sch), 1.0f * s);
			const float x = b0.x + b.theta1 / (kPi * 0.5f) * w;
			c.dl->AddCircleFilled(ImVec2(x, b0.y + h - b.reflectance * h), 4.5f * s, rgba(col::text, sch));
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			c.dl->AddText(ImVec2(b0.x, b0.y + h + 3.0f * s), rgba(col::text_faint, sch), "0\xC2\xB0");
			c.dl->AddText(ImVec2(b0.x + w - ImGui::GetFontSize() * 1.6f, b0.y + h + 3.0f * s), rgba(col::text_faint, sch), "90\xC2\xB0");
			c.dl->AddText(ImVec2(b0.x + 6.0f * s, b0.y - 2.0f * s), rgba(col::text_faint, sch), "R");
			ImGui::PopFont();
		}

		let_go(c, m_Origin, kPi * 0.5f + 0.75f);

		if (m_Goal == "bend" && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && b.from_air && !b.tir && std::abs(degrees(b.theta2) - m_Target[0]) < 0.75f;
			m_FlashAt = mul(b.refracted, 1.5f);
		}
		if (m_Goal == "critical") {
			m_Exercise.solved = m_Touched && !b.from_air && std::abs(b.theta1 - crit) < 0.75f * kPi / 180.0f;
			m_FlashAt = P;
		}
	}

	// ====================================================================
	// CAMERA: placed by where it looks from, where it looks at, and which way is up
	// ====================================================================

	void FigureView::draw_camera(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float axes_in = part("axes", f.shows("axes"));
		const float cross_in = part("cross", f.shows("cross"));
		const float image_in = part("image", f.shows("image"));
		// The sliders first: they take a press before the view does.
		int row = 0;
		const std::string roll_name = tex_words("roll");
		if (f.shows("roll")) slider(c, row++, roll_name.c_str(), m_Roll, -60.0f, 60.0f, 5.0f, rgba(col::accent_text, 1.0f), "\xC2\xB0");
		if (f.shows("fov")) slider(c, row++, "\\text{fov}", m_Fov, 10.0f, 120.0f, 5.0f, rgba(col::info, 1.0f), "\xC2\xB0");
		slider(c, row++, "h", m_EyeH, 0.5f, 4.0f, 0.5f, rgba(col::warning, 1.0f));
		const View3 v = make_view(c, m_Yaw, m_Pitch, { 0.0f, 1.0f, 0.0f }, 9.0f);

		// The eye, dragged at its height, half a unit at a time.
		V3 eye{ m_Handles[0].x, m_EyeH, m_Handles[0].y };
		const bool over_eye = c.hovered && length(sub(c.mouse, v.screen(eye))) < 14.0f * s;
		m_Hot = over_eye ? 0 : -1;
		if (c.pressed && !c.taken && over_eye) {
			m_Drag = 0;
			c.taken = true;
		}
		if (m_Drag == 0 && c.active) {
			V3 g;
			if (at_height(v, c.mouse, m_EyeH, g)) {
				const ImVec2 sp = snap({ g.x, g.z }, 0.5f);
				m_Handles[0] = { std::clamp(sp.x, -3.5f, 3.5f), std::clamp(sp.y, -3.5f, 3.5f) };
			}
			m_Hot = 0;
			m_Touched = true;
		}
		if (m_Hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		orbit(c);
		eye = { m_Handles[0].x, m_EyeH, m_Handles[0].y };
		axes3(c, v, 4, 0.45f); // faint: the camera's own axes have their colours
		// The two points' names, in the page's language: they're words, unlike vup, the
		// book's own name, which the words of the lesson use too.
		const std::string eye_name = std::string("\\mathbf{") + tr("eye") + "}";
		const std::string at_name = std::string("\\mathbf{") + tr("at") + "}";

		// The ball it looks at.
		const ImVec2 at_s = v.screen(kLookAt);
		c.dl->AddCircleFilled(at_s, 0.35f * v.scale, rgba(col::danger, 0.9f), 32);
		c.dl->AddCircle(at_s, 0.35f * v.scale, rgba(col::text, 0.5f), 32, 1.0f * s);
		label(c, ImVec2(at_s.x + 0.35f * v.scale + 6.0f * s, at_s.y + 6.0f * s), at_name, fs, rgba(col::danger, 1.0f));

		// The eye, on a stalk down to the ground, and its line of sight.
		const V3 foot{ eye.x, 0.0f, eye.z };
		dashed_s(c, v.screen(foot), v.screen(eye), rgba(col::warning, 0.7f));
		c.dl->AddCircleFilled(v.screen(foot), 3.0f * s, rgba(col::warning, 0.7f), 12);
		dashed_s(c, v.screen(eye), at_s, rgba(col::text_faint, 1.0f));

		const CameraAxes ax = camera_axes(eye, m_Roll);
		const float fd = 1.0f; // the image's distance from the eye
		if (ax.ok && image_in > 0.0f) {
			const float hh = fd * std::tan(m_Fov * 0.5f * kPi / 180.0f), hw = hh * 16.0f / 9.0f;
			const V3 mid = eye - ax.w * fd;
			const V3 k[4] = { mid + ax.u * hw + ax.v * hh, mid - ax.u * hw + ax.v * hh, mid - ax.u * hw - ax.v * hh, mid + ax.u * hw - ax.v * hh };
			const float reach = length3(kLookAt - eye) * 1.15f / fd;
			for (const V3& corner : k) dashed_s(c, v.screen(eye), v.screen(eye + (corner - eye) * reach), rgba(col::info, 0.45f * image_in));
			c.dl->AddQuadFilled(v.screen(k[0]), v.screen(k[1]), v.screen(k[2]), v.screen(k[3]), rgba(col::info, 0.18f * image_in));
			c.dl->AddQuad(v.screen(k[0]), v.screen(k[1]), v.screen(k[2]), v.screen(k[3]), rgba(col::info, image_in), 2.0f * s);
			// A pixel's ray, from the eye through a spot that wanders over the image.
			const V3 q = mid + ax.u * (hw * 0.75f * std::sin(m_Clock * 0.6f)) + ax.v * (hh * 0.6f * std::sin(m_Clock * 1.1f));
			c.dl->AddLine(v.screen(eye), v.screen(eye + (q - eye) * reach), rgba(col::warning, image_in), 2.0f * s);
			c.dl->AddCircleFilled(v.screen(q), 3.5f * s, rgba(col::warning, image_in), 12);
			label(c, ImVec2(v.screen(k[2]).x + 4.0f * s, v.screen(k[2]).y + fs * 1.2f), tex_words("image"), fs * 0.85f, rgba(col::info, image_in), image_in);
		}
		// The up vector, and the camera's own axes: u to its right, v up, w behind it.
		if (cross_in > 0.0f) {
			arrow_s(c, v.screen(eye), v.screen(eye + ax.vup * 1.5f), rgba(col::text_dim, cross_in), 2.0f);
			const ImVec2 tip = v.screen(eye + ax.vup * 1.5f);
			label(c, ImVec2(tip.x + 6.0f * s, tip.y), "\\mathbf{vup}", fs * 0.9f, rgba(col::text_dim, cross_in), cross_in);
		}
		if (ax.ok && axes_in > 0.0f) {
			const struct { V3 d; ImVec4 colour; const char* name; } axes[] = {
				{ ax.u, col::axis_x, "\\mathbf{u}" }, { ax.v, col::axis_y, "\\mathbf{v}" }, { ax.w, col::axis_z, "\\mathbf{w}" } };
			for (const auto& a : axes) {
				arrow_s(c, v.screen(eye), v.screen(eye + a.d * 1.3f), rgba(a.colour, axes_in), 3.0f);
				const ImVec2 tip = v.screen(eye + a.d * 1.45f);
				label(c, ImVec2(tip.x + 4.0f * s, tip.y + 6.0f * s), a.name, fs, rgba(a.colour, axes_in), axes_in);
			}
		}
		{
			const ImVec2 es = v.screen(eye);
			c.dl->AddCircleFilled(es, 6.5f * s, rgba(col::warning, 1.0f), 20);
			c.dl->AddCircle(es, 6.5f * s, ImGui::GetColorU32(col::chrome), 20, 1.5f * s);
			if (m_Hot == 0) c.dl->AddCircle(es, 13.0f * s, ImGui::GetColorU32(col::alpha(col::accent, 0.75f)), 24, 1.5f * s);
			label(c, ImVec2(es.x - 12.0f * s, es.y - 14.0f * s), eye_name, fs, rgba(col::warning, 1.0f));
		}

		// What the axes are, and how they're made.
		int line = 0;
		if (cross_in > 0.0f) {
			// Two lines each for the fractions.
			const std::string eye_at = eye_name + " - " + at_name;
			corner_label(c, 0, "\\mathbf{w} = \\frac{" + eye_at + "}{\\lVert " + eye_at + " \\rVert}", rgba(col::axis_z, cross_in), cross_in);
			corner_label(c, 2, "\\mathbf{u} = \\frac{\\mathbf{vup} \\times \\mathbf{w}}{\\lVert \\mathbf{vup} \\times \\mathbf{w} \\rVert}", rgba(col::axis_x, cross_in), cross_in);
			corner_label(c, 4, "\\mathbf{v} = \\mathbf{w} \\times \\mathbf{u}", rgba(col::axis_y, cross_in), cross_in);
			line = 5;
		}
		if (ax.ok && axes_in > 0.0f && cross_in < 0.5f) {
			const auto r3 = [](V3 a) { return V3{ rounded(a.x), rounded(a.y), rounded(a.z) }; };
			corner_label(c, line++, "\\mathbf{u} = " + triple(r3(ax.u)), rgba(col::axis_x, axes_in), axes_in);
			corner_label(c, line++, "\\mathbf{v} = " + triple(r3(ax.v)), rgba(col::axis_y, axes_in), axes_in);
			corner_label(c, line++, "\\mathbf{w} = " + triple(r3(ax.w)), rgba(col::axis_z, axes_in), axes_in);
		}
		if (!ax.ok) {
			const ImVec2 at(c.p0.x + 14.0f * s, c.p0.y + 12.0f * s + fs * (1.0f + 1.6f * line) - fs * 0.78f);
			words_at(c, at, tr("Looking straight down: vup and w point the same way, vup x w is zero, and the camera has no right."), rgba(col::danger, 1.0f));
		}
		turn_hint(c);

		if (m_Goal == "look" && m_Target.size() == 3) {
			const V3 look = ax.ok ? ax.w * -1.0f : V3{};
			m_Exercise.solved = m_Touched && ax.ok && dot3(look, normalize3({ m_Target[0], m_Target[1], m_Target[2] })) > std::cos(1.0f * kPi / 180.0f);
			m_FlashAt = c.world(v.screen(eye));
		}
	}

	// ====================================================================
	// LENS: a camera's lens from the side, and how sharp each depth comes out
	// ====================================================================

	void FigureView::draw_lens(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float rays = part("rays", f.shows("rays"));
		const float objects = part("objects", f.shows("objects"));
		int row = 0;
		const std::string focus_name = tex_words("focus");
		if (f.shows("focus") || m_Goal == "balance") slider(c, row++, focus_name.c_str(), m_Focus, 1.0f, 12.0f, 0.25f, rgba(col::success, 1.0f));
		if (f.shows("aperture")) slider(c, row++, "a", m_Aperture, 0.0f, 1.2f, 0.05f, rgba(col::info, 1.0f));
		grid(c, false);

		const ImVec2 lo = c.lo(), hi = c.hi();
		const float a = m_Aperture, F = m_Focus;
		const float xf = kLensX + F;
		constexpr float kImageW = 300.0f, kImageH = 96.0f; // the size the balls' image is drawn at, before the UI scale
		// The axis, the camera behind its lens, and the plane in focus.
		dashed(c, { kLensX, 0.0f }, { hi.x, 0.0f }, rgba(col::text_faint, 0.9f));
		c.dl->AddRectFilled(c.screen({ kLensX - 0.9f, 0.55f }), c.screen({ kLensX - 0.05f, -0.55f }), rgba(col::text_faint, 0.5f), 3.0f * s);
		if (a > 0.0f) {
			c.dl->AddLine(c.screen({ kLensX, -a }), c.screen({ kLensX, a }), rgba(col::info, 1.0f), 5.0f * s);
			label_at(c, { kLensX, a }, -20.0f, -10.0f, tex_words("lens"), rgba(col::info, 1.0f), 1.0f, 0.85f);
		} else {
			c.dl->AddCircleFilled(c.screen({ kLensX, 0.0f }), 4.5f * s, rgba(col::info, 1.0f));
			label_at(c, { kLensX, 0.0f }, -26.0f, -14.0f, tex_words("pinhole"), rgba(col::info, 1.0f), 1.0f, 0.85f);
		}
		if (xf < hi.x) {
			// Up to the image over the corner (below) where it passes behind it, and
			// then with no name, which the image would hide some of: the focus
			// slider, in the same green, says it.
			const bool covered = c.screen({ xf, 0.0f }).x + 8.0f * s < c.p0.x + 2.0f * 16.0f * s + kImageW * s;
			const float named = covered ? 1.0f - objects : 1.0f;
			const float top = covered && objects > 0.5f ? c.world(ImVec2(c.p0.x, c.p0.y + (16.0f + kImageH) * s + 2.9f * fs)).y : hi.y - 0.3f;
			dashed(c, { xf, lo.y + 0.3f }, { xf, top }, rgba(col::success, 0.9f), 2.0f);
			if (named > 0.0f) label_at(c, { xf, hi.y - 0.3f }, 8.0f, 16.0f, tex_words("in focus"), rgba(col::success, named), named, 0.85f);
		}
		// A pixel's rays: from all over the lens, through the one point in focus.
		if (rays > 0.0f) {
			constexpr int kRays = 7;
			for (int k = 0; k < kRays; ++k) {
				const float y = a * (2.0f * k / (kRays - 1) - 1.0f);
				const ImVec2 from{ kLensX, y };
				const ImVec2 d = normalized(sub({ xf, 0.0f }, from));
				c.dl->AddLine(c.screen(from), c.screen(add(from, mul(d, 20.0f))), rgba(col::warning, 0.55f * rays), 1.5f * s);
			}
		}
		// Three balls, and how wide the pixel's rays are where each is: that much of it
		// blurs into the one pixel.
		float b[3] = {};
		for (int i = 0; i < 3; ++i) b[i] = blur(a, F, kBallZ[i]);
		if (objects > 0.0f) {
			for (int i = 0; i < 3; ++i) {
				const float x = kLensX + kBallZ[i];
				const ImVec4 bc = disc_colour(i);
				c.dl->AddCircleFilled(c.screen({ x, 0.0f }), kBallR * c.scale, rgba(bc, 0.85f * objects), 32);
				// Over the ball: as wide as the pixel's rays are there, with its ends marked.
				const float half = a * std::abs(kBallZ[i] - F) / F;
				if (half > 0.01f) {
					const ImVec2 top = c.screen({ x, half }), bottom = c.screen({ x, -half });
					const ImU32 bar = rgba(col::text, 0.9f * objects);
					c.dl->AddLine(top, bottom, bar, 2.0f * s);
					c.dl->AddLine(ImVec2(top.x - 6.0f * s, top.y), ImVec2(top.x + 6.0f * s, top.y), bar, 2.0f * s);
					c.dl->AddLine(ImVec2(bottom.x - 6.0f * s, bottom.y), ImVec2(bottom.x + 6.0f * s, bottom.y), bar, 2.0f * s);
				}
			}
			// On the image: each ball, sharp or blurred by its spread.
			const float w = kImageW * s, h = kImageH * s;
			const ImVec2 b0(c.p0.x + 16.0f * s, c.p0.y + 16.0f * s + fs * 1.3f);
			c.dl->AddRectFilled(ImVec2(b0.x - 8.0f * s, b0.y - fs * 1.4f), ImVec2(b0.x + w + 8.0f * s, b0.y + h + fs * 1.6f), rgba(col::chrome, 0.92f * objects), 6.0f * s);
			c.dl->AddRectFilled(b0, ImVec2(b0.x + w, b0.y + h), ImGui::GetColorU32(col::field), 4.0f * s);
			words_at(c, ImVec2(b0.x, b0.y - fs * 1.3f), tr("on the image"), rgba(col::text_dim, objects));
			const float px = 160.0f * s; // the image's pixels per unit of angle
			for (int i = 0; i < 3; ++i) {
				const ImVec2 at(b0.x + w * (i + 0.5f) / 3.0f, b0.y + h * 0.5f);
				const float core = kBallR / kBallZ[i] * px, spread = b[i] * px;
				const ImVec4 bc = disc_colour(i);
				constexpr int kLayers = 10;
				if (spread < 0.5f) {
					c.dl->AddCircleFilled(at, core, rgba(bc, objects), 32);
				} else {
					for (int k = 0; k < kLayers; ++k) {
						const float r = core + spread * (1.0f - 2.0f * static_cast<float>(k) / (kLayers - 1));
						if (r > 0.5f) c.dl->AddCircleFilled(at, r, rgba(bc, objects * 0.22f), 32);
					}
				}
				label(c, ImVec2(at.x - 26.0f * s, b0.y + h + fs * 1.2f), tex_words("blur") + " = " + num(rounded(b[i], 0.001f)), fs * 0.75f,
					rgba(bc, objects), objects);
			}
		}

		if (m_Goal == "balance") {
			m_Exercise.solved = m_Touched && a > 0.04f && std::abs(b[0] - b[2]) <= 0.02f * std::max(b[0], b[2]) + 1e-5f;
			m_FlashAt = { xf, 0.0f };
		}
	}

} // namespace editor
