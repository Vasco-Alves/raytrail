#pragma once

// The BVH walk: how the BVH finds what a ray hits, recorded step by step as
// the tracer's own query runs (BVH::traverse or BVH::occluded, listened to
// through their BvhListener hooks), so that the editor can play it back box
// by box. The query enters the root's box. An inner node splits in two: the
// children whose boxes the ray crosses go on a stack, the nearer on top, and
// the others are left out with everything they hold. A leaf's shapes are
// tested one by one, and the nearest hit so far passes over every box that
// lies beyond it. A model holds a BVH of its own, of triangles, walked the
// same way in the model's space. The walk keeps the geometry it shows, so it
// outlives the BVH it was recorded from.

#include "bvh.hpp"

#include <cfloat>
#include <cstdint>
#include <vector>

namespace raytrail::raytracing {

	struct BvhWalk {
		enum class Query : uint8_t {
			Nearest, // the nearest hit: camera and bounce rays, and shadow rays aimed at an emitter (which must reach it)
			Any,     // any opaque hit: the shadow rays of point and directional lights, which stop at the first
		};
		enum class Shape : uint8_t { None, Sphere, Cube, Plane, Model };

		struct Event {
			enum class Kind : uint8_t {
				Enter,    // a node off the stack, its box crossed nearer than the best hit: what it holds may be hit
				Skip,     // a node off the stack, its box missed or met beyond the best hit: passed over with all it holds
				Push,     // a child of the node entered, put on the stack for later: its box crossed (or, any hit, not
				          // tested yet)
				Cull,     // a child whose box the ray misses, or meets beyond the best hit: left out, never visited
				Test,     // a shape tested, with its result; or a model gone into: its own walk follows, then its Result
				Result,   // what the walk in a model found
				Triangle, // one of a model's triangles tested
			};
			Kind kind = Kind::Enter;
			bool model = false;   // a node or a triangle of a model's own BVH
			uint32_t index = 0;   // the node, the primitive (Test, Result) or the triangle
			uint32_t prim = 0;    // the primitive: the shape, the model, or the model the node or triangle is in
			uint32_t entity = 0;  // the primitive's entity
			int parent = -1;      // the event of the parent's Enter: a node's, or the leaf of a shape or triangle;
			                      // for a model's root, the model's Test; -1 for the scene's root
			int depth = 0;        // a node's depth below its root (a shape or triangle: its leaf's, plus one)
			int count = 0;        // a leaf's shapes or triangles (0: an inner node)
			float t = FLT_MAX;    // where the ray enters the box (below 0: it starts inside) or meets the shape or
			                      // triangle, in world units; FLT_MAX: it doesn't (or a Push not tested yet)
			bool hit = false;     // a test, a triangle or a model's result: a hit nearer than the best so far, which
			                      // becomes the best
			float best = FLT_MAX; // the best hit so far, before this event (at first, how far the query looks)
			bool glass = false;   // a shape that lets light through: an any-hit walk goes on past it
			Shape shape = Shape::None;
			// Where it is in the world. A node: the box lo..hi, through `frame`
			// for a model's node (the model's matrix). A shape: the unit sphere,
			// cube or plane through `frame` (its matrix), or a model's box lo..hi
			// through it. A triangle: its corners a, b and c.
			Vector3 lo{}, hi{};
			Matrix frame = MatrixIdentity();
			Vector3 a{}, b{}, c{};
		};

		Query query = Query::Nearest;
		Vector3 origin{}, direction{}; // the ray; direction: unit
		float max_t = FLT_MAX;         // how far the query looks
		std::vector<Event> events;

		// What it found: the nearest hit, or (any hit) the opaque surface that
		// blocks the light. `glass`: an any-hit walk crossed glass, which doesn't
		// block (the tracer then follows the ray through it, surface by surface).
		bool hit = false;
		float t = FLT_MAX;
		uint32_t entity = 0;
		bool glass = false;
		// Its work: the nodes it entered and the shapes and triangles it tested
		// (a camera ray's: what the BVH Cost view shows for its pixel). And the
		// scene's shapes (a model counts as one), and the tests a ray would make
		// without any BVH: every shape, and every triangle of every model.
		BvhCost cost;
		int shapes = 0;
		long long tests_without = 0;
		// The scene without its floor, when that runs to the horizon: the box
		// round all its shapes but a plane far bigger than the rest of them, for
		// a view to cut that plane, and the boxes that hold it, down to.
		Vector3 scene_lo{}, scene_hi{};

