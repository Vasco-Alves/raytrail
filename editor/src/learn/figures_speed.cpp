// Speed: the figures of the course's sixth part (learn/figures.hpp): a ray against a
// box, as the times it is between each pair of its sides, in the plane and in space;
// shapes in boxes, boxes in boxes, and a ray's walk down them; what that saves as the
// shapes grow in number; how likely a box is to be hit; what each place to cut a row of
// shapes in two costs; and a model's one tree, with the ray as each of its copies sees it.

#include "figure_canvas.hpp"
#include "editor/panels/bvh_walk_view.hpp"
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

		// When a ray is between two walls: the t it goes in at, and the t it comes out at.
		struct Span {
			float in = 0.0f, out = 0.0f;
		};
		// As Raytrail works it out: a ray along the walls slopes by a hair rather than not
		// at all, so it is between them always (nearly) or never.
		Span between(float o, float d, float lo, float hi) {
			const float inv = 1.0f / (std::abs(d) > 1e-8f ? d : 1e-8f);
			const float a = (lo - o) * inv, b = (hi - o) * inv;
			return { std::min(a, b), std::max(a, b) };
		}
		// In both at once: from the last way in to the first way out.
		Span both(Span a, Span b) { return { std::max(a.in, b.in), std::min(a.out, b.out) }; }
		// There is such a time, and it isn't all behind where the ray starts.
		bool crosses(Span s) { return s.in <= s.out && s.out >= 0.0f; }

		struct Disc {
			ImVec2 at{};
			float r = 0.0f;
		};
		// A box of the plane, round what is put in it.
		struct Box {
			ImVec2 lo{ FLT_MAX, FLT_MAX }, hi{ -FLT_MAX, -FLT_MAX };
			void take(const Disc& d) {
				lo = { std::min(lo.x, d.at.x - d.r), std::min(lo.y, d.at.y - d.r) };
				hi = { std::max(hi.x, d.at.x + d.r), std::max(hi.y, d.at.y + d.r) };
			}
			// Half its border, across and up: only ratios of it matter.
			float border() const { return (hi.x - lo.x) + (hi.y - lo.y); }
		};
		Span in_box(ImVec2 o, ImVec2 d, const Box& b) {
			return both(between(o.x, d.x, b.lo.x, b.hi.x), between(o.y, d.y, b.lo.y, b.hi.y));
		}

		// What cutting a row of shapes in two after its first, its second, ... costs: the
		// shapes of each side, by how likely a ray through the whole is to cross its box.
		std::vector<float> cut_costs(const std::vector<Disc>& row) {
			const size_t n = row.size();
			std::vector<float> left(n), right(n);
			Box a, b;
			for (size_t i = 0; i < n; ++i) {
				a.take(row[i]);
				b.take(row[n - 1 - i]);
				left[i] = a.border();
				right[n - 1 - i] = b.border();
			}
			std::vector<float> cost;
			for (size_t k = 1; k < n; ++k)
				cost.push_back((left[k - 1] * static_cast<float>(k) + right[k] * static_cast<float>(n - k)) / a.border());
			return cost;
		}

		// A sentence at the figure's top left, `line` lines down, or on its last line (-1), as
		// big as fits in one.
		void sentence(const FigureCanvas& c, int line, const std::string& text, ImU32 colour) {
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
		void formula(const FigureCanvas& c, ImVec2 at, const std::string& latex, float size, ImU32 colour, float along = 0.5f) {
			const ui::FormulaBox box = ui::formula_box(latex.c_str(), size);
			ui::formula_at(c.dl, ImVec2(at.x - box.width * along, at.y + (box.ascent - box.descent) * 0.5f), latex.c_str(), size, colour);
		}
		// The same in pieces, each in its own colour, at the figure's top left.
		struct Piece {
			std::string latex;
			ImVec4 colour;
		};
		void pieces(const FigureCanvas& c, const std::vector<Piece>& list, float alpha) {
			ImVec2 at(c.p0.x + 14.0f * c.s, c.p0.y + 12.0f * c.s + c.fs);
			for (const Piece& p : list) {
				ui::formula_at(c.dl, at, p.latex.c_str(), c.fs, rgba(p.colour, alpha));
				at.x += ui::formula_size(p.latex.c_str(), c.fs).x;
			}
		}
		// Small words over a plate, from a point of the screen.
		void plate_words(const FigureCanvas& c, ImVec2 at, const char* text, ImU32 colour, float alpha) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const ImVec2 size = ImGui::CalcTextSize(text);
			ImGui::PopFont();
			c.dl->AddRectFilled(ImVec2(at.x - 4.0f * c.s, at.y - 1.0f * c.s), ImVec2(at.x + size.x + 4.0f * c.s, at.y + size.y + 1.0f * c.s), rgba(col::chrome, alpha));
			small_words(c, at, text, colour);
		}
		// A number to three places, for a direction: two aren't enough to divide by.
		std::string fine(float v) {
			std::string t = fmt("%.3f", v);
			while (t.back() == '0') t.pop_back();
			if (t.back() == '.') t.pop_back();
			return t == "-0" ? "0" : t;
		}

		ImVec4 of(::Color colour) {
			return ImVec4(colour.r / 255.0f, colour.g / 255.0f, colour.b / 255.0f, colour.a / 255.0f);
		}

		// =================================================================
		// A RAY AND A BOX, AS TIMES
		// =================================================================

		// Where the ray starts: as far left as t = 0 is on the axis under it, so that a
		// flat ray's points are right over their times.
		constexpr ImVec2 kEye{ -4.7f, -0.3f };
		constexpr float kAimRest = 0.33f; // aimed through the box, up to the right
		constexpr float kFloor = -1.05f;  // the ray and the box over it, their times under it
		constexpr float kTimeLo = -1.6f, kTimeHi = 11.0f;
		constexpr float kBarY = -1.55f, kBarStep = 0.52f; // the first bar's height, and from one to the next

		float time_x(float t) { return kEye.x + std::clamp(t, kTimeLo, kTimeHi); }

		// The times, along an axis: a mark at each whole one.
		void time_axis(const FigureCanvas& c, float y, float alpha) {
			const float s = c.s;
			const ImU32 line = rgba(col::text_faint, alpha), text = rgba(col::text_dim, alpha);
			c.dl->AddLine(c.screen({ time_x(kTimeLo), y }), c.screen({ time_x(kTimeHi), y }), line, 1.5f * s);
			for (int t = -1; t <= 10; ++t) {
				const ImVec2 at = c.screen({ time_x(static_cast<float>(t)), y });
				c.dl->AddLine(ImVec2(at.x, at.y - 3.0f * s), ImVec2(at.x, at.y + 3.0f * s), line, 1.5f * s);
				small_words(c, ImVec2(at.x, at.y + 4.0f * s), t < 0 ? minus_sign() + std::to_string(-t) : std::to_string(t), text, true);
			}
			formula(c, add(c.screen({ time_x(kTimeHi), y }), ImVec2(12.0f * s, 0.0f)), "t", c.fs, text);
		}

		// When the ray is between a pair of sides: a bar along the times, its two ends named,
		// brighter while it is between the others too.
		void time_bar(const FigureCanvas& c, float y, Span span, Span shared, float shared_alpha, const char* name, const ImVec4& colour, float alpha) {
			if (alpha <= 0.01f) return;
			const float s = c.s, h = 9.0f * s, size = c.fs * 0.8f;
			formula(c, add(c.screen({ time_x(kTimeLo), y }), ImVec2(-14.0f * s, 0.0f)), name, c.fs, rgba(colour, alpha));
			if (span.out <= kTimeLo || span.in >= kTimeHi) return; // nowhere near
			const ImVec2 a = c.screen({ time_x(span.in), y }), b = c.screen({ time_x(span.out), y });
			c.dl->AddRectFilled(ImVec2(a.x, a.y - h), ImVec2(b.x, b.y + h), rgba(col::chrome, alpha));
			c.dl->AddRectFilled(ImVec2(a.x, a.y - h), ImVec2(b.x, b.y + h), rgba(colour, 0.3f * alpha));
			if (crosses(shared) && shared.in < kTimeHi)
				c.dl->AddRectFilled(ImVec2(c.screen({ time_x(shared.in), y }).x, a.y - h), ImVec2(c.screen({ time_x(shared.out), y }).x, b.y + h),
					rgba(colour, 0.35f * alpha * shared_alpha));
			// Each end with its time, inside the bar if both fit, outside if not; one off
			// the axis has neither.
			const std::string in = num(rounded(span.in)), out = num(rounded(span.out));
			const float in_w = ui::formula_size(in.c_str(), size).x, out_w = ui::formula_size(out.c_str(), size).x;
			const bool fits = b.x - a.x > in_w + out_w + 24.0f * s;
			const ImU32 text = rgba(col::text, alpha);
			if (span.in > kTimeLo) {
				c.dl->AddRectFilled(ImVec2(a.x - 1.5f * s, a.y - h), ImVec2(a.x + 1.5f * s, a.y + h), rgba(colour, alpha));
				formula(c, ImVec2(a.x + (fits ? 7.0f : -7.0f) * s, a.y), in, size, text, fits ? 0.0f : 1.0f);
			}
			if (span.out < kTimeHi) {
				c.dl->AddRectFilled(ImVec2(b.x - 1.5f * s, b.y - h), ImVec2(b.x + 1.5f * s, b.y + h), rgba(colour, alpha));
				formula(c, ImVec2(b.x + (fits ? -7.0f : 7.0f) * s, b.y), out, size, text, fits ? 1.0f : 0.0f);
			}
		}

		// When it is in them all at once: a band behind the bars, down to the axis.
		void time_shared(const FigureCanvas& c, float top, float axis, Span span, float alpha) {
			if (alpha <= 0.01f || !crosses(span) || span.in >= kTimeHi) return;
			const ImVec2 a = c.screen({ time_x(span.in), top }), b = c.screen({ time_x(span.out), axis });
			c.dl->AddRectFilled(a, b, rgba(kLight, 0.13f * alpha));
			c.dl->AddLine(ImVec2(a.x, b.y), b, rgba(kLight, alpha), 5.0f * c.s);
			for (const float x : { a.x, b.x }) c.dl->AddLine(ImVec2(x, a.y), ImVec2(x, b.y), rgba(kLight, 0.8f * alpha), 1.5f * c.s);
		}

		// A point of the ray where it goes in between two sides (a dot) or out (a ring).
		void passes(const FigureCanvas& c, ImVec2 at, const ImVec4& colour, bool in, float alpha) {
			if (alpha <= 0.01f) return;
			const float r = 5.0f * c.s;
			c.dl->AddCircleFilled(at, r + 1.5f * c.s, rgba(col::chrome, alpha), 16);
			if (in) c.dl->AddCircleFilled(at, r, rgba(colour, alpha), 16);
			else c.dl->AddCircle(at, r - 1.0f * c.s, rgba(colour, alpha), 16, 2.0f * c.s);
		}

		const Box kSlabs{ { 0.3f, 0.6f }, { 3.3f, 2.6f } };

		// A rock made of triangles in that box, touching each of its sides: its corners as
		// shares of the box, across and up.
		constexpr ImVec2 kRock[] = {
			{ 0.10f, 0.22f }, { 0.30f, 0.00f }, { 0.62f, 0.04f }, { 0.90f, 0.16f }, { 1.00f, 0.46f },
			{ 0.86f, 0.78f }, { 0.66f, 1.00f }, { 0.38f, 0.92f }, { 0.14f, 0.76f }, { 0.00f, 0.48f },
			{ 0.34f, 0.36f }, { 0.66f, 0.34f }, { 0.50f, 0.66f },
		};
		constexpr int kRockTriangles[][3] = {
			{ 9, 0, 10 }, { 0, 1, 10 }, { 1, 2, 10 }, { 2, 11, 10 }, { 2, 3, 11 }, { 3, 4, 11 }, { 4, 5, 11 },
			{ 5, 12, 11 }, { 5, 6, 12 }, { 6, 7, 12 }, { 7, 8, 12 }, { 8, 10, 12 }, { 8, 9, 10 }, { 10, 11, 12 },
		};
		ImVec2 rock(int corner) {
			return { mix(kSlabs.lo.x, kSlabs.hi.x, kRock[corner].x), mix(kSlabs.lo.y, kSlabs.hi.y, kRock[corner].y) };
		}
		// Of a shape made of triangles, the one a ray meets first, and where; -1 for none.
		template <size_t N, class Corner>
		int first_hit(ImVec2 o, ImVec2 d, const int (&triangles)[N][3], Corner corner, float& t_hit) {
			int hit = -1;
			t_hit = FLT_MAX;
			for (int i = 0; i < static_cast<int>(N); ++i)
				for (int k = 0; k < 3; ++k) {
					const ImVec2 p = corner(triangles[i][k]), edge = sub(corner(triangles[i][(k + 1) % 3]), p);
					const float across = cross(d, edge);
					if (std::abs(across) < 1e-6f) continue;
					const float t = cross(sub(p, o), edge) / across, u = cross(sub(p, o), d) / across;
					if (t <= 0.0f || u < 0.0f || u > 1.0f || t >= t_hit) continue;
					t_hit = t;
					hit = i;
				}
			return hit;
		}

		// =================================================================
		// BOXES IN BOXES
		// =================================================================

		// Twelve shapes, numbered as the leaves of their tree hold them, left to right.
		const std::vector<Disc>& shapes() {
			static const std::vector<Disc> list = {
				{ { -4.24f, -2.15f }, 0.4f }, { { -3.12f, -1.65f }, 0.32f }, { { -4.83f, -0.53f }, 0.32f }, { { -3.79f, 0.15f }, 0.3f },
				{ { -4.51f, 1.23f }, 0.38f }, { { -3.48f, 1.63f }, 0.31f }, { { -1.68f, -0.84f }, 0.38f }, { { -0.86f, -2.29f }, 0.36f },
				{ { -0.32f, -1.21f }, 0.32f }, { { -1.9f, 1.4f }, 0.36f }, { { -1.04f, 0.68f }, 0.31f }, { { -0.15f, 1.5f }, 0.34f },
			};
			return list;
		}
		constexpr int kLeafMost = 2; // the shapes a leaf holds at most (Raytrail's hold four)

		struct TreeNode {
			Box box;
			std::vector<int> shapes; // those in it
			int parent = -1, left = -1, right = -1;
			int depth = 0;
			float across = 0.0f; // its place in the tree's drawing, 0 to 1
			bool leaf() const { return left < 0; }
		};
		struct Tree {
			std::vector<TreeNode> nodes; // a box before those in it, the left half first
			int depth = 0;
			int leaves = 0;
		};

		// Built as Raytrail builds its own, in the plane: from the top, each box's shapes
		// sorted across or up by their centres and cut where that costs least, until a leaf
		// is small enough or no cut is cheaper than testing them all.
		int build(Tree& tree, std::vector<int> list, int parent, int depth) {
			const std::vector<Disc>& all = shapes();
			const int me = static_cast<int>(tree.nodes.size());
			tree.nodes.emplace_back();
			tree.nodes[me].parent = parent;
			tree.nodes[me].depth = depth;
			for (const int i : list) tree.nodes[me].box.take(all[i]);
			tree.nodes[me].shapes = list;
			std::sort(tree.nodes[me].shapes.begin(), tree.nodes[me].shapes.end());
			tree.depth = std::max(tree.depth, depth);

			std::vector<int> best;
			size_t cut = 0;
			float cheapest = static_cast<float>(list.size());
			for (int axis = 0; axis < 2 && list.size() > static_cast<size_t>(kLeafMost); ++axis) {
				std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
					return axis == 0 ? all[a].at.x < all[b].at.x : all[a].at.y < all[b].at.y;
				});
				std::vector<Disc> row;
				for (const int i : list) row.push_back(all[i]);
				const std::vector<float> cost = cut_costs(row);
				for (size_t k = 0; k < cost.size(); ++k)
					if (cost[k] < cheapest) {
						cheapest = cost[k];
						best = list;
						cut = k + 1;
					}
			}
			if (best.empty()) {
				tree.nodes[me].across = static_cast<float>(tree.leaves++);
				return me;
			}
			const int left = build(tree, std::vector<int>(best.begin(), best.begin() + static_cast<std::ptrdiff_t>(cut)), me, depth + 1);
			const int right = build(tree, std::vector<int>(best.begin() + static_cast<std::ptrdiff_t>(cut), best.end()), me, depth + 1);
			tree.nodes[me].left = left;
			tree.nodes[me].right = right;
			tree.nodes[me].across = 0.5f * (tree.nodes[left].across + tree.nodes[right].across);
			return me;
		}
		const Tree& shapes_tree() {
			static const Tree tree = [] {
				Tree t;
				std::vector<int> all(shapes().size());
				for (size_t i = 0; i < all.size(); ++i) all[i] = static_cast<int>(i);
				build(t, all, -1, 0);
				for (TreeNode& n : t.nodes) n.across /= static_cast<float>(std::max(t.leaves - 1, 1));
				return t;
			}();
			return tree;
		}

		// Where a ray meets a disc; FLT_MAX when it doesn't.
		float meets(ImVec2 o, ImVec2 d, const Disc& disc) {
			const ImVec2 oc = sub(o, disc.at);
			const float b = dot(oc, d), under = b * b - (dot(oc, oc) - disc.r * disc.r);
			if (under < 0.0f) return FLT_MAX;
			const float root = std::sqrt(under);
			const float t = -b - root > 1e-3f ? -b - root : -b + root;
			return t > 1e-3f ? t : FLT_MAX;
		}

		// A ray's walk down the tree, as Raytrail walks its own: into a box, its halves
		// tried, the nearer one next and the other waiting; a leaf's shapes tested; a box
		// that waited passed over if a hit was found before it.
		struct Move {
			enum class Kind { Enter, Test, Pass, End };
			Kind kind = Kind::End;
			int node = -1, shape = -1;
			bool left = false, right = false; // Enter: the halves the ray crosses
			float t = FLT_MAX;                // Test: where it hits the shape
			bool nearest = false;             // Test: nearer than any before
		};
		struct Walk {
			std::vector<Move> moves;
			uint32_t leaves = 0; // those whose shapes were tested: a bit each, by node
			int leaf_count = 0;
			int hit = -1;
			float t = FLT_MAX;
		};
		Walk walk(ImVec2 o, ImVec2 d) {
			const Tree& tree = shapes_tree();
			Walk w;
			const auto enters = [&](int node) {
				const Span s = in_box(o, d, tree.nodes[node].box);
				return crosses(s) && s.in < w.t ? s.in : FLT_MAX;
			};
			std::vector<int> waiting;
			if (enters(0) < FLT_MAX) waiting.push_back(0);
			while (!waiting.empty()) {
				const int at = waiting.back();
				waiting.pop_back();
				const TreeNode& node = tree.nodes[at];
				Move m;
				m.node = at;
				if (enters(at) == FLT_MAX) {
					m.kind = Move::Kind::Pass;
					w.moves.push_back(m);
					continue;
				}
				m.kind = Move::Kind::Enter;
				if (!node.leaf()) {
					const float l = enters(node.left), r = enters(node.right);
					m.left = l < FLT_MAX;
					m.right = r < FLT_MAX;
					w.moves.push_back(m);
					if (m.left && m.right) {
						waiting.push_back(l <= r ? node.right : node.left);
						waiting.push_back(l <= r ? node.left : node.right);
					} else if (m.left || m.right) {
						waiting.push_back(m.left ? node.left : node.right);
					}
					continue;
				}
				w.moves.push_back(m);
				w.leaves |= 1u << at;
				++w.leaf_count;
				for (const int i : node.shapes) {
					Move test;
					test.kind = Move::Kind::Test;
					test.node = at;
					test.shape = i;
					test.t = meets(o, d, shapes()[i]);
					test.nearest = test.t < w.t;
					if (test.nearest) {
						w.t = test.t;
						w.hit = i;
					}
					w.moves.push_back(test);
				}
			}
			w.moves.push_back({});
			return w;
		}

		// Rays for the exercise, whose walks read at a glance: none only grazes a box or a
		// shape, or meets two at nearly the same time. The first is the one the figure
		// starts with: it goes into four boxes, and passes two over.
		constexpr struct Aim {
			ImVec2 at;
			float degrees;
		} kAims[] = {
			{ { -6.58f, 0.73f }, -34.0f }, { { -4.6f, 2.35f }, -83.0f }, { { -6.58f, 1.81f }, -43.0f }, { { -3.7f, -3.05f }, 47.0f },
			{ { -6.58f, 0.37f }, -14.0f }, { { -3.7f, -3.05f }, 90.0f }, { { -6.58f, -2.15f }, 31.0f }, { { -2.8f, -3.05f }, 127.0f },
			{ { -6.58f, -2.51f }, 59.0f }, { { 0.57f, -2.15f }, 154.0f }, { { -6.58f, 1.81f }, -15.0f }, { { 0.57f, -0.35f }, 161.0f },
		};

		// The tree beside the shapes: across, and down from its root a level at a time.
		constexpr float kTreeX0 = 1.35f, kTreeX1 = 6.45f, kTreeTop = 1.95f, kTreeStep = 1.25f;
		constexpr float kInnerHalf = 0.17f;
		constexpr ImVec2 kLeafHalf{ 0.33f, 0.42f };
		ImVec2 tree_place(const TreeNode& n) {
			return { mix(kTreeX0, kTreeX1, n.across), kTreeTop - kTreeStep * static_cast<float>(n.depth) };
		}

		// =================================================================
		// HOW MANY TESTS, HOW LIKELY A BOX, WHERE TO CUT
		// =================================================================

		// What Raytrail's own tree takes: balls of a size, at random in a cube, a twentieth
		// of it full, and rays at random through it. Boxes entered and shapes tested, for
		// each ray that hits something or nothing, on average.
		constexpr struct Measured {
			int shapes;
			float tests;
		} kMeasured[] = {
			{ 16, 4.75f }, { 32, 7.84f }, { 64, 10.55f }, { 128, 13.2f }, { 256, 15.7f }, { 512, 19.71f },
			{ 1024, 23.74f }, { 4096, 30.81f }, { 16384, 36.82f }, { 65536, 41.9f },
		};
		constexpr int kMeasuredLast = static_cast<int>(std::size(kMeasured)) - 1;

		// The big box rays are thrown across.
		const Box kThrown{ { -6.5f, -2.0f }, { -0.5f, 2.0f } };
		constexpr float kThrownMost = 4000.0f;

		// A number from 0 to 1 for a pair of whole ones, the same every time.
		double hash01(uint32_t a, uint32_t b) {
			uint32_t v = a * 0x9E3779B1u + b * 0x85EBCA77u + 0x165667B1u;
			v ^= v >> 15;
			v *= 0x2C1B3C6Du;
			v ^= v >> 12;
			v *= 0x297A2D39u;
			v ^= v >> 15;
			return v / 4294967296.0;
		}
		// The i-th random line across the big box: any direction and any distance from its
		// middle alike, those that miss the box left out.
		struct Line {
			ImVec2 at, dir;
		};
		const std::vector<Line>& thrown_lines() {
			static const std::vector<Line> lines = [] {
				std::vector<Line> out;
				const ImVec2 middle = mul(add(kThrown.lo, kThrown.hi), 0.5f);
				const float reach = 0.5f * length(sub(kThrown.hi, kThrown.lo));
				for (uint32_t i = 0; out.size() < static_cast<size_t>(kThrownMost); ++i) {
					const ImVec2 n = unit(kPi * static_cast<float>(hash01(i, 1u)));
					const Line l{ add(middle, mul(n, reach * (2.0f * static_cast<float>(hash01(i, 2u)) - 1.0f))), perp(n) };
					const Span s = in_box(l.at, l.dir, kThrown);
					if (s.in < s.out) out.push_back(l);
				}
				return out;
			}();
			return lines;
		}

		// A row of twelve shapes to cut, by its number: in three groups, some tight and some
		// not, one cut clearly the cheapest, and that not the one with half on each side.
		constexpr int kRowShapes = 12, kRowShown = 373; // the row the explanations cut
		std::vector<Disc> row_of(int number) {
			std::vector<Disc> row;
			for (uint32_t attempt = 0; attempt < 400; ++attempt) {
				const uint32_t seed = static_cast<uint32_t>(number) * 401u + attempt;
				uint32_t draws = 0;
				const auto u = [&] { return hash01(seed, ++draws); };
				const int first = 1 + static_cast<int>(u() * 8.0);
				const int second = 1 + static_cast<int>(u() * (kRowShapes - 1 - first));
				const int groups[] = { first, second, kRowShapes - first - second };
				if (std::min({ groups[0], groups[1], groups[2] }) < 1) continue;
				row.clear();
				double x = 0.0;
				for (int g = 0; g < 3; ++g) {
					const double tight = 0.55 + 0.5 * u();
					for (int j = 0; j < groups[g]; ++j) {
						x += j == 0 && g > 0 ? 1.2 + 2.6 * u() : tight;
						const double r = 0.24 + 0.16 * u();
						row.push_back({ { static_cast<float>(x), static_cast<float>(0.1 + r + u() * (2.4 - 2.0 * r)) }, static_cast<float>(r) });
					}
				}
				// As wide as the figure, no two on top of each other.
				constexpr float wide = 10.9f;
				const float lo = row.front().at.x, hi = row.back().at.x;
				float nearest = FLT_MAX;
				for (Disc& d : row) d.at.x = -0.5f * wide + (d.at.x - lo) / (hi - lo) * wide;
				for (size_t i = 1; i < row.size(); ++i) nearest = std::min(nearest, row[i].at.x - row[i - 1].at.x);
				if (nearest < 0.42f) continue;
				std::vector<float> cost = cut_costs(row);
				const auto best = std::min_element(cost.begin(), cost.end());
				if (best - cost.begin() + 1 == kRowShapes / 2) continue;
				std::sort(cost.begin(), cost.end());
				if (cost[1] - cost[0] >= 0.25f && cost[0] <= 9.5f) break;
			}
			return row;
		}
		constexpr float kRowUp = 0.25f, kRowAlone = -0.95f; // the row's floor, over the costs and without them
		constexpr float kCostBase = -3.5f, kCostUnit = 0.245f; // a cost of 0, and how high one test is

		// =================================================================
		// A MODEL AND ITS COPIES
		// =================================================================

		// The model: a fish made of triangles, in order from its tail to its nose, the right
		// way up at the origin of its own space.
		constexpr ImVec2 kFish[] = {
			{ 1.3f, 0.0f }, { 0.7f, 0.42f }, { 0.0f, 0.5f }, { -0.65f, 0.16f }, { -1.25f, 0.55f }, { -1.0f, 0.0f }, { -1.25f, -0.5f },
			{ -0.65f, -0.12f }, { 0.0f, -0.42f }, { 0.7f, -0.34f }, { 0.35f, 0.02f }, { -0.25f, 0.04f }, { -0.4f, 0.9f },
		};
		constexpr int kFishTriangles[][3] = {
			{ 3, 4, 5 }, { 3, 5, 7 }, { 7, 5, 6 }, { 2, 3, 12 }, { 3, 7, 11 }, { 3, 11, 2 }, { 7, 8, 11 },
			{ 2, 11, 10 }, { 8, 10, 11 }, { 1, 2, 10 }, { 8, 9, 10 }, { 0, 1, 10 }, { 9, 0, 10 },
		};
		// Its tree: each box is round a run of those triangles, from one to before another.
		constexpr int kFishBoxes[][2] = { { 0, 13 }, { 0, 6 }, { 6, 13 }, { 0, 3 }, { 3, 6 }, { 6, 9 }, { 9, 13 } };
		ImVec2 fish(int corner) { return kFish[corner]; }

		// Where a copy stands: scaled first, then turned, then moved (M = T R S).
		struct Place {
			ImVec2 at{};
			float degrees = 0.0f, scale = 1.0f;
			ImVec2 turn_out(ImVec2 d) const { return mul(rotate(d, radians(degrees)), scale); }
			ImVec2 out(ImVec2 p) const { return add(at, turn_out(p)); }
			ImVec2 turn_in(ImVec2 d) const { return mul(rotate(d, -radians(degrees)), 1.0f / scale); }
			ImVec2 in(ImVec2 p) const { return turn_in(sub(p, at)); }
		};
		// The box of a run of the fish's triangles, in its own space or round a copy.
		Box fish_box(int first, int last, const Place& place = {}) {
			Box b;
			for (int i = first; i < last; ++i)
				for (const int k : kFishTriangles[i]) b.take({ place.out(kFish[k]), 0.0f });
			return b;
		}
		void draw_fish(const FigureCanvas& c, const Place& place, const ImVec4& colour, int lit, float alpha) {
			for (int i = 0; i < static_cast<int>(std::size(kFishTriangles)); ++i) {
				ImVec2 p[3];
				for (int k = 0; k < 3; ++k) p[k] = c.screen(place.out(kFish[kFishTriangles[i][k]]));
				c.dl->AddTriangleFilled(p[0], p[1], p[2], i == lit ? rgba(kLight, 0.75f * alpha) : rgba(colour, 0.25f * alpha));
				c.dl->AddTriangle(p[0], p[1], p[2], rgba(colour, 0.8f * alpha), 1.0f * c.s);
			}
			c.dl->AddCircleFilled(c.screen(place.out({ 0.88f, 0.1f })), 0.07f * place.scale * c.scale, rgba(col::text, alpha), 12);
		}

		// The figure's copies, and the ray it starts with.
		constexpr Place kCopies[] = { { { -2.1f, 1.7f }, 25.0f, 1.15f }, { { 0.9f, -1.0f }, 160.0f, 1.7f }, { { 3.4f, 1.6f }, -70.0f, 1.2f } };
		constexpr ImVec2 kCopiesEye{ -4.6f, -2.6f };
		constexpr float kCopiesRest = 0.62f;

		// The exercise's: a copy and a ray in whole numbers, so that the model sees the ray
		// on the halves of its grid.
		constexpr struct Taken {
			Place place;
			ImVec2 from;
			float degrees;
		} kTaken[] = {
			{ { { -1.0f, -1.0f }, 90.0f, 1.0f }, { -3.0f, 0.0f }, 0.0f }, { { { -2.0f, 1.0f }, 180.0f, 1.0f }, { -3.0f, 3.0f }, -90.0f },
			{ { { 0.0f, -2.0f }, 0.0f, 2.0f }, { -2.0f, 3.0f }, -90.0f }, { { { -2.0f, 0.0f }, 90.0f, 2.0f }, { 2.0f, -1.0f }, 180.0f },
			{ { { 2.0f, -1.0f }, 180.0f, 2.0f }, { -4.0f, -2.0f }, 0.0f }, { { { -1.0f, 0.0f }, 270.0f, 2.0f }, { 3.0f, 1.0f }, 180.0f },
			{ { { 3.0f, 0.0f }, 90.0f, 2.0f }, { -2.0f, 2.0f }, 0.0f }, { { { 1.0f, 0.0f }, 270.0f, 2.0f }, { -4.0f, -1.0f }, 0.0f },
			{ { { -2.0f, 2.0f }, 180.0f, 2.0f }, { -4.0f, -1.0f }, 90.0f },
		};

		// A part of the figure with units of its own, on a panel with its name.
		FigureCanvas panel(const FigureCanvas& c, ImVec2 lo, ImVec2 hi, float unit, const char* name) {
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
			grid(p, true);
			c.dl->PopClipRect();
			c.dl->AddRect(p.p0, p.p1, rgba(col::border, 1.0f), 6.0f * c.s);
			plate_words(c, add(p.p0, ImVec2(9.0f * c.s, 5.0f * c.s)), name, rgba(col::text_dim, 1.0f), 0.8f);
			return p;
		}

	} // namespace

	// ====================================================================
	// RANDOM TARGETS
	// ====================================================================

	bool FigureView::pick_speed_target() {
		const auto rnd = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(m_Rng); };
		const std::vector<float> old = m_Target;
		const auto pick = [&](auto make, auto fine) {
			for (int tries = 0; tries < 60; ++tries) {
				m_Target = { static_cast<float>(make()) };
				if (m_Target != old && fine()) break;
			}
		};
		if (m_Goal == "through") {
			const Span now = in_box(kEye, unit(m_Angle), kSlabs);
			pick([&] { return 0.5f * static_cast<float>(rnd(2, 6)); }, [&] { return std::abs(now.out - now.in - m_Target[0]) > 0.3f; });
			return true;
		}
		if (m_Goal == "walk") {
			pick([&] { return rnd(1, static_cast<int>(std::size(kAims))); }, [] { return true; });
			return true;
		}
		if (m_Goal == "chance") {
			const ImVec2 size = m_Handles.size() >= 2 ? sub(m_Handles[1], m_Handles[0]) : ImVec2(0.0f, 0.0f);
			pick([&] { return 0.1f * static_cast<float>(rnd(3, 7)); },
				[&] { return std::abs((size.x + size.y) / kThrown.border() - m_Target[0]) > 0.04f; });
			return true;
		}
		if (m_Goal == "cheapest") {
			pick([&] { return rnd(1, 999); }, [] { return true; });
			return true;
		}
		if (m_Goal == "take") {
			pick([&] { return rnd(1, static_cast<int>(std::size(kTaken))); }, [] { return true; });
			return true;
		}
		return false;
	}

	// ====================================================================
	// SLABS: a ray and a box, as the times it is between its sides
	// ====================================================================

	void FigureView::draw_slabs(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "through" && !m_Target.empty();
		const float shape_p = part("shape", f.shows("shape"));
		const float x_p = part("slab", f.shows("slab") || f.shows("slabs"));
		const float y_p = part("slabs", f.shows("slabs"));

		// The ray, dragged over the times and not on them; in the exercise, only turned.
		if (exercise) m_Origin = kEye;
		FigureCanvas over = c;
		if (m_Drag < 0 && c.world(c.mouse).y < kFloor) over.hovered = over.pressed = false;
		aim_ray(over, !exercise, kAimRest, 0.3f, true);
		c.taken = over.taken;
		m_Origin.y = std::max(m_Origin.y, kFloor + 0.3f);

		const ImVec2 lo = c.lo(), hi = c.hi();
		const ImVec2 O{ rounded(m_Origin.x), rounded(m_Origin.y) }; // as they are written, so that the sums on show are exact
		const auto towards = [&](float angle) { return exercise ? unit(angle) : ImVec2(rounded(std::cos(angle), 0.001f), rounded(std::sin(angle), 0.001f)); };
		// How long the ray is in the box, as its two times are written.
		const auto stay = [&](float angle) {
			const Span in = in_box(O, towards(angle), kSlabs);
			return crosses(in) ? rounded(in.out) - rounded(std::max(in.in, 0.0f)) : 0.0f;
		};
		const auto right = [&](float angle) { return std::abs(stay(angle) - m_Target[0]) < 1e-3f; };
		// The exercise's handle, far out along the ray, where a pixel turns it the least: D's
		// tip is so near that a pixel there may be half a unit in the box.
		const auto grip = [&](float angle) {
			const ImVec2 d = unit(angle);
			return add(m_Origin, mul(d, in_box(m_Origin, d, { { lo.x + 0.4f, kFloor + 0.35f }, { 5.6f, hi.y - 0.35f } }).out));
		};
		const bool held = m_RayHot == 1;
		if (exercise) m_RayHot = -1; // it is the handle that lights up, not the tip
		// Let go within a few pixels of what the exercise asks for, it settles there.
		if (exercise && m_Touched && m_Drag < 0) {
			const float from = m_Angle, reach = 3.5f * s / (c.scale * length(sub(grip(from), m_Origin)));
			for (int i = 0; i <= 400 && !right(m_Angle); ++i) {
				const float a = from + reach * static_cast<float>(i % 2 ? i + 1 : -i) / 400.0f; // on one side and the other, farther each time
				if (right(a)) m_Angle = a;
			}
		}
		const ImVec2 D = towards(m_Angle);
		const Span sx = between(O.x, D.x, kSlabs.lo.x, kSlabs.hi.x), sy = between(O.y, D.y, kSlabs.lo.y, kSlabs.hi.y);
		const Span in = both(sx, sy);
		const bool through = crosses(in);
		constexpr float far_t = 16.0f;
		const auto at = [&](float t) { return add(m_Origin, mul(D, std::min(t, far_t))); };

		c.dl->PushClipRect(c.p0, ImVec2(c.p1.x, c.screen({ 0.0f, kFloor }).y), true);
		// Between two sides: the strip between their lines, on and on either way.
		const auto wall = [&](ImVec2 a, ImVec2 b, const ImVec4& colour, float alpha) { segment(c, a, b, rgba(colour, 0.75f * alpha), 1.5f); };
		if (x_p > 0.0f) {
			c.dl->AddRectFilled(c.screen({ kSlabs.lo.x, hi.y }), c.screen({ kSlabs.hi.x, lo.y }), rgba(col::axis_x, 0.12f * x_p));
			for (const float x : { kSlabs.lo.x, kSlabs.hi.x }) wall({ x, lo.y }, { x, hi.y }, col::axis_x, x_p);
		}
		if (y_p > 0.0f) {
			c.dl->AddRectFilled(c.screen({ lo.x, kSlabs.hi.y }), c.screen({ hi.x, kSlabs.lo.y }), rgba(col::axis_y, 0.12f * y_p));
			for (const float y : { kSlabs.lo.y, kSlabs.hi.y }) wall({ lo.x, y }, { hi.x, y }, col::axis_y, y_p);
		}

		// The rock in the box, the triangle the ray meets lit; then the box.
		float t_rock = FLT_MAX;
		const int met = first_hit(m_Origin, D, kRockTriangles, rock, t_rock);
		if (shape_p > 0.0f) {
			for (int i = 0; i < static_cast<int>(std::size(kRockTriangles)); ++i) {
				const int* k = kRockTriangles[i];
				const ImVec2 p[] = { c.screen(rock(k[0])), c.screen(rock(k[1])), c.screen(rock(k[2])) };
				const float lit = through ? 1.0f : 0.45f;
				c.dl->AddTriangleFilled(p[0], p[1], p[2], i == met ? rgba(kLight, 0.75f * shape_p) : rgba(col::info, (0.2f + 0.07f * static_cast<float>(i % 3)) * lit * shape_p));
				c.dl->AddTriangle(p[0], p[1], p[2], rgba(col::info, 0.8f * lit * shape_p), 1.0f * s);
			}
		}
		c.dl->AddRect(c.screen({ kSlabs.lo.x, kSlabs.hi.y }), c.screen({ kSlabs.hi.x, kSlabs.lo.y }), rgba(col::text, 0.95f), 0.0f, 0, 2.5f * s);

		// The ray; bright while it is in the box, or between the one pair of sides shown.
		segment(c, m_Origin, at(far_t), rgba(col::text_dim, 0.6f), 1.5f);
		if (sx.out > 0.0f && x_p > 0.0f) segment(c, at(std::max(sx.in, 0.0f)), at(sx.out), rgba(col::axis_x, x_p * (1.0f - y_p)), 4.0f);
		if (through) segment(c, at(std::max(in.in, 0.0f)), at(in.out), rgba(kLight, std::max(shape_p, y_p)), 4.0f);
		if (met >= 0) dot_at(c, at(t_rock), rgba(kLight, shape_p), 5.0f);
		c.dl->PopClipRect();
		// The sides' lines, named, clear of the box.
		if (x_p > 0.0f) {
			const float y = kFloor + 0.32f;
			formula(c, add(c.screen({ kSlabs.lo.x, y }), ImVec2(-8.0f * s, 0.0f)), "x = " + num(kSlabs.lo.x), fs * 0.85f, rgba(col::axis_x, x_p), 1.0f);
			formula(c, add(c.screen({ kSlabs.hi.x, y }), ImVec2(8.0f * s, 0.0f)), "x = " + num(kSlabs.hi.x), fs * 0.85f, rgba(col::axis_x, x_p), 0.0f);
		}
		if (y_p > 0.0f) {
			for (const float y : { kSlabs.lo.y, kSlabs.hi.y })
				formula(c, add(c.screen({ 6.8f, y }), ImVec2(0.0f, -10.0f * s)), "y = " + num(y), fs * 0.85f, rgba(col::axis_y, y_p), 1.0f);
		}
		draw_aim(c, !exercise);
		// Where the ray goes in and out, over D's name, which may be beside one of them.
		c.dl->PushClipRect(c.p0, ImVec2(c.p1.x, c.screen({ 0.0f, kFloor }).y), true);
		const struct { Span span; ImVec4 colour; float alpha; } pairs[] = { { sx, col::axis_x, x_p }, { sy, col::axis_y, y_p } };
		for (const auto& p : pairs) {
			if (p.span.in >= 0.0f && p.span.in < far_t) passes(c, c.screen(at(p.span.in)), p.colour, true, p.alpha);
			if (p.span.out >= 0.0f && p.span.out < far_t) passes(c, c.screen(at(p.span.out)), p.colour, false, p.alpha);
		}
		c.dl->PopClipRect();
		if (exercise) handle(c, grip(m_Angle), rgba(col::text, 1.0f), held);

		// What is tested, counted: the box, and its triangles only when the ray crosses it.
		if (shape_p > 0.0f) {
			constexpr float y = -2.0f;
			constexpr int triangles = static_cast<int>(std::size(kRockTriangles));
			const ImU32 lit = rgba(kLight, shape_p), dim = rgba(col::text_faint, 0.6f * shape_p);
			c.dl->AddRect(c.screen({ -5.6f, y + 0.22f }), c.screen({ -5.0f, y - 0.22f }), lit, 0.0f, 0, 2.5f * s);
			small_words(c, c.screen({ -5.3f, y - 0.42f }), tr("the box"), rgba(col::text_dim, shape_p), true);
			for (int i = 0; i < triangles; ++i) {
				const float x = -3.9f + 0.52f * static_cast<float>(i);
				const ImVec2 p[] = { c.screen({ x - 0.19f, y - 0.2f }), c.screen({ x + 0.19f, y - 0.2f }), c.screen({ x, y + 0.22f }) };
				if (through) c.dl->AddTriangleFilled(p[0], p[1], p[2], lit);
				else c.dl->AddTriangle(p[0], p[1], p[2], dim, 1.5f * s);
			}
			small_words(c, c.screen({ -3.9f + 0.26f * static_cast<float>(triangles - 1), y - 0.42f }),
				fmt(tr("the shape's %d triangles"), triangles), rgba(col::text_dim, shape_p), true);
			const int tests = through ? 1 + triangles : 1;
			ImGui::PushFont(nullptr, ui::kFontSizeTitle);
			const ImVec2 size = ImGui::CalcTextSize("15");
			words_centred(c, add(c.screen({ 5.1f, y }), ImVec2(0.0f, -size.y * 0.5f)), std::to_string(tests), rgba(col::text, shape_p));
			ImGui::PopFont();
			small_words(c, c.screen({ 5.1f, y - 0.42f }), tests == 1 ? tr("test") : tr("tests"), rgba(col::text_dim, shape_p), true);
			sentence(c, 0, !through ? tr("It misses the box, so it can't hit the shape: that one test is enough.")
				: met >= 0 ? tr("It crosses the box, so the triangles are tested, and it hits one.")
				: tr("It crosses the box and misses the shape: only its triangles can tell."), rgba(col::text, shape_p));
		}

		// The times it is between each pair of sides, and between both at once.
		if (x_p > 0.0f) {
			const float axis = kBarY - 2.0f * kBarStep - 0.05f;
			time_shared(c, kBarY + 0.2f, axis, in, y_p);
			time_axis(c, axis, x_p);
			time_bar(c, kBarY, sx, in, y_p, "x", col::axis_x, x_p);
			time_bar(c, kBarY - kBarStep, sy, in, y_p, "y", col::axis_y, y_p);
		}
		if (x_p > 0.0f && y_p < 0.5f) {
			const float a = x_p * (1.0f - 2.0f * y_p);
			const auto time = [&](float x, float t) {
				return "\\frac{" + num(x) + " - " + term(O.x) + "}{" + fine(D.x) + "} = " + num(rounded(t));
			};
			// Going left, it meets the far side first.
			const float first = D.x >= 0.0f ? kSlabs.lo.x : kSlabs.hi.x, second = D.x >= 0.0f ? kSlabs.hi.x : kSlabs.lo.x;
			if (std::abs(D.x) > 0.02f) corner_label(c, 0, time(first, sx.in) + ", \\quad " + time(second, sx.out), rgba(col::text, a), a);
			else sentence(c, 0, tr("It runs along the two sides: always between them, or never."), rgba(col::text, a));
		}
		if (y_p > 0.5f) {
			const float a = 2.0f * y_p - 1.0f;
			const auto t = [](float v) { return std::abs(v) > 999.0f ? std::string(v < 0.0f ? "-\\infty" : "\\infty") : num(rounded(v)); };
			// (Not in the exercise, whose handle goes along there: the bars tell it too.)
			if (!exercise)
				corner_label(c, 0, "t_{in} = \\max(" + t(sx.in) + ", " + t(sy.in) + ") = " + t(in.in) + "\\quad t_{out} = \\min(" + t(sx.out) + ", " +
					t(sy.out) + ") = " + t(in.out), rgba(col::text, a), a);
			const bool behind = in.in <= in.out && in.out < 0.0f;
			sentence(c, -1, behind ? tr("The box is behind where the ray starts: it can't be hit.")
				: !through ? tr("Out of one pair before it is in the other: it misses the box.")
				: in.in < 0.0f ? tr("It starts inside the box: it went in before t = 0.")
				: tr("In both pairs at once for a while: it goes through the box."), rgba(through ? kLight : col::text_dim, a));
		}
		let_go(c, kEye, kAimRest);

		if (exercise) {
			const ImVec2 middle = at(0.5f * (std::max(in.in, 0.0f) + in.out));
			if (through) label_at(c, middle, 10.0f, 26.0f, "t_{out} - t_{in} = " + num(rounded(stay(m_Angle))), rgba(kLight, 1.0f));
			m_Exercise.solved = m_Touched && right(m_Angle);
			m_FlashAt = middle;
		}
	}

	// ====================================================================
	// BOX_3D: the same, of a box in space: three pairs of sides
	// ====================================================================

	void FigureView::draw_box_3d(FigureCanvas& c, const Figure&) {
		const float s = c.s;
		orbit(c);
		View3 v = make_view(c, m_Yaw, m_Pitch, {}, 1.0f);
		v.centre = c.screen({ 0.6f, 1.05f });
		v.scale = c.scale;

		// A ray from one place, aimed all over the box and off it.
		constexpr V3 half{ 1.5f, 0.95f, 1.15f };
		constexpr V3 o{ -4.4f, 0.5f, 2.4f };
		const V3 aim{ 1.5f * std::sin(m_Clock * 0.43f), 1.35f * std::sin(m_Clock * 0.55f + 0.6f), 1.2f * std::sin(m_Clock * 0.31f + 2.0f) };
		const V3 d = normalize3(aim - o);
		const struct { const char* name; ImVec4 colour; Span span; } pairs[] = {
			{ "x", col::axis_x, between(o.x, d.x, -half.x, half.x) },
			{ "y", col::axis_y, between(o.y, d.y, -half.y, half.y) },
			{ "z", col::axis_z, between(o.z, d.z, -half.z, half.z) },
		};
		// The last way in and the first way out, and whose they are.
		int last = 0, first = 0;
		for (int i = 1; i < 3; ++i) {
			if (pairs[i].span.in > pairs[last].span.in) last = i;
			if (pairs[i].span.out < pairs[first].span.out) first = i;
		}
		const Span in{ pairs[last].span.in, pairs[first].span.out };
		const bool through = crosses(in);
		const auto at = [&](float t) { return v.screen(o + d * t); };

		c.dl->PushClipRect(c.p0, ImVec2(c.p1.x, c.screen({ 0.0f, kFloor }).y), true);
		// The faces: those looking away first, then the ray, then those looking this way.
		const auto faces = [&](bool front) {
			for (int axis = 0; axis < 3; ++axis)
				for (const float side : { -1.0f, 1.0f }) {
					const V3 n{ axis == 0 ? side : 0.0f, axis == 1 ? side : 0.0f, axis == 2 ? side : 0.0f };
					if ((dot3(n, v.fwd) < 0.0f) != front) continue;
					ImVec2 p[4];
					for (int k = 0; k < 4; ++k) {
						const float a = k == 0 || k == 3 ? -1.0f : 1.0f, b = k < 2 ? -1.0f : 1.0f;
						const V3 q{ axis == 0 ? side : a, axis == 1 ? side : axis == 0 ? a : b, axis == 2 ? side : b };
						p[k] = v.screen({ q.x * half.x, q.y * half.y, q.z * half.z });
					}
					c.dl->AddQuadFilled(p[0], p[1], p[2], p[3], rgba(pairs[axis].colour, front ? 0.16f : 0.22f));
					c.dl->AddQuad(p[0], p[1], p[2], p[3], rgba(col::text, front ? 0.85f : 0.3f), (front ? 1.8f : 1.0f) * s);
				}
		};
		faces(false);
		const ImVec2 from = at(0.0f);
		c.dl->AddLine(from, at(kTimeHi), rgba(col::text_dim, 0.7f), 1.5f * s);
		if (through) c.dl->AddLine(at(std::max(in.in, 0.0f)), at(in.out), rgba(kLight, 1.0f), 4.0f * s);
		faces(true);
		for (const auto& p : pairs) {
			if (p.span.in >= 0.0f && p.span.in < kTimeHi) passes(c, at(p.span.in), p.colour, true, 1.0f);
			if (p.span.out >= 0.0f && p.span.out < kTimeHi) passes(c, at(p.span.out), p.colour, false, 1.0f);
		}
		arrow_s(c, from, at(1.0f), rgba(col::accent_text, 1.0f));
		c.dl->AddCircleFilled(from, 5.5f * s, rgba(col::text, 1.0f));
		label(c, ImVec2(from.x - 22.0f * s, from.y + 22.0f * s), "\\mathbf{O}", c.fs, rgba(col::text, 1.0f));
		c.dl->PopClipRect();

		constexpr float top = -1.35f, step = 0.48f, axis = top - 3.0f * step + 0.02f;
		time_shared(c, top + 0.19f, axis, in, 1.0f);
		time_axis(c, axis, 1.0f);
		for (int i = 0; i < 3; ++i) time_bar(c, top - step * static_cast<float>(i), pairs[i].span, in, 1.0f, pairs[i].name, pairs[i].colour, 1.0f);
		sentence(c, 0, through ? fmt(tr("In all three pairs at once from t = %s to %s: it goes through."), num(rounded(in.in)).c_str(), num(rounded(in.out)).c_str())
			: fmt(tr("Out of the %s pair before it is in the %s pair: it misses the box."), pairs[first].name, pairs[last].name),
			rgba(through ? kLight : col::text_dim, 1.0f));
		turn_hint(c);
	}

	// ====================================================================
	// BVH: shapes in boxes in boxes, and a ray's walk down them
	// ====================================================================

	void FigureView::draw_bvh(FigureCanvas& c, const Figure& f) {
		using Do = Move::Kind;
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "walk" && !m_Target.empty();
		const bool walking = f.shows("walk") || exercise, building = f.shows("tree") && !walking;
		const float walk_p = part("walk", walking), tree_p = part("tree", building);
		const float plain_p = std::max(0.0f, 1.0f - walk_p - tree_p);
		const std::vector<Disc>& all = shapes();
		const Tree& tree = shapes_tree();
		const int count = static_cast<int>(all.size());

		// The ray: the exercise's own, or one to drag among the shapes.
		if (exercise || !m_Aimed) {
			const Aim& a = kAims[exercise ? std::clamp(static_cast<int>(m_Target[0]), 1, static_cast<int>(std::size(kAims))) - 1 : 0];
			m_Origin = a.at;
			m_Angle = radians(a.degrees);
		}
		if (!exercise && !building) {
			aim_ray(c, true, 0.0f, 0.0f, true);
			m_Origin = { std::min(m_Origin.x, 0.6f), std::clamp(m_Origin.y, -3.2f, 2.4f) };
		} else {
			m_RayHot = -1;
		}
		const ImVec2 D = unit(m_Angle);
		const Walk w = walk(m_Origin, D);

		// What is being shown, a move at a time, from its start whenever that changes. The
		// ray being dragged, or the exercise done: where it all comes to.
		const int mode = exercise ? 3 : walking ? 2 : building ? 1 : 0;
		if (mode != m_CountsMode || m_Drag >= 0) m_Play = 0.0f;
		m_CountsMode = mode;
		m_Play += m_Dt;
		const auto playing = [&](int last, float each, float rest) {
			if (m_Drag >= 0) return last;
			return std::min(static_cast<int>(std::fmod(m_Play, each * static_cast<float>(last) + rest) / each), last);
		};
		const int moves = static_cast<int>(w.moves.size());
		const int now = exercise ? (m_Exercise.done ? moves - 1 : -1) : playing(moves - 1, 1.6f, 4.5f);
		const int level = playing(tree.depth, 1.6f, 5.0f);
		const int turn = playing(count, 0.45f, 3.0f); // one by one: the shape being tested, or `count`: done

		// What became of each box and each shape, so far.
		enum class Seen { Not, In, Waits, Out };
		enum class Tried { Not, Missed, Nearest, Farther };
		std::vector<Seen> seen(tree.nodes.size(), Seen::Not);
		std::vector<Tried> tried(all.size(), Tried::Not);
		int boxes = 0, tests = 0, nearest = -1;
		const auto test = [&](int shape, float t, bool is_nearest) {
			++tests;
			if (is_nearest && nearest >= 0) tried[nearest] = Tried::Farther;
			if (is_nearest) nearest = shape;
			tried[shape] = is_nearest ? Tried::Nearest : t < FLT_MAX ? Tried::Farther : Tried::Missed;
		};
		float t_nearest = FLT_MAX;
		if (mode >= 2) {
			for (int i = 0; i <= now; ++i) {
				const Move& m = w.moves[i];
				if (m.kind == Do::Enter) {
					++boxes;
					seen[m.node] = Seen::In;
					const TreeNode& n = tree.nodes[m.node];
					if (!n.leaf()) {
						seen[n.left] = m.left ? Seen::Waits : Seen::Out;
						seen[n.right] = m.right ? Seen::Waits : Seen::Out;
					}
				} else if (m.kind == Do::Pass) {
					seen[m.node] = Seen::Out;
				} else if (m.kind == Do::Test) {
					test(m.shape, m.t, m.nearest);
					if (m.nearest) t_nearest = m.t;
				}
			}
		} else if (mode == 0) {
			for (int i = 0; i < std::min(turn + 1, count); ++i) {
				const float t = meets(m_Origin, D, all[i]);
				test(i, t, t < t_nearest);
				t_nearest = std::min(t_nearest, t);
			}
		}
		std::vector<char> gone(tree.nodes.size(), 0); // in a box that was left out
		std::vector<char> hidden(all.size(), 0);
		for (size_t i = 0; i < tree.nodes.size(); ++i) {
			const TreeNode& n = tree.nodes[i];
			gone[i] = n.parent >= 0 && (gone[n.parent] || seen[n.parent] == Seen::Out);
			if (n.leaf() && (gone[i] || seen[i] == Seen::Out))
				for (const int k : n.shapes) hidden[k] = 1;
		}
		const Move* move = mode >= 2 && now >= 0 ? &w.moves[now] : nullptr;
		const auto seen_colour = [](Seen state) {
			return state == Seen::In ? of(walk_colours::entered) : state == Seen::Waits ? of(walk_colours::stacked)
				: state == Seen::Out ? of(walk_colours::out) : of(walk_colours::around);
		};

		// The leaves, to click in the exercise: in the tree, or round their shapes.
		const auto box_on_screen = [&](const TreeNode& n, ImVec2& a, ImVec2& b) {
			const float pad = (3.0f + 3.0f * static_cast<float>(tree.depth - n.depth)) * s; // each clear of those in it
			a = c.screen({ n.box.lo.x, n.box.hi.y });
			b = c.screen({ n.box.hi.x, n.box.lo.y });
			a = ImVec2(a.x - pad, a.y - pad);
			b = ImVec2(b.x + pad, b.y + pad);
		};
		const auto leaf_in_tree = [&](const TreeNode& n, ImVec2& a, ImVec2& b) {
			const ImVec2 p = tree_place(n);
			a = c.screen({ p.x - kLeafHalf.x, p.y + kLeafHalf.y });
			b = c.screen({ p.x + kLeafHalf.x, p.y - kLeafHalf.y });
		};
		const auto over = [&](ImVec2 a, ImVec2 b) { return c.hovered && c.mouse.x >= a.x && c.mouse.x <= b.x && c.mouse.y >= a.y && c.mouse.y <= b.y; };
		int hot = -1;
		if (exercise && !m_Exercise.done) {
			for (int i = 0; i < static_cast<int>(tree.nodes.size()); ++i) {
				if (!tree.nodes[i].leaf()) continue;
				ImVec2 a, b, p, q;
				box_on_screen(tree.nodes[i], a, b);
				leaf_in_tree(tree.nodes[i], p, q);
				if (over(a, b) || over(p, q)) hot = i;
			}
			if (hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			if (hot >= 0 && c.pressed && !c.taken) {
				m_Marked ^= 1u << hot;
				m_Touched = c.taken = true;
			}
		}
		const auto marked = [&](int node) { return exercise && !m_Exercise.done && (m_Marked >> node & 1u) != 0; };

		// The boxes round the shapes, those in others inside them.
		for (int i = 0; i < static_cast<int>(tree.nodes.size()); ++i) {
			const TreeNode& n = tree.nodes[i];
			ImVec2 a, b;
			box_on_screen(n, a, b);
			if (tree_p > 0.0f && n.depth <= level) {
				const bool newest = n.depth == level;
				if (newest) c.dl->AddRectFilled(a, b, rgba(col::accent, 0.08f * tree_p), 3.0f * s);
				c.dl->AddRect(a, b, rgba(newest ? col::accent_text : col::text_dim, (newest ? 1.0f : 0.5f) * tree_p), 3.0f * s, 0, (newest ? 2.0f : 1.2f) * s);
			}
			if (walk_p <= 0.0f) continue;
			const Seen state = seen[i];
			const bool current = move && move->node == i && move->kind != Do::End;
			const float alpha = gone[i] ? 0.12f : state == Seen::Not ? 0.4f : current ? 1.0f : 0.75f;
			if (current || hot == i || marked(i))
				c.dl->AddRectFilled(a, b, rgba(marked(i) || hot == i ? col::accent : seen_colour(state), (marked(i) ? 0.22f : 0.1f) * walk_p), 3.0f * s);
			c.dl->AddRect(a, b, rgba(marked(i) ? col::accent_text : seen_colour(state), (marked(i) ? 1.0f : alpha) * walk_p), 3.0f * s, 0,
				(current || marked(i) ? 2.8f : 1.5f) * s);
		}

		// The ray, bright as far as the nearest hit so far. Not while the tree is built:
		// that is done before any ray.
		const float ray_p = 1.0f - tree_p;
		if (ray_p > 0.0f) {
			const ImVec2 stop = add(m_Origin, mul(D, std::min(t_nearest, 14.0f)));
			c.dl->PushClipRect(c.p0, ImVec2(c.screen({ kTreeX0 - 0.55f, 0.0f }).x, c.p1.y), true);
			segment(c, m_Origin, stop, rgba(col::text, 0.85f * ray_p), 2.0f);
			if (t_nearest < FLT_MAX) segment(c, stop, add(m_Origin, mul(D, 14.0f)), rgba(col::text_dim, 0.35f * ray_p), 1.5f);
			c.dl->PopClipRect();
		}

		// The shapes, numbered.
		const auto shape_colour = [](Tried state) {
			return state == Tried::Nearest ? of(walk_colours::hit) : state == Tried::Farther ? of(walk_colours::farther)
				: state == Tried::Missed ? of(walk_colours::out) : col::info;
		};
		const int testing = mode == 0 ? (turn < count ? turn : -1) : move && move->kind == Do::Test ? move->shape : -1;
		const auto number = [&](ImVec2 at, int k, ImU32 colour) {
			const std::string text = std::to_string(k + 1);
			const float size = fs * 0.85f;
			const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str());
			c.dl->AddText(ImGui::GetFont(), size, ImVec2(at.x - extent.x * 0.5f, at.y - extent.y * 0.5f), colour, text.c_str());
		};
		for (int i = 0; i < count; ++i) {
			const ImVec2 at = c.screen(all[i].at);
			const float r = all[i].r * c.scale;
			const bool out = hidden[i] != 0 && tried[i] == Tried::Not;
			const ImVec4 colour = shape_colour(tried[i]);
			c.dl->AddCircleFilled(at, r, rgba(colour, out ? 0.06f : tried[i] == Tried::Nearest ? 0.4f : 0.18f), 40);
			c.dl->AddCircle(at, r, rgba(colour, out ? 0.3f : 0.95f), 40, (i == testing ? 3.5f : 1.8f) * s);
			number(at, i, rgba(col::text, out ? 0.35f : 1.0f));
		}
		if (t_nearest < FLT_MAX) dot_at(c, add(m_Origin, mul(D, t_nearest)), rgba(of(walk_colours::hit), 1.0f), 4.5f);
		if (ray_p > 0.5f) draw_aim(c, !exercise);

		// The tree: a box over its two halves, down to the leaves and their shapes.
		const float drawn_p = std::max(walk_p, tree_p);
		if (drawn_p > 0.0f) {
			const auto shown = [&](const TreeNode& n) { return tree_p > walk_p && n.depth > level ? 0.0f : drawn_p; };
			for (int i = 1; i < static_cast<int>(tree.nodes.size()); ++i) {
				const TreeNode& n = tree.nodes[i];
				const TreeNode& p = tree.nodes[n.parent];
				const ImVec2 from = tree_place(p), to = tree_place(n);
				segment(c, { from.x, from.y - kInnerHalf }, { to.x, to.y + (n.leaf() ? kLeafHalf.y : kInnerHalf) },
					rgba(gone[i] ? col::text_faint : seen_colour(seen[i]), (gone[i] ? 0.25f : 0.6f) * shown(n)), 1.5f);
			}
			for (int i = 0; i < static_cast<int>(tree.nodes.size()); ++i) {
				const TreeNode& n = tree.nodes[i];
				const float a = shown(n);
				if (a <= 0.0f) continue;
				const bool newest = tree_p > walk_p && n.depth == level;
				const bool current = move && move->node == i && move->kind != Do::End;
				const ImVec4 colour = marked(i) || newest ? col::accent_text : seen_colour(seen[i]);
				const float strong = gone[i] ? 0.25f : seen[i] == Seen::Not && !newest && !marked(i) ? 0.55f : 1.0f;
				ImVec2 lo, hi;
				if (n.leaf()) {
					leaf_in_tree(n, lo, hi);
				} else {
					const ImVec2 p = tree_place(n);
					lo = c.screen({ p.x - kInnerHalf, p.y + kInnerHalf });
					hi = c.screen({ p.x + kInnerHalf, p.y - kInnerHalf });
				}
				c.dl->AddRectFilled(lo, hi, rgba(marked(i) || hot == i ? col::accent : seen[i] == Seen::Not ? col::raised : colour,
					(marked(i) ? 0.4f : hot == i ? 0.25f : current ? 0.45f : 0.2f) * a * (gone[i] ? 0.4f : 1.0f)), 4.0f * s);
				c.dl->AddRect(lo, hi, rgba(colour, strong * a), 4.0f * s, 0, (current || marked(i) ? 2.8f : 1.6f) * s);
				for (size_t k = 0; k < n.shapes.size() && n.leaf(); ++k) {
					const int shape = n.shapes[k];
					const float line = fs * 0.95f, y = (lo.y + hi.y) * 0.5f + (static_cast<float>(k) - 0.5f * static_cast<float>(n.shapes.size() - 1)) * line;
					const ImVec4 ink = tried[shape] == Tried::Not ? col::text : shape_colour(tried[shape]);
					number(ImVec2((lo.x + hi.x) * 0.5f, y), shape, rgba(ink, a * (hidden[shape] ? 0.35f : 1.0f)));
				}
			}
			// What the colours say.
			if (walk_p > 0.5f && (!exercise || m_Exercise.done)) {
				const struct { ImVec4 colour; const char* name; } keys[] = {
					{ of(walk_colours::entered), tr("entered") }, { of(walk_colours::stacked), tr("waiting") }, { of(walk_colours::out), tr("left out") },
				};
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				float wide = 0.0f;
				for (const auto& k : keys) wide += ImGui::CalcTextSize(k.name).x + 36.0f * s;
				ImVec2 at = c.screen({ 0.5f * (kTreeX0 + kTreeX1), -2.85f });
				at.x -= 0.5f * (wide - 18.0f * s);
				for (const auto& k : keys) {
					const float h = ImGui::GetFontSize();
					c.dl->AddRectFilled(ImVec2(at.x, at.y + h * 0.5f - 5.0f * s), ImVec2(at.x + 10.0f * s, at.y + h * 0.5f + 5.0f * s), rgba(k.colour, walk_p), 2.0f * s);
					words_at(c, ImVec2(at.x + 16.0f * s, at.y), k.name, rgba(col::text_dim, walk_p));
					at.x += ImGui::CalcTextSize(k.name).x + 36.0f * s;
				}
				ImGui::PopFont();
			}
		}
		// Without one: the shapes in a list, each tested in its turn.
		if (plain_p > 0.0f) {
			for (int i = 0; i < count; ++i) {
				const ImVec2 at{ 1.6f + 0.92f * static_cast<float>(i % 6), 0.75f - 0.95f * static_cast<float>(i / 6) };
				const ImVec2 lo = c.screen({ at.x - 0.36f, at.y + 0.36f }), hi = c.screen({ at.x + 0.36f, at.y - 0.36f });
				const ImVec4 colour = shape_colour(tried[i]);
				const bool done = tried[i] != Tried::Not;
				c.dl->AddRectFilled(lo, hi, rgba(done ? colour : col::raised, (done ? 0.22f : 1.0f) * plain_p), 4.0f * s);
				c.dl->AddRect(lo, hi, rgba(done ? colour : col::text_faint, plain_p), 4.0f * s, 0, (i == testing ? 3.0f : 1.5f) * s);
				number(c.screen(at), i, rgba(col::text, (done ? 1.0f : 0.55f) * plain_p));
			}
			const ImVec2 at = c.screen({ 3.9f, -1.15f });
			ImGui::PushFont(nullptr, ui::kFontSizeTitle);
			const float h = ImGui::GetFontSize();
			words_centred(c, at, std::to_string(tests), rgba(col::text, plain_p));
			ImGui::PopFont();
			words_centred(c, ImVec2(at.x, at.y + h * 1.15f), tests == 1 ? tr("test") : tr("tests"), rgba(col::text_dim, plain_p));
		}

		// The move being made, in words, and the count so far.
		const ImU32 words = rgba(col::text, 1.0f), dim = rgba(col::text_dim, 1.0f);
		const auto t_words = [](float t) { return num(rounded(t)); };
		if (mode == 0) {
			sentence(c, 0, turn < count ? fmt(tr("One by one: shape %d."), turn + 1)
				: nearest >= 0 ? fmt(tr("One by one: %d tests to find that shape %d is the nearest it hits."), tests, nearest + 1)
				: fmt(tr("One by one: %d tests to find that it hits nothing."), tests), words);
		} else if (mode == 1) {
			sentence(c, 0, level == 0 ? tr("A box round every shape.")
				: level < tree.depth ? tr("Each box in two, and those in two again.")
				: fmt(tr("Down to its leaves: %d boxes of one or two shapes."), tree.leaves), words);
		} else if (exercise && !m_Exercise.done) {
			int marks = 0;
			for (int i = 0; i < static_cast<int>(tree.nodes.size()); ++i) marks += marked(i) ? 1 : 0;
			const bool wrong = marks >= w.leaf_count && m_Marked != w.leaves;
			sentence(c, 0, fmt(tr("Leaves marked: %d of %d."), marks, w.leaf_count), words);
			if (wrong) sentence(c, 1, tr("Not those: follow the ray from the root, the nearer box first."), rgba(col::warning, 1.0f));
		} else if (move) {
			std::string say;
			switch (move->kind) {
			case Do::Enter:
				say = tree.nodes[move->node].leaf() ? tr("Into a leaf: its shapes are tested.")
					: move->left && move->right ? tr("Into a box: the ray crosses both halves. The nearer goes first, the other waits.")
					: move->left || move->right ? tr("Into a box: the ray crosses one half. The other is left out, with all it holds.")
					: tr("Into a box: the ray misses both halves.");
				break;
			case Do::Test:
				say = move->t == FLT_MAX ? fmt(tr("Shape %d: missed."), move->shape + 1)
					: move->nearest ? fmt(tr("Shape %d: hit at t = %s, the nearest so far."), move->shape + 1, t_words(move->t).c_str())
					: fmt(tr("Shape %d: hit at t = %s, past the nearest."), move->shape + 1, t_words(move->t).c_str());
				break;
			case Do::Pass: say = tr("A box that waited starts past that hit: passed over, unopened."); break;
			case Do::End:
				say = boxes == 0 ? std::string(tr("It misses the box round every shape: nothing to test."))
					: w.hit >= 0 ? fmt(tr("Done: it hits shape %d, and nothing nearer."), w.hit + 1) : std::string(tr("Done: it hits nothing."));
				break;
			}
			sentence(c, 0, say, words);
			sentence(c, 1, fmt(tr("Boxes entered: %d. Shapes tested: %d of %d."), boxes, tests, count), dim);
		}

		if (exercise) {
			m_Exercise.solved = m_Touched && m_Marked == w.leaves;
			m_FlashAt = w.hit >= 0 ? add(m_Origin, mul(D, w.t)) : m_Origin;
		}
	}

	// ====================================================================
	// GROWTH: tests a ray, as the shapes grow in number
	// ====================================================================

	void FigureView::draw_growth(FigureCanvas& c, const Figure&) {
		const float s = c.s, fs = c.fs;
		constexpr float x0 = -5.7f, x1 = 5.9f, y0 = -2.55f, y1 = 2.05f, most = 60.0f;
		const auto gx = [&](float shapes) { return mix(x0, x1, (std::log2(shapes) - 4.0f) / 12.0f); };
		const auto gy = [&](float tests) { return mix(y0, y1, tests / most); };

		// The mark: dragged, or on its own from one size of scene to the next.
		if (c.pressed && !c.taken) {
			m_Drag = 0;
			c.taken = m_Aimed = true;
		}
		const float w = c.world(c.mouse).x;
		if (m_Drag == 0 && c.active) {
			for (int i = 0; i <= kMeasuredLast; ++i)
				if (std::abs(gx(static_cast<float>(kMeasured[i].shapes)) - w) < std::abs(gx(static_cast<float>(kMeasured[m_Mark].shapes)) - w)) m_Mark = i;
		} else if (!m_Aimed) {
			m_Play += m_Dt;
			m_Mark = static_cast<int>(m_Play / 2.0f) % (kMeasuredLast + 1);
		}
		m_Mark = std::clamp(m_Mark, 0, kMeasuredLast);
		if (c.hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

		// The axes: tests up, and shapes across, each step twice as many.
		const ImU32 line = rgba(col::border, 0.9f), text = rgba(col::text_dim, 1.0f);
		for (int t = 0; t <= 60; t += 20) {
			segment(c, { x0, gy(static_cast<float>(t)) }, { x1, gy(static_cast<float>(t)) }, t == 0 ? rgba(col::text_faint, 1.0f) : line, t == 0 ? 1.5f : 1.0f);
			small_words_to(c, add(c.screen({ x0, gy(static_cast<float>(t)) }), ImVec2(-8.0f * s, 0.0f)), std::to_string(t), text);
		}
		for (int n = 16; n <= 65536; n *= 4) {
			const ImVec2 at = c.screen({ gx(static_cast<float>(n)), y0 });
			c.dl->AddLine(at, ImVec2(at.x, at.y + 4.0f * s), rgba(col::text_faint, 1.0f), 1.5f * s);
			small_words(c, ImVec2(at.x, at.y + 6.0f * s), std::to_string(n), text, true);
		}
		small_words(c, add(c.screen({ x0, y1 }), ImVec2(-8.0f * s, -ui::kFontSizeSmall * s - 8.0f * s)), tr("tests for each ray"), text);
		small_words(c, add(c.screen({ 0.5f * (x0 + x1), y0 }), ImVec2(0.0f, 6.0f * s + ui::kFontSizeSmall * s * 1.25f)), tr("shapes in the scene"), text, true);

		// One by one, as many as there are shapes: off the top at once.
		std::vector<ImVec2> steep;
		for (int i = 0; i <= 40; ++i) {
			const float n = 16.0f * std::pow(0.93f * most / 16.0f, static_cast<float>(i) / 40.0f);
			steep.push_back(c.screen({ gx(n), gy(n) }));
		}
		const ImU32 plain = rgba(of(walk_colours::out), 1.0f), tree = rgba(col::accent_text, 1.0f);
		for (size_t i = 0; i + 1 < steep.size(); ++i) c.dl->AddLine(steep[i], steep[i + 1], plain, 2.0f * s);
		const ImVec2 up = sub(steep.back(), steep[steep.size() - 2]);
		arrow_s(c, steep.back(), add(steep.back(), mul(up, 16.0f * s / std::max(length(up), 1e-3f))), plain, 2.0f);

		// With the tree, as measured.
		const auto point = [&](int i) { return c.screen({ gx(static_cast<float>(kMeasured[i].shapes)), gy(kMeasured[i].tests) }); };
		for (int i = 0; i < kMeasuredLast; ++i) c.dl->AddLine(point(i), point(i + 1), tree, 2.0f * s);
		const ImVec2 at = point(m_Mark);
		c.dl->AddLine(ImVec2(at.x, c.screen({ 0.0f, y1 }).y), ImVec2(at.x, c.screen({ 0.0f, y0 }).y), rgba(col::text_faint, 0.8f), 1.0f * s);
		for (int i = 0; i <= kMeasuredLast; ++i) {
			const ImVec2 p = point(i);
			c.dl->AddCircleFilled(p, 6.0f * s, rgba(col::chrome, 1.0f), 16);
			c.dl->AddCircleFilled(p, 4.0f * s, tree, 16);
		}
		c.dl->AddCircleFilled(at, 7.0f * s, tree, 20);
		c.dl->AddCircle(at, 7.0f * s, rgba(col::text, 1.0f), 20, 2.0f * s);
		// The two lines' names, over the mark's.
		ImGui::PushFont(nullptr, ui::kFontSize);
		const auto name = [&](ImVec2 p, const char* words, float along) {
			const ImVec2 size = ImGui::CalcTextSize(words);
			p.x -= along * size.x;
			c.dl->AddRectFilled(ImVec2(p.x - 3.0f * s, p.y), ImVec2(p.x + size.x + 3.0f * s, p.y + size.y), rgba(col::chrome, 1.0f));
			words_at(c, p, words, rgba(col::text, 1.0f));
		};
		name(add(steep.back(), ImVec2(12.0f * s, -fs * 0.3f)), tr("one by one"), 0.0f);
		name(add(point(kMeasuredLast), ImVec2(0.0f, -fs - 14.0f * s)), tr("with the tree"), 1.0f);
		ImGui::PopFont();

		// What the mark says.
		const Measured& m = kMeasured[m_Mark];
		const float times = static_cast<float>(m.shapes) / m.tests;
		sentence(c, 0, fmt(tr("%d shapes: %d tests for each ray one by one, %s with the tree. %s times fewer."), m.shapes, m.shapes,
			num(rounded(m.tests, 0.1f)).c_str(), (times < 10.0f ? num(rounded(times, 0.1f)) : std::to_string(std::lround(times))).c_str()), rgba(col::text, 1.0f));
	}

	// ====================================================================
	// BOX_CHANCE: how many of the rays that cross a box cross one inside it
	// ====================================================================

	void FigureView::draw_box_chance(FigureCanvas& c, const Figure&) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "chance" && !m_Target.empty();
		const float told = part("told", !exercise || m_Exercise.done); // the exercise doesn't say until it's done

		// The small box, by two of its corners, kept in the big one and half a unit wide.
		drag_handles(c, 0.5f, 2);
		ImVec2 &lo = m_Handles[0], &hi = m_Handles[1];
		constexpr float least = 0.5f;
		if (m_Drag == 0) lo = { std::clamp(lo.x, kThrown.lo.x, hi.x - least), std::clamp(lo.y, kThrown.lo.y, hi.y - least) };
		if (m_Drag == 1) hi = { std::clamp(hi.x, lo.x + least, kThrown.hi.x), std::clamp(hi.y, lo.y + least, kThrown.hi.y) };
		const Box small{ lo, hi };

		// Rays across the big box, a few and then many; the last ones drawn, those that
		// cross the small box too lit, and all of them counted.
		m_Thrown = std::min(m_Thrown + m_Dt * (m_Thrown < 40.0f ? 12.0f : m_Thrown < 400.0f ? 90.0f : 500.0f), kThrownMost);
		const std::vector<Line>& lines = thrown_lines();
		const int count = std::max(1, static_cast<int>(m_Thrown)), drawn = 70;
		int crossed = 0;
		c.dl->AddRectFilled(c.screen({ kThrown.lo.x, kThrown.hi.y }), c.screen({ kThrown.hi.x, kThrown.lo.y }), rgba(col::raised, 0.5f));
		for (int i = 0; i < count; ++i) {
			const Line& l = lines[i];
			const Span in = in_box(l.at, l.dir, small);
			const bool too = in.in <= in.out;
			crossed += too ? 1 : 0;
			if (i < count - drawn) continue;
			const Span big = in_box(l.at, l.dir, kThrown);
			segment(c, add(l.at, mul(l.dir, big.in)), add(l.at, mul(l.dir, big.out)), rgba(too ? kLight : col::text_faint, too ? 0.55f : 0.5f), 1.2f);
		}
		c.dl->AddRect(c.screen({ kThrown.lo.x, kThrown.hi.y }), c.screen({ kThrown.hi.x, kThrown.lo.y }), rgba(col::text, 0.95f), 0.0f, 0, 2.0f * s);
		c.dl->AddRectFilled(c.screen({ lo.x, hi.y }), c.screen({ hi.x, lo.y }), rgba(col::accent, 0.25f));
		c.dl->AddRect(c.screen({ lo.x, hi.y }), c.screen({ hi.x, lo.y }), rgba(col::accent_text, 1.0f), 0.0f, 0, 2.5f * s);
		for (int i = 0; i < 2; ++i) handle(c, m_Handles[i], rgba(col::accent_text, 1.0f), m_Hot == i);

		// Their sizes.
		const float w = hi.x - lo.x, h = hi.y - lo.y;
		const ImVec2 big{ kThrown.hi.x - kThrown.lo.x, kThrown.hi.y - kThrown.lo.y };
		const ImU32 ink = rgba(col::text, 1.0f), of_small = rgba(col::accent_text, 1.0f);
		formula(c, add(c.screen({ 0.5f * (kThrown.lo.x + kThrown.hi.x), kThrown.lo.y }), ImVec2(0.0f, 16.0f * s)), "W = " + num(big.x), fs, ink);
		formula(c, add(c.screen({ kThrown.hi.x, 0.5f * (kThrown.lo.y + kThrown.hi.y) }), ImVec2(10.0f * s, 0.0f)), "H = " + num(big.y), fs, ink, 0.0f);
		label(c, add(c.screen({ 0.5f * (lo.x + hi.x), hi.y }), ImVec2(-ui::formula_size("w = 2.5", fs * 0.9f).x * 0.5f, -7.0f * s)), "w = " + num(w), fs * 0.9f, of_small);
		label(c, add(c.screen({ hi.x, 0.5f * (lo.y + hi.y) }), ImVec2(9.0f * s, fs * 0.3f)), "h = " + num(h), fs * 0.9f, of_small);

		// The share of the rays that cross the small one too, and the share its border is
		// of the big one's: two bars, from nothing to all.
		constexpr float x0 = 1.1f, x1 = 6.3f;
		const float share = static_cast<float>(crossed) / static_cast<float>(count), ratio = (w + h) / (big.x + big.y);
		const auto bar = [&](float y, float v, const ImVec4& colour, const std::string& title, float alpha) {
			if (alpha <= 0.01f) return;
			const ImVec2 a = c.screen({ x0, y }), b = c.screen({ x1, y });
			const float thick = 9.0f * s;
			small_words(c, ImVec2(a.x, a.y - thick - ui::kFontSizeSmall * s - 7.0f * s), title, rgba(col::text_dim, alpha));
			c.dl->AddRectFilled(ImVec2(a.x, a.y - thick), ImVec2(b.x, b.y + thick), rgba(col::field, alpha), 3.0f * s);
			if (told <= 0.01f) return;
			const float to = mix(a.x, b.x, v * told);
			c.dl->AddRectFilled(ImVec2(a.x, a.y - thick), ImVec2(to, a.y + thick), rgba(colour, 0.85f), 3.0f * s);
			if (told > 0.5f) formula(c, ImVec2(to + 8.0f * s, a.y), num(rounded(v)), fs, rgba(col::text, 2.0f * told - 1.0f), 0.0f);
		};
		bar(1.35f, share, kLight, told > 0.5f ? fmt(tr("%d rays, %d through the small box too"), count, crossed) : tr("rays through the small box too"), 1.0f);
		bar(-0.15f, ratio, col::accent_text, tr("its border, against the big one's"), told);
		if (exercise) { // where the rays' bar has to come to
			const float x = mix(x0, x1, m_Target[0]);
			const ImVec2 a = c.screen({ x, 1.35f });
			c.dl->AddLine(ImVec2(a.x, a.y - 14.0f * s), ImVec2(a.x, a.y + 14.0f * s), rgba(col::text, 1.0f), 2.5f * s);
			formula(c, ImVec2(a.x, a.y + 24.0f * s), num(m_Target[0]), fs, ink);
		}
		if (told > 0.5f) {
			const float a = 2.0f * told - 1.0f;
			formula(c, c.screen({ 0.5f * (x0 + x1), -1.35f }), "\\frac{w + h}{W + H} = \\frac{" + num(w) + " + " + num(h) + "}{" + num(big.x) + " + " + num(big.y) + "} = " +
				num(rounded(ratio)), fs, rgba(col::text, a));
		}
		if (exercise) {
			m_Exercise.solved = m_Touched && std::abs(ratio - m_Target[0]) < 1e-3f;
			m_FlashAt = mul(add(lo, hi), 0.5f);
		}
	}

	// ====================================================================
	// CUT: a row of shapes, where to cut it in two, and what each cut costs
	// ====================================================================

	void FigureView::draw_cut(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "cheapest" && !m_Target.empty();
		const bool told = f.shows("cost") && (!exercise || m_Exercise.done);
		const float cost_p = part("cost", f.shows("cost") || exercise), all_p = part("told", told);
		const std::vector<Disc> row = row_of(exercise ? static_cast<int>(m_Target[0]) : kRowShown);
		const std::vector<float> cost = cut_costs(row);
		const int cuts = static_cast<int>(cost.size());
		const auto cut_x = [&](int k) { return 0.5f * (row[k].at.x + row[k + 1].at.x); }; // between its k-th and the next, from 0

		// The cut: dragged from anywhere, from one gap to the next; left alone, on its own.
		if (c.pressed && !c.taken) {
			m_Drag = 0;
			c.taken = m_Aimed = m_Touched = true;
		}
		if (c.hovered || m_Drag == 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		if (m_Drag == 0 && c.active) {
			const float x = c.world(c.mouse).x;
			for (int k = 0; k < cuts; ++k)
				if (std::abs(cut_x(k) - x) < std::abs(cut_x(std::clamp(m_Mark, 0, cuts - 1)) - x)) m_Mark = k;
		} else if (!m_Aimed && !exercise) {
			// There and back.
			m_Play += m_Dt;
			const int step = static_cast<int>(m_Play / 1.1f) % (2 * cuts - 2);
			m_Mark = step < cuts ? step : 2 * cuts - 2 - step;
		}
		m_Mark = std::clamp(m_Mark, 0, cuts - 1);
		const int k = m_Mark, n_left = k + 1, n_right = static_cast<int>(row.size()) - n_left;
		if (exercise && m_Touched && m_Drag < 0) m_Marked |= 1u << k; // let go: this one's cost is told

		Box left, right, whole;
		for (int i = 0; i < static_cast<int>(row.size()); ++i) {
			(i <= k ? left : right).take(row[i]);
			whole.take(row[i]);
		}
		const float raise = mix(kRowAlone, kRowUp, cost_p);
		const auto up = [&](ImVec2 p) { return ImVec2(p.x, p.y + raise); };
		const auto box = [&](const Box& b, float pad, const ImVec4& colour, float fill, float thick) {
			const ImVec2 a = c.screen(up({ b.lo.x, b.hi.y })), z = c.screen(up({ b.hi.x, b.lo.y }));
			const ImVec2 p0(a.x - pad * s, a.y - pad * s), p1(z.x + pad * s, z.y + pad * s);
			if (fill > 0.0f) c.dl->AddRectFilled(p0, p1, rgba(colour, fill), 3.0f * s);
			c.dl->AddRect(p0, p1, rgba(colour, 1.0f), 3.0f * s, 0, thick * s);
		};
		const ImVec4 left_colour = col::info, right_colour = col::warning;
		box(whole, 8.0f, col::text_faint, 0.0f, 1.2f);
		box(left, 3.0f, left_colour, 0.12f, 2.0f);
		box(right, 3.0f, right_colour, 0.12f, 2.0f);
		for (int i = 0; i < static_cast<int>(row.size()); ++i) {
			const ImVec4 colour = i <= k ? left_colour : right_colour;
			const ImVec2 at = c.screen(up(row[i].at));
			c.dl->AddCircleFilled(at, row[i].r * c.scale, rgba(colour, 0.35f), 36);
			c.dl->AddCircle(at, row[i].r * c.scale, rgba(colour, 1.0f), 36, 1.8f * s);
		}
		const float x = cut_x(k), row_top = whole.hi.y + raise + 0.2f, row_low = raise - 0.15f;
		const auto cy = [](float v) { return kCostBase + kCostUnit * v; };

		// Two plain ways to choose, for the first look: down the middle, and half and half.
		if (cost_p < 1.0f) {
			const float a = 1.0f - cost_p;
			const ImU32 dim = rgba(col::text_dim, a);
			const float middle = 0.5f * (whole.lo.x + whole.hi.x), halves = cut_x(static_cast<int>(row.size()) / 2 - 1);
			for (const float way : { middle, halves }) dashed(c, { way, row_low }, { way, row_low - 0.85f }, dim);
			// Each beside its line, away from the other's.
			const float mid_side = middle > halves ? 1.0f : -1.0f;
			const struct { float x, side; const char* name; } ways[] = { { middle, mid_side, tr("down the middle") }, { halves, -mid_side, tr("half the shapes on each side") } };
			for (const auto& way : ways) {
				const ImVec2 at = add(c.screen({ way.x, row_low - 0.7f }), ImVec2(8.0f * s * way.side, 0.0f));
				if (way.side < 0.0f) small_words_to(c, at, way.name, dim);
				else small_words(c, ImVec2(at.x, at.y - ui::kFontSizeSmall * s * 0.5f), way.name, dim);
			}
			sentence(c, 0, fmt(tr("%d shapes on the left, %d on the right."), n_left, n_right), rgba(col::text, a));
		}

		// The costs, a point for each cut, right under it, against testing them all.
		const float S = whole.border(), share_left = rounded(left.border() / S), share_right = rounded(right.border() / S);
		const float total = rounded(share_left * static_cast<float>(n_left) + share_right * static_cast<float>(n_right)); // as the sum on show comes to
		const auto known = [&](int i) { return !exercise || (m_Marked >> i & 1u) != 0; };
		const bool open = known(k) && (m_Drag < 0 || !exercise);
		if (cost_p > 0.0f) {
			const ImU32 dim = rgba(col::text_dim, cost_p);
			const float x0 = -6.1f, x1 = 6.1f, uncut = static_cast<float>(row.size());
			for (int v = 0; v <= 12; v += 4) {
				if (v < 12) segment(c, { x0, cy(static_cast<float>(v)) }, { x1, cy(static_cast<float>(v)) }, v == 0 ? rgba(col::text_faint, cost_p) : rgba(col::border, 0.9f * cost_p), v == 0 ? 1.5f : 1.0f);
				small_words_to(c, add(c.screen({ x0, cy(static_cast<float>(v)) }), ImVec2(-6.0f * s, 0.0f)), std::to_string(v), dim);
			}
			dashed(c, { x0, cy(uncut) }, { x1, cy(uncut) }, dim);
			segment(c, { x, row_low }, { x, open ? cy(cost[k]) : cy(0.0f) }, rgba(col::text, 0.5f * cost_p), 1.2f);
			const float words_y = c.screen({ 0.0f, cy(uncut) }).y - ui::kFontSizeSmall * s - 5.0f * s;
			const char* uncut_words = tr("not cut: all 12 tested");
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const float uncut_w = ImGui::CalcTextSize(uncut_words).x;
			ImGui::PopFont();
			plate_words(c, ImVec2(c.screen({ x0, 0.0f }).x, words_y), tr("tests for each ray"), dim, cost_p);
			plate_words(c, ImVec2(c.screen({ x1, 0.0f }).x - uncut_w, words_y), uncut_words, dim, cost_p);
			const auto point = [&](int i) { return c.screen({ cut_x(i), cy(cost[i]) }); };
			for (int i = 0; i + 1 < cuts; ++i) c.dl->AddLine(point(i), point(i + 1), rgba(col::accent_text, 0.8f * all_p), 2.0f * s);
			for (int i = 0; i < cuts; ++i) {
				const float a = std::max(all_p, known(i) ? cost_p : 0.0f);
				if (a <= 0.0f) continue;
				c.dl->AddCircleFilled(point(i), 6.0f * s, rgba(col::chrome, a), 16);
				c.dl->AddCircleFilled(point(i), 4.0f * s, rgba(col::accent_text, a), 16);
			}
			if (open) {
				c.dl->AddCircleFilled(point(k), 7.0f * s, rgba(col::accent_text, cost_p), 20);
				c.dl->AddCircle(point(k), 7.0f * s, rgba(col::text, cost_p), 20, 2.0f * s);
				// Under the point, on the side the line comes down from.
				const std::string text = num(total);
				const float w = ui::formula_size(text.c_str(), fs).x;
				const float slope = told ? cost[std::min(k + 1, cuts - 1)] - cost[std::max(k - 1, 0)] : 0.0f;
				const bool lowest = k > 0 && k + 1 < cuts && cost[k] < cost[k - 1] && cost[k] < cost[k + 1];
				const float dx = !told || lowest ? -0.5f * w : slope < 0.0f ? -w - 4.0f * s : 4.0f * s;
				label(c, add(point(k), ImVec2(dx, 26.0f * s)), text, fs, rgba(col::text, cost_p), cost_p);
			}
			// The sum it comes from: each side's share of the border, times its shapes.
			pieces(c, {
				{ "\\frac{S_L}{S}\\,n_L", left_colour }, { "\\;+\\;", col::text }, { "\\frac{S_R}{S}\\,n_R", right_colour }, { "\\;=\\;", col::text },
				{ num(share_left) + " \\cdot " + std::to_string(n_left), left_colour }, { "\\;+\\;", col::text },
				{ num(share_right) + " \\cdot " + std::to_string(n_right), right_colour }, { "\\;=\\;" + (open ? num(total) : std::string("\\text{?}")), col::text },
			}, cost_p);
		}

		// The cut, over it all, with its handle under the row.
		segment(c, { x, row_top }, { x, row_low }, rgba(col::text, 1.0f), 2.5f);
		const ImVec2 grip = c.screen({ x, row_low });
		c.dl->AddTriangleFilled(ImVec2(grip.x - 6.0f * s, grip.y + 7.0f * s), ImVec2(grip.x + 6.0f * s, grip.y + 7.0f * s), ImVec2(grip.x, grip.y - 3.0f * s), rgba(col::text, 1.0f));

		if (exercise) {
			const int best = static_cast<int>(std::min_element(cost.begin(), cost.end()) - cost.begin());
			m_Exercise.solved = m_Touched && k == best;
			m_FlashAt = { x, cy(cost[k]) };
		}
	}

	// ====================================================================
	// COPIES: one model, one tree, and the ray as each of its copies sees it
	// ====================================================================

	void FigureView::draw_copies(FigureCanvas& c, const Figure&) {
		const float s = c.s, fs = c.fs;
		const bool exercise = m_Goal == "take" && !m_Target.empty();
		const Taken& asked = kTaken[exercise ? std::clamp(static_cast<int>(m_Target[0]), 1, static_cast<int>(std::size(kTaken))) - 1 : 0];
		constexpr float low = -2.6f, high = 2.55f;
		FigureCanvas w = panel(c, { -6.8f, low }, { -0.2f, high }, 0.62f, tr("the world"));
		FigureCanvas m = panel(c, { 0.2f, low }, { 6.8f, high }, exercise ? 0.88f : 1.3f, tr("the model's own space"));

		// The ray in the world; in the exercise, the one asked about.
		if (exercise) {
			m_Origin = asked.from;
			m_Angle = radians(asked.degrees);
			m_RayHot = -1;
		} else {
			aim_ray(w, true, kCopiesRest, 0.5f, true);
			c.taken = w.taken;
		}
		const ImVec2 O = m_Origin, D = unit(m_Angle);

		// Each copy: whether the ray crosses its box in the world, and what it finds in the
		// model, where it's the same model for them all.
		struct Copy {
			Place place;
			ImVec4 colour;
			ImVec2 o, d; // the ray as the model sees it
			Span box;    // its way through the copy's box, in the world
			int triangle = -1;
			float t = FLT_MAX;
		};
		std::vector<Copy> copies;
		const ImVec4 colours[] = { col::info, col::warning, col::accent_text };
		for (int i = 0; i < (exercise ? 1 : 3); ++i) {
			Copy k;
			k.place = exercise ? asked.place : kCopies[i];
			k.colour = colours[i];
			k.o = k.place.in(O);
			k.d = k.place.turn_in(D);
			k.box = in_box(O, D, fish_box(0, 13, k.place));
			if (crosses(k.box)) k.triangle = first_hit(k.o, k.d, kFishTriangles, fish, k.t);
			copies.push_back(k);
		}
		// The copy with the nearest hit; when none is hit, the one whose box comes first.
		int first = -1;
		for (int i = 0; i < static_cast<int>(copies.size()); ++i) {
			const Copy& k = copies[i];
			if (crosses(k.box) && (first < 0 || std::pair(k.t, k.box.in) < std::pair(copies[first].t, copies[first].box.in))) first = i;
		}
		const float t_hit = first >= 0 ? copies[first].t : FLT_MAX;
		const bool hit = t_hit < FLT_MAX;
		const auto dots = [&](const FigureCanvas& p, ImVec2 o, ImVec2 d, float t, bool nearest) {
			const ImVec2 at = p.screen(add(o, mul(d, t)));
			p.dl->AddCircleFilled(at, 6.5f * s, rgba(col::chrome, 1.0f), 16);
			if (nearest) p.dl->AddCircleFilled(at, 5.0f * s, rgba(kLight, 1.0f), 16);
			else p.dl->AddCircle(at, 4.0f * s, rgba(kLight, 1.0f), 16, 1.8f * s);
		};
		// The nearest hit's t beside it, on the side of the ray with more room: away from the
		// other hits first, and then from the middle of the model.
		const auto time = [&](const FigureCanvas& p, bool inside, ImVec2 o, ImVec2 d, float t) {
			const std::string text = "t = " + num(rounded(t));
			const float size = fs * 0.9f;
			const ImVec2 at = p.screen(add(o, mul(d, t))), box = ui::formula_size(text.c_str(), size), n = normalized(ImVec2(d.y, d.x));
			const ImVec2 middle = p.screen(inside ? ImVec2(0.0f, 0.0f) : copies[first].place.at);
			ImVec2 best{};
			float room = -1.0f;
			for (const float side : { 1.0f, -1.0f }) {
				const ImVec2 to = add(at, mul(n, side * (12.0f * s + 0.5f * (std::abs(n.x) * box.x + std::abs(n.y) * box.y))));
				float free = 0.2f * length(sub(to, middle));
				for (int i = 0; inside && i < static_cast<int>(copies.size()); ++i)
					if (i != first && copies[i].t < FLT_MAX) free += length(sub(to, p.screen(add(copies[i].o, mul(copies[i].d, copies[i].t)))));
				if (free > room) {
					room = free;
					best = to;
				}
			}
			label(p, ImVec2(best.x - 0.5f * box.x, best.y + 0.35f * size), text, size, rgba(kLight, 1.0f));
		};

		// The world: the copies, each in the box the scene's tree has for it.
		w.dl->PushClipRect(w.p0, w.p1, true);
		for (int i = 0; i < static_cast<int>(copies.size()); ++i) {
			const Copy& k = copies[i];
			const Box b = fish_box(0, 13, k.place);
			w.dl->AddRect(w.screen({ b.lo.x, b.hi.y }), w.screen({ b.hi.x, b.lo.y }), rgba(k.colour, crosses(k.box) ? 0.9f : 0.35f), 0.0f, 0, 1.5f * s);
			draw_fish(w, k.place, k.colour, i == first ? k.triangle : -1, crosses(k.box) ? 1.0f : 0.6f);
			if (exercise) { // its own axes, one long each
				arrow(w, k.place.at, k.place.out({ 1.0f, 0.0f }), rgba(col::axis_x, 1.0f), 2.0f);
				arrow(w, k.place.at, k.place.out({ 0.0f, 1.0f }), rgba(col::axis_y, 1.0f), 2.0f);
			}
		}
		segment(w, O, add(O, mul(D, std::min(t_hit, 20.0f))), rgba(col::text, 0.85f), 2.0f);
		if (hit) segment(w, add(O, mul(D, t_hit)), add(O, mul(D, 20.0f)), rgba(col::text_dim, 0.4f), 1.5f);
		for (int i = 0; i < static_cast<int>(copies.size()); ++i)
			if (copies[i].t < FLT_MAX) dots(w, O, D, copies[i].t, i == first);
		if (hit && (!exercise || m_Exercise.done)) time(w, false, O, D, t_hit);
		draw_aim(w, !exercise);
		w.dl->PopClipRect();

		// The model, once: the right way up, in its own tree's boxes.
		m.dl->PushClipRect(m.p0, m.p1, true);
		for (int i = static_cast<int>(std::size(kFishBoxes)) - 1; i >= 0; --i) {
			const Box b = fish_box(kFishBoxes[i][0], kFishBoxes[i][1]);
			const float pad = (i == 0 ? 7.0f : i < 3 ? 4.0f : 1.0f) * s;
			const ImVec2 a = m.screen({ b.lo.x, b.hi.y }), z = m.screen({ b.hi.x, b.lo.y });
			m.dl->AddRect(ImVec2(a.x - pad, a.y - pad), ImVec2(z.x + pad, z.y + pad), rgba(of(walk_colours::model), i == 0 ? 0.9f : i < 3 ? 0.6f : 0.4f), 0.0f, 0, 1.3f * s);
		}
		draw_fish(m, {}, exercise ? copies[0].colour : col::text_dim, hit && (!exercise || m_Exercise.done) ? copies[first].triangle : -1, 1.0f);
		if (!exercise) {
			for (int i = 0; i < static_cast<int>(copies.size()); ++i) {
				const Copy& k = copies[i];
				if (!crosses(k.box)) continue;
				const ImU32 ink = rgba(k.colour, i == first ? 1.0f : 0.6f);
				segment(m, k.o, add(k.o, mul(k.d, 40.0f)), ink, i == first ? 2.2f : 1.5f);
				// Which way it goes, before it comes to the model.
				const Span in = in_box(k.o, k.d, fish_box(0, 13));
				const float at = crosses(in) ? std::max(in.in, 0.0f) : -dot(k.o, k.d) / dot(k.d, k.d), l = length(k.d);
				if (at > 0.6f / l) arrow(m, add(k.o, mul(k.d, at - 0.55f / l)), add(k.o, mul(k.d, at - 0.15f / l)), ink, 2.2f);
			}
			for (int i = 0; i < static_cast<int>(copies.size()); ++i)
				if (copies[i].t < FLT_MAX) dots(m, copies[i].o, copies[i].d, copies[i].t, i == first);
			if (hit) time(m, true, copies[first].o, copies[first].d, t_hit);
		} else {
			// The one being placed. Its start carries its way along, turned or shortened at the
			// panel's edges, so that its tip is always there to drag; with no way to carry,
			// it leaves the tip where it is.
			const ImVec2 way = sub(m_Handles[1], m_Handles[0]);
			const bool carrying = m_Drag == 0;
			if (!m_Exercise.done) drag_handles(m, 0.5f, 2);
			else m_Hot = -1;
			c.taken = m.taken;
			if (m_Drag == 0 && !carrying) m_Way = way;
			if (m_Drag == 0 && !zero(m_Way)) {
				const ImVec2 most{ 0.5f * std::floor((m.hi().x - 0.25f) / 0.5f), 0.5f * std::floor((m.hi().y - 0.25f) / 0.5f) };
				const auto inside = [&](ImVec2 p) { return ImVec2(std::clamp(p.x, -most.x, most.x), std::clamp(p.y, -most.y, most.y)); };
				m_Handles[1] = inside(add(m_Handles[0], m_Way));
				if (same(m_Handles[1], m_Handles[0])) m_Handles[1] = inside(sub(m_Handles[0], m_Way));
			}
			const ImVec2 o = m_Handles[0], d = sub(m_Handles[1], o);
			segment(m, o, add(o, mul(d, 60.0f)), rgba(col::text_dim, 0.6f), 1.5f);
			if (!zero(d)) arrow(m, o, m_Handles[1], rgba(col::accent_text, 1.0f));
			if (m_Exercise.done) {
				dots(m, o, d, t_hit, true);
				time(m, true, o, d, t_hit);
			}
			handle(m, o, rgba(col::text, 1.0f), m_Hot == 0);
			handle(m, m_Handles[1], rgba(col::accent_text, 1.0f), m_Hot == 1);
			label_at(m, o, -26.0f, 22.0f, "\\mathbf{O}_{\\text{local}}", rgba(col::text, 1.0f));
			label_at(m, m_Handles[1], 9.0f, -9.0f, "\\mathbf{D}_{\\text{local}}", rgba(col::accent_text, 1.0f));
			m_Exercise.solved = m_Touched && same(o, copies[0].o) && same(d, copies[0].d);
			m_FlashAt = c.world(m.screen(o));
		}
		m.dl->PopClipRect();

		// The ray, in numbers: as given, and as the model sees it.
		const auto at = [](ImVec2 p) { return "(" + num(rounded(p.x)) + ", " + num(rounded(p.y)) + ")"; };
		if (exercise) {
			corner_label(c, 0, "M = T" + at(asked.place.at) + "\\,R(" + num(asked.place.degrees) + "\xC2\xB0)\\,S(" + num(asked.place.scale) + ") \\quad \\mathbf{O} = " + at(O) +
				" \\quad \\mathbf{D} = " + at(D), rgba(col::text, 1.0f));
			formula(c, ImVec2(m.p0.x + 6.0f * s, c.p1.y - 20.0f * s), "\\mathbf{O}_{\\text{local}} = " + at(m_Handles[0]) + " \\quad \\mathbf{D}_{\\text{local}} = " + at(sub(m_Handles[1], m_Handles[0])), fs,
				rgba(col::text, 1.0f), 0.0f);
			return;
		}
		if (first >= 0) {
			const Copy& k = copies[first];
			corner_label(c, 0, "\\mathbf{O}_{\\text{local}} = M^{-1}\\,\\mathbf{O} = " + at(k.o) + " \\quad \\mathbf{D}_{\\text{local}} = M^{-1}\\,\\mathbf{D} = " + at(k.d),
				rgba(k.colour, 1.0f));
		}
		sentence(c, -1, hit ? tr("The nearest hit, at the same t in the world and in the model's space.")
			: first >= 0 ? tr("It crosses a copy's box, and misses the model in it.")
			: tr("It crosses no copy's box: the model isn't even tried."), rgba(hit ? kLight : col::text_dim, 1.0f));
		let_go(c, kCopiesEye, kCopiesRest);
	}

} // namespace editor
