#pragma once

// How the path inspector plays a BVH walk back (raytracing::BvhWalk, recorded
// by RaytracerSystem::walk_bvh), kept free of ImGui so the tests can check it:
// the steps it shows one at a time, what the walk has done by each one, and
// what each one draws in the world, as a PathOverlay the views draw as they
// draw a path: the boxes, the shapes and triangles tested, the ray and the
// nearest hit so far.

#include "editor/panels/path_view.hpp"
#include "editor/ui/i18n.hpp"

#include <raytrail/render/bvh_walk.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace editor {

	// One step of a walk's playback: one of its events, and those it brings
	// along. Entering an inner node shows its two children, put on the stack
	// or left out; entering a leaf of a model, the triangles it tests. A leaf
	// of the scene tests its shapes one per step; going into a model and
	// coming out of it are steps of their own, and so is passing a node over.
	// The last step is the walk's end: what it found.
	struct WalkStep {
		int event = -1; // the step's event (-1: the end)
		int last = 0;   // one past the last event it shows
	};

	inline std::vector<WalkStep> walk_steps(const raytrail::raytracing::BvhWalk& walk) {
		using Kind = raytrail::raytracing::BvhWalk::Event::Kind;
		std::vector<WalkStep> steps;
		const int n = static_cast<int>(walk.events.size());
		for (int i = 0; i < n;) {
			const auto& e = walk.events[static_cast<size_t>(i)];
			int last = i + 1;
			if (e.kind == Kind::Enter) {
				while (last < n) {
					const auto& f = walk.events[static_cast<size_t>(last)];
					const bool brought = f.parent == i && (e.count == 0 ? f.kind == Kind::Push || f.kind == Kind::Cull
						: e.model && f.kind == Kind::Triangle);
					if (!brought) break;
					++last;
				}
			}
			steps.push_back({ i, last });
			i = last;
		}
		steps.push_back({ -1, n });
		return steps;
	}

	// What a walk has done by the end of a step: the nodes it entered and
	// the shapes and triangles it tested (the BVH Cost view's two counts, so
	// far), and the boxes on its stacks, waiting.
	struct WalkTally {
		int nodes = 0;
		int tests = 0;
		int stacked = 0;
	};

	inline WalkTally walk_tally(const raytrail::raytracing::BvhWalk& walk, int last) {
		using Kind = raytrail::raytracing::BvhWalk::Event::Kind;
		WalkTally t;
		last = std::clamp(last, 0, static_cast<int>(walk.events.size()));
		for (int i = 0; i < last; ++i) {
			const auto& e = walk.events[static_cast<size_t>(i)];
			switch (e.kind) {
			case Kind::Enter: ++t.nodes; if (e.depth > 0) --t.stacked; break;
			case Kind::Skip: if (e.depth > 0) --t.stacked; break;
			case Kind::Push: ++t.stacked; break;
			case Kind::Test: if (e.shape != raytrail::raytracing::BvhWalk::Shape::Model) ++t.tests; break;
			case Kind::Triangle: ++t.tests; break;
			default: break;
			}
		}
		t.stacked = std::max(0, t.stacked);
		return t;
	}

	// The event of the walk's nearest hit by the end of a step (a shape's
	// test, a model's result or one of its triangles; -1: none yet). For an
	// any-hit walk, the opaque one that ended it.
	inline int walk_best(const raytrail::raytracing::BvhWalk& walk, int last) {
		using Kind = raytrail::raytracing::BvhWalk::Event::Kind;
		const bool any = walk.query == raytrail::raytracing::BvhWalk::Query::Any;
		int best = -1;
		last = std::clamp(last, 0, static_cast<int>(walk.events.size()));
		for (int i = 0; i < last; ++i) {
			const auto& e = walk.events[static_cast<size_t>(i)];
			const bool found = (e.kind == Kind::Test && e.shape != raytrail::raytracing::BvhWalk::Shape::Model)
				|| e.kind == Kind::Result || e.kind == Kind::Triangle;
			if (!found || !e.hit) continue;
			if (any) {
				// Glass lets the light through; a triangle counts once its model's result does.
				if (e.kind != Kind::Triangle && !e.glass) best = i;
			} else {
				best = i;
			}
		}
		return best;
	}

	// ---- What a walk draws ----

	namespace walk_colours {
		inline constexpr ::Color entered { 255, 226, 110, 255 }; // the box the walk is in
		inline constexpr ::Color stacked { 90, 196, 255, 255 };  // on the stack, for later
		inline constexpr ::Color out     { 240, 84, 84, 255 };   // left out, passed over, missed
		inline constexpr ::Color around  { 205, 205, 218, 255 }; // the boxes around the one it is in
		inline constexpr ::Color hit     { 110, 240, 140, 255 }; // the nearest hit so far
		inline constexpr ::Color farther { 255, 166, 60, 255 };  // a hit beyond the nearest so far, or glass
		inline constexpr ::Color model   { 190, 150, 255, 255 }; // a model, walked inside
	}

	// The box lo..hi through `frame`: its 12 edges.
	inline void add_box_lines(PathOverlay& o, const Vector3& lo, const Vector3& hi, const Matrix& frame, ::Color c, float width) {
		Vector3 p[8];
		for (int i = 0; i < 8; ++i)
			p[i] = Vector3Transform({ (i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z }, frame);
		static constexpr int kEdges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 },
			{ 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for (const auto& e : kEdges) o.lines.push_back({ p[e[0]], p[e[1]], c, width });
	}

	// The unit sphere through `frame`: its three great circles.
	inline void add_sphere_lines(PathOverlay& o, const Matrix& frame, ::Color c, float width) {
		constexpr int kSegments = 32;
		for (int axis = 0; axis < 3; ++axis) {
			Vector3 previous{};
			for (int k = 0; k <= kSegments; ++k) {
				const float a = 2.0f * PI * static_cast<float>(k) / static_cast<float>(kSegments);
				const float u = std::cos(a), v = std::sin(a);
				const Vector3 local = axis == 0 ? Vector3{ 0.0f, u, v } : axis == 1 ? Vector3{ u, 0.0f, v } : Vector3{ u, v, 0.0f };
				const Vector3 p = Vector3Transform(local, frame);
				if (k > 0) o.lines.push_back({ previous, p, c, width });
				previous = p;
			}
		}
	}

	// The corners of a plane, in order round it: the square from -1 to 1 lying at
	// y = 0, through `frame`.
	inline std::array<Vector3, 4> plane_corners(const Matrix& frame) {
		return { Vector3Transform({ -1.0f, 0.0f, -1.0f }, frame), Vector3Transform({ 1.0f, 0.0f, -1.0f }, frame),
			Vector3Transform({ 1.0f, 0.0f, 1.0f }, frame), Vector3Transform({ -1.0f, 0.0f, 1.0f }, frame) };
	}

	// A plane's outline, cut down to the box from `lo` to `hi`: a floor that runs
	// to the horizon would have its edges out of sight. With nothing of it in
	// there, whole.
	inline void add_plane_lines(PathOverlay& o, const Matrix& frame, const Vector3& lo, const Vector3& hi, ::Color c, float width) {
		const std::array<Vector3, 4> corners = plane_corners(frame);
		std::vector<Vector3> outline(corners.begin(), corners.end());
		// By one face of the box at a time: the corners on its inner side stay, and
		// a side that crosses it ends there.
		for (int face = 0; face < 6; ++face) {
			const auto inside = [&](const Vector3& p) { // how far: negative, outside
				const int axis = face / 2;
				return face % 2 ? (&hi.x)[axis] - (&p.x)[axis] : (&p.x)[axis] - (&lo.x)[axis];
			};
			std::vector<Vector3> kept;
			for (size_t i = 0; i < outline.size(); ++i) {
				const Vector3 a = outline[i], b = outline[(i + 1) % outline.size()];
				const float in_a = inside(a), in_b = inside(b);
				if (in_a >= 0.0f) kept.push_back(a);
				if ((in_a >= 0.0f) != (in_b >= 0.0f)) kept.push_back(Vector3Lerp(a, b, in_a / (in_a - in_b)));
			}
			outline = std::move(kept);
		}
		if (outline.empty()) outline.assign(corners.begin(), corners.end());
		for (size_t i = 0; i < outline.size(); ++i) o.lines.push_back({ outline[i], outline[(i + 1) % outline.size()], c, width });
	}

	// Where a walk is drawn: its scene, with the ray's start and what it hit, and
	// a margin. A floor that runs to the horizon, and the boxes that hold it, are
	// cut down to it.
	inline void walk_region(const raytrail::raytracing::BvhWalk& w, Vector3& lo, Vector3& hi) {
		lo = Vector3Min(w.scene_lo, w.origin);
		hi = Vector3Max(w.scene_hi, w.origin);
		if (w.hit && w.t < 1e30f) {
			const Vector3 p = Vector3Add(w.origin, Vector3Scale(w.direction, w.t));
			lo = Vector3Min(lo, p);
			hi = Vector3Max(hi, p);
		}
		const float margin = 0.15f * Vector3Distance(lo, hi) + 0.5f;
		lo = Vector3Subtract(lo, { margin, margin, margin });
		hi = Vector3Add(hi, { margin, margin, margin });
	}

	// What the overlay is built from: the walk, its steps and its playback,
	// and the colour of the ray it walks.
	struct WalkOverlayInput {
		const raytrail::raytracing::BvhWalk* walk = nullptr;
		const std::vector<WalkStep>* steps = nullptr;
		const PathPlayback* playback = nullptr;
		::Color ray = path_colours::camera;
	};

	// What a walk draws at the step its playback is on. Faint, around it: the
	// boxes it is inside, and those waiting on the stack. The step: the box it
	// enters (and its children, put on the stack or left out) or passes over;
	// the shape it tests, green when it is the nearest hit so far, orange when
	// hit beyond it, red when missed; a model's box, going in and coming out;
	// a model's leaf with its triangles. At the end, every box it entered and
	// what it found. Then the ray, bright up to the nearest hit so far and faint
	// beyond, with a dot on that hit. A step's own part grows in first, what it
	// brings along after.
	inline PathOverlay build_walk_overlay(const WalkOverlayInput& in) {
		using raytrail::raytracing::BvhWalk;
		using Kind = BvhWalk::Event::Kind;
		PathOverlay o;
		if (!in.walk || !in.steps || !in.playback || in.steps->empty()) return o;
		const BvhWalk& w = *in.walk;
		const std::vector<WalkStep>& steps = *in.steps;
		const int n = static_cast<int>(steps.size());
		const PathPlayback& playback = *in.playback;
		const int current = std::max(0, playback.current(n));
		const float reveal = playback.at_end(n) ? 1.0f : playback.reveal(current, n);
		const WalkStep& step = steps[static_cast<size_t>(current)];
		const float own = std::min(1.0f, reveal / 0.35f);
		const float along = std::clamp((reveal - 0.3f) / 0.5f, 0.0f, 1.0f);

		Vector3 region_lo, region_hi;
		walk_region(w, region_lo, region_hi);
		const auto faded = [](::Color c, float a) {
			c.a = static_cast<unsigned char>(std::clamp(static_cast<float>(c.a) * a, 0.0f, 255.0f));
			return c;
		};
		const auto node_box = [&](const BvhWalk::Event& e, ::Color c, float width) {
			if (c.a == 0) return;
			if (e.model) {
				add_box_lines(o, e.lo, e.hi, e.frame, c, width);
				return;
			}
			const Vector3 lo = Vector3Max(e.lo, region_lo), hi = Vector3Min(e.hi, region_hi);
			if (lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z) add_box_lines(o, lo, hi, MatrixIdentity(), c, width);
		};
		const auto shape = [&](const BvhWalk::Event& e, ::Color c, float width) {
			if (c.a == 0) return;
			switch (e.shape) {
			case BvhWalk::Shape::Sphere: add_sphere_lines(o, e.frame, c, width); break;
			case BvhWalk::Shape::Cube: add_box_lines(o, { -1.0f, -1.0f, -1.0f }, { 1.0f, 1.0f, 1.0f }, e.frame, c, width); break;
			case BvhWalk::Shape::Plane: add_plane_lines(o, e.frame, region_lo, region_hi, c, width); break;
			case BvhWalk::Shape::Model: add_box_lines(o, e.lo, e.hi, e.frame, c, width); break;
			case BvhWalk::Shape::None: break;
			}
		};
		// Whether `shape` draws only a part of it: a plane that reaches out of the region.
		const auto cut_down = [&](const BvhWalk::Event& e) {
			if (e.shape != BvhWalk::Shape::Plane) return false;
			for (const Vector3& p : plane_corners(e.frame))
				if (p.x < region_lo.x || p.y < region_lo.y || p.z < region_lo.z || p.x > region_hi.x || p.y > region_hi.y || p.z > region_hi.z)
					return true;
			return false;
		};
		const auto triangle = [&](const BvhWalk::Event& e, ::Color c, float width) {
			if (c.a == 0) return;
			o.lines.push_back({ e.a, e.b, c, width });
			o.lines.push_back({ e.b, e.c, c, width });
			o.lines.push_back({ e.c, e.a, c, width });
		};
		// A test's colour: the nearest hit so far, a hit beyond it (or glass a
		// shadow ray goes through), or a miss.
		const auto outcome = [&](const BvhWalk::Event& e) {
			if (e.hit) return w.query == BvhWalk::Query::Any && e.glass ? walk_colours::farther : walk_colours::hit;
			return e.t < 1e30f ? walk_colours::farther : walk_colours::out;
		};
		// The boxes around an event, faint: its leaf or parent and theirs, up
		// to the scene's root (through the model a model's root hangs from).
		const auto surroundings = [&](int from) {
			for (int p = from; p >= 0; p = w.events[static_cast<size_t>(p)].parent) {
				const BvhWalk::Event& e = w.events[static_cast<size_t>(p)];
				if (e.kind == Kind::Test) shape(e, faded(walk_colours::model, 0.55f), 1.5f);
				else node_box(e, faded(walk_colours::around, 0.3f), 1.0f);
			}
		};
		// The triangle a model's walk hit, for its result (-1: none).
		const auto hit_triangle = [&](int result) {
			const BvhWalk::Event& r = w.events[static_cast<size_t>(result)];
			for (int i = result - 1; i >= 0; --i) {
				const BvhWalk::Event& f = w.events[static_cast<size_t>(i)];
				if (f.kind == Kind::Test && f.prim == r.prim) break;
				if (f.kind == Kind::Triangle && f.hit) return i;
			}
			return -1;
		};
		// Where the step's own part is drawn, for a camera following it.
		const auto own_part = [&](size_t from) {
			if (from >= o.lines.size()) return;
			Vector3 lo = o.lines[from].a, hi = lo;
			for (size_t k = from; k < o.lines.size(); ++k) {
				lo = Vector3Min(lo, Vector3Min(o.lines[k].a, o.lines[k].b));
				hi = Vector3Max(hi, Vector3Max(o.lines[k].a, o.lines[k].b));
			}
			o.boxed = true;
			o.box_centre = Vector3Scale(Vector3Add(lo, hi), 0.5f);
			o.box_radius = std::max(0.05f, 0.5f * Vector3Distance(lo, hi));
		};

		const bool end = step.event < 0;
		const int shown = step.last;
		if (end) {
			// Every box it entered, and what it found.
			for (int i = 0; i < shown; ++i) {
				const BvhWalk::Event& e = w.events[static_cast<size_t>(i)];
				if (e.kind == Kind::Enter) node_box(e, faded(e.model ? walk_colours::model : walk_colours::entered, 0.28f), 1.0f);
			}
			// (A camera following it frames the ray, below: a floor's outline
			// would take it far away.)
			const int best = walk_best(w, shown);
			if (best >= 0) {
				const BvhWalk::Event& b = w.events[static_cast<size_t>(best)];
				shape(b, walk_colours::hit, 2.5f);
				if (b.kind == Kind::Result)
					if (const int tri = hit_triangle(best); tri >= 0) triangle(w.events[static_cast<size_t>(tri)], walk_colours::hit, 2.5f);
			}
		} else {
			const BvhWalk::Event& e = w.events[static_cast<size_t>(step.event)];
			// The boxes on the stack before this step, waiting.
			std::vector<int> waiting;
			for (int i = 0; i < step.event; ++i) {
				const BvhWalk::Event& f = w.events[static_cast<size_t>(i)];
				if (f.kind == Kind::Push) {
					waiting.push_back(i);
				} else if ((f.kind == Kind::Enter || f.kind == Kind::Skip) && f.depth > 0) {
					for (size_t k = waiting.size(); k-- > 0;) {
						const BvhWalk::Event& p = w.events[static_cast<size_t>(waiting[k])];
						if (p.model == f.model && p.index == f.index && (!f.model || p.prim == f.prim)) {
							waiting.erase(waiting.begin() + static_cast<std::ptrdiff_t>(k));
							break;
						}
					}
				}
			}
			// Around it (a test: its leaf, drawn below, and what holds the leaf).
			const bool test = e.kind == Kind::Test;
			surroundings(test && e.parent >= 0 ? w.events[static_cast<size_t>(e.parent)].parent : e.parent);
			for (const int i : waiting)
				if (i != step.event) node_box(w.events[static_cast<size_t>(i)], faded(walk_colours::stacked, 0.5f), 1.25f);

			const size_t from = o.lines.size();
			switch (e.kind) {
			case Kind::Enter:
				node_box(e, faded(e.model ? walk_colours::model : walk_colours::entered, own), 3.0f);
				own_part(from);
				for (int i = step.event + 1; i < step.last; ++i) {
					const BvhWalk::Event& f = w.events[static_cast<size_t>(i)];
					if (f.kind == Kind::Push) node_box(f, faded(walk_colours::stacked, along), 2.0f);
					else if (f.kind == Kind::Cull) node_box(f, faded(walk_colours::out, along), 1.75f);
					else if (f.kind == Kind::Triangle) triangle(f, faded(outcome(f), along), 2.0f);
				}
				// A leaf of the scene: the shapes it holds, tested in the steps that follow.
				if (!e.model && e.count > 0) {
					for (size_t i = static_cast<size_t>(step.last); i < w.events.size(); ++i) {
						const BvhWalk::Event& f = w.events[i];
						if (f.kind == Kind::Test && f.parent == step.event) shape(f, faded(walk_colours::around, 0.6f * along), 1.25f);
					}
				}
				break;
			case Kind::Skip:
				node_box(e, faded(walk_colours::out, own), 2.5f);
				own_part(from);
				break;
			case Kind::Test:
				if (e.parent >= 0) node_box(w.events[static_cast<size_t>(e.parent)], faded(walk_colours::entered, 0.55f), 1.5f);
				{
					const size_t mine = o.lines.size();
					shape(e, faded(e.shape == BvhWalk::Shape::Model ? walk_colours::model : outcome(e), own), 3.0f);
					// A floor that runs to the horizon: a camera following the walk
					// looks where the ray meets it.
					if (!cut_down(e)) {
						own_part(mine);
					} else if (e.t < 1e30f) {
						o.boxed = true;
						o.box_centre = Vector3Add(w.origin, Vector3Scale(w.direction, e.t));
						o.box_radius = 2.0f;
					}
				}
				break;
			case Kind::Result:
				shape(e, faded(e.hit ? walk_colours::hit : walk_colours::out, own), 3.0f);
				own_part(from);
				if (e.hit)
					if (const int tri = hit_triangle(step.event); tri >= 0) triangle(w.events[static_cast<size_t>(tri)], faded(walk_colours::hit, own), 2.5f);
				break;
			default:
				break;
			}
		}

		// The ray: bright up to the nearest hit so far, faint beyond (an
		// any-hit walk looks as far as its light, whatever it hits).
		const int best = walk_best(w, end ? shown : step.last);
		const float far = w.max_t < 1e30f ? w.max_t : kOpenRayLength;
		const BvhWalk::Event* found = best >= 0 ? &w.events[static_cast<size_t>(best)] : nullptr;
		const float reach = found ? std::min(found->t, far) : far;
		const Vector3 stop = Vector3Add(w.origin, Vector3Scale(w.direction, reach));
		if (reach < far) o.lines.push_back({ stop, Vector3Add(w.origin, Vector3Scale(w.direction, far)), faded(in.ray, 0.3f), 1.25f });
		o.lines.push_back({ w.origin, stop, with_alpha(in.ray, 255), 2.5f });
		if (found) {
			o.dots.push_back({ stop, walk_colours::hit, 4.0f });
			o.labels.push_back({ stop, end ? (w.query == BvhWalk::Query::Any ? N_("blocks the light") : N_("nearest hit")) : N_("nearest so far"),
				walk_colours::hit });
		}
		o.vertices = { w.origin, Vector3Add(w.origin, Vector3Scale(w.direction, found ? reach : std::min(far, 5.0f))) };
		if (!o.boxed) {
			o.boxed = true;
			o.box_centre = Vector3Scale(Vector3Add(o.vertices[0], o.vertices[1]), 0.5f);
			o.box_radius = std::max(0.5f, 0.5f * Vector3Distance(o.vertices[0], o.vertices[1]));
		}
		return o;
	}

} // namespace editor