		bool empty() const { return events.empty(); }
	};

	namespace detail {

		inline Vector3 inverse_direction(const Vector3& d) {
			return { 1.0f / (std::abs(d.x) > 1e-8f ? d.x : 1e-8f), 1.0f / (std::abs(d.y) > 1e-8f ? d.y : 1e-8f),
				1.0f / (std::abs(d.z) > 1e-8f ? d.z : 1e-8f) };
		}

		// Listens to a BVH query and writes down what it does. It keeps a copy
		// of each stack (the scene's, and the model's being walked) to know the
		// parent and depth of the node taken off it.
		class WalkRecorder : public BvhListener {
		public:
			WalkRecorder(const BVH& bvh, BvhWalk& walk) : m_Bvh(bvh), m_Walk(walk) {
				m_Inv = inverse_direction(walk.direction);
				m_Best = walk.max_t;
				m_Scene.stack.push_back({ 0, 0, -1 }); // the root
			}

			void node() { m_Walk.cost.node(); }
			void primitive() { m_Walk.cost.primitive(); }

			void popped(bool model, uint32_t node, bool entered) {
				Level& level = model ? m_Model : m_Scene;
				Pending p{ node, 0, -1 };
				if (!level.stack.empty()) {
					p = level.stack.back();
					level.stack.pop_back();
				}
				BvhWalk::Event e = node_event(model, node, p.parent, p.depth);
				e.kind = entered ? BvhWalk::Event::Kind::Enter : BvhWalk::Event::Kind::Skip;
				if (entered) level.entered = static_cast<int>(m_Walk.events.size());
				m_Walk.events.push_back(e);
			}

			void opened(bool model, uint32_t node, float t_left, float t_right) {
				Level& level = model ? m_Model : m_Scene;
				const uint32_t left = model ? m_Bvh.m_prims[m_ModelPrim].blas->m_nodes[node].left_child : m_Bvh.m_nodes[node].left_child;
				const uint32_t right = left + 1;
				const int depth = level.entered >= 0 ? m_Walk.events[static_cast<size_t>(level.entered)].depth + 1 : 1;
				const bool cross_left = t_left != FLT_MAX, cross_right = t_right != FLT_MAX;
				child(model, left, cross_left, level.entered, depth);
				child(model, right, cross_right, level.entered, depth);
				// The stack as the query fills it: the farther first, the nearer on top.
				const auto push = [&](uint32_t n) { level.stack.push_back({ n, depth, level.entered }); };
				if (cross_left && cross_right) {
					if (t_left <= t_right) { push(right); push(left); }
					else { push(left); push(right); }
				} else if (cross_left) {
					push(left);
				} else if (cross_right) {
					push(right);
				}
			}

			void opened_any(uint32_t node) {
				const uint32_t left = m_Bvh.m_nodes[node].left_child, right = left + 1;
				const int depth = m_Scene.entered >= 0 ? m_Walk.events[static_cast<size_t>(m_Scene.entered)].depth + 1 : 1;
				for (const uint32_t n : { left, right }) {
					BvhWalk::Event e = node_event(false, n, m_Scene.entered, depth);
					e.kind = BvhWalk::Event::Kind::Push;
					e.t = FLT_MAX; // tested when it comes off the stack
					m_Walk.events.push_back(e);
				}
				m_Scene.stack.push_back({ right, depth, m_Scene.entered });
				m_Scene.stack.push_back({ left, depth, m_Scene.entered });
			}

