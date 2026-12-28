// Drawing with triangles: the figures of the course's seventh part (learn/figures.hpp):
// which pixels a triangle covers; a point of it as three weights, and what they mix, on
// the page and in perspective; which triangle is in front, by a distance kept in each
// pixel, and how finely it's kept; a corner's way from its model to the screen, what is
// cut off on it, and what never gets drawn.

#include "figure_canvas.hpp"
#include "editor/ui/ease.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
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

		ImVec4 blend(const ImVec4& a, const ImVec4& b, float t) {
			return ImVec4(mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t), mix(a.w, b.w, t));
		}

		// =================================================================
		// A TRIANGLE AND THE PIXELS
		// =================================================================

		// Twice the area of the triangle A, B, P, with a sign: above 0 when P is to the left
		// of the way from A to B.
		float side(ImVec2 a, ImVec2 b, ImVec2 p) { return cross(sub(b, a), sub(p, a)); }

		// The image's pixels are this wide, and what they ask is about their centre.
		constexpr float kCell = 0.5f;
		ImVec2 cell_centre(ImVec2 p) { return { (std::floor(p.x / kCell) + 0.5f) * kCell, (std::floor(p.y / kCell) + 0.5f) * kCell }; }

		// Whose a pixel is when its centre is right on an edge: of the triangles on both
		// sides of it, of neither, or of one of them, by the top-left rule.
		enum class OnEdge { Both, Neither, Rule };

		bool covers(ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 p, OnEdge on_edge = OnEdge::Rule) {
			if (side(a, b, c) < 0.0f) std::swap(b, c); // the way round that has the inside on the left
			const ImVec2 corners[3] = { a, b, c };
			for (int i = 0; i < 3; ++i) {
				const ImVec2 from = corners[i], to = corners[(i + 1) % 3];
				const float w = side(from, to, p);
				if (w > 0.0f) continue;
				if (w < 0.0f || on_edge == OnEdge::Neither) return false;
				// A left edge goes down; a top one is flat, with the triangle under it.
				const bool top_left = to.y < from.y || (to.y == from.y && to.x < from.x);
				if (on_edge == OnEdge::Rule && !top_left) return false;
			}
			return true;
		}

		// The line through two points, dashed, from one edge of the figure to the other.
		void whole_line(const FigureCanvas& c, ImVec2 a, ImVec2 b, ImU32 colour, float thickness) {
			const ImVec2 lo = c.lo(), hi = c.hi(), d = sub(b, a);
			float t0 = -FLT_MAX, t1 = FLT_MAX;
			for (int axis = 0; axis < 2; ++axis) {
				const float o = axis == 0 ? a.x : a.y, v = axis == 0 ? d.x : d.y;
				const float low = axis == 0 ? lo.x : lo.y, high = axis == 0 ? hi.x : hi.y;
				if (std::abs(v) < 1e-5f) continue;
				t0 = std::max(t0, std::min((low - o) / v, (high - o) / v));
				t1 = std::min(t1, std::max((low - o) / v, (high - o) / v));
			}
			if (t0 < t1) dashed(c, add(a, mul(d, t0)), add(a, mul(d, t1)), colour, thickness);
		}

		// A label pushed away from the middle of a triangle, out past one of its corners or
		// from the middle of a side.
		void label_out(const FigureCanvas& c, ImVec2 at, ImVec2 middle, float px, const std::string& latex, ImU32 colour, float alpha = 1.0f, float size = 1.0f) {
			ImVec2 out = sub(c.screen(at), c.screen(middle));
			const float l = std::max(length(out), 1e-3f);
			out = mul(out, px * c.s / l);
			const ui::FormulaBox box = ui::formula_box(latex.c_str(), c.fs * size);
			const ImVec2 p = add(c.screen(at), out);
			label(c, ImVec2(p.x - box.width * 0.5f, p.y + (box.ascent - box.descent) * 0.5f), latex, c.fs * size, colour, alpha);
		}

		std::string with_sign(float v) {
			const float r = rounded(v);
			return (r > 0.0f ? "+" : "") + num(r);
		}

		// =================================================================
		// WEIGHTS
		// =================================================================

		// A triangle's three corners, each with its colour in all that is about its weight.
		const ImVec4 kCorner[3] = { { 0.95f, 0.36f, 0.34f, 1.0f }, { 0.36f, 0.80f, 0.42f, 1.0f }, { 0.40f, 0.62f, 1.0f, 1.0f } };
		constexpr const char* kCornerName[3] = { "\\mathbf{A}", "\\mathbf{B}", "\\mathbf{C}" };

		// A triangle whose corners have a colour each: the graphics card mixes them.
		void blended_triangle(const FigureCanvas& c, const ImVec2 (&at)[3], const ImU32 (&colour)[3]) {
			const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
			c.dl->PrimReserve(3, 3);
			for (int i = 0; i < 3; ++i) c.dl->PrimVtx(c.screen(at[i]), white, colour[i]);
		}

		// Where the view from above has the eye, looking right, and the image in front of it.
		constexpr ImVec2 kAboveEye{ -6.1f, 1.35f };
		constexpr float kAboveFocal = 1.5f, kAboveHalf = 1.4f;
		constexpr int kPlanks = 8;

		// =================================================================
		// WHAT IS IN FRONT
		// =================================================================

		// Three triangles, each over the far end of the next: whichever way they are put in
		// order, one is over another that it's under. On an image of coarse pixels.
		constexpr int kTilesX = 20, kTilesY = 18;
		constexpr float kTile = 0.32f;
		// How far their ends are; and evenly in between: they are seen without perspective.
		constexpr float kBladeNear = 2.0f, kBladeFar = 9.0f;
		struct Tile {
			float z[3]; // how far each triangle is there; FLT_MAX where it isn't
			int nearest = -1;
		};
		struct Blades {
			ImVec2 at[3][3]; // each one's corners: near, far, near
			std::vector<Tile> tiles;
			int size[3] = {}; // the pixels each covers
		};
		ImVec2 tile_centre(int i, int j) {
			return { (static_cast<float>(i) - 0.5f * kTilesX + 0.5f) * kTile, (static_cast<float>(j) - 0.5f * kTilesY + 0.5f) * kTile };
		}
		const Blades& blades() {
			static const Blades all = [] {
				Blades b;
				const ImVec2 one[3] = { { -2.97f, -1.83f }, { 2.9f, -1.66f }, { -1.33f, 0.88f } };
				const float z[3] = { kBladeNear, kBladeFar, kBladeNear };
				ImVec2 lo{ FLT_MAX, FLT_MAX }, hi{ -FLT_MAX, -FLT_MAX };
				for (int k = 0; k < 3; ++k)
					for (int i = 0; i < 3; ++i) {
						const ImVec2 p = b.at[k][i] = rotate(one[i], 2.0f * kPi / 3.0f * static_cast<float>(k));
						lo = { std::min(lo.x, p.x), std::min(lo.y, p.y) };
						hi = { std::max(hi.x, p.x), std::max(hi.y, p.y) };
					}
				for (auto& blade : b.at)
					for (ImVec2& p : blade) p = sub(p, mul(add(lo, hi), 0.5f));
				for (int j = 0; j < kTilesY; ++j)
					for (int i = 0; i < kTilesX; ++i) {
						const ImVec2 p = tile_centre(i, j);
						Tile tile;
						for (int k = 0; k < 3; ++k) {
							const ImVec2* v = b.at[k];
							tile.z[k] = FLT_MAX;
							if (!covers(v[0], v[1], v[2], p)) continue;
							const float whole = side(v[0], v[1], v[2]);
							const float w[3] = { side(v[1], v[2], p) / whole, side(v[2], v[0], p) / whole, side(v[0], v[1], p) / whole };
							tile.z[k] = w[0] * z[0] + w[1] * z[1] + w[2] * z[2];
							++b.size[k];
							if (tile.nearest < 0 || tile.z[k] < tile.z[tile.nearest]) tile.nearest = k;
						}
						b.tiles.push_back(tile);
					}
				return b;
			}();
			return all;
		}

		// The distances of depth_steps: from the near plane to the far one, in so many steps.
		constexpr float kFarPlane = 20.0f;
		constexpr int kSteps = 16;
		// How far the step `k` starts, with the near plane at n: they are even in 1 / z.
		float step_start(int k, float n) { return 1.0f / (1.0f / n - static_cast<float>(k) / kSteps * (1.0f / n - 1.0f / kFarPlane)); }
		float stored(float z, float n) { return (1.0f / n - 1.0f / z) / (1.0f / n - 1.0f / kFarPlane); }
		int step_of(float z, float n) { return std::clamp(static_cast<int>(std::floor(stored(z, n) * kSteps)), 0, kSteps - 1); }

		// The exercise's scenes: a ball near the eye and two surfaces far from it. What tells
		// these apart is a near plane from half a unit or more this side of the ball up to it.
		constexpr struct Apart {
			float ball, first, second;
		} kApart[] = { { 3.0f, 13.5f, 15.5f }, { 1.5f, 9.0f, 11.5f }, { 2.0f, 11.0f, 13.0f }, { 2.5f, 12.5f, 14.5f }, { 3.5f, 14.0f, 16.0f },
			{ 4.0f, 15.0f, 17.0f }, { 4.5f, 16.0f, 18.0f } };

		// =================================================================
		// A CORNER'S WAY TO THE SCREEN
		// =================================================================

		// Which way round some points of the screen go, by twice the area they enclose: above
		// 0, anticlockwise.
		float turning(const ImVec2* p, int count) {
			float twice = 0.0f;
			for (int i = 0; i < count; ++i) twice -= cross(p[i], p[(i + 1) % count]); // y goes down on the screen
			return twice;
		}

		// A house on its own axes: its corners, and its faces, each one's corners anticlockwise
		// seen from outside. Q is the corner in front, on the right, under the roof.
		const V3 kHouse[10] = { { -1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 0.0f, 1.8f, 1.0f }, { -1.0f, 1.0f, 1.0f },
			{ -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, -1.0f }, { 1.0f, 1.0f, -1.0f }, { 0.0f, 1.8f, -1.0f }, { -1.0f, 1.0f, -1.0f } };
		constexpr int kHouseQ = 2;
		struct HouseFace {
			int corners[5];
			int count;
			bool roof;
			float light;
		};
		constexpr HouseFace kHouseFaces[] = { { { 0, 1, 2, 3, 4 }, 5, false, 0.8f }, { { 6, 5, 9, 8, 7 }, 5, false, 0.45f }, { { 1, 6, 7, 2, 0 }, 4, false, 0.6f },
			{ { 4, 9, 5, 0, 0 }, 4, false, 0.5f }, { { 2, 7, 8, 3, 0 }, 4, true, 0.8f }, { { 3, 8, 9, 4, 0 }, 4, true, 0.6f }, { { 0, 5, 6, 1, 0 }, 4, false, 0.3f } };
		const V3 kHouseDoor[4] = { { -0.28f, 0.0f, 1.0f }, { 0.28f, 0.0f, 1.0f }, { 0.28f, 0.62f, 1.0f }, { -0.28f, 0.62f, 1.0f } };

		// The house wherever `to` puts its corners on the screen: the faces that look at the eye
		// are the ones whose corners still go anticlockwise there.
		template <typename To>
		void draw_house(const FigureCanvas& c, To to, float alpha) {
			for (const HouseFace& face : kHouseFaces) {
				ImVec2 at[5];
				for (int i = 0; i < face.count; ++i) at[i] = to(kHouse[face.corners[i]]);
				if (turning(at, face.count) <= 0.0f) continue;
				std::reverse(at, at + face.count); // clockwise, as ImGui fills
				c.dl->AddConvexPolyFilled(at, face.count, ImGui::GetColorU32(col::alpha(blend(col::field, face.roof ? col::accent_text : col::info, face.light), alpha)));
				for (int i = 0; i < face.count; ++i) c.dl->AddLine(at[i], at[(i + 1) % face.count], rgba(col::text, 0.8f * alpha), 1.5f * c.s);
				if (&face != &kHouseFaces[0]) continue;
				ImVec2 door[4];
				for (int i = 0; i < 4; ++i) door[3 - i] = to(kHouseDoor[i]);
				c.dl->AddConvexPolyFilled(door, 4, rgba(col::field, 0.85f * alpha));
			}
		}

		// The camera of the journey: over the ground so high, looking at a point over the
		// world's origin; its picture is this big, in pixels, and `kShotFocal` of them away.
		constexpr float kShotHigh = 2.5f, kShotWide = 640.0f, kShotTall = 360.0f, kShotFocal = 386.0f;
		const V3 kShotAt{ 0.0f, 0.8f, 0.0f };

		// Under a point of the screen, the one at a height over the ground.
		bool at_level(const View3& v, ImVec2 s, float y, V3& out) {
			if (std::abs(v.fwd.y) < 0.12f) return false;
			const V3 q = v.target + v.right * ((s.x - v.centre.x) / v.scale) + v.up * ((v.centre.y - s.y) / v.scale);
			out = q + v.fwd * ((y - q.y) / v.fwd.y);
			return true;
		}

		// Three axes from a point, each with its name.
		void small_axes(const FigureCanvas& c, const View3& v, V3 from, const V3 (&dir)[3], float length, const char* const (&names)[3], float alpha) {
			const ImVec4 colours[3] = { col::axis_x, col::axis_y, col::axis_z };
			for (int i = 0; i < 3; ++i) {
				arrow_s(c, v.screen(from), v.screen(from + dir[i] * length), rgba(colours[i], alpha), 2.0f);
				const ImVec2 at = v.screen(from + dir[i] * (length + 0.35f));
				formula(c, at, names[i], c.fs * 0.85f, rgba(colours[i], alpha));
			}
		}
		void ground_grid(const FigureCanvas& c, const View3& v, int extent, float alpha) {
			const float e = static_cast<float>(extent);
			for (int i = -extent; i <= extent; ++i) {
				const float k = static_cast<float>(i);
				c.dl->AddLine(v.screen({ k, 0.0f, -e }), v.screen({ k, 0.0f, e }), rgba(col::border, 0.7f * alpha), 1.0f);
				c.dl->AddLine(v.screen({ -e, 0.0f, k }), v.screen({ e, 0.0f, k }), rgba(col::border, 0.7f * alpha), 1.0f);
			}
		}

		// =================================================================
		// WHAT IS LEFT OUT
		// =================================================================

		// The clip figure's near plane, in front of the eye (kEyeX): the image is on it.
		constexpr float kCutAt = 1.1f;

		// Seen from above, what may be in front of a camera that turns: its outline, and the
		// box round it, which is all that's asked about.
		struct Thing {
			std::vector<ImVec2> outline;
			ImVec2 lo{ FLT_MAX, FLT_MAX }, hi{ -FLT_MAX, -FLT_MAX };
		};
		constexpr ImVec2 kTurntable{ -0.4f, -0.35f };
		constexpr float kViewHalf = 0.5f, kViewNear = 0.45f; // half the angle it sees, in radians
		const std::vector<Thing>& things() {
			static const std::vector<Thing> all = [] {
				struct Shape {
					ImVec2 at;
					float size, turn;
					int sides; // 0: round
				};
				const Shape shapes[] = { { { 3.3f, 1.5f }, 0.6f, 0.0f, 0 }, { { 5.3f, 0.2f }, 0.75f, 0.35f, 4 }, { { 3.6f, -1.9f }, 0.7f, 1.2f, 3 }, { { 1.1f, -2.6f }, 0.55f, 0.0f, 0 },
					{ { -1.9f, -2.5f }, 0.75f, 0.7f, 4 }, { { -4.4f, -2.2f }, 0.65f, 0.4f, 3 }, { { -3.4f, -0.4f }, 0.5f, 0.0f, 0 }, { { -5.8f, 0.4f }, 0.7f, 0.25f, 4 },
					{ { -4.0f, 1.6f }, 0.75f, 2.4f, 3 }, { { -1.6f, 2.0f }, 0.5f, 0.0f, 0 }, { { 1.3f, 1.8f }, 0.7f, 0.6f, 4 }, { { 5.6f, 2.6f }, 0.6f, 0.9f, 3 },
					{ { 5.9f, -2.7f }, 0.6f, 0.0f, 0 }, { { 1.6f, 0.5f }, 0.4f, 0.8f, 4 } };
				std::vector<Thing> list;
				for (const Shape& shape : shapes) {
					Thing thing;
					const int sides = shape.sides == 0 ? 28 : shape.sides;
					for (int i = 0; i < sides; ++i) {
						const ImVec2 p = add(shape.at, mul(unit(shape.turn + 2.0f * kPi * static_cast<float>(i) / static_cast<float>(sides)), shape.size));
						thing.outline.push_back(p);
						thing.lo = { std::min(thing.lo.x, p.x), std::min(thing.lo.y, p.y) };
						thing.hi = { std::max(thing.hi.x, p.x), std::max(thing.hi.y, p.y) };
					}
					list.push_back(std::move(thing));
				}
				return list;
			}();
			return all;
		}

		// A pyramid of six triangles, their corners anticlockwise seen from outside.
		constexpr float kPyramidHigh = 1.7f;
		const V3 kPyramid[5] = { { -1.0f, -0.65f, 1.0f }, { 1.0f, -0.65f, 1.0f }, { 1.0f, -0.65f, -1.0f }, { -1.0f, -0.65f, -1.0f }, { 0.0f, kPyramidHigh - 0.65f, 0.0f } };
		constexpr int kPyramidFaces[6][3] = { { 0, 1, 4 }, { 1, 2, 4 }, { 2, 3, 4 }, { 3, 0, 4 }, { 0, 3, 2 }, { 0, 2, 1 } };
		// The order the cards show them in, and the corner each starts counting from.
		constexpr int kCardFace[6] = { 2, 5, 0, 3, 4, 1 }, kCardFirst[6] = { 1, 0, 2, 1, 2, 0 };
		// The exercise's views, none with a face almost edge on: 2, 3 or 4 of the six are seen.
		constexpr struct Look {
			float yaw, pitch;
		} kLooks[] = { { -1.35f, -0.79f }, { 1.35f, 0.77f }, { 2.92f, 0.79f }, { -2.9f, -0.79f }, { 0.23f, -0.79f }, { -0.25f, 0.8f }, { 1.8f, -0.78f }, { -1.81f, 0.8f },
			{ 2.2f, -0.38f }, { -0.66f, -0.4f }, { 0.9f, -0.38f }, { -2.2f, -0.4f }, { -0.62f, 1.15f }, { 2.5f, 0.39f }, { 0.7f, 0.37f }, { -0.9f, 0.4f } };

	} // namespace

	// ====================================================================
	// RANDOM TARGETS
	// ====================================================================

	bool FigureView::pick_raster_target() {
		const auto rnd = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(m_Rng); };
		const std::vector<float> old = m_Target;
		const auto pick = [&](auto make, auto fine) {
			for (int tries = 0; tries < 60; ++tries) {
				m_Target = make();
				if (m_Target != old && fine()) break;
			}
		};
		if (m_Goal == "cover" && m_Kind == Kind::Coverage) {
			const float now = m_Handles.size() >= 3 ? std::abs(side(m_Handles[0], m_Handles[1], m_Handles[2])) * 0.5f / (kCell * kCell) : 0.0f;
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(15, 70)) }; }, [&] { return std::abs(m_Target[0] - now) > 8.0f; });
			return true;
		}
		if (m_Goal == "weigh") {
			pick([&] {
				const int a = rnd(1, 8), b = rnd(1, 9 - a);
				return std::vector<float>{ 0.1f * static_cast<float>(a), 0.1f * static_cast<float>(b), 0.1f * static_cast<float>(10 - a - b) };
			}, [&] {
				if (m_Handles.size() < 4) return true;
				const float whole = side(m_Handles[0], m_Handles[1], m_Handles[2]);
				return std::abs(side(m_Handles[1], m_Handles[2], m_Handles[3]) / whole - m_Target[0]) > 0.1f ||
					std::abs(side(m_Handles[2], m_Handles[0], m_Handles[3]) / whole - m_Target[1]) > 0.1f;
			});
			return true;
		}
		if (m_Goal == "apart") {
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(1, static_cast<int>(std::size(kApart)))) }; }, [] { return true; });
			return true;
		}
		if (m_Goal == "front") {
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(1, static_cast<int>(std::size(kLooks)))) }; }, [] { return true; });
			return true;
		}
		return false;
	}

	// ====================================================================
	// COVERAGE: which pixels a triangle covers
	// ====================================================================

	void FigureView::draw_coverage(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool exercise = m_Goal == "cover" && !m_Target.empty();
		const bool shared = f.shows("shared");
		const float sides_p = part("sides", f.shows("sides"));
		const float box_p = part("box", f.shows("box"));
		const float shared_p = part("shared", shared);

		// The triangle's corners and a pixel's centre, P; or the corners of two triangles, A B C
		// and C B D. P goes from centre to centre; and so do the two triangles' corners, so
		// that there can be pixels right on the side they share.
		const std::vector<ImVec2> before = m_Handles;
		drag_handles(c, 0.0f, 8, shared ? 0xF0u : f.shows("sides") ? 0x0Fu : 0x07u);
		if (exercise && m_Drag >= 0) { // by quarters of a pixel, and never onto a centre: a hand can stop at an exact count
			constexpr float kQuarter = 0.25f * kCell;
			ImVec2& corner = m_Handles[m_Drag];
			corner = { (std::floor(corner.x / kQuarter) + 0.5f) * kQuarter, (std::floor(corner.y / kQuarter) + 0.5f) * kQuarter };
		}
		const auto placed = [&](int i) { return i >= 3 ? cell_centre(m_Handles[i]) : m_Handles[i]; };
		const auto apart = [&] { // each triangle on its own side of BC
			const float a = side(placed(5), placed(6), placed(4)), d = side(placed(5), placed(6), placed(7));
			return std::abs(a) >= 1.0f && std::abs(d) >= 1.0f && (a > 0.0f) != (d > 0.0f);
		};
		if (!apart()) m_Handles = before;
		const int first = shared ? 4 : 0;
		const ImVec2 A = placed(first), B = placed(first + 1), C = placed(first + 2), P = placed(3), D = placed(7);
		for (int i = 0; i < 8; ++i)
			if (m_Drag != i) m_Handles[i] = placed(i);

		// With two: what becomes of the pixels on the side they share, one way after another.
		m_Play = shared ? m_Play + m_Dt : 0.0f;
		constexpr float kEach = 3.6f;
		const OnEdge on_edge = shared ? static_cast<OnEdge>(static_cast<int>(m_Play / kEach) % 3) : OnEdge::Rule;

		// The image: the pixels whose centre is in the triangle, lit.
		const ImVec2 lo = c.lo(), hi = c.hi();
		const int i0 = static_cast<int>(std::floor(lo.x / kCell)), i1 = static_cast<int>(std::ceil(hi.x / kCell));
		const int j0 = static_cast<int>(std::floor(lo.y / kCell)), j1 = static_cast<int>(std::ceil(hi.y / kCell));
		const ImVec2 box_lo{ std::min({ A.x, B.x, C.x }), std::min({ A.y, B.y, C.y }) }, box_hi{ std::max({ A.x, B.x, C.x }), std::max({ A.y, B.y, C.y }) };
		int covered = 0, tested = 0, twice = 0, missed = 0, on_side = 0;
		struct Mark {
			ImVec2 at;
			int owners;
		};
		std::vector<Mark> marks;
		for (int j = j0; j < j1; ++j)
			for (int i = i0; i < i1; ++i) {
				const ImVec2 p{ (static_cast<float>(i) + 0.5f) * kCell, (static_cast<float>(j) + 0.5f) * kCell };
				const bool in = covers(A, B, C, p, on_edge), in_other = shared && covers(C, B, D, p, on_edge);
				const bool in_box = p.x >= box_lo.x && p.x <= box_hi.x && p.y >= box_lo.y && p.y <= box_hi.y;
				covered += in ? 1 : 0;
				tested += in_box ? 1 : 0;
				ImVec4 colour = col::field;
				if (in) colour = blend(colour, col::info, 0.62f);
				if (in_other) colour = in ? blend(col::info, kLight, 0.85f) : blend(colour, col::success, 0.62f * shared_p);
				if (in_box && !in) colour = blend(colour, col::warning, 0.26f * box_p);
				c.dl->AddRectFilled(c.screen({ p.x - 0.5f * kCell, p.y + 0.5f * kCell }), c.screen({ p.x + 0.5f * kCell, p.y - 0.5f * kCell }), ImGui::GetColorU32(colour));
				if (shared && side(B, C, p) == 0.0f && dot(sub(p, B), sub(p, C)) < 0.0f) {
					marks.push_back({ p, (in ? 1 : 0) + (in_other ? 1 : 0) });
					++on_side;
					twice += in && in_other ? 1 : 0;
					missed += !in && !in_other ? 1 : 0;
				}
				const ImVec2 at = c.screen(p);
				const float r = (in || in_other ? 1.8f : 1.2f) * s;
				c.dl->AddRectFilled(ImVec2(at.x - r, at.y - r), ImVec2(at.x + r, at.y + r),
					in || in_other ? rgba(col::text, 0.9f) : rgba(blend(col::text_faint, col::warning, in_box ? box_p : 0.0f), 0.75f));
			}
		const ImU32 line = rgba(col::chrome, 0.7f);
		for (int i = i0; i <= i1; ++i) c.dl->AddLine(c.screen({ i * kCell, lo.y }), c.screen({ i * kCell, hi.y }), line, 1.0f);
		for (int j = j0; j <= j1; ++j) c.dl->AddLine(c.screen({ lo.x, j * kCell }), c.screen({ hi.x, j * kCell }), line, 1.0f);

		// The box round it: no pixel out of it is tested.
		if (box_p > 0.0f) c.dl->AddRect(c.screen({ box_lo.x, box_hi.y }), c.screen({ box_hi.x, box_lo.y }), rgba(col::warning, box_p), 0.0f, 0, 2.0f * s);

		// The triangle, and each side by where P is: to the side the triangle is on, or not.
		const ImVec2 corners[3] = { A, B, C }, middle = mul(add(add(A, B), C), 1.0f / 3.0f);
		const float whole = side(A, B, C);
		std::vector<std::string> wrong;
		for (int i = 0; i < 3; ++i) {
			const ImVec2 from = corners[i], to = corners[(i + 1) % 3];
			const float w = side(from, to, P);
			const bool agrees = w * whole >= 0.0f;
			if (!agrees) wrong.push_back(std::string(1, static_cast<char>('A' + i)) + static_cast<char>('A' + (i + 1) % 3));
			const ImVec4 colour = blend(col::text, agrees ? col::success : col::danger, sides_p);
			if (sides_p > 0.0f) whole_line(c, from, to, rgba(colour, 0.45f * sides_p), 1.5f);
			segment(c, from, to, rgba(colour, 0.95f), mix(2.0f, 3.0f, sides_p));
		}
		if (shared_p > 0.0f) {
			segment(c, C, D, rgba(col::text, 0.95f * shared_p), 2.0f);
			segment(c, D, B, rgba(col::text, 0.95f * shared_p), 2.0f);
			// How many of the two each pixel on that side is painted by.
			for (const Mark& m : marks) {
				const ImVec2 at = c.screen(m.at);
				const float r = 0.36f * kCell * c.scale;
				const ImVec4 colour = m.owners == 1 ? col::text : m.owners == 2 ? kLight : col::danger;
				c.dl->AddCircleFilled(at, r, rgba(col::chrome, 0.92f * shared_p), 20);
				c.dl->AddCircle(at, r, rgba(colour, shared_p), 20, 1.6f * s);
				formula(c, at, std::to_string(m.owners), std::min(c.fs * 0.85f, r * 1.35f), rgba(colour, shared_p));
			}
		}
		if (sides_p > 0.0f) {
			for (int i = 0; i < 3; ++i) {
				const ImVec2 from = corners[i], to = corners[(i + 1) % 3];
				const float w = side(from, to, P);
				label_out(c, mul(add(from, to), 0.5f), middle, 24.0f, with_sign(w), rgba(w * whole >= 0.0f ? col::success : col::danger, sides_p), sides_p, 0.95f);
			}
			// P's pixel.
			c.dl->AddRect(c.screen({ P.x - 0.5f * kCell, P.y + 0.5f * kCell }), c.screen({ P.x + 0.5f * kCell, P.y - 0.5f * kCell }), rgba(col::warning, sides_p), 0.0f, 0, 2.0f * s);
			handle(c, P, rgba(col::warning, sides_p), m_Hot == 3);
			label_at(c, P, 14.0f, -14.0f, "\\mathbf{P}", rgba(col::warning, sides_p), sides_p);
		}
		for (int i = 0; i < 3; ++i) {
			handle(c, corners[i], rgba(col::text, 1.0f), m_Hot == first + i);
			label_out(c, corners[i], shared ? mul(add(B, C), 0.5f) : middle, 22.0f, kCornerName[i], rgba(col::text, 1.0f));
		}
		if (shared_p > 0.0f) {
			handle(c, D, rgba(col::text, shared_p), m_Hot == 7);
			label_out(c, D, mul(add(B, C), 0.5f), 22.0f, "\\mathbf{D}", rgba(col::text, shared_p), shared_p);
		}

		// What it comes to.
		const ImU32 words = rgba(col::text, 1.0f);
		if (exercise) {
			const int want = static_cast<int>(m_Target[0]);
			sentence(c, 0, fmt(tr("Pixels covered: %d. Wanted: %d."), covered, want), words);
			m_Exercise.solved = m_Touched && covered == want;
			m_FlashAt = middle;
		} else if (shared) {
			sentence(c, 0, on_side == 0 ? std::string(tr("No pixel has its centre right on the side they share: nothing to decide."))
				: on_edge == OnEdge::Both ? fmt(tr("If the side counts for both: %d pixels painted twice."), twice)
				: on_edge == OnEdge::Neither ? fmt(tr("If it counts for neither: %d holes."), missed)
				: fmt(tr("With the rule: the %d pixels on the side, painted once each."), on_side), words);
		} else if (f.shows("sides")) {
			sentence(c, 0, wrong.empty() ? std::string(tr("P is on the triangle's side of all three: its pixel is inside."))
				: fmt(tr("P is on the other side of %s: its pixel is outside."),
					wrong.size() == 1 ? wrong[0].c_str() : fmt(tr("%s and of %s"), wrong[0].c_str(), wrong[1].c_str()).c_str()), words);
		} else if (f.shows("box")) {
			sentence(c, 0, fmt(tr("Pixels tested: %d. Covered: %d. Tested for nothing: %d."), tested, covered, tested - covered), words);
		} else {
			sentence(c, 0, fmt(tr("Pixels covered: %d."), covered), words);
		}
	}

	// ====================================================================
	// BARYCENTRIC: a point of a triangle as three weights
	// ====================================================================

	void FigureView::draw_barycentric(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "weigh" && m_Target.size() == 3;
		const float mix_p = part("mix", f.shows("mix"));

		const std::vector<ImVec2> before = m_Handles;
		drag_handles(c, 0.0f, 4, exercise ? 0x8u : 0xFu);
		if (std::abs(side(m_Handles[0], m_Handles[1], m_Handles[2])) < 3.0f) m_Handles = before; // not flat
		const ImVec2 at[3] = { m_Handles[0], m_Handles[1], m_Handles[2] }, P = m_Handles[3];
		const ImVec2 middle = mul(add(add(at[0], at[1]), at[2]), 1.0f / 3.0f);

		// Each corner's weight: the triangle on the other side of P, against the whole. The
		// last one is written as what is left of 1, so that the sum on show is exact.
		const float whole = side(at[0], at[1], at[2]);
		const float exact[3] = { side(at[1], at[2], P) / whole, side(at[2], at[0], P) / whole, side(at[0], at[1], P) / whole };
		const float w[3] = { rounded(exact[0]), rounded(exact[1]), rounded(1.0f - rounded(exact[0]) - rounded(exact[1])) };
		const bool inside = exact[0] >= 0.0f && exact[1] >= 0.0f && exact[2] >= 0.0f;

		// The triangle: in the three colours, mixed; or cut by P in three.
		const ImVec4 pure[3] = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } };
		if (mix_p > 0.0f) blended_triangle(c, at, { rgba(pure[0], mix_p), rgba(pure[1], mix_p), rgba(pure[2], mix_p) });
		const float areas_p = 1.0f - mix_p;
		for (int i = 0; i < 3; ++i) {
			const ImVec2 b = at[(i + 1) % 3], d = at[(i + 2) % 3];
			if (areas_p > 0.0f) c.dl->AddTriangleFilled(c.screen(P), c.screen(b), c.screen(d), rgba(kCorner[i], (exact[i] >= 0.0f ? 0.34f : 0.12f) * areas_p));
			segment(c, b, d, rgba(col::text, 0.85f), 2.0f);
			segment(c, P, at[i], rgba(col::text, mix(0.6f, 0.35f, mix_p)), 1.5f);
		}
		// Each part's share, in it when it's big enough to hold it.
		for (int i = 0; i < 3 && areas_p > 0.0f; ++i) {
			const ImVec2 b = at[(i + 1) % 3], d = at[(i + 2) % 3];
			if (exact[i] < 0.09f) continue;
			formula(c, c.screen(mul(add(add(P, b), d), 1.0f / 3.0f)), num(w[i]), fs, rgba(col::text, areas_p));
		}
		for (int i = 0; i < 3; ++i) {
			handle(c, at[i], rgba(kCorner[i], 1.0f), m_Hot == i);
			label_out(c, at[i], middle, 22.0f, kCornerName[i], rgba(kCorner[i], 1.0f));
		}
		// P: with what the three make of it, in the colours.
		if (mix_p > 0.0f) {
			const ImVec4 made(std::clamp(exact[0], 0.0f, 1.0f), std::clamp(exact[1], 0.0f, 1.0f), std::clamp(exact[2], 0.0f, 1.0f), 1.0f);
			c.dl->AddCircleFilled(c.screen(P), 17.0f * s, rgba(col::chrome, mix_p), 32);
			c.dl->AddCircleFilled(c.screen(P), 14.0f * s, rgba(made, mix_p), 32);
			c.dl->AddCircle(c.screen(P), 17.0f * s, rgba(m_Hot == 3 ? col::accent_text : col::text, mix_p), 32, 2.0f * s);
		}
		if (areas_p > 0.0f) handle(c, P, rgba(kLight, areas_p), m_Hot == 3);
		label_at(c, P, mix(11.0f, 22.0f, mix_p), mix(-13.0f, -18.0f, mix_p), "\\mathbf{P}", rgba(kLight, 1.0f));

		// P as the sum of the three corners, each by its weight.
		const auto signed_term = [&](int i) { return (w[i] < 0.0f ? "\\;-\\;" : i == 0 ? "" : "\\;+\\;") + num(std::abs(w[i])) + "\\,"; };
		pieces(c, { { "\\mathbf{P} = ", kLight }, { signed_term(0) + kCornerName[0], kCorner[0] }, { signed_term(1) + kCornerName[1], kCorner[1] },
			{ signed_term(2) + kCornerName[2], kCorner[2] } }, 1.0f);

		// The three along a bar as long as 1: outside the triangle, one goes back from past
		// it, and it's drawn smaller when that doesn't fit.
		const float reach = std::max(exact[0], 0.0f) + std::max(exact[1], 0.0f) + std::max(exact[2], 0.0f);
		const float bar = std::min(9.0f * c.scale, (c.p1.x - c.p0.x - 90.0f * s) / reach), h = 11.0f * s;
		const ImVec2 from((c.p0.x + c.p1.x - bar * reach) * 0.5f, c.p1.y - 34.0f * s);
		float x = from.x;
		for (int i = 0; i < 3; ++i) {
			if (exact[i] <= 0.0f) continue;
			const float wide = exact[i] * bar;
			c.dl->AddRectFilled(ImVec2(x, from.y - h), ImVec2(x + wide, from.y + h), rgba(kCorner[i], 0.55f));
			c.dl->AddRect(ImVec2(x, from.y - h), ImVec2(x + wide, from.y + h), rgba(kCorner[i], 1.0f), 0.0f, 0, 1.5f * s);
			// Its number in the middle, or beside the mark at 1 when it would fall on it.
			float at_x = x + wide * 0.5f;
			const float before_one = from.x + bar - x, after_one = x + wide - from.x - bar;
			const bool crossed = !inside && std::abs(at_x - from.x - bar) < 22.0f * s;
			if (crossed) at_x = from.x + bar + (before_one >= after_one ? -22.0f : 22.0f) * s;
			if ((crossed ? std::max(before_one, after_one) : wide) > (crossed ? 42.0f : 34.0f) * s) formula(c, ImVec2(at_x, from.y), num(w[i]), fs * 0.85f, rgba(col::text, 1.0f));
			x += wide;
		}
		for (int i = 0; i < 3; ++i) {
			if (exact[i] >= 0.0f) continue;
			const float wide = -exact[i] * bar;
			c.dl->AddRectFilled(ImVec2(x - wide, from.y + h + 3.0f * s), ImVec2(x, from.y + h + 9.0f * s), rgba(kCorner[i], 1.0f));
			x -= wide;
		}
		for (const float end : { from.x, from.x + bar }) c.dl->AddLine(ImVec2(end, from.y - h - 6.0f * s), ImVec2(end, from.y + h + 6.0f * s), rgba(col::text, 1.0f), 2.0f * s);
		formula(c, ImVec2(from.x - 10.0f * s, from.y), "0", fs * 0.9f, rgba(col::text_dim, 1.0f), 1.0f);
		if (reach < 1.02f) formula(c, ImVec2(from.x + bar + 10.0f * s, from.y), "1", fs * 0.9f, rgba(col::text_dim, 1.0f), 0.0f);
		else formula(c, ImVec2(from.x + bar, from.y - h - 15.0f * s), "1", fs * 0.9f, rgba(col::text_dim, 1.0f));

		if (exercise) {
			// Where the bar has to be cut.
			for (const float to : { m_Target[0], m_Target[0] + m_Target[1] }) {
				const ImVec2 tip(from.x + to * bar, from.y - h - 3.0f * s);
				c.dl->AddTriangleFilled(tip, ImVec2(tip.x - 6.0f * s, tip.y - 10.0f * s), ImVec2(tip.x + 6.0f * s, tip.y - 10.0f * s), rgba(kLight, 1.0f));
			}
			bool there = true;
			for (int i = 0; i < 3; ++i) there = there && std::abs(exact[i] - m_Target[i]) <= 0.02f;
			m_Exercise.solved = m_Touched && there;
			m_FlashAt = P;
		} else if (!inside) {
			sentence(c, 1, tr("Outside: a weight below 0."), rgba(col::text_dim, 1.0f));
		}
	}

	// ====================================================================
	// PERSPECTIVE MIX: halfway on the screen, and halfway on the surface
	// ====================================================================

	void FigureView::draw_perspective_mix(FigureCanvas& c, const Figure&) {
		const float s = c.s;
		slider(c, 0, "s", m_Along, 0.0f, 1.0f, 0.01f, rgba(kLight, 1.0f));
		drag_handles(c, 0.0f, 2);
		const ImVec2 E = kAboveEye;
		const float image_x = E.x + kAboveFocal;
		// Both ends in front of the image, and in what it sees.
		for (ImVec2& p : m_Handles) {
			p.x = std::clamp(p.x, image_x + 0.5f, 6.6f);
			const float reach = (p.x - E.x) / kAboveFocal * kAboveHalf * 0.94f;
			p.y = std::clamp(p.y, std::max(E.y - reach, -0.2f), std::min(E.y + reach, 2.7f));
		}
		const ImVec2 A = m_Handles[0], B = m_Handles[1];
		const float za = A.x - E.x, zb = B.x - E.x;
		// How far along the wall what is seen `on` of the way across it, and the other way.
		const auto along = [&](float on) { return (on / zb) / ((1.0f - on) / za + on / zb); };
		const auto across = [&](float t) { return t * zb / mix(za, zb, t); };
		const auto on_wall = [&](float t) { return add(A, mul(sub(B, A), t)); };
		const auto on_image = [&](ImVec2 p) { return ImVec2(image_x, E.y + kAboveFocal * (p.y - E.y) / (p.x - E.x)); };
		const float t = along(m_Along);

		// From above: the eye, the image, and the wall in planks as wide as each other.
		const ImVec4 plank[2] = { blend(col::info, col::chrome, 0.15f), blend(col::info, col::chrome, 0.62f) };
		const ImU32 dim = rgba(col::text_dim, 1.0f);
		for (int k = 0; k <= kPlanks; ++k) segment(c, E, on_wall(static_cast<float>(k) / kPlanks), rgba(col::text_faint, 0.42f), 1.0f);
		segment(c, { image_x, E.y - kAboveHalf }, { image_x, E.y + kAboveHalf }, rgba(col::text, 0.55f), 2.0f);
		for (int k = 0; k < kPlanks; ++k) {
			const ImVec2 p = on_wall(static_cast<float>(k) / kPlanks), q = on_wall(static_cast<float>(k + 1) / kPlanks);
			segment(c, p, q, rgba(plank[k % 2], 1.0f), 8.0f);
			segment(c, on_image(p), on_image(q), rgba(plank[k % 2], 1.0f), 8.0f);
		}
		const ImVec2 M = on_wall(t);
		segment(c, E, M, rgba(kLight, 0.95f), 2.0f);
		dot_at(c, on_image(M), rgba(kLight, 1.0f), 5.0f);
		dot_at(c, M, rgba(kLight, 1.0f), 5.5f);
		{
			const ImVec2 e = c.screen(E);
			const float b = 13.0f * s;
			c.dl->AddTriangleFilled(e, ImVec2(e.x - b * 1.6f, e.y - b), ImVec2(e.x - b * 1.6f, e.y + b), rgba(col::text_dim, 0.6f));
			c.dl->AddCircleFilled(e, 5.0f * s, rgba(col::text, 1.0f), 16);
		}
		small_words(c, ImVec2(c.screen({ image_x, 0.0f }).x, c.screen({ 0.0f, E.y - kAboveHalf }).y + 5.0f * s), tr("image"), dim, true);
		handle(c, A, rgba(col::text, 1.0f), m_Hot == 0);
		handle(c, B, rgba(col::text, 1.0f), m_Hot == 1);
		// Their names off the wall, however it's turned: the higher end's over it.
		label_at(c, A, -6.0f, A.y >= B.y ? -16.0f : 16.0f, "\\mathbf{A}", rgba(col::text, 1.0f));
		label_at(c, B, -6.0f, A.y >= B.y ? 16.0f : -16.0f, "\\mathbf{B}", rgba(col::text, 1.0f));

		// The wall as the image has it, twice: its planks spread evenly over it, and as they are.
		const auto wall = [&](float x0, float x1, const char* name, bool evenly, float mark) {
			constexpr float kTop = -1.3f, kFloor = -2.7f;
			const float mid = 0.5f * (kTop + kFloor), tall = 0.5f * (kTop - kFloor);
			// Its height goes by the distance; the nearer end fills the strip.
			const float nearest = std::min(za, zb), ha = tall * nearest / za, hb = tall * nearest / zb;
			const auto x_of = [&](float on) { return mix(x0, x1, on); };
			const auto h_of = [&](float on) { return mix(ha, hb, on); };
			constexpr int kRows = 3;
			for (int k = 0; k < kPlanks; ++k) {
				const float a = static_cast<float>(k) / kPlanks, b = static_cast<float>(k + 1) / kPlanks;
				const float p = evenly ? a : across(a), q = evenly ? b : across(b);
				for (int r = 0; r < kRows; ++r) {
					const float up = 1.0f - 2.0f * static_cast<float>(r) / kRows, down = 1.0f - 2.0f * static_cast<float>(r + 1) / kRows;
					c.dl->AddQuadFilled(c.screen({ x_of(p), mid + h_of(p) * up }), c.screen({ x_of(q), mid + h_of(q) * up }), c.screen({ x_of(q), mid + h_of(q) * down }),
						c.screen({ x_of(p), mid + h_of(p) * down }), rgba(plank[(k + r) % 2], 1.0f));
				}
			}
			const float x = x_of(m_Along), h = h_of(m_Along);
			c.dl->AddLine(c.screen({ x, mid + h + 0.12f }), c.screen({ x, mid - h - 0.12f }), rgba(kLight, 1.0f), 2.5f * s);
			small_words(c, ImVec2(c.screen({ x0, 0.0f }).x, c.screen({ 0.0f, kTop }).y - ui::kFontSizeSmall * s * 1.55f), name, dim);
			label_at(c, { x, mid - h - 0.12f }, -8.0f, 16.0f, num(rounded(mark)), rgba(kLight, 1.0f), 1.0f, 0.9f);
		};
		wall(-6.6f, -0.4f, tr("mixed in equal parts"), true, m_Along);
		wall(0.4f, 6.6f, tr("counting the distance"), false, t);

		sentence(c, 0, fmt(tr("On the image, %s of the way from A to B. On the wall, %s."), num(rounded(m_Along)).c_str(), num(rounded(t)).c_str()), rgba(col::text, 1.0f));
	}

	// ====================================================================
	// DEPTH BUFFER: three triangles, and which one each pixel shows
	// ====================================================================

	void FigureView::draw_depth_buffer(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool kept = f.shows("distance");
		const float kept_p = part("distance", kept);
		const Blades& all = blades();
		const ImVec4 paint[3] = { col::info, col::warning, col::success };

		// They are painted in order, and again after a while; from the start with another order.
		const float each = kept ? 1.9f : 0.9f;
		m_Play += m_Dt;
		if (m_Play > 3.0f * each + 9.0f) m_Play = 0.0f;
		const int painted = std::min(static_cast<int>(m_Play / each), 3);
		const float coming = painted < 3 ? ui::ease_in_out(std::min(1.0f, std::fmod(m_Play, each) / (0.5f * each))) : 0.0f;
		const int now = painted < 3 ? m_Order[painted] : -1;

		// What each pixel has so far: a triangle, or none. With the distances kept, one goes
		// where it's nearer than what was there; without them, over it all.
		std::vector<int> shown(all.tiles.size(), -1);
		const auto goes = [&](size_t t, int k) {
			const Tile& tile = all.tiles[t];
			return tile.z[k] < FLT_MAX && (!kept || shown[t] < 0 || tile.z[k] < tile.z[shown[t]]);
		};
		int wrong = 0, passed = 0;
		for (size_t t = 0; t < all.tiles.size(); ++t) {
			for (int i = 0; i < painted; ++i)
				if (goes(t, m_Order[i])) shown[t] = m_Order[i];
			if (now >= 0 && goes(t, now)) ++passed;
			if (painted == 3 && shown[t] != all.tiles[t].nearest) ++wrong;
		}

		// Two panels with the same pixels: what is painted, and beside it what there is to see
		// or, once they are kept, the distances.
		constexpr float kHalfX = 0.5f * kTilesX * kTile, kHalfY = 0.5f * kTilesY * kTile, kDown = -0.25f;
		int hover = -1;
		const auto image = [&](float x, const char* name, auto cell) {
			FigureCanvas p = c;
			p.centre = c.screen({ x, kDown });
			p.p0 = p.screen({ -kHalfX, kHalfY });
			p.p1 = p.screen({ kHalfX, -kHalfY });
			c.dl->AddRectFilled(p.p0, p.p1, rgba(col::field, 1.0f));
			for (int j = 0; j < kTilesY; ++j)
				for (int i = 0; i < kTilesX; ++i) {
					const ImVec2 at = tile_centre(i, j);
					const ImVec2 a = p.screen({ at.x - 0.5f * kTile, at.y + 0.5f * kTile }), b = p.screen({ at.x + 0.5f * kTile, at.y - 0.5f * kTile });
					cell(static_cast<size_t>(j * kTilesX + i), a, b);
					if (c.hovered && c.mouse.x >= a.x && c.mouse.x < b.x && c.mouse.y >= a.y && c.mouse.y < b.y) hover = j * kTilesX + i;
				}
			const ImU32 line = rgba(col::chrome, 0.6f);
			for (int i = 0; i <= kTilesX; ++i) c.dl->AddLine(p.screen({ i * kTile - kHalfX, -kHalfY }), p.screen({ i * kTile - kHalfX, kHalfY }), line, 1.0f);
			for (int j = 0; j <= kTilesY; ++j) c.dl->AddLine(p.screen({ -kHalfX, j * kTile - kHalfY }), p.screen({ kHalfX, j * kTile - kHalfY }), line, 1.0f);
			small_words(c, ImVec2(p.p0.x, p.p0.y - ui::kFontSizeSmall * 1.35f * s), name, rgba(col::text_dim, 1.0f));
			return p;
		};
		const ImVec4 none = col::field;
		const FigureCanvas left = image(-3.45f, tr("as it is painted"), [&](size_t t, ImVec2 a, ImVec2 b) {
			ImVec4 colour = shown[t] < 0 ? none : blend(none, paint[shown[t]], 0.8f);
			if (now >= 0 && goes(t, now)) colour = blend(colour, paint[now], 0.8f * coming);
			if (colour.x != none.x || colour.y != none.y) c.dl->AddRectFilled(a, b, ImGui::GetColorU32(colour));
			// Behind what was there: left as it was.
			if (now >= 0 && kept && all.tiles[t].z[now] < FLT_MAX && !goes(t, now)) {
				const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
				const float r = 0.22f * (b.x - a.x);
				c.dl->AddLine(ImVec2(m.x - r, m.y - r), ImVec2(m.x + r, m.y + r), rgba(paint[now], coming), 2.0f * s);
				c.dl->AddLine(ImVec2(m.x - r, m.y + r), ImVec2(m.x + r, m.y - r), rgba(paint[now], coming), 2.0f * s);
			}
		});
		const FigureCanvas right = image(3.45f, kept ? tr("the distance kept in each pixel") : tr("as it should be"), [&](size_t t, ImVec2 a, ImVec2 b) {
			const Tile& tile = all.tiles[t];
			if (kept_p < 1.0f && tile.nearest >= 0) c.dl->AddRectFilled(a, b, ImGui::GetColorU32(blend(none, paint[tile.nearest], 0.8f * (1.0f - kept_p))));
			if (kept_p <= 0.0f) return;
			const int has = now >= 0 && coming > 0.5f && goes(t, now) ? now : shown[t];
			if (has < 0) return;
			const float z = tile.z[has], light = 1.0f - (z - kBladeNear) / (kBladeFar - kBladeNear);
			const float v = mix(0.27f, 0.93f, light);
			c.dl->AddRectFilled(a, b, rgba(ImVec4(v, v, v, 1.0f), kept_p));
			const std::string digit = std::to_string(static_cast<int>(std::lround(z)));
			const float size = 0.72f * (b.y - a.y);
			const ImVec2 wide = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, digit.c_str());
			c.dl->AddText(ImGui::GetFont(), size, ImVec2((a.x + b.x - wide.x) * 0.5f, (a.y + b.y - wide.y) * 0.5f),
				light > 0.42f ? rgba(col::chrome, kept_p) : rgba(col::text, kept_p), digit.c_str());
		});

		// The wrong ones, each with the colour it should have in it.
		for (size_t t = 0; t < all.tiles.size() && painted == 3; ++t) {
			if (shown[t] == all.tiles[t].nearest) continue;
			const ImVec2 at = left.screen(tile_centre(static_cast<int>(t) % kTilesX, static_cast<int>(t) / kTilesX));
			const float r = 0.5f * kTile * c.scale - 1.5f * s, in = 0.4f * r;
			c.dl->AddRect(ImVec2(at.x - r, at.y - r), ImVec2(at.x + r, at.y + r), rgba(col::danger, 1.0f), 0.0f, 0, 2.0f * s);
			c.dl->AddRectFilled(ImVec2(at.x - in, at.y - in), ImVec2(at.x + in, at.y + in), rgba(paint[all.tiles[t].nearest], 1.0f));
		}

		// Each triangle's number, on the pixels that are only its own.
		for (int k = 0; k < 3; ++k) {
			const bool there = k == now || std::find(m_Order, m_Order + painted, k) != m_Order + painted;
			const ImVec2 at = mul(add(add(all.at[k][0], all.at[k][1]), all.at[k][2]), 1.0f / 3.0f);
			const auto number = [&](const FigureCanvas& p, float alpha) {
				if (alpha <= 0.01f) return;
				c.dl->AddCircleFilled(p.screen(at), 11.0f * s, rgba(col::chrome, 0.9f * alpha), 24);
				formula(p, p.screen(at), std::to_string(k + 1), c.fs, rgba(paint[k], alpha));
			};
			number(left, there ? 1.0f : 0.0f);
			number(right, 1.0f - kept_p);
		}

		// The one under the mouse goes to the end of the order when it's clicked.
		const bool on_left = c.mouse.x < (left.p1.x + right.p0.x) * 0.5f;
		const int hot = hover >= 0 && on_left ? shown[static_cast<size_t>(hover)] : -1;
		if (hot >= 0) {
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			const ImVec2* v = all.at[hot];
			c.dl->AddTriangle(left.screen(v[0]), left.screen(v[1]), left.screen(v[2]), rgba(col::text, 0.9f), 2.0f * s);
			if (c.pressed && !c.taken) {
				std::rotate(std::find(m_Order, m_Order + 3, hot), std::find(m_Order, m_Order + 3, hot) + 1, m_Order + 3);
				m_Play = 0.0f;
				m_Touched = c.taken = true;
			}
		}
		if (hover >= 0) {
			const ImVec2 at = tile_centre(hover % kTilesX, hover / kTilesX);
			for (const FigureCanvas* p : { &left, &right })
				c.dl->AddRect(p->screen({ at.x - 0.5f * kTile, at.y + 0.5f * kTile }), p->screen({ at.x + 0.5f * kTile, at.y - 0.5f * kTile }), rgba(col::text, 1.0f), 0.0f, 0, 2.0f * s);
			const Tile& tile = all.tiles[static_cast<size_t>(hover)];
			std::vector<int> here;
			for (int k = 0; k < 3; ++k)
				if (tile.z[k] < FLT_MAX) here.push_back(k);
			const auto far_away = [&](int k) { return num(rounded(tile.z[k])); };
			if (here.size() == 1) sentence(c, -1, fmt(tr("Here, triangle %d alone, %s away."), here[0] + 1, far_away(here[0]).c_str()), rgba(col::text_dim, 1.0f));
			if (here.size() == 2) sentence(c, -1, fmt(tr("Here, triangle %d is %s away, and triangle %d, %s."), here[0] + 1, far_away(here[0]).c_str(),
				here[1] + 1, far_away(here[1]).c_str()), rgba(col::text_dim, 1.0f));
		}

		const ImU32 words = rgba(col::text, 1.0f);
		if (now >= 0 && !kept) sentence(c, 0, fmt(tr("Painting triangle %d, over what there is."), now + 1), words);
		else if (now >= 0) sentence(c, 0, fmt(tr("Triangle %d: %d of its %d pixels are nearer than what was there."), now + 1, passed, all.size[now]), words);
		else if (!kept) sentence(c, 0, fmt(tr("In the order %d, %d, %d there are %d wrong pixels. Click a triangle to paint it last."),
			m_Order[0] + 1, m_Order[1] + 1, m_Order[2] + 1, wrong), words);
		else sentence(c, 0, fmt(tr("In the order %d, %d, %d all is right. Click a triangle to paint it last: nothing changes."),
			m_Order[0] + 1, m_Order[1] + 1, m_Order[2] + 1), words);
	}

	// ====================================================================
	// DEPTH STEPS: how finely distances are kept, near and far
	// ====================================================================

	void FigureView::draw_depth_steps(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool exercise = m_Goal == "apart" && !m_Target.empty();
		const float scene_p = part("surfaces", exercise || f.shows("surfaces"));
		slider(c, 0, "n", m_Near, 0.1f, 5.0f, 0.05f, rgba(col::accent_text, 1.0f));
		const float n = m_Near;
		const Apart scene = kApart[exercise ? std::clamp(static_cast<int>(m_Target[0]), 1, static_cast<int>(std::size(kApart))) - 1 : 0];

		// The distance across; over it, the number that is stored for it, from 0 to 1.
		constexpr float kLeft = -5.75f, kUnit = 0.592f, kZero = -0.15f, kOne = 2.65f, kStripTop = -0.5f, kStripLow = -0.9f, kGround = -2.6f;
		const auto x_of = [&](float z) { return kLeft + z * kUnit; };
		const auto y_of = [&](float d) { return mix(kZero, kOne, d); };
		const ImU32 axis = rgba(col::text_faint, 1.0f), dim = rgba(col::text_dim, 1.0f);
		segment(c, { kLeft, kZero }, { x_of(kFarPlane) + 0.15f, kZero }, axis, 1.5f);
		segment(c, { kLeft, kZero }, { kLeft, kOne + 0.15f }, axis, 1.5f);

		// Each step, as high as the others, goes across to the curve and down to the distance
		// it starts at.
		for (int k = 1; k <= kSteps; ++k) {
			const float z = step_start(k, n), y = y_of(static_cast<float>(k) / kSteps);
			segment(c, { kLeft, y }, { x_of(z), y }, rgba(col::text_faint, 0.4f), 1.0f);
			segment(c, { x_of(z), y }, { x_of(z), kStripTop }, rgba(col::text_faint, 0.4f), 1.0f);
		}
		constexpr int kPoints = 160;
		for (int i = 0; i < kPoints; ++i) {
			const auto at = [&](int k) {
				const float d = static_cast<float>(k) / kPoints;
				return ImVec2(x_of(1.0f / (1.0f / n - d * (1.0f / n - 1.0f / kFarPlane))), y_of(d));
			};
			segment(c, at(i), at(i + 1), rgba(col::accent_text, 1.0f), 2.5f);
		}
		formula(c, add(c.screen({ kLeft, kZero }), ImVec2(-8.0f * s, 0.0f)), "0", c.fs * 0.85f, dim, 1.0f);
		formula(c, add(c.screen({ kLeft, kOne }), ImVec2(-8.0f * s, 0.0f)), "1", c.fs * 0.85f, dim, 1.0f);
		small_words(c, add(c.screen({ kLeft, kOne + 0.15f }), ImVec2(8.0f * s, -ui::kFontSizeSmall * 0.9f * s)), tr("the number kept"), dim);

		// The steps along the distance: the surfaces' own, by whether it's one or two.
		const int one = step_of(scene.first, n), two = step_of(scene.second, n);
		const bool apart = one != two, cut = n > scene.ball + 1e-4f;
		for (int k = 0; k < kSteps; ++k) {
			const ImVec2 a = c.screen({ x_of(step_start(k, n)), kStripTop }), b = c.screen({ x_of(step_start(k + 1, n)), kStripLow });
			ImVec4 colour = blend(col::accent_text, col::chrome, k % 2 == 0 ? 0.45f : 0.72f);
			if (k == one || k == two) colour = blend(colour, blend(apart ? col::success : col::danger, col::chrome, k == two && apart ? 0.35f : 0.1f), 0.85f * scene_p);
			c.dl->AddRectFilled(a, b, ImGui::GetColorU32(colour));
		}
		for (int z = 0; z <= 20; z += 5) small_words(c, add(c.screen({ x_of(static_cast<float>(z)), kStripLow }), ImVec2(0.0f, 3.0f * s)), std::to_string(z), dim, true);

		// The near plane, down through it all; and under the steps, the scene from the side.
		dashed(c, { x_of(n), kOne + 0.1f }, { x_of(n), scene_p > 0.5f ? kGround : kStripLow }, rgba(col::accent_text, 0.9f), 1.5f);
		if (scene_p > 0.0f) {
			segment(c, { kLeft, kGround }, { x_of(kFarPlane), kGround }, rgba(col::text_faint, scene_p), 1.5f);
			const ImVec2 e = c.screen({ kLeft, kGround + 0.55f });
			const float b = 11.0f * s;
			c.dl->AddTriangleFilled(e, ImVec2(e.x - b * 1.5f, e.y - b), ImVec2(e.x - b * 1.5f, e.y + b), rgba(col::text_dim, 0.6f * scene_p));
			c.dl->AddCircleFilled(e, 4.5f * s, rgba(col::text, scene_p), 16);
			const float r = 0.3f;
			const ImVec2 ball = c.screen({ x_of(scene.ball) + r, kGround + r });
			c.dl->AddCircleFilled(ball, r * c.scale, rgba(cut ? col::danger : kLight, (cut ? 0.25f : 0.85f) * scene_p), 32);
			if (cut) c.dl->AddCircle(ball, r * c.scale, rgba(col::danger, scene_p), 32, 1.5f * s);
			for (const float z : { scene.first, scene.second }) {
				const ImVec4 colour = apart ? col::success : col::danger;
				segment(c, { x_of(z), kGround }, { x_of(z), kStripTop }, rgba(colour, 0.35f * scene_p), 1.5f);
				segment(c, { x_of(z), kGround }, { x_of(z), kGround + 1.0f }, rgba(colour, scene_p), 5.0f);
				small_words(c, add(c.screen({ x_of(z), kGround }), ImVec2(0.0f, 3.0f * s)), num(z), rgba(col::text_dim, scene_p), true);
			}
			small_words(c, add(c.screen({ x_of(scene.ball) + r, kGround }), ImVec2(0.0f, 3.0f * s)), num(scene.ball), rgba(col::text_dim, scene_p), true);
		}

		const ImU32 words = rgba(col::text, 1.0f);
		if (scene_p > 0.5f) {
			if (cut) sentence(c, 0, tr("The ball is nearer than the near plane: it's cut off."), rgba(col::warning, 1.0f));
			else if (apart) sentence(c, 0, fmt(tr("One in step %d and the other in step %d: told apart."), one + 1, two + 1), words);
			else sentence(c, 0, fmt(tr("Both in step %d of %d: it's as if they were at the same distance."), one + 1, kSteps), words);
		} else {
			sentence(c, 0, fmt(tr("%d steps, and the last one takes from %s to %s."), kSteps, num(rounded(step_start(kSteps - 1, n), 0.1f)).c_str(), num(kFarPlane).c_str()), words);
		}
		if (exercise) {
			m_Exercise.solved = m_Touched && apart && !cut;
			m_FlashAt = { x_of(0.5f * (scene.first + scene.second)), kGround + 0.5f };
		}
	}

	// ====================================================================
	// JOURNEY: a corner on its own axes, the world's, the camera's, the screen
	// ====================================================================

	void FigureView::draw_journey(FigureCanvas& c, const Figure& f) {
		if (f.shows("programs")) {
			draw_programs(c);
			return;
		}
		const float s = c.s, fs = c.fs;
		constexpr float kIn = 0.55f, kOut = 6.9f, kHigh = 3.55f, kTop = 3.62f, kLowTop = kTop - kHigh - 0.75f;
		const FigureCanvas own = panel(c, { -kOut, kTop - kHigh }, { -kIn, kTop }, 1.0f, tr("on the house's own axes"), false);
		const FigureCanvas world = panel(c, { kIn, kTop - kHigh }, { kOut, kTop }, 1.0f, tr("in the world"), false);
		const FigureCanvas seen = panel(c, { -kOut, kLowTop - kHigh }, { -kIn, kLowTop }, 1.0f, tr("on the camera's axes"), false);
		const FigureCanvas image = panel(c, { kIn, kLowTop - kHigh }, { kOut, kLowTop }, 1.0f, tr("on the screen"), false);
		const View3 own_v = make_view(own, 0.55f, 0.38f, { 0.0f, 0.55f, 0.0f }, 4.7f);
		const View3 world_v = make_view(world, 0.35f, 0.6f, { 0.0f, 0.55f, 0.9f }, 9.2f);
		const View3 seen_v = make_view(seen, 1.05f, 0.42f, { 0.3f, -0.1f, -3.5f }, 7.4f);

		// The house, dragged over the ground, and turned by the tip of its x axis; and the
		// camera, dragged at its height.
		const auto house_x = [&] { return V3{ std::cos(radians(m_Turn)), 0.0f, -std::sin(radians(m_Turn)) }; };
		constexpr float kReach = 2.1f;
		const auto spot = [&](int i) {
			const V3 h{ m_Handles[0].x, 0.0f, m_Handles[0].y };
			return i == 0 ? h : i == 1 ? h + house_x() * kReach : V3{ m_Handles[1].x, kShotHigh, m_Handles[1].y };
		};
		m_Hot = -1;
		float best = 14.0f * s;
		for (int i = 0; i < 3; ++i) {
			const float d = length(sub(c.mouse, world_v.screen(spot(i))));
			if (world.hovered && d < best) {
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
			if (at_level(world_v, c.mouse, m_Drag == 2 ? kShotHigh : 0.0f, g)) {
				const auto half_steps = [](float v, float reach) { return std::clamp(std::round(v * 2.0f) * 0.5f, -reach, reach); };
				if (m_Drag == 0) m_Handles[0] = { half_steps(g.x, 2.0f), half_steps(g.z, 2.0f) };
				if (m_Drag == 1) m_Turn = std::round(degrees(std::atan2(-(g.z - m_Handles[0].y), g.x - m_Handles[0].x)) / 15.0f) * 15.0f;
				if (m_Drag == 2) {
					// Neither in the house nor too far to be on the panel.
					const ImVec2 at{ half_steps(g.x, 4.0f), half_steps(g.z, 5.0f) };
					if (length(at) >= 3.9f && at.y >= 0.0f) m_Handles[1] = at;
				}
			}
			m_Hot = m_Drag;
			m_Touched = true;
		}
		if (m_Hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		const bool dragging = m_Drag >= 0 && c.active, camera_moves = dragging && m_Drag == 2;

		// The same corner four times.
		const V3 origin = spot(0), eye = spot(2), ax = house_x(), az{ std::sin(radians(m_Turn)), 0.0f, std::cos(radians(m_Turn)) };
		const V3 back = normalize3(eye - kShotAt), right = normalize3(cross3({ 0.0f, 1.0f, 0.0f }, back)), up = cross3(back, right);
		const auto to_world = [&](V3 p) { return origin + ax * p.x + V3{ 0.0f, p.y, 0.0f } + az * p.z; };
		const auto to_camera = [&](V3 p) { return V3{ dot3(p - eye, right), dot3(p - eye, up), dot3(p - eye, back) }; };
		const auto to_pixel = [&](V3 p) { return ImVec2(kShotWide * 0.5f + kShotFocal * p.x / -p.z, kShotTall * 0.5f - kShotFocal * p.y / -p.z); };
		const V3 q = kHouse[kHouseQ], q_world = to_world(q), q_seen = to_camera(q_world);
		const ImVec2 q_pixel = to_pixel(q_seen);

		// What happens now: a matrix after another, or what the mouse is moving.
		m_Play += m_Dt;
		const int now = dragging ? -1 : static_cast<int>(m_Play / 3.6f) % 3;
		const char* const names[3] = { "x", "y", "z" };
		const auto told = [&](const FigureCanvas& p, const std::string& where, bool changes) {
			formula(p, ImVec2(p.p0.x + 12.0f * s, p.p1.y - 15.0f * s), "\\mathbf{Q} = " + where, fs, rgba(changes ? kLight : col::text, 1.0f), 0.0f);
		};
		const auto corner = [&](ImVec2 at) {
			c.dl->AddCircleFilled(at, 5.0f * s, rgba(kLight, 1.0f), 20);
			c.dl->AddCircle(at, 5.0f * s, rgba(col::chrome, 1.0f), 20, 1.5f * s);
			label(c, ImVec2(at.x + 9.0f * s, at.y - 7.0f * s), "\\mathbf{Q}", fs, rgba(kLight, 1.0f));
		};
		const V3 plain[3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };

		// On its own axes: always the same.
		c.dl->PushClipRect(own.p0, own.p1, true);
		ground_grid(own, own_v, 2, 1.0f);
		small_axes(own, own_v, {}, plain, 1.8f, names, 1.0f);
		draw_house(own, [&](V3 p) { return own_v.screen(p); }, 0.72f);
		corner(own_v.screen(q));
		c.dl->PopClipRect();
		told(own, triple(q), false);

		// In the world, with the camera.
		c.dl->PushClipRect(world.p0, world.p1, true);
		ground_grid(world, world_v, 5, 1.0f);
		const bool house_behind = dot3(origin, world_v.fwd) > 0.0f; // of the world's axes
		if (!house_behind) small_axes(world, world_v, {}, plain, 1.6f, names, 1.0f);
		draw_house(world, [&](V3 p) { return world_v.screen(to_world(p)); }, 0.72f);
		if (house_behind) small_axes(world, world_v, {}, plain, 1.6f, names, 1.0f);
		arrow_s(world, world_v.screen(origin), world_v.screen(spot(1)), rgba(col::axis_x, 0.9f), 2.0f);
		const auto shot = [&](V3 e, V3 r, V3 u, V3 w, const View3& v) {
			const V3 middle = e - w * 0.9f;
			const float h = 0.9f * 0.5f * kShotTall / kShotFocal, wide = h * kShotWide / kShotTall;
			const ImVec2 k[4] = { v.screen(middle + r * wide + u * h), v.screen(middle - r * wide + u * h), v.screen(middle - r * wide - u * h), v.screen(middle + r * wide - u * h) };
			for (const ImVec2& at : k) c.dl->AddLine(v.screen(e), at, rgba(col::text_dim, 1.0f), 1.5f * s);
			c.dl->AddQuadFilled(k[0], k[1], k[2], k[3], rgba(col::text, 0.16f));
			c.dl->AddQuad(k[0], k[1], k[2], k[3], rgba(col::text, 0.9f), 1.5f * s);
		};
		dashed_s(world, world_v.screen(eye), world_v.screen({ eye.x, 0.0f, eye.z }), rgba(col::text_faint, 1.0f));
		shot(eye, right, up, back, world_v);
		corner(world_v.screen(q_world));
		for (int i = 0; i < 3; ++i) {
			const ImVec2 at = world_v.screen(spot(i));
			c.dl->AddCircleFilled(at, 5.5f * s, rgba(i == 1 ? col::axis_x : col::text, 1.0f), 20);
			c.dl->AddCircle(at, 5.5f * s, rgba(col::chrome, 1.0f), 20, 1.5f * s);
			if (m_Hot == i) c.dl->AddCircle(at, 13.0f * s, rgba(col::accent, 0.75f), 24, 1.5f * s);
		}
		c.dl->PopClipRect();
		const auto short_triple = [](V3 v) { return triple({ rounded(v.x), rounded(v.y), rounded(v.z) }); };
		told(world, short_triple(q_world), dragging && !camera_moves);

		// On the camera's axes: it's the camera that stands still.
		c.dl->PushClipRect(seen.p0, seen.p1, true);
		dashed_s(seen, seen_v.screen({}), seen_v.screen({ 0.0f, 0.0f, -8.0f }), rgba(col::text_faint, 0.9f));
		small_axes(seen, seen_v, {}, plain, 1.3f, names, 1.0f);
		draw_house(seen, [&](V3 p) { return seen_v.screen(to_camera(to_world(p))); }, 0.72f);
		shot({}, plain[0], plain[1], plain[2], seen_v);
		corner(seen_v.screen(q_seen));
		c.dl->PopClipRect();
		told(seen, short_triple(q_seen), dragging);

		// On the screen, in pixels from its top left corner.
		const float unit_px = std::min((image.p1.x - image.p0.x - 24.0f * s) / kShotWide, (image.p1.y - image.p0.y - 58.0f * s) / kShotTall);
		const ImVec2 shot0(image.centre.x - 0.5f * kShotWide * unit_px, image.p0.y + 27.0f * s), shot1(shot0.x + kShotWide * unit_px, shot0.y + kShotTall * unit_px);
		const auto on_shot = [&](V3 p) { return add(shot0, mul(to_pixel(to_camera(to_world(p))), unit_px)); };
		c.dl->AddRectFilled(shot0, shot1, ImGui::GetColorU32(blend(col::field, col::info, 0.16f)));
		c.dl->PushClipRect(shot0, shot1, true);
		draw_house(image, on_shot, 0.95f);
		corner(on_shot(q));
		c.dl->PopClipRect();
		c.dl->AddRect(shot0, shot1, rgba(col::text, 0.9f), 0.0f, 0, 1.5f * s);
		told(image, "(" + std::to_string(std::lround(q_pixel.x)) + ", " + std::to_string(std::lround(q_pixel.y)) + ")", dragging);
		formula(image, ImVec2(image.p1.x - 12.0f * s, image.p1.y - 15.0f * s), fmt("%.0f \\times %.0f", kShotWide, kShotTall), fs * 0.85f, rgba(col::text_faint, 1.0f), 1.0f);

		// From one to the next: the three matrices.
		const auto colour = [&](int i) { return rgba(now == i ? col::accent_text : col::text_dim, 1.0f); };
		const float upper = kTop - 0.5f * kHigh, lower = kLowTop - 0.5f * kHigh, between = 0.5f * (kTop - kHigh + kLowTop), far_x = 0.5f * (kIn + kOut);
		arrow(c, { -kIn + 0.1f, upper }, { kIn - 0.1f, upper }, colour(0), now == 0 ? 3.0f : 2.0f);
		segment(c, { far_x, kTop - kHigh }, { far_x, between }, colour(1), now == 1 ? 3.0f : 2.0f);
		segment(c, { far_x, between }, { -far_x, between }, colour(1), now == 1 ? 3.0f : 2.0f);
		arrow(c, { -far_x, between }, { -far_x, kLowTop }, colour(1), now == 1 ? 3.0f : 2.0f);
		arrow(c, { -kIn + 0.1f, lower }, { kIn - 0.1f, lower }, colour(2), now == 2 ? 3.0f : 2.0f);
		label_at(c, { 0.0f, upper }, -7.0f, -14.0f, "M", colour(0));
		label_at(c, { 0.0f, between }, -5.0f, 5.0f, "V", colour(1));
		label_at(c, { 0.0f, lower }, -5.0f, -14.0f, "P", colour(2));

		const ImU32 words = rgba(col::text, 1.0f);
		if (camera_moves) sentence(c, 0, tr("The camera moves: Q's place on the house and in the world stays, and the other two change."), words);
		else if (dragging) sentence(c, 0, tr("The house moves: Q's place on it stays, and the other three change."), words);
		else sentence(c, 0, now == 0 ? tr("M, the model matrix: from the house's own axes to the world's.")
			: now == 1 ? tr("V, the view matrix: from the world's axes to the camera's.")
			: tr("P, the projection, and a division by the distance: from the camera's axes to a pixel."), words);
	}

	// What of all that the reader writes, and what the graphics card does by itself.
	void FigureView::draw_programs(FigureCanvas& c) {
		const float s = c.s;
		constexpr int kStages = 5, kGridX = 9, kGridY = 9;
		constexpr float kWide = 2.35f, kGap = 0.45f, kTop = 1.75f, kLow = -1.15f, kDot = 0.23f;
		constexpr float kEach = 3.4f;
		m_Play += m_Dt;
		const int now = static_cast<int>(m_Play / kEach) % kStages;
		const float along = std::fmod(m_Play, kEach) / kEach;

		// The triangle all of them have: a corner of it out of what can be seen, past `kEdge`.
		const ImVec2 A{ -0.9f, -0.75f }, B{ 1.2f, -0.2f }, C{ -0.15f, 0.95f };
		constexpr float kEdge = 0.8f;
		const auto cut_at = [&](ImVec2 from, ImVec2 to) { return add(from, mul(sub(to, from), (kEdge - from.x) / (to.x - from.x))); };
		const ImVec2 left[4] = { A, cut_at(A, B), cut_at(C, B), C };
		struct Dot {
			ImVec2 at;
			ImVec4 colour;
			bool hidden;
		};
		std::vector<Dot> dots;
		const float whole = side(A, B, C);
		const ImVec2 ball{ -0.55f, -0.35f }; // something nearer, already painted
		constexpr float kBall = 0.55f;
		for (int j = kGridY - 1; j >= 0; --j)
			for (int i = 0; i < kGridX; ++i) {
				const ImVec2 p{ (static_cast<float>(i) - 0.5f * (kGridX - 1)) * kDot, (static_cast<float>(j) - 0.5f * (kGridY - 1)) * kDot };
				if (p.x > kEdge || !covers(A, B, C, p)) continue;
				const float w[3] = { side(B, C, p) / whole, side(C, A, p) / whole, side(A, B, p) / whole };
				ImVec4 colour{ 0.0f, 0.0f, 0.0f, 1.0f };
				for (int k = 0; k < 3; ++k) colour = ImVec4(colour.x + w[k] * kCorner[k].x, colour.y + w[k] * kCorner[k].y, colour.z + w[k] * kCorner[k].z, 1.0f);
				dots.push_back({ p, colour, length(sub(p, ball)) < kBall });
			}
		const int pixels = static_cast<int>(dots.size());
		const int nearer = static_cast<int>(std::count_if(dots.begin(), dots.end(), [](const Dot& d) { return !d.hidden; }));

		const struct {
			const char* name;
			bool yours;
			std::string runs;
		} stages[kStages] = { { tr("vertex shader"), true, tr("3 corners") }, { tr("cut and divide"), false, tr("1 triangle") },
			{ tr("which pixels"), false, fmt(tr("%d pixels"), pixels) }, { tr("fragment shader"), true, fmt(tr("%d pixels"), pixels) },
			{ tr("which are nearer"), false, fmt(tr("%d of %d pixels"), nearer, pixels) } };
		const float from = -0.5f * (kStages * kWide + (kStages - 1) * kGap);
		for (int k = 0; k < kStages; ++k) {
			const bool active = k == now;
			const ImVec4 tone = stages[k].yours ? col::accent_text : col::text_dim;
			const float x0 = from + static_cast<float>(k) * (kWide + kGap);
			const ImVec2 a = c.screen({ x0, kTop }), b = c.screen({ x0 + kWide, kLow });
			c.dl->AddRectFilled(a, b, rgba(stages[k].yours ? col::accent : col::field, stages[k].yours ? 0.16f : 0.7f), 6.0f * s);
			c.dl->AddRect(a, b, rgba(tone, active ? 1.0f : 0.45f), 6.0f * s, 0, (active ? 2.5f : 1.2f) * s);
			small_words(c, ImVec2((a.x + b.x) * 0.5f, a.y - (ui::kFontSizeSmall + 9.0f) * s), stages[k].name, rgba(tone, 1.0f), true);
			small_words(c, ImVec2((a.x + b.x) * 0.5f, b.y + 7.0f * s), stages[k].runs, rgba(active ? col::text : col::text_dim, 1.0f), true);
			if (k + 1 < kStages) arrow(c, { x0 + kWide + 0.04f, 0.5f * (kTop + kLow) }, { x0 + kWide + kGap - 0.04f, 0.5f * (kTop + kLow) }, rgba(col::text_dim, 1.0f), 2.0f);

			FigureCanvas p = c;
			p.p0 = a;
			p.p1 = b;
			p.centre = mul(add(a, b), 0.5f);
			// How far the stage has got: all of it, but for the one that is being told.
			const float done = active ? std::min(1.0f, along * 1.5f) : 1.0f;
			const auto outline = [&](const ImVec2* at, int count, ImU32 colour) {
				for (int i = 0; i < count; ++i) segment(p, at[i], at[(i + 1) % count], colour, 1.8f);
			};
			c.dl->PushClipRect(a, b, true);
			if (k == 0) {
				// The corners, from where the model has them to where they go.
				const ImVec2 corners[3] = { A, { 0.95f, -0.2f }, C };
				for (int i = 0; i < 3; ++i) {
					const ImVec2 own = add(rotate(mul(corners[i], 0.45f), 0.9f), { -0.1f, 0.1f }), at = add(own, mul(sub(corners[i], own), ui::ease_in_out(done)));
					dot_at(p, own, rgba(col::text_faint, 1.0f), 2.5f);
					dashed(p, own, at, rgba(col::text_faint, 0.9f), 1.2f);
					dot_at(p, at, rgba(kCorner[i], 1.0f), 5.0f);
				}
			} else if (k == 1) {
				const float cut = ui::ease_in_out(done);
				const ImVec2 off[3] = { left[1], B, left[2] };
				segment(p, { kEdge, -1.3f }, { kEdge, 1.3f }, rgba(col::danger, 0.8f), 1.5f);
				dashed(p, off[0], off[1], rgba(col::danger, 1.0f - 0.45f * cut), 1.8f);
				dashed(p, off[1], off[2], rgba(col::danger, 1.0f - 0.45f * cut), 1.8f);
				p.dl->AddConvexPolyFilled(std::vector<ImVec2>{ p.screen(left[3]), p.screen(left[2]), p.screen(left[1]), p.screen(left[0]) }.data(), 4, rgba(col::text, 0.14f * cut));
				outline(left, 4, rgba(col::text, 0.9f));
			} else {
				const int so_far = static_cast<int>(done * static_cast<float>(pixels) + 0.5f);
				if (k == 4) c.dl->AddCircleFilled(p.screen(ball), kBall * c.scale, rgba(col::info, 0.55f), 32);
				for (int i = 0; i < pixels; ++i) {
					const Dot& dot = dots[static_cast<size_t>(i)];
					const ImVec2 q0 = p.screen({ dot.at.x - 0.5f * kDot, dot.at.y + 0.5f * kDot }), q1 = p.screen({ dot.at.x + 0.5f * kDot, dot.at.y - 0.5f * kDot });
					const bool there = i < so_far;
					if (k == 2 && there) c.dl->AddRectFilled(q0, q1, rgba(col::text, 0.2f));
					if (k == 3 && there) c.dl->AddRectFilled(q0, q1, ImGui::GetColorU32(dot.colour));
					if (k == 4 && (!there || !dot.hidden)) c.dl->AddRectFilled(q0, q1, ImGui::GetColorU32(dot.colour));
					if (k < 4 || !dot.hidden || !there) c.dl->AddRect(q0, q1, rgba(k == 2 ? col::text : col::chrome, k == 2 ? (there ? 0.9f : 0.2f) : 0.6f), 0.0f, 0, 1.0f);
				}
				if (k < 4) outline(left, 4, rgba(col::text, k == 2 ? 0.9f : 0.35f));
			}
			c.dl->PopClipRect();
		}

		// Whose each is.
		const float row = c.screen({ 0.0f, -2.35f }).y, box = 11.0f * s;
		const auto key = [&](float x, bool yours, const char* text) {
			const ImVec2 at = c.screen({ x, 0.0f });
			c.dl->AddRectFilled(ImVec2(at.x, row - box * 0.5f), ImVec2(at.x + box, row + box * 0.5f), rgba(yours ? col::accent : col::field, yours ? 0.5f : 1.0f), 2.0f * s);
			c.dl->AddRect(ImVec2(at.x, row - box * 0.5f), ImVec2(at.x + box, row + box * 0.5f), rgba(yours ? col::accent_text : col::text_dim, 1.0f), 2.0f * s);
			words_at(c, ImVec2(at.x + box + 8.0f * s, row - c.fs * 0.55f), text, rgba(col::text, 1.0f));
		};
		key(-4.6f, true, tr("what you write"));
		key(0.6f, false, tr("what the card does by itself"));

		const char* const told[kStages] = { N_("Yours, for each corner: from the model's axes to the camera's view."),
			N_("The card cuts off what is out of view, and divides by the distance."),
			N_("The card finds the pixels the triangle covers, and mixes in each what the corners bring."),
			N_("Yours, for each of those pixels: its colour."), N_("The card keeps the pixels nearer than what was there.") };
		sentence(c, 0, tr(told[now]), rgba(col::text, 1.0f));
	}

	// ====================================================================
	// CLIP: what of a triangle is in front of the near plane
	// ====================================================================

	void FigureView::draw_clip(FigureCanvas& c, const Figure& f) {
		if (f.shows("boxes")) {
			draw_view_boxes(c);
			return;
		}
		const float s = c.s, fs = c.fs;
		drag_handles(c, 0.0f, 3);
		const ImVec2 E{ kEyeX, 0.0f }, lo = c.lo(), hi = c.hi();
		const float at_x = E.x + kCutAt;
		const ImVec2 corners[3] = { m_Handles[0], m_Handles[1], m_Handles[2] };
		const char* const names[3] = { "A", "B", "C" };

		// What of it is past the plane: corner by corner, with the points where it crosses.
		std::vector<ImVec2> kept, cut, crossings;
		int behind = 0;
		for (int i = 0; i < 3; ++i) {
			const ImVec2 a = corners[i], b = corners[(i + 1) % 3];
			const bool a_in = a.x > at_x, b_in = b.x > at_x;
			behind += a_in ? 0 : 1;
			(a_in ? kept : cut).push_back(a);
			if (a_in == b_in) continue;
			const ImVec2 x = add(a, mul(sub(b, a), (at_x - a.x) / (b.x - a.x)));
			kept.push_back(x);
			cut.push_back(x);
			crossings.push_back(x);
		}
		const auto fill = [&](const std::vector<ImVec2>& list, ImU32 colour) {
			if (list.size() < 3) return;
			std::vector<ImVec2> at;
			for (const ImVec2& p : list) at.push_back(c.screen(p));
			if (turning(at.data(), static_cast<int>(at.size())) > 0.0f) std::reverse(at.begin(), at.end());
			c.dl->AddConvexPolyFilled(at.data(), static_cast<int>(at.size()), colour);
		};

		// The side of the plane where nothing is drawn, the eye, and the image on the plane.
		c.dl->AddRectFilled(c.p0, c.screen({ at_x, lo.y }), rgba(col::danger, 0.07f));
		dashed(c, E, { hi.x, 0.0f }, rgba(col::text_faint, 0.9f));
		const ImVec2 e = c.screen(E);
		const float b = 13.0f * s;
		c.dl->AddTriangleFilled(e, ImVec2(e.x - b * 1.6f, e.y - b), ImVec2(e.x - b * 1.6f, e.y + b), rgba(col::text_dim, 0.6f));
		segment(c, { at_x, lo.y }, { at_x, hi.y }, rgba(col::accent_text, 0.85f), 1.5f);
		segment(c, { at_x, -kImageHalf }, { at_x, kImageHalf }, rgba(col::text, 0.9f), 4.0f);
		small_words(c, add(c.screen({ at_x, lo.y }), ImVec2(8.0f * s, -(ui::kFontSizeSmall + 8.0f) * s)), tr("the near plane"), rgba(col::accent_text, 1.0f));

		// The triangle: what is cut off, and what goes on, in one triangle or in two.
		fill(cut, rgba(col::danger, 0.22f));
		fill(kept, rgba(col::info, 0.4f));
		for (int i = 0; i < 3; ++i) {
			const ImVec2 p = corners[i], q = corners[(i + 1) % 3];
			const bool p_in = p.x > at_x, q_in = q.x > at_x;
			const ImU32 in = rgba(col::text, 0.95f), out = rgba(col::danger, 0.9f);
			if (p_in == q_in) {
				if (p_in) segment(c, p, q, in, 2.0f);
				else dashed(c, p, q, out, 2.0f);
				continue;
			}
			const ImVec2 x = add(p, mul(sub(q, p), (at_x - p.x) / (q.x - p.x)));
			segment(c, p_in ? p : q, x, in, 2.0f);
			dashed(c, x, p_in ? q : p, out, 2.0f);
		}
		if (crossings.size() == 2) segment(c, crossings[0], crossings[1], rgba(col::info, 1.0f), 3.0f);
		if (kept.size() == 4) segment(c, kept[0], kept[2], rgba(col::info, 1.0f), 2.0f); // four corners: two triangles

		// On the image, what is left of it, through its ends' rays.
		if (kept.size() >= 3) {
			ImVec2 low = kept[0], high = kept[0];
			const auto slope = [&](ImVec2 p) { return (p.y - E.y) / (p.x - E.x); };
			for (const ImVec2& p : kept) {
				if (slope(p) < slope(low)) low = p;
				if (slope(p) > slope(high)) high = p;
			}
			segment(c, E, low, rgba(kLight, 0.35f), 1.2f);
			segment(c, E, high, rgba(kLight, 0.35f), 1.2f);
			const float y0 = std::clamp(slope(low) * kCutAt, -kImageHalf, kImageHalf), y1 = std::clamp(slope(high) * kCutAt, -kImageHalf, kImageHalf);
			if (y1 > y0) segment(c, { at_x, y0 }, { at_x, y1 }, rgba(kLight, 1.0f), 5.0f);
		}
		// Where a corner behind the eye would be drawn, were it divided by its distance too.
		std::string wrong;
		for (int i = 0; i < 3; ++i) {
			const float z = corners[i].x - E.x;
			if (z > -0.15f) continue;
			const ImVec2 to{ at_x, kCutAt * corners[i].y / z };
			dashed(c, corners[i], to, rgba(col::danger, 0.55f), 1.5f);
			if (to.y > hi.y - 0.2f || to.y < lo.y + 0.2f) continue;
			const ImVec2 x = c.screen(to);
			const float r = 6.0f * s;
			c.dl->AddLine(ImVec2(x.x - r, x.y - r), ImVec2(x.x + r, x.y + r), rgba(col::danger, 1.0f), 2.5f * s);
			c.dl->AddLine(ImVec2(x.x - r, x.y + r), ImVec2(x.x + r, x.y - r), rgba(col::danger, 1.0f), 2.5f * s);
			label(c, ImVec2(x.x + 12.0f * s, x.y + 5.0f * s), std::string("\\mathbf{") + names[i] + "}'", fs * 0.9f, rgba(col::danger, 1.0f));
			wrong = names[i];
		}
		c.dl->AddCircleFilled(e, 5.0f * s, rgba(col::text, 1.0f), 16);
		for (const ImVec2& x : crossings) {
			const ImVec2 at = c.screen(x);
			const float r = 4.5f * s;
			c.dl->AddRectFilled(ImVec2(at.x - r, at.y - r), ImVec2(at.x + r, at.y + r), rgba(col::info, 1.0f));
			c.dl->AddRect(ImVec2(at.x - r, at.y - r), ImVec2(at.x + r, at.y + r), rgba(col::chrome, 1.0f), 0.0f, 0, 1.5f * s);
		}
		const ImVec2 middle = mul(add(add(corners[0], corners[1]), corners[2]), 1.0f / 3.0f);
		for (int i = 0; i < 3; ++i) {
			const bool in = corners[i].x > at_x;
			handle(c, corners[i], rgba(in ? col::text : col::danger, 1.0f), m_Hot == i);
			label_out(c, corners[i], middle, 22.0f, std::string("\\mathbf{") + names[i] + "}", rgba(in ? col::text : col::danger, 1.0f));
		}

		sentence(c, 0, behind == 0 ? tr("All three corners are past the near plane: the triangle goes on whole.")
			: behind == 1 ? tr("One corner cut off: four are left, and it goes on as two triangles.")
			: behind == 2 ? tr("Two corners cut off: what is left is one triangle, smaller.")
			: tr("All three corners cut off: nothing is left of it."), rgba(col::text, 1.0f));
		if (!wrong.empty()) sentence(c, 1, fmt(tr("Divided by its distance, %s would be drawn at %s', on the wrong side."), wrong.c_str(), wrong.c_str()), rgba(col::text_dim, 1.0f));
	}

	// From above: a camera that turns, and the objects whose box is in what it sees.
	void FigureView::draw_view_boxes(FigureCanvas& c) {
		const float s = c.s;
		const ImVec2 E = kTurntable;
		constexpr float kTip = 2.6f;
		const ImVec2 tip = add(E, mul(unit(m_Angle), kTip));
		const bool over = c.hovered && length(sub(c.mouse, c.screen(tip))) < 14.0f * s;
		if (c.pressed && !c.taken && over) {
			m_Drag = 0;
			c.taken = true;
		}
		if (m_Drag == 0 && c.active) {
			const ImVec2 to = sub(c.world(c.mouse), E);
			if (length(to) > 0.2f) m_Angle = std::atan2(to.y, to.x);
			m_Aimed = m_Touched = true;
		} else if (!m_Aimed) {
			m_Angle += 0.25f * m_Dt;
		}
		if (over || (m_Drag == 0 && c.active)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

		// What it sees: past its near plane, and between its two sides.
		const ImVec2 D = unit(m_Angle), sides[2] = { unit(m_Angle + kViewHalf), unit(m_Angle - kViewHalf) };
		const auto inside = [&](ImVec2 p, int plane) { // on the side of each plane that is seen
			const ImVec2 v = sub(p, E);
			return plane == 0 ? dot(v, D) >= kViewNear : plane == 1 ? cross(v, sides[0]) >= 0.0f : cross(sides[1], v) >= 0.0f;
		};
		constexpr float kFar = 20.0f;
		const float near_reach = kViewNear / std::cos(kViewHalf);
		const ImVec2 view[4] = { add(E, mul(sides[0], near_reach)), add(E, mul(sides[0], kFar)), add(E, mul(sides[1], kFar)), add(E, mul(sides[1], near_reach)) };
		c.dl->AddQuadFilled(c.screen(view[0]), c.screen(view[1]), c.screen(view[2]), c.screen(view[3]), rgba(kLight, 0.09f));
		segment(c, view[0], view[1], rgba(kLight, 0.8f), 1.5f);
		segment(c, view[3], view[2], rgba(kLight, 0.8f), 1.5f);
		segment(c, view[0], view[3], rgba(kLight, 0.8f), 2.5f);

		int sent = 0, for_nothing = 0;
		for (const Thing& thing : things()) {
			// Left out when its box is wholly on the wrong side of one of the planes.
			const ImVec2 box[4] = { thing.lo, { thing.hi.x, thing.lo.y }, thing.hi, { thing.lo.x, thing.hi.y } };
			bool goes = true;
			for (int plane = 0; plane < 3; ++plane) goes = goes && std::any_of(box, box + 4, [&](ImVec2 p) { return inside(p, plane); });
			// Seen when some of it is in the view, or the view's edge goes through it.
			bool seen = false;
			const size_t count = thing.outline.size();
			for (size_t i = 0; i < count && !seen; ++i)
				for (int k = 0; k <= 12 && !seen; ++k) {
					const ImVec2 p = add(thing.outline[i], mul(sub(thing.outline[(i + 1) % count], thing.outline[i]), static_cast<float>(k) / 12.0f));
					seen = inside(p, 0) && inside(p, 1) && inside(p, 2);
				}
			sent += goes ? 1 : 0;
			for_nothing += goes && !seen ? 1 : 0;
			const ImVec4 colour = !goes ? col::text_faint : seen ? col::info : col::warning;
			std::vector<ImVec2> at;
			for (const ImVec2& p : thing.outline) at.push_back(c.screen(p));
			std::reverse(at.begin(), at.end());
			c.dl->AddConvexPolyFilled(at.data(), static_cast<int>(at.size()), rgba(colour, goes ? 0.75f : 0.22f));
			c.dl->AddRect(c.screen({ thing.lo.x, thing.hi.y }), c.screen({ thing.hi.x, thing.lo.y }), rgba(colour, goes ? 1.0f : 0.5f), 0.0f, 0, (goes ? 1.8f : 1.0f) * s);
		}

		// The camera, and what turns it.
		const ImVec2 e = c.screen(E);
		const float b = 11.0f * s;
		const ImVec2 d(D.x, -D.y), n(-d.y, d.x);
		c.dl->AddTriangleFilled(add(e, mul(d, b * 0.4f)), add(sub(e, mul(d, b * 1.3f)), mul(n, b)), sub(sub(e, mul(d, b * 1.3f)), mul(n, b)), rgba(col::text_dim, 1.0f));
		c.dl->AddCircleFilled(e, 5.0f * s, rgba(col::text, 1.0f), 16);
		dashed(c, E, add(E, mul(D, kTip)), rgba(kLight, 0.7f), 1.5f);
		handle(c, add(E, mul(D, kTip)), rgba(kLight, 1.0f), over || (m_Drag == 0 && c.active));

		const int count = static_cast<int>(things().size());
		sentence(c, 0, fmt(tr("Sent to the card: %d objects of %d."), sent, count), rgba(col::text, 1.0f));
		if (for_nothing > 0) sentence(c, 1, fmt(tr("For nothing: %d. The box reaches the view, and the object doesn't."), for_nothing), rgba(col::warning, 1.0f));
	}

	// ====================================================================
	// FACES: which way each triangle's corners go round, on the screen
	// ====================================================================

	void FigureView::draw_faces(FigureCanvas& c, const Figure&) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "front" && !m_Target.empty();
		const bool told = !exercise || m_Exercise.done;
		if (exercise && !m_Exercise.done) {
			const Look& look = kLooks[std::clamp(static_cast<int>(m_Target[0]), 1, static_cast<int>(std::size(kLooks))) - 1];
			m_Yaw = look.yaw;
			m_Pitch = look.pitch;
		} else if (!exercise && !m_Aimed) {
			m_Yaw += 0.3f * m_Dt;
		}

		// The cards, one for each triangle, and beside them the pyramid they are of.
		constexpr float kCardX = -1.55f, kCardWide = 2.72f, kCardHigh = 3.1f, kCardGap = 0.16f, kCardTop = 3.1f;
		const auto card = [&](int i, ImVec2& a, ImVec2& b) {
			const float x = kCardX + static_cast<float>(i % 3) * (kCardWide + kCardGap), y = kCardTop - static_cast<float>(i / 3) * (kCardHigh + kCardGap);
			a = c.screen({ x, y });
			b = c.screen({ x + kCardWide, y - kCardHigh });
		};
		FigureCanvas solid = c;
		solid.p0 = c.screen({ -6.9f, kCardTop });
		solid.p1 = c.screen({ kCardX - 0.3f, kCardTop - 2.0f * kCardHigh - kCardGap });
		solid.centre = mul(add(solid.p0, solid.p1), 0.5f);
		int hot = -1;
		for (int i = 0; i < 6; ++i) {
			ImVec2 a, b;
			card(i, a, b);
			if (c.hovered && c.mouse.x >= a.x && c.mouse.x <= b.x && c.mouse.y >= a.y && c.mouse.y <= b.y) hot = i;
		}
		// Turned by dragging, unless it's the exercise's view that is being asked about.
		if (told && c.pressed && !c.taken && hot < 0) m_Orbit = c.taken = true;
		if (told && m_Orbit && c.active) {
			const ImVec2 d = ImGui::GetIO().MouseDelta;
			m_Yaw -= d.x * 0.01f;
			m_Pitch = std::clamp(m_Pitch + d.y * 0.01f, -1.45f, 1.45f);
			m_Aimed = true;
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
		}
		if (exercise && !m_Exercise.done && hot >= 0) {
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			if (c.pressed && !c.taken) {
				m_Marked ^= 1u << hot;
				m_Touched = c.taken = true;
			}
		}

		const View3 v = make_view(solid, m_Yaw, m_Pitch, {}, 3.35f);
		struct Face {
			ImVec2 at[3]; // on the screen, from the corner the card counts from
			float area;   // against its own, with its sign: -1 to 1
		};
		Face faces[6];
		uint32_t front = 0u;
		for (int i = 0; i < 6; ++i) {
			const int* corner = kPyramidFaces[kCardFace[i]];
			V3 own[3];
			for (int k = 0; k < 3; ++k) {
				own[k] = kPyramid[corner[(k + kCardFirst[i]) % 3]];
				faces[i].at[k] = v.screen(own[k]);
			}
			const float whole = length3(cross3(own[1] - own[0], own[2] - own[0])) * v.scale * v.scale;
			faces[i].area = turning(faces[i].at, 3) / whole;
			if (faces[i].area > 0.0f) front |= 1u << i;
		}

		// The pyramid: its edges, those at the back dashed once it's known which they are.
		if (told)
			for (int i = 0; i < 6; ++i)
				if (faces[i].area > 0.0f) c.dl->AddTriangleFilled(faces[i].at[0], faces[i].at[2], faces[i].at[1], ImGui::GetColorU32(blend(col::field, col::success, 0.2f + 0.45f * faces[i].area)));
		constexpr int kEdges[8][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 0, 4 }, { 1, 4 }, { 2, 4 }, { 3, 4 } };
		for (const auto& edge : kEdges) {
			bool in_front = !told;
			for (int i = 0; i < 6 && !in_front; ++i) {
				const int* corner = kPyramidFaces[kCardFace[i]];
				in_front = faces[i].area > 0.0f && std::count(corner, corner + 3, edge[0]) > 0 && std::count(corner, corner + 3, edge[1]) > 0;
			}
			const ImVec2 a = v.screen(kPyramid[edge[0]]), b = v.screen(kPyramid[edge[1]]);
			if (in_front) c.dl->AddLine(a, b, rgba(col::text, 0.85f), 2.0f * s);
			else dashed_s(c, a, b, rgba(col::text_faint, 0.8f), 1.5f);
		}
		if (hot >= 0) {
			const Face& face = faces[hot];
			c.dl->AddTriangleFilled(face.at[0], face.area > 0.0f ? face.at[2] : face.at[1], face.area > 0.0f ? face.at[1] : face.at[2], rgba(kLight, 0.28f));
			c.dl->AddTriangle(face.at[0], face.at[1], face.at[2], rgba(kLight, 1.0f), 2.5f * s);
		}
		if (told) turn_hint(c);

		// Each triangle on its card, as big as fits, its corners counted.
		int marks = 0, want = 0;
		for (int i = 0; i < 6; ++i) {
			ImVec2 a, b;
			card(i, a, b);
			const Face& face = faces[i];
			const bool marked = exercise && !m_Exercise.done && (m_Marked >> i & 1u) != 0, seen = (front >> i & 1u) != 0;
			marks += marked ? 1 : 0;
			want += seen ? 1 : 0;
			const ImVec4 tone = told ? (seen ? col::success : col::danger) : marked ? col::accent_text : col::border;
			c.dl->AddRectFilled(a, b, rgba(marked ? col::accent : col::field, marked ? 0.22f : 0.6f), 6.0f * s);
			c.dl->AddRect(a, b, rgba(hot == i && !marked ? col::text_dim : tone, told ? 0.7f : 1.0f), 6.0f * s, 0, (marked || hot == i ? 2.2f : 1.2f) * s);

			ImVec2 lo = face.at[0], hi = face.at[0];
			for (const ImVec2& p : face.at) {
				lo = { std::min(lo.x, p.x), std::min(lo.y, p.y) };
				hi = { std::max(hi.x, p.x), std::max(hi.y, p.y) };
			}
			const float low_room = told ? 24.0f * s : 0.0f, room_x = b.x - a.x - 50.0f * s, room_y = b.y - a.y - 50.0f * s - low_room;
			const float grow = std::min({ room_x / std::max(hi.x - lo.x, 1.0f), room_y / std::max(hi.y - lo.y, 1.0f), 1.6f });
			const ImVec2 from = mul(add(lo, hi), 0.5f), to((a.x + b.x) * 0.5f, (a.y + b.y - low_room) * 0.5f);
			ImVec2 at[3], middle{};
			for (int k = 0; k < 3; ++k) {
				at[k] = add(to, mul(sub(face.at[k], from), grow));
				middle = add(middle, mul(at[k], 1.0f / 3.0f));
			}
			if (told) c.dl->AddTriangleFilled(at[0], seen ? at[2] : at[1], seen ? at[1] : at[2], rgba(tone, 0.3f));
			// (Side by side: joined, a sharp corner's lines stick out past its dot.)
			for (int k = 0; k < 3; ++k) c.dl->AddLine(at[k], at[(k + 1) % 3], rgba(col::text, 0.9f), 2.0f * s);
			// From 1 to 2 to 3, and back.
			for (int k = 0; k < 3; ++k) {
				const ImVec2 p = add(at[k], mul(sub(middle, at[k]), 0.3f)), q = add(at[(k + 1) % 3], mul(sub(middle, at[(k + 1) % 3]), 0.3f));
				if (told) arrow_s(c, add(p, mul(sub(q, p), 0.12f)), add(p, mul(sub(q, p), 0.88f)), rgba(tone, 0.95f), 1.6f);
			}
			for (int k = 0; k < 3; ++k) {
				const ImVec2 out = mul(normalized(sub(at[k], middle)), 12.0f * s);
				c.dl->AddCircleFilled(at[k], 3.0f * s, rgba(col::text, 1.0f), 12);
				formula(c, add(at[k], out), std::to_string(k + 1), fs * 0.95f, rgba(kLight, 1.0f));
			}
			if (told) formula(c, ImVec2((a.x + b.x) * 0.5f, b.y - 14.0f * s), with_sign(face.area), fs * 0.95f, rgba(tone, 1.0f));
		}

		const ImU32 words = rgba(col::text, 1.0f);
		if (told) {
			sentence(c, 0, fmt(tr("Anticlockwise, an area above 0: %d are drawn. The other %d look away, and are left out."), want, 6 - want), words);
		} else {
			sentence(c, 0, fmt(tr("Triangles marked: %d of %d."), marks, want), words);
			if (marks >= want && m_Marked != front) sentence(c, -1, tr("Not those: on each, go from 1 to 2 to 3, and see which way you turn."), rgba(col::warning, 1.0f));
		}
		if (exercise) {
			m_Exercise.solved = m_Exercise.done || (m_Touched && m_Marked == front); // it can be turned once it's done
			m_FlashAt = c.world(solid.centre);
		}
	}

} // namespace editor
