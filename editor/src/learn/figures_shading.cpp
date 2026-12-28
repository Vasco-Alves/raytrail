// Light on triangles, without following a ray: the figures of the course's seventh part
// (learn/figures.hpp) about a pixel's colour, where it's worked out and what the eye's
// place has to do with it; and about the map of what the sun sees, which tells what is in
// shadow.

#include "figure_canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace editor {

	using lessons::Figure;
	using Kind = lessons::Figure::Kind;
	using namespace fig;

	namespace {

		// =================================================================
		// A PIXEL'S COLOUR
		// =================================================================

		// A surface's colour as the lesson's shade() works it out: some light from all around
		// and the lamp's, by its slant (n . l), and on top the shine, white, where the normal
		// is about halfway between the light and the eye (n . h).
		const ImVec4 kPaint{ 0.35f, 0.60f, 0.90f, 1.0f };
		float matte(float n_l) { return 0.2f + 0.8f * std::max(0.0f, n_l); }
		float shine(float n_l, float n_h, float shininess) { return n_l > 0.0f ? std::pow(std::max(0.0f, n_h), shininess) : 0.0f; }
		ImVec4 shaded(float n_l, float n_h, float shininess) {
			const float m = matte(n_l), w = shine(n_l, n_h, shininess);
			return ImVec4(std::min(1.0f, kPaint.x * m + w), std::min(1.0f, kPaint.y * m + w), std::min(1.0f, kPaint.z * m + w), 1.0f);
		}

		// ---- facets ----
		constexpr float kFacetR = 1.85f, kFacetX = 4.65f, kFacetY = 0.05f; // the balls, side by side
		constexpr float kFacetShine = 40.0f;
		constexpr float kFacetFront = 4.0f; // how far in front of them the light is

		// A ball of triangles as the eye sees it, its axis tilted to it: x right, y up, z to the
		// eye. A corner is one long from the middle, and so its own normal.
		struct BallMesh {
			std::vector<V3> corners;
			std::vector<std::array<int, 3>> front;    // the triangles that face the eye
			std::vector<std::pair<int, int>> outline; // the sides only one of those has
			int triangles = 0, corners_seen = 0;
		};
		BallMesh ball_mesh(int slices, float turn) {
			BallMesh ball;
			const int rings = slices / 2;
			const float ct = std::cos(0.38f), st = std::sin(0.38f);
			const auto corner = [&](int ring, int slice) {
				const float polar = kPi * static_cast<float>(ring) / static_cast<float>(rings);
				const float around = 2.0f * kPi * static_cast<float>(slice) / static_cast<float>(slices) + turn;
				const V3 p{ std::sin(polar) * std::cos(around), std::cos(polar), std::sin(polar) * std::sin(around) };
				return V3{ p.x, p.y * ct - p.z * st, p.y * st + p.z * ct };
			};
			// The two ends first, then each ring's.
			ball.corners = { corner(0, 0), corner(rings, 0) };
			for (int ring = 1; ring < rings; ++ring)
				for (int slice = 0; slice < slices; ++slice) ball.corners.push_back(corner(ring, slice));
			const auto at = [&](int ring, int slice) { return ring == 0 ? 0 : ring == rings ? 1 : 2 + (ring - 1) * slices + slice % slices; };

			std::vector<char> seen(ball.corners.size(), 0);
			std::vector<std::pair<int, int>> sides;
			const auto triangle = [&](int a, int b, int c) {
				++ball.triangles;
				const V3 &p = ball.corners[a], &q = ball.corners[b], &r = ball.corners[c];
				if (cross3(q - p, r - p).z <= 0.0f) return; // it looks away
				ball.front.push_back({ a, b, c });
				for (const int k : { a, b, c }) seen[k] = 1;
				for (const auto& [from, to] : { std::pair{ a, b }, std::pair{ b, c }, std::pair{ c, a } }) sides.push_back(std::minmax(from, to));
			};
			for (int ring = 0; ring < rings; ++ring)
				for (int slice = 0; slice < slices; ++slice) {
					const int a = at(ring, slice), b = at(ring, slice + 1), c = at(ring + 1, slice), d = at(ring + 1, slice + 1);
					if (ring > 0) triangle(a, b, d);
					if (ring < rings - 1) triangle(a, d, c);
				}
			ball.corners_seen = static_cast<int>(std::count(seen.begin(), seen.end(), 1));
			std::sort(sides.begin(), sides.end());
			for (size_t i = 0; i < sides.size(); ++i)
				if ((i == 0 || sides[i] != sides[i - 1]) && (i + 1 == sides.size() || sides[i] != sides[i + 1])) ball.outline.push_back(sides[i]);
			return ball;
		}

		// ---- highlight ----
		constexpr ImVec2 kShineP{ 0.0f, -2.35f };
		constexpr float kShineAway = 4.6f;       // how far from P the exercise's light is
		constexpr float kShineReach = 2.3f;      // the curve, for a brightness of 1
		constexpr float kShineEdge = 1.48f;      // the light and the eye, at most this far round from the normal

		// The eye: where it is, in the figure.
		void eye_at(const FigureCanvas& c, ImVec2 w, ImU32 colour) {
			const ImVec2 at = c.screen(w);
			const float size = c.fs * 1.5f;
			const ImVec2 box = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, ICON_FA_EYE);
			c.dl->AddCircleFilled(at, 17.0f * c.s, rgba(col::chrome, 0.9f), 28);
			c.dl->AddText(ImGui::GetFont(), size, ImVec2(at.x - box.x * 0.5f, at.y - box.y * 0.5f), colour, ICON_FA_EYE);
		}

		// =================================================================
		// THE MAP OF WHAT THE SUN SEES
		// =================================================================

		// The scene from the side: things on the ground, and one in the air.
		struct Thing {
			ImVec2 lo, hi;
		};
		constexpr float kMapGround = -2.75f;
		constexpr float kWallThick = 0.5f;
		constexpr Thing kThings[] = {
			{ { -2.2f, kMapGround }, { -2.2f + kWallThick, -0.6f } }, // a wall
			{ { 0.95f, kMapGround }, { 2.25f, -1.8f } },              // a box
			{ { 3.1f, -0.75f }, { 4.5f, -0.5f } },                    // a shelf, in the air
		};
		constexpr float kMapLeft = -6.7f, kMapRight = 6.9f; // the ground, from here to there
		constexpr ImVec2 kMapFocus{ 0.4f, -2.0f };          // what the map is about: its middle looks here
		constexpr float kMapAway = 4.5f, kMapWide = 8.4f;   // how far from there it is, and its width
		constexpr float kMaxSun = 0.92f;                    // the sun's tilt, at most
		constexpr int kTexels = 17, kFineTexels = 60;       // "soft" has it finer

		// A straight piece of surface, and the way it faces.
		struct Stretch {
			ImVec2 from, to, n;
		};
		const std::vector<Stretch>& stretches() {
			static const std::vector<Stretch> all = [] {
				std::vector<Stretch> list;
				float x = kMapLeft;
				for (const Thing& t : kThings) {
					const bool stands = t.lo.y == kMapGround;
					if (stands) list.push_back({ { x, kMapGround }, { t.lo.x, kMapGround }, { 0.0f, 1.0f } });
					if (stands) x = t.hi.x;
				}
				list.push_back({ { x, kMapGround }, { kMapRight, kMapGround }, { 0.0f, 1.0f } });
				for (const Thing& t : kThings) {
					list.push_back({ { t.lo.x, t.hi.y }, t.hi, { 0.0f, 1.0f } });
					list.push_back({ t.lo, { t.lo.x, t.hi.y }, { -1.0f, 0.0f } });
					list.push_back({ { t.hi.x, t.lo.y }, t.hi, { 1.0f, 0.0f } });
					if (t.lo.y > kMapGround) list.push_back({ t.lo, { t.hi.x, t.lo.y }, { 0.0f, -1.0f } });
				}
				return list;
			}();
			return all;
		}

		// How far along `d` from `o` the first thing is, or the ground.
		float first_met(ImVec2 o, ImVec2 d) {
			float best = d.y < -1e-5f ? (kMapGround - o.y) / d.y : FLT_MAX;
			for (const Thing& t : kThings) {
				float enter = 0.0f, leave = FLT_MAX;
				const float from[2] = { o.x, o.y }, way[2] = { d.x, d.y }, lo[2] = { t.lo.x, t.lo.y }, hi[2] = { t.hi.x, t.hi.y };
				for (int k = 0; k < 2; ++k) {
					if (std::abs(way[k]) < 1e-6f) {
						if (from[k] < lo[k] || from[k] > hi[k]) leave = -1.0f;
						continue;
					}
					const float t0 = (lo[k] - from[k]) / way[k], t1 = (hi[k] - from[k]) / way[k];
					enter = std::max(enter, std::min(t0, t1));
					leave = std::min(leave, std::max(t0, t1));
				}
				if (enter < leave) best = std::min(best, enter);
			}
			return best;
		}

		// The map: a row of texels across the sun's light, each with how far from it is the
		// first thing its light meets.
		struct SunMap {
			ImVec2 l, across, middle; // towards the sun; along the row; the row's middle
			float texel = 0.0f;
			std::vector<float> kept;

			SunMap(float tilt, int texels) : l(from_up(tilt)), across{ l.y, -l.x }, middle(add(kMapFocus, mul(l, kMapAway))),
				texel(kMapWide / static_cast<float>(texels)), kept(static_cast<size_t>(texels)) {
				for (size_t i = 0; i < kept.size(); ++i) kept[i] = first_met(place(static_cast<float>(i) + 0.5f), mul(l, -1.0f));
			}
			// A place along the row, counted in texels.
			ImVec2 place(float texels) const { return add(middle, mul(across, texels * texel - kMapWide * 0.5f)); }
			// Where P falls on it, in texels, and how far from it P is.
			float along(ImVec2 P) const { return (dot(sub(P, middle), across) + kMapWide * 0.5f) / texel; }
			float away(ImVec2 P) const { return dot(sub(middle, P), l); }
			// The share of the light that gets to P, by so many readings to each side of its
			// own: what is off the map is lit.
			float light(ImVec2 P, float margin, int each_side = 0) const {
				const int i = static_cast<int>(std::floor(along(P)));
				float lit = 0.0f;
				for (int k = i - each_side; k <= i + each_side; ++k)
					lit += k < 0 || k >= static_cast<int>(kept.size()) || away(P) <= kept[k] + margin ? 1.0f : 0.0f;
				return lit / static_cast<float>(2 * each_side + 1);
			}
			// The least margin that keeps every lit surface of the scene, flat or upright, out of
			// its own shadow: what half a texel (or all those read) is on its slope.
			float least_margin(int each_side = 0) const {
				const float x = std::max(std::abs(l.x), 0.05f), y = std::max(l.y, 0.05f);
				return (0.5f + static_cast<float>(each_side)) * texel * std::max(x / y, x > 0.3f ? y / x : 0.0f);
			}
			// And the margin past which light gets in under the wall.
			float most_margin() const { return kWallThick / std::max(std::abs(l.x), 0.05f); }
		};

	} // namespace

	// ====================================================================
	// RANDOM TARGETS
	// ====================================================================

	bool FigureView::pick_shading_target() {
		const auto rnd = [&](int lo, int hi) { return static_cast<float>(std::uniform_int_distribution<int>(lo, hi)(m_Rng)); };
		const std::vector<float> old = m_Target;
		if (m_Goal == "shine") {
			// The surface's slope and the light's place, in degrees from straight up: the eye's
			// place, as far from the normal on its other side, in the figure, well away from
			// where the eye is now; and the light not there either.
			const float now = m_Handles.size() > 1 ? degrees(std::atan2(m_Handles[1].x - kShineP.x, m_Handles[1].y - kShineP.y)) : 0.0f;
			for (int tries = 0; tries < 100; ++tries) {
				const float tilt = 5.0f * rnd(-5, 5), light = 5.0f * rnd(-12, 12), eye = 2.0f * tilt - light;
				m_Target = { tilt, light };
				if (m_Target != old && tilt != 0.0f && std::abs(light - tilt) >= 15.0f && std::abs(light - tilt) <= 60.0f && std::abs(eye) <= 62.0f
					&& std::abs(eye - now) > 25.0f && std::abs(light - now) > 12.0f) break;
			}
			return true;
		}
		if (m_Goal == "margin") {
			do m_Target = { 4.0f * rnd(9, 13) * (rnd(0, 1) > 0.0f ? 1.0f : -1.0f) }; // the sun's tilt, in degrees
			while (m_Target == old);
			return true;
		}
		return false;
	}

	// ====================================================================
	// FACETS: a colour a triangle, a corner or a pixel
	// ====================================================================

	void FigureView::draw_facets(FigureCanvas& c, const Figure&) {
		const float s = c.s;
		const std::string name = tex_words("slices");
		slider(c, 0, name.c_str(), m_Slices, 6.0f, 40.0f, 2.0f, rgba(col::accent_text, 1.0f));
		drag_handles(c, 0.0f, 1);
		const ImVec2 sun_at = m_Handles[0];

		const BallMesh ball = ball_mesh(static_cast<int>(m_Slices), 0.22f * m_Clock);
		const V3 l = normalize3({ sun_at.x, sun_at.y - kFacetY, kFacetFront }), h = normalize3(l + V3{ 0.0f, 0.0f, 1.0f });
		const auto colour = [&](V3 n) { return ImGui::ColorConvertFloat4ToU32(shaded(dot3(n, l), dot3(n, h), kFacetShine)); };
		const ImVec2 white = ImGui::GetFontTexUvWhitePixel();

		float pixels = 0.0f;
		for (int way = 0; way < 3; ++way) {
			const ImVec2 middle = c.screen({ (static_cast<float>(way) - 1.0f) * kFacetX, kFacetY });
			const float r = kFacetR * c.scale;
			const auto spot = [&](V3 p) { return ImVec2(middle.x + p.x * r, middle.y - p.y * r); };
			for (const auto& t : ball.front) {
				const V3 corner[3] = { ball.corners[t[0]], ball.corners[t[1]], ball.corners[t[2]] };
				const ImU32 one = colour(normalize3(cross3(corner[1] - corner[0], corner[2] - corner[0])));
				c.dl->PrimReserve(3, 3);
				for (const V3& p : corner) c.dl->PrimVtx(spot(p), white, way == 0 ? one : colour(p)); // the graphics card mixes the corners'
			}
			// By pixel, over that: a pixel left between two of the smaller triangles shows it, and not a hole.
			for (const auto& t : ball.front) {
				if (way < 2) break;
				const V3 corner[3] = { ball.corners[t[0]], ball.corners[t[1]], ball.corners[t[2]] };
				// The normal mixed at every pixel; here, at the corners of smaller triangles.
				const ImVec2 at[3] = { spot(corner[0]), spot(corner[1]), spot(corner[2]) };
				const float longest = std::max({ length(sub(at[1], at[0])), length(sub(at[2], at[1])), length(sub(at[0], at[2])) });
				const int cuts = std::clamp(static_cast<int>(std::ceil(longest / (7.0f * s))), 1, 24);
				pixels += std::abs(cross(sub(at[1], at[0]), sub(at[2], at[0]))) * 0.5f;
				c.dl->PrimReserve(cuts * cuts * 3, (cuts + 1) * (cuts + 2) / 2);
				const unsigned int first = c.dl->_VtxCurrentIdx;
				for (int i = 0; i <= cuts; ++i)
					for (int j = 0; j <= i; ++j) {
						const float b = static_cast<float>(i - j) / static_cast<float>(cuts), d = static_cast<float>(j) / static_cast<float>(cuts), a = 1.0f - b - d;
						const V3 p = corner[0] * a + corner[1] * b + corner[2] * d;
						c.dl->PrimWriteVtx(spot(p), white, colour(normalize3(p)));
					}
				const auto index = [&](int i, int j) { return static_cast<ImDrawIdx>(first + static_cast<unsigned int>(i * (i + 1) / 2 + j)); };
				for (int i = 0; i < cuts; ++i)
					for (int j = 0; j <= i; ++j) {
						for (const ImDrawIdx k : { index(i, j), index(i + 1, j), index(i + 1, j + 1) }) c.dl->PrimWriteIdx(k);
						if (j == i) continue;
						for (const ImDrawIdx k : { index(i, j), index(i + 1, j + 1), index(i, j + 1) }) c.dl->PrimWriteIdx(k);
					}
			}
			// The outline, its steps smoothed: it's made of straight sides, whichever way it's lit.
			for (const auto& [a, b] : ball.outline) c.dl->AddLine(spot(ball.corners[a]), spot(ball.corners[b]), rgba(col::chrome, 1.0f), 2.0f * s);

			const char* names[] = { N_("By triangle"), N_("By corner"), N_("By pixel") };
			const char* about[] = { N_("a colour for each"), N_("and the colours, mixed"), N_("with the normal, mixed") };
			const int times[] = { static_cast<int>(ball.front.size()), ball.corners_seen, static_cast<int>(pixels) };
			const float under = middle.y + (kFacetR + 0.22f) * c.scale;
			words_centred(c, ImVec2(middle.x, middle.y - (kFacetR + 0.22f) * c.scale - c.fs), tr(names[way]), rgba(col::text, 1.0f));
			words_centred(c, ImVec2(middle.x, under), fmt(tr("%s times"), thousands(times[way]).c_str()), rgba(kLight, 1.0f));
			small_words(c, ImVec2(middle.x, under + c.fs * 1.35f), tr(about[way]), rgba(col::text_dim, 1.0f), true);
		}
		sentence(c, 0, fmt(tr("The same ball of %d triangles, and how many times its colour is worked out:"), ball.triangles), rgba(col::text, 1.0f));

		// The light, in front of them.
		sun(c, sun_at, m_Hot == 0);
	}

	// ====================================================================
	// HIGHLIGHT: the shine, from where the eye is
	// ====================================================================

	void FigureView::draw_highlight(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool exercise = m_Goal == "shine" && m_Target.size() == 2;
		if (f.shows("shininess")) {
			const std::string name = tex_words("shininess");
			slider(c, 0, name.c_str(), m_Shininess, 5.0f, 200.0f, 5.0f, rgba(col::accent_text, 1.0f));
		}
		// In the exercise the light and the surface are set, and only the eye moves.
		drag_handles(c, 0.0f, 2, exercise ? 2u : 3u);
		const float tilt = exercise ? radians(m_Target[0]) : 0.0f;
		if (exercise) m_Handles[0] = add(kShineP, mul(from_up(radians(m_Target[1])), kShineAway));
		const ImVec2 n = from_up(tilt), P = kShineP;
		// Above the surface, and neither on P nor out of the figure.
		for (ImVec2& at : m_Handles) {
			const ImVec2 way = sub(at, P);
			const float round = std::clamp(std::atan2(cross(way, n), dot(way, n)), -kShineEdge, kShineEdge);
			at = add(P, mul(from_up(tilt + round), std::clamp(length(way), 2.2f, 5.6f)));
			const ImVec2 lo = c.lo(), hi = c.hi();
			at = { std::clamp(at.x, lo.x + 0.4f, hi.x - 0.4f), std::clamp(at.y, lo.y + 0.4f, hi.y - 0.4f) };
		}
		const ImVec2 l = normalized(sub(m_Handles[0], P)), v = normalized(sub(m_Handles[1], P)), h = normalized(add(l, v));
		const float n_l = dot(n, l), n_h = dot(n, h);
		const float curve = part("curve", f.shows("curve") || (exercise && m_Exercise.done));
		const float halfway = part("halfway", f.shows("halfway") || (exercise && m_Exercise.done));

		// The surface, and what's under it.
		{
			const ImVec2 along{ n.y, -n.x };
			const ImVec2 a = sub(P, mul(along, 20.0f)), b = add(P, mul(along, 20.0f));
			const ImVec2 quad[4] = { c.screen(a), c.screen(b), c.screen(sub(b, mul(n, 20.0f))), c.screen(sub(a, mul(n, 20.0f))) };
			c.dl->AddConvexPolyFilled(quad, 4, rgba(kPaint, 0.16f));
			c.dl->AddLine(quad[0], quad[1], rgba(kPaint, 1.0f), 3.0f * s);
		}

		// How bright P is from every side: the matte light the same from all, and the shine on
		// top of it.
		if (curve > 0.0f) {
			constexpr int kSteps = 240;
			std::vector<ImVec2> whole, flat;
			for (int i = 0; i <= kSteps; ++i) {
				const float a = tilt + mix(-0.5f, 0.5f, static_cast<float>(i) / kSteps) * kPi;
				const ImVec2 d = from_up(a);
				const float m = matte(n_l), w = shine(n_l, dot(n, normalized(add(l, d))), m_Shininess);
				flat.push_back(c.screen(add(P, mul(d, m * kShineReach))));
				whole.push_back(c.screen(add(P, mul(d, (m + w) * kShineReach))));
			}
			const ImVec2 white = ImGui::GetFontTexUvWhitePixel(), from = c.screen(P);
			const auto fan = [&](const std::vector<ImVec2>& rim, ImU32 colour) {
				c.dl->PrimReserve(kSteps * 3, kSteps * 3);
				for (int i = 0; i < kSteps; ++i)
					for (const ImVec2& p : { from, rim[i], rim[i + 1] }) c.dl->PrimVtx(p, white, colour);
			};
			fan(whole, rgba(col::text, 0.16f * curve));
			fan(flat, rgba(kPaint, 0.3f * curve));
			c.dl->AddPolyline(flat.data(), static_cast<int>(flat.size()), rgba(kPaint, curve), 0, 1.5f * s);
			c.dl->AddPolyline(whole.data(), static_cast<int>(whole.size()), rgba(col::text, 0.9f * curve), 0, 2.0f * s);
		}

		// The light's way in, the eye's line, and the three directions.
		segment(c, m_Handles[0], P, rgba(kLight, 0.45f), 2.0f);
		dashed(c, P, m_Handles[1], rgba(col::info, 0.7f));
		if (curve > 0.0f) {
			const ImVec2 end = add(P, mul(v, (matte(n_l) + shine(n_l, n_h, m_Shininess)) * kShineReach));
			segment(c, P, end, rgba(col::info, curve), 3.0f);
			dot_at(c, end, rgba(col::info, curve), 5.0f);
		}
		arrow(c, P, add(P, mul(n, 1.5f)), rgba(col::text, 1.0f), 2.5f);
		label_at(c, add(P, mul(n, 1.5f)), 7.0f, 2.0f, "\\mathbf{n}", rgba(col::text, 1.0f));
		arrow(c, P, add(P, mul(l, 1.1f)), rgba(kLight, 1.0f), 3.0f);
		label_at(c, add(P, mul(l, 1.1f)), l.x < 0.0f ? -18.0f : 9.0f, 4.0f, "\\mathbf{l}", rgba(kLight, 1.0f));
		arrow(c, P, add(P, mul(v, 1.1f)), rgba(col::info, 1.0f), 3.0f);
		label_at(c, add(P, mul(v, 1.1f)), v.x < 0.0f ? -20.0f : 9.0f, 4.0f, "\\mathbf{v}", rgba(col::info, 1.0f));
		if (halfway > 0.0f) {
			arrow(c, P, add(P, mul(h, 2.0f)), rgba(col::accent_text, halfway), 3.0f);
			label_at(c, add(P, mul(h, 2.0f)), h.x < n.x ? -22.0f : 9.0f, -2.0f, "\\mathbf{h}", rgba(col::accent_text, halfway), halfway);
			if (n_h < 0.9995f) angle_arc(c, P, n, h, 1.25f * c.scale / s, rgba(col::accent_text, halfway));
		}
		dot_at(c, P, rgba(col::text, 1.0f), 5.0f);
		sun(c, m_Handles[0], m_Hot == 0);
		eye_at(c, m_Handles[1], rgba(col::info, 1.0f));
		if (m_Hot == 1) c.dl->AddCircle(c.screen(m_Handles[1]), 21.0f * s, rgba(col::accent, 0.75f), 32, 1.5f * s);

		// What the eye sees of P, and the numbers.
		{
			const float side = 54.0f * s;
			const ImVec2 a(c.p1.x - 16.0f * s - side, c.p0.y + 14.0f * s), b(a.x + side, a.y + side);
			c.dl->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(shaded(n_l, n_h, m_Shininess)), 8.0f * s);
			c.dl->AddRect(a, b, rgba(col::border, 1.0f), 8.0f * s, 0, 1.5f * s);
			small_words_to(c, ImVec2(a.x - 10.0f * s, (a.y + b.y) * 0.5f), tr("P, as the eye sees it"), rgba(col::text_dim, 1.0f));
		}
		corner_label(c, 0, "\\mathbf{n} \\cdot \\mathbf{l} = " + num(rounded(n_l)), rgba(kLight, 1.0f));
		if (halfway > 0.0f) {
			corner_label(c, 1, "\\mathbf{n} \\cdot \\mathbf{h} = " + fine(n_h), rgba(col::accent_text, halfway), halfway);
			corner_label(c, 2, "(\\mathbf{n} \\cdot \\mathbf{h})^{" + num(m_Shininess) + "} = " + num(rounded(shine(n_l, n_h, m_Shininess))), rgba(col::text, halfway), halfway);
		}

		if (exercise) {
			m_Exercise.solved = m_Touched && std::acos(std::clamp(n_h, -1.0f, 1.0f)) < radians(1.5f);
			m_FlashAt = m_Handles[1];
		}
	}

	// ====================================================================
	// SHADOW MAP: what the sun sees, and what it says is in shadow
	// ====================================================================

	void FigureView::draw_shadow_map(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool exercise = m_Goal == "margin" && !m_Target.empty();
		const bool stepped = f.shows("margin"), soft = f.shows("soft");
		const float point = part("point", f.shows("point"));
		const float steps = part("margin", stepped);
		const float rays = part("rays", !stepped && !soft);
		const std::string name = soft ? tex_words("readings") : tex_words("margin");
		if (stepped) slider(c, 0, name.c_str(), m_Margin, 0.0f, 1.2f, 0.01f, rgba(col::accent_text, 1.0f));
		if (soft) slider(c, 0, name.c_str(), m_Readings, 1.0f, 5.0f, 2.0f, rgba(col::accent_text, 1.0f));

		// The sun, dragged round, unless the exercise sets it.
		if (exercise) m_SunTilt = radians(m_Target[0]);
		const float reach = kMapAway + 0.95f;
		{
			const ImVec2 at = add(kMapFocus, mul(from_up(m_SunTilt), reach));
			const bool over = !exercise && c.hovered && length(sub(c.mouse, c.screen(at))) < 18.0f * s;
			if (c.pressed && !c.taken && over) {
				m_Drag = 1;
				c.taken = true;
			}
			if (m_Drag == 1 && c.active && !exercise) {
				const ImVec2 w = sub(c.world(c.mouse), kMapFocus);
				m_SunTilt = std::clamp(std::atan2(w.x, std::max(w.y, 0.05f)), -kMaxSun, kMaxSun);
				m_Touched = true;
			}
			m_Hot = over || m_Drag == 1 ? 1 : -1;
			if (m_Hot == 1) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		}
		// P, dragged along the surfaces: the nearest place on them to the mouse.
		if (f.shows("point")) {
			const bool over = c.hovered && m_Hot < 0 && length(sub(c.mouse, c.screen(m_Handles[0]))) < 16.0f * s;
			if (c.pressed && !c.taken && over) {
				m_Drag = 0;
				c.taken = true;
			}
			if (m_Drag == 0 && c.active) {
				const ImVec2 w = c.world(c.mouse);
				float best = FLT_MAX;
				for (const Stretch& one : stretches()) {
					const ImVec2 d = sub(one.to, one.from);
					const ImVec2 q = add(one.from, mul(d, std::clamp(dot(sub(w, one.from), d) / dot(d, d), 0.0f, 1.0f)));
					if (length(sub(q, w)) >= best) continue;
					best = length(sub(q, w));
					m_Handles[0] = q;
				}
				m_Touched = true;
			}
			if (over || m_Drag == 0) {
				m_Hot = 0;
				ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			}
		}

		const SunMap map(m_SunTilt, soft ? kFineTexels : kTexels);
		const int each_side = soft ? (static_cast<int>(m_Readings) - 1) / 2 : 0;
		const float margin = stepped ? m_Margin : map.least_margin(each_side) + 0.01f;

		// The ground and the things on it, and the light on each bit of their surfaces: as it
		// really falls, or as the map says.
		ground_line(c, kMapGround, 0.6f);
		for (const Thing& t : kThings) c.dl->AddRectFilled(c.screen({ t.lo.x, t.hi.y }), c.screen({ t.hi.x, t.lo.y }), rgba(col::field_active, 1.0f));
		const auto lit = [&](ImVec2 p, ImVec2 n) {
			if (dot(n, map.l) <= 0.0f) return 0.0f;
			if (stepped || soft) return map.light(p, margin, each_side);
			const ImVec2 off = add(p, mul(n, 0.002f));
			return first_met(add(off, mul(map.l, 12.0f)), mul(map.l, -1.0f)) >= 12.0f - 0.01f ? 1.0f : 0.0f;
		};
		for (const Stretch& one : stretches()) {
			const float whole = length(sub(one.to, one.from)), step = 2.0f * s / c.scale;
			const ImVec2 d = mul(sub(one.to, one.from), 1.0f / whole), in = mul(one.n, one.from.y == kMapGround && one.n.y > 0.0f ? -0.24f : -0.13f);
			const float slant = std::max(0.0f, dot(one.n, map.l));
			// Stretches of the same light in one piece.
			float from = 0.0f, was = lit(add(one.from, mul(d, step * 0.5f)), one.n);
			const auto band = [&](float to, float share) {
				const float bright = 0.12f + 0.88f * slant * share;
				const ImVec4 colour(bright * kLight.x + 0.03f, bright * kLight.y + 0.03f, bright * kLight.z * 0.9f + 0.09f, 1.0f);
				const ImVec2 a = add(one.from, mul(d, from)), b = add(one.from, mul(d, to));
				const ImVec2 quad[4] = { c.screen(a), c.screen(b), c.screen(add(b, in)), c.screen(add(a, in)) };
				c.dl->AddQuadFilled(quad[0], quad[1], quad[2], quad[3], ImGui::ColorConvertFloat4ToU32(colour));
			};
			for (float t = step * 1.5f; t < whole; t += step) {
				const float now = lit(add(one.from, mul(d, t)), one.n);
				if (now == was) continue;
				band(t - step * 0.5f, was);
				from = t - step * 0.5f;
				was = now;
			}
			band(whole, was);
		}

		// The sun's light, a ray from each texel to the first thing it meets; or, with a
		// margin, how far each texel says there is light: a step across, that much farther.
		const ImVec2 back = mul(map.l, -1.0f);
		const float at_p = map.along(m_Handles[0]);
		const int own = point > 0.0f && at_p >= 0.0f && at_p < static_cast<float>(map.kept.size()) ? static_cast<int>(at_p) : -1;
		for (size_t i = 0; i < map.kept.size(); ++i) {
			const float k = static_cast<float>(i) + 0.5f;
			const ImVec2 from = map.place(k);
			if (rays > 0.0f && static_cast<int>(i) != own) {
				const ImVec2 end = add(from, mul(back, map.kept[i]));
				c.dl->AddLine(c.screen(from), c.screen(end), rgba(kLight, (own >= 0 ? 0.16f : 0.4f) * rays), 1.5f * s);
				dot_at(c, end, rgba(kLight, (own >= 0 ? 0.35f : 0.9f) * rays), 2.5f);
			}
			if (steps > 0.0f) {
				const ImVec2 down = mul(back, map.kept[i] + margin);
				c.dl->AddLine(c.screen(from), c.screen(add(from, down)), rgba(col::accent_text, 0.18f * steps), 1.0f * s);
				c.dl->AddLine(c.screen(add(map.place(k - 0.5f), down)), c.screen(add(map.place(k + 0.5f), down)), rgba(col::accent_text, steps), 2.0f * s);
			}
		}
		// The map itself: each texel lighter the nearer what it keeps is.
		for (size_t i = 0; i < map.kept.size(); ++i) {
			const float k = static_cast<float>(i), grey = std::clamp(1.05f - 0.13f * map.kept[i], 0.0f, 1.0f);
			const ImVec2 up = mul(map.l, 0.34f), a = map.place(k), b = map.place(k + 1.0f);
			const ImVec2 quad[4] = { c.screen(a), c.screen(b), c.screen(add(b, up)), c.screen(add(a, up)) };
			c.dl->AddQuadFilled(quad[0], quad[1], quad[2], quad[3], ImGui::ColorConvertFloat4ToU32(ImVec4(grey, grey, grey, 1.0f)));
			c.dl->AddQuad(quad[0], quad[1], quad[2], quad[3], rgba(col::border, 1.0f), 1.0f * s);
		}
		// Its name, past its upper end.
		{
			const bool right = map.across.y >= 0.0f;
			const ImVec2 end = c.screen(add(map.place(right ? static_cast<float>(map.kept.size()) : 0.0f), mul(map.l, 0.17f)));
			if (right) small_words(c, ImVec2(end.x + 12.0f * s, end.y - 8.0f * s), tr("The map, edge on"), rgba(col::text_dim, 1.0f));
			else small_words_to(c, ImVec2(end.x - 12.0f * s, end.y), tr("The map, edge on"), rgba(col::text_dim, 1.0f));
		}

		// P's two distances: its own, from the map, and the one its texel keeps.
		if (point > 0.0f) {
			const ImVec2 P = m_Handles[0], foot = add(P, mul(map.l, map.away(P)));
			if (own >= 0) {
				const float kept = map.kept[own], away = map.away(P);
				const bool sees = away <= kept + margin;
				const ImVec2 from = map.place(static_cast<float>(own) + 0.5f), end = add(from, mul(back, kept));
				const ImVec2 up = mul(map.l, 0.34f), a = map.place(static_cast<float>(own)), b = map.place(static_cast<float>(own) + 1.0f);
				c.dl->AddQuad(c.screen(a), c.screen(b), c.screen(add(b, up)), c.screen(add(a, up)), rgba(kLight, point), 3.0f * s);
				c.dl->AddLine(c.screen(from), c.screen(end), rgba(kLight, point), 2.5f * s);
				dot_at(c, end, rgba(kLight, point), 4.5f);
				dashed(c, foot, P, rgba(col::info, point), 2.0f);
				const ImU32 colour = rgba(sees ? col::success : col::warning, point);
				sentence(c, -1, sees ? fmt(tr("P is %s from the map, and %s is what's kept: about the same. It's what the sun sees."), num(rounded(away)).c_str(), num(rounded(kept)).c_str())
					: fmt(tr("P is %s from the map, but %s is what's kept: something nearer is in the way."), num(rounded(away)).c_str(), num(rounded(kept)).c_str()), colour);
			} else {
				sentence(c, -1, tr("P is off the map: with nothing kept about it, it counts as lit."), rgba(col::text_dim, point));
			}
			handle(c, P, rgba(col::info, point), m_Hot == 0);
			label_at(c, P, 10.0f, -10.0f, "\\mathbf{P}", rgba(col::info, point), point);
		}
		sun(c, add(kMapFocus, mul(map.l, reach)), m_Hot == 1);

		if (stepped) {
			const bool stripes = m_Margin < map.least_margin(), gap = m_Margin > map.most_margin();
			if (exercise) {
				m_Exercise.solved = m_Touched && !stripes && !gap && m_Margin <= map.least_margin() + 0.08f;
				m_FlashAt = add(kMapFocus, { 0.0f, -0.6f });
			}
			sentence(c, -1, stripes ? tr("Stripes: a surface is in its own shadow.")
				: gap ? tr("Light gets in at the foot of the wall.") : tr("Neither stripes nor light at the foot of the wall."),
				rgba(stripes || gap ? col::warning : col::success, steps));
		}
		if (soft) {
			const int readings = static_cast<int>(m_Readings);
			sentence(c, -1, readings == 1 ? std::string(tr("One reading: lit, or in shadow.")) :
				fmt(tr("%d readings in a row: %d in the square."), readings, readings * readings), rgba(col::text, 1.0f));
		}
	}

} // namespace editor