			void testing(uint32_t prim) {
				const BVH::Prim& p = m_Bvh.m_prims[prim];
				BvhWalk::Event e;
				e.kind = BvhWalk::Event::Kind::Test;
				e.index = e.prim = prim;
				e.entity = p.entity;
				e.parent = m_Scene.entered;
				e.depth = m_Scene.entered >= 0 ? m_Walk.events[static_cast<size_t>(m_Scene.entered)].depth + 1 : 0;
				e.count = 0;
				e.best = m_Best;
				e.glass = p.surface.transmission > 0.0f;
				e.frame = p.world;
				switch (p.kind) {
				case BVH::Prim::Kind::Sphere:
				case BVH::Prim::Kind::Ellipsoid: e.shape = BvhWalk::Shape::Sphere; break;
				case BVH::Prim::Kind::Cube: e.shape = BvhWalk::Shape::Cube; break;
				case BVH::Prim::Kind::Plane: e.shape = BvhWalk::Shape::Plane; break;
				case BVH::Prim::Kind::Model: e.shape = BvhWalk::Shape::Model; break;
				case BVH::Prim::Kind::None: e.shape = BvhWalk::Shape::None; break;
				}
				m_Testing = static_cast<int>(m_Walk.events.size());
				if (p.kind == BVH::Prim::Kind::Model && p.blas) {
					e.lo = p.blas->local_bounds.min;
					e.hi = p.blas->local_bounds.max;
					// The ray in the model's space, as BVH::test_primitive takes it.
					const Vector3 lo = Vector3Transform(m_Walk.origin, p.inv_world);
					const Vector3 ld = Vector3Subtract(Vector3Transform(Vector3Add(m_Walk.origin, m_Walk.direction), p.inv_world), lo);
					m_Scale = Vector3Length(ld);
					m_LocalOrigin = lo;
					m_LocalInv = inverse_direction(m_Scale > 0.0f ? Vector3Scale(ld, 1.0f / m_Scale) : ld);
					m_ModelPrim = prim;
					m_ModelBest = m_Best;
					m_Model = Level{};
					m_Model.stack.push_back({ 0, 0, m_Testing }); // its root
					m_InModel = true;
				}
				m_Walk.events.push_back(e);
			}

			void tested(uint32_t prim, bool hit, float t) {
				const BVH::Prim& p = m_Bvh.m_prims[prim];
				if (m_InModel && prim == m_ModelPrim) {
					BvhWalk::Event e = m_Walk.events[static_cast<size_t>(m_Testing)];
					e.kind = BvhWalk::Event::Kind::Result;
					e.hit = hit;
					e.t = hit ? t : FLT_MAX;
					e.best = m_Best;
					m_Walk.events.push_back(e);
					m_InModel = false;
				} else if (m_Testing >= 0) {
					BvhWalk::Event& e = m_Walk.events[static_cast<size_t>(m_Testing)];
					e.hit = hit;
					// A failed test: a miss, or a hit beyond the best one.
					e.t = hit ? t : m_Bvh.distance_to(prim, m_Walk.origin, m_Walk.direction);
				}
				if (hit) {
					if (m_Walk.query == BvhWalk::Query::Nearest) m_Best = t;
					else if (p.surface.transmission <= 0.0f) {
						m_Walk.t = t; // the opaque surface that blocks the light: the walk ends here
						m_Walk.entity = p.entity;
					}
				}
				m_Testing = -1;
			}

			void triangle(uint32_t tri, bool hit, float t) {
				const BVH::Prim& p = m_Bvh.m_prims[m_ModelPrim];
				const Triangle& tr = p.blas->m_triangles[tri];
				BvhWalk::Event e;
				e.kind = BvhWalk::Event::Kind::Triangle;
				e.model = true;
				e.index = tri;
				e.prim = m_ModelPrim;
				e.entity = p.entity;
				e.parent = m_Model.entered;
				e.depth = m_Model.entered >= 0 ? m_Walk.events[static_cast<size_t>(m_Model.entered)].depth + 1 : 0;
				// A crossing behind the ray's start (or on it) is no hit at all.
				e.t = t == FLT_MAX || t <= 0.001f || m_Scale <= 0.0f ? FLT_MAX : t / m_Scale;
				e.hit = hit;
				e.best = m_ModelBest;
				e.frame = p.world;
				e.a = Vector3Transform(tr.v0, p.world);
				e.b = Vector3Transform(tr.v1, p.world);
				e.c = Vector3Transform(tr.v2, p.world);
				if (hit) m_ModelBest = e.t;
				m_Walk.events.push_back(e);
			}

		private:
			struct Pending {
				uint32_t node = 0;
				int depth = 0;
				int parent = -1;
			};
			struct Level {
				std::vector<Pending> stack; // as the query's, bottom first
				int entered = -1;           // the event of the node entered last
			};

			// A node's event: its box and where the ray enters it (however far),
			// in world units.
			BvhWalk::Event node_event(bool model, uint32_t node, int parent, int depth) const {
				BvhWalk::Event e;
				e.model = model;
				e.index = node;
				e.parent = parent;
				e.depth = depth;
				if (model) {
					const BVH::Prim& p = m_Bvh.m_prims[m_ModelPrim];
					const TriangleNode& n = p.blas->m_nodes[node];
					e.prim = m_ModelPrim;
					e.entity = p.entity;
					e.count = static_cast<int>(n.triangle_count);
					e.lo = n.bounds.min;
					e.hi = n.bounds.max;
					e.frame = p.world;
					const float t = n.bounds.intersect(m_LocalOrigin, m_LocalInv, FLT_MAX);
					e.t = t == FLT_MAX || m_Scale <= 0.0f ? FLT_MAX : t / m_Scale;
					e.best = m_ModelBest;
				} else {
					const BVHNode& n = m_Bvh.m_nodes[node];
					e.count = static_cast<int>(n.triangle_count);
					e.lo = n.bounds.min;
					e.hi = n.bounds.max;
					e.t = n.bounds.intersect(m_Walk.origin, m_Inv, FLT_MAX);
					e.best = m_Best;
				}
				return e;
			}

			// A child of the node just entered: on the stack, or left out.
			void child(bool model, uint32_t node, bool crossed, int parent, int depth) {
				BvhWalk::Event e = node_event(model, node, parent, depth);
				e.kind = crossed ? BvhWalk::Event::Kind::Push : BvhWalk::Event::Kind::Cull;
				m_Walk.events.push_back(e);
			}

			const BVH& m_Bvh;
			BvhWalk& m_Walk;
			Vector3 m_Inv{};
			float m_Best = FLT_MAX;     // the nearest hit so far (world units), or how far the query looks
			Level m_Scene, m_Model;
			int m_Testing = -1;         // the event of the shape or model being tested
			// The model being walked: the ray in its space and how a world
			// distance stretches there, and its nearest triangle so far.
			bool m_InModel = false;
			uint32_t m_ModelPrim = 0;
			Vector3 m_LocalOrigin{}, m_LocalInv{};
			float m_Scale = 1.0f;
			float m_ModelBest = FLT_MAX;
		};

	} // namespace detail

	// Records the walk of one query of `bvh` along a ray (`direction`: unit),
	// as the tracer runs it: the nearest hit within max_t, or any opaque one.
	inline BvhWalk record_bvh_walk(const BVH& bvh, const Vector3& origin, const Vector3& direction, float max_t,
		BvhWalk::Query query) {
		BvhWalk walk;
		walk.query = query;
		walk.origin = origin;
		walk.direction = direction;
		walk.max_t = max_t;

		AABB scene;
		for (const BVH::Prim& p : bvh.m_prims)
			if (p.kind != BVH::Prim::Kind::Plane) scene.grow(p.aabb);
		if (!scene.valid()) {
			scene.grow(Vector3Subtract(origin, { 5.0f, 5.0f, 5.0f }));
			scene.grow(Vector3Add(origin, { 5.0f, 5.0f, 5.0f }));
		}
		// A table top or a wall is part of it; a plane many times as big isn't.
		const float rest = Vector3Distance(scene.min, scene.max);
		for (const BVH::Prim& p : bvh.m_prims)
			if (p.kind == BVH::Prim::Kind::Plane && Vector3Distance(p.aabb.min, p.aabb.max) <= 4.0f * rest) scene.grow(p.aabb);
		walk.scene_lo = scene.min;
		walk.scene_hi = scene.max;
		walk.shapes = static_cast<int>(bvh.m_prims.size());
		for (const BVH::Prim& p : bvh.m_prims)
			walk.tests_without += p.kind == BVH::Prim::Kind::Model && p.blas ? static_cast<long long>(p.blas->m_triangles.size()) : 1;
		if (bvh.empty()) return walk;

		const Vector3 inv = detail::inverse_direction(direction);
		detail::WalkRecorder recorder(bvh, walk);
		if (query == BvhWalk::Query::Nearest) {
			if (const auto hit = bvh.traverse(origin, direction, inv, max_t, recorder)) {
				walk.hit = true;
				walk.t = hit->hit_distance;
				walk.entity = hit->entity;
			}
		} else {
			bool glass = false;
			walk.hit = bvh.occluded(origin, direction, inv, max_t, glass, recorder);
			walk.glass = glass;
			if (!walk.hit) {
				walk.t = FLT_MAX;
				walk.entity = 0;
			}
		}
		return walk;
	}

} // namespace raytrail::raytracing
