#pragma once

#include "raytracing_math.hpp"
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/assets/assets.hpp>

#include <vector>
#include <optional>
#include <algorithm>
#include <numeric>
#include <cstdint>
#include <cmath>
#include <cfloat>

namespace raytrail::raytracing {
	class TriangleBVH;
}

namespace raytrail::assets {
	const raytrail::raytracing::TriangleBVH* internal_get_model_bvh(ModelId id);
}

namespace raytrail::raytracing {

	// What a BVH query tells whoever listens, as it goes: the BVH Cost view
	// counts its work (BvhCost), the BVH walk records it step by step
	// (bvh_walk.hpp). A listener inherits these hooks, which do nothing (and
	// compile away), and defines the ones it needs. `model`: in a model's own
	// BVH (its nodes and triangles, in its space), while the model is tested.
	struct BvhListener {
		void node() {}      // a node entered: its box crossed, nearer than the best hit so far
		void primitive() {} // a shape or a triangle tested (a model counts through its own nodes and triangles)
		// A node taken off the stack: entered, or passed over (its box missed,
		// or met beyond the best hit so far).
		void popped(bool /*model*/, uint32_t /*node*/, bool /*entered*/) {}
		// An inner node entered by a nearest-hit query: its children's boxes,
		// crossed at t_left and t_right (FLT_MAX: missed, or met beyond the best
		// hit). Those crossed go on the stack, the nearer on top (the left one
		// when level).
		void opened(bool /*model*/, uint32_t /*node*/, float /*t_left*/, float /*t_right*/) {}
		// An inner node entered by an any-hit query: both children go on the
		// stack untested, the left one on top.
		void opened_any(uint32_t /*node*/) {}
		// A shape or a model about to be tested (a model: its own walk follows),
		// and the result: whether it hits nearer than the best so far, at t.
		void testing(uint32_t /*prim*/) {}
		void tested(uint32_t /*prim*/, bool /*hit*/, float /*t*/) {}
		// A model's triangle tested (which of its triangles): where the ray
		// crosses it (model units; FLT_MAX: it doesn't), and whether that is a
		// hit nearer than the best so far.
		void triangle(uint32_t /*tri*/, bool /*hit*/, float /*t*/) {}
	};

	// The work of one nearest-hit query, for the BVH Cost debug view: the nodes
	// it enters (those whose box the ray crosses, top-level and model BVHs
	// alike) and the shapes and triangles it tests. A model counts through its
	// own nodes and triangles. raytracer.comp counts the same things.
	struct BvhCost : BvhListener {
		int nodes = 0;
		int primitives = 0;
		void node() { ++nodes; }
		void primitive() { ++primitives; }
		int total() const { return nodes + primitives; }
	};

	namespace detail {
		// What the queries listen with when nobody asks: nothing (compiled away).
		struct NoCost : BvhListener {};
	}

	// How many levels a tree may go below its root: a node that deep stays a
	// leaf, whatever it holds. A walk leaves at most one node per level for
	// later, and the GPU keeps those of both levels, the scene's and a model's,
	// in one stack of 64 (raytracer.comp's walk_stack says what a larger one
	// costs), so together they can't pass it. No ordinary scene gets near them:
	// the demo's trees go 3 and 22 levels down, its dragon having 100,000
	// triangles. What would is a split that takes one thing off at a time, as
	// triangles squashed onto a line do.
	inline constexpr int SCENE_BVH_MAX_DEPTH = 24;
	inline constexpr int MODEL_BVH_MAX_DEPTH = 40;
	static_assert(SCENE_BVH_MAX_DEPTH + MODEL_BVH_MAX_DEPTH <= 64, "raytracer.comp's walk_stack holds 64");

	// ============================================================
	// BLAS: Triangle BVH (Upgraded to an actual Tree!)
	// ============================================================
	struct TriangleNode {
		AABB     bounds;
		uint32_t left_child = 0;
		uint32_t first_triangle = 0;
		uint32_t triangle_count = 0;

		bool is_leaf() const { return triangle_count > 0; }
	};

	class TriangleBVH {
	public:
		AABB local_bounds;
		bool closed = false; // closed_outwards: its triangles' backs don't show from outside

		void build_from_model(const ::Model& model) {
			m_triangles.clear();
			m_nodes.clear();
			m_triangle_indices.clear();
			local_bounds = AABB();
			closed = false;

			// 1. The triangles, each vertex with its normal if the file has them, in the
			// model's space (a normal through the inverse transpose, as the world's are)
			const Matrix& to_model = model.transform;
			const Matrix  back = MatrixInvert(to_model);
			for (int m = 0; m < model.meshCount; m++) {
				const ::Mesh& mesh = model.meshes[m];
				for (int i = 0; i < mesh.triangleCount; i++) {
					Vector3 at[3], normals[3];
					for (int k = 0; k < 3; k++) {
						const int j = 3 * (mesh.indices ? mesh.indices[i * 3 + k] : i * 3 + k);
						at[k] = Vector3Transform({ mesh.vertices[j], mesh.vertices[j + 1], mesh.vertices[j + 2] }, to_model);
						local_bounds.grow(at[k]);
						if (!mesh.normals) continue;
						const float x = mesh.normals[j], y = mesh.normals[j + 1], z = mesh.normals[j + 2];
						normals[k] = { back.m0 * x + back.m1 * y + back.m2 * z, back.m4 * x + back.m5 * y + back.m6 * z,
							back.m8 * x + back.m9 * y + back.m10 * z };
					}
					Triangle t{ at[0], at[1], at[2] };
					t.set_normals(mesh.normals ? normals : nullptr);
					m_triangles.push_back(t);
				}
			}

			if (m_triangles.empty()) return;
			closed = closed_outwards(m_triangles);

			// 2. Setup Indices for Sorting
			m_triangle_indices.resize(m_triangles.size());
			std::iota(m_triangle_indices.begin(), m_triangle_indices.end(), 0u);

			// 3. Build the Tree
			m_nodes.reserve(m_triangles.size() * 2);
			m_nodes.push_back({}); // Root node
			subdivide(0, 0, static_cast<uint32_t>(m_triangle_indices.size()));
		}

		// The nearest triangle hit closer than max_t (model-space units), which of
		// m_triangles; a caller that already has a hit elsewhere passes its distance
		// to prune the walk.
		bool intersect(const Vector3& local_origin, const Vector3& local_dir, float& out_t, uint32_t& out_triangle,
			float max_t = FLT_MAX) const {
			detail::NoCost none;
			return intersect(local_origin, local_dir, out_t, out_triangle, max_t, none);
		}

		// The same query, telling `cost` (a BvhListener) what it does: the nodes
		// it enters and the triangles it tests.
		template <class Cost>
		bool intersect(const Vector3& local_origin, const Vector3& local_dir, float& out_t, uint32_t& out_triangle,
			float max_t, Cost& cost) const {
			if (m_nodes.empty()) return false;

			Vector3 inv_dir = {
				1.0f / (std::abs(local_dir.x) > 1e-8f ? local_dir.x : 1e-8f),
				1.0f / (std::abs(local_dir.y) > 1e-8f ? local_dir.y : 1e-8f),
				1.0f / (std::abs(local_dir.z) > 1e-8f ? local_dir.z : 1e-8f)
			};

			float closest_t = max_t;
			bool hit = false;

			uint32_t stack[64];
			int top = 0;
			stack[top++] = 0;

			while (top > 0) {
				const uint32_t index = stack[--top];
				const TriangleNode& node = m_nodes[index];

				// Check if the ray hits this box at all
				if (node.bounds.intersect(local_origin, inv_dir, closest_t) == FLT_MAX) {
					cost.popped(true, index, false);
					continue;
				}
				cost.popped(true, index, true);
				cost.node();

				if (node.is_leaf()) {
					// We reached the bottom. Test the 1 or 2 triangles inside this tiny box.
					for (uint32_t i = node.first_triangle; i < node.first_triangle + node.triangle_count; ++i) {
						const Triangle& tri = m_triangles[m_triangle_indices[i]];
						cost.primitive();
						float t, u, v;
						const bool crossed = intersect_triangle(local_origin, local_dir, tri.v0, tri.v1, tri.v2, t, u, v);
						cost.triangle(m_triangle_indices[i], crossed && t > 0.001f && t < closest_t, crossed ? t : FLT_MAX);
						if (crossed) {
							if (t > 0.001f && t < closest_t) {
								closest_t = t;
								hit = true;
								out_triangle = m_triangle_indices[i];
							}
						}
					}
				} else {
					// Push children (closest first for early pruning)
					float tL = m_nodes[node.left_child].bounds.intersect(local_origin, inv_dir, closest_t);
					float tR = m_nodes[node.left_child + 1].bounds.intersect(local_origin, inv_dir, closest_t);
					cost.opened(true, index, tL, tR);

					if (tL != FLT_MAX && tR != FLT_MAX) {
						if (tL <= tR) { stack[top++] = node.left_child + 1; stack[top++] = node.left_child; } else { stack[top++] = node.left_child; stack[top++] = node.left_child + 1; }
					} else if (tL != FLT_MAX) stack[top++] = node.left_child;
					else if (tR != FLT_MAX) stack[top++] = node.left_child + 1;
				}
			}

			if (hit) out_t = closest_t;
			return hit;
		}

	public:
		std::vector<Triangle> m_triangles;
		std::vector<TriangleNode> m_nodes;
		std::vector<uint32_t> m_triangle_indices;

	private:
		// Helper to get the center point of a triangle
		Vector3 get_centroid(const Triangle& t) const {
			return { (t.v0.x + t.v1.x + t.v2.x) / 3.0f, (t.v0.y + t.v1.y + t.v2.y) / 3.0f, (t.v0.z + t.v1.z + t.v2.z) / 3.0f };
		}

		// The SAH Builder for the Triangles
		void subdivide(uint32_t node_idx, uint32_t first, uint32_t count, int depth = 0) {
			for (uint32_t i = first; i < first + count; ++i) {
				const Triangle& tri = m_triangles[m_triangle_indices[i]];
				m_nodes[node_idx].bounds.grow(tri.v0);
				m_nodes[node_idx].bounds.grow(tri.v1);
				m_nodes[node_idx].bounds.grow(tri.v2);
			}

			// Stop branching if we have very few triangles in this box, or the
			// tree is as deep as it may be
			if (count <= 2 || depth >= MODEL_BVH_MAX_DEPTH) {
				m_nodes[node_idx].first_triangle = first;
				m_nodes[node_idx].triangle_count = count;
				return;
			}

			int best_axis = -1;
			uint32_t best_split = 0;
			float best_cost = FLT_MAX;

			for (int axis = 0; axis < 3; ++axis) {
				std::sort(m_triangle_indices.begin() + first, m_triangle_indices.begin() + first + count,
					[&](uint32_t a, uint32_t b) {
						Vector3 ca = get_centroid(m_triangles[a]);
						Vector3 cb = get_centroid(m_triangles[b]);
						return (&ca.x)[axis] < (&cb.x)[axis];
					});

				std::vector<AABB> left_box(count), right_box(count);
				AABB run{};
				for (uint32_t i = 0; i < count; ++i) {
					const Triangle& tri = m_triangles[m_triangle_indices[first + i]];
					run.grow(tri.v0); run.grow(tri.v1); run.grow(tri.v2);
					left_box[i] = run;
				}
				run = {};
				for (int i = (int)count - 1; i >= 0; --i) {
					const Triangle& tri = m_triangles[m_triangle_indices[first + i]];
					run.grow(tri.v0); run.grow(tri.v1); run.grow(tri.v2);
					right_box[i] = run;
				}

				float parent_sa = m_nodes[node_idx].bounds.surface_area();
				if (parent_sa <= 0.0f) parent_sa = 1.0f;

				for (uint32_t split = 1; split < count; ++split) {
					float cost = (left_box[split - 1].surface_area() * split + right_box[split].surface_area() * (count - split)) / parent_sa;
					if (cost < best_cost) {
						best_cost = cost;
						best_axis = axis;
						best_split = split;
					}
				}
			}

			if (best_axis < 0 || best_cost >= count * 1.0f) {
				m_nodes[node_idx].first_triangle = first;
				m_nodes[node_idx].triangle_count = count;
				return;
			}

			std::sort(m_triangle_indices.begin() + first, m_triangle_indices.begin() + first + count,
				[&](uint32_t a, uint32_t b) {
					Vector3 ca = get_centroid(m_triangles[a]);
					Vector3 cb = get_centroid(m_triangles[b]);
					return (&ca.x)[best_axis] < (&cb.x)[best_axis];
				});

			uint32_t left_child_idx = static_cast<uint32_t>(m_nodes.size());
			m_nodes.push_back({});
			m_nodes.push_back({});

			m_nodes[node_idx].left_child = left_child_idx;

			subdivide(left_child_idx, first, best_split, depth + 1);
			subdivide(left_child_idx + 1, first + best_split, count - best_split, depth + 1);
		}
	};

	// ============================================================
	// AABB CONSTRUCTION — one helper per primitive type
	// ============================================================
	namespace detail {

		// Transforms all 8 unit-cube corners through model_matrix → exact OBB→AABB
		inline AABB aabb_from_cube(const Matrix& m) {
			constexpr Vector3 corners[8] = {
				{-1,-1,-1},{1,-1,-1},{-1,1,-1},{1,1,-1},
				{-1,-1, 1},{1,-1, 1},{-1,1, 1},{1,1, 1}
			};
			AABB box;
			for (auto& c : corners) box.grow(Vector3Transform(c, m));
			return box;
		}

		// Sphere: the unit sphere through the WORLD matrix, as both backends
		// intersect it (an ellipsoid under uneven scale; a child follows its
		// parent). The box half-extent on each axis is the length of that row of
		// the matrix's linear part.
		inline AABB aabb_from_sphere(const Matrix& m) {
			const Vector3 r = {
				std::sqrt(m.m0 * m.m0 + m.m4 * m.m4 + m.m8 * m.m8),
				std::sqrt(m.m1 * m.m1 + m.m5 * m.m5 + m.m9 * m.m9),
				std::sqrt(m.m2 * m.m2 + m.m6 * m.m6 + m.m10 * m.m10)
			};
			return AABB{
				{ m.m12 - r.x, m.m13 - r.y, m.m14 - r.z },
				{ m.m12 + r.x, m.m13 + r.y, m.m14 + r.z }
			};
		}

		// A plane is a square this many units from its centre to each side,
		// along its own x and z axes: as far as its box in the BVH reaches, so
		// that the BVH changes what a ray costs, never what it finds (an endless
		// plane met past its box was found without the BVH and missed with it).
		// raytracer.comp's intersect_plane bounds it the same.
		inline constexpr float PLANE_HALF_EXTENT = 1000.0f;

		// Plane: a large finite slab so SAH cost doesn't blow up. The slab is
		// thin in the normal direction and huge in the tangent directions, which
		// are the entity's local x and z axes through its WORLD matrix.
		inline AABB aabb_from_plane(const Matrix& m) {
			constexpr float HALF_EXTENT = PLANE_HALF_EXTENT;
			constexpr float THICKNESS = 0.01f;

			const Vector3 centre = { m.m12, m.m13, m.m14 };
			const Vector3 ax = Vector3Scale(Vector3Normalize({ m.m0, m.m1, m.m2 }), HALF_EXTENT);
			const Vector3 az = Vector3Scale(Vector3Normalize({ m.m8, m.m9, m.m10 }), HALF_EXTENT);
			AABB box;
			for (float sx : { -1.0f, 1.0f }) {
				for (float sz : { -1.0f, 1.0f }) {
					box.grow(Vector3Add(centre, Vector3Add(Vector3Scale(ax, sx), Vector3Scale(az, sz))));
				}
			}
			Vector3 n = Vector3Normalize(Vector3CrossProduct(az, ax));
			box.min.x -= std::abs(n.x) * THICKNESS;  box.max.x += std::abs(n.x) * THICKNESS;
			box.min.y -= std::abs(n.y) * THICKNESS;  box.max.y += std::abs(n.y) * THICKNESS;
			box.min.z -= std::abs(n.z) * THICKNESS;  box.max.z += std::abs(n.z) * THICKNESS;
			return box;
		}

		inline AABB aabb_from_model(const raytrail::components::TransformComponent& t, const raytrail::components::Model3DComponent& m) {
			const auto* blas = raytrail::assets::internal_get_model_bvh(m.model);
			if (!blas || !blas->local_bounds.valid()) return {};

			// Transform all 8 corners of the model's bounding box to world space
			Vector3 corners[8] = {
				{blas->local_bounds.min.x, blas->local_bounds.min.y, blas->local_bounds.min.z},
				{blas->local_bounds.max.x, blas->local_bounds.min.y, blas->local_bounds.min.z},
				{blas->local_bounds.min.x, blas->local_bounds.max.y, blas->local_bounds.min.z},
				{blas->local_bounds.max.x, blas->local_bounds.max.y, blas->local_bounds.min.z},
				{blas->local_bounds.min.x, blas->local_bounds.min.y, blas->local_bounds.max.z},
				{blas->local_bounds.max.x, blas->local_bounds.min.y, blas->local_bounds.max.z},
				{blas->local_bounds.min.x, blas->local_bounds.max.y, blas->local_bounds.max.z},
				{blas->local_bounds.max.x, blas->local_bounds.max.y, blas->local_bounds.max.z}
			};

			AABB box;
			for (auto& c : corners) box.grow(Vector3Transform(c, t.model_matrix));
			return box;
		}

		inline AABB compute_aabb(const raytrail::components::TransformComponent& t,
			const raytrail::components::Shape3DComponent& s) {
			switch (s.type) {
			case raytrail::components::Shape3DComponent::Cube:   return aabb_from_cube(t.model_matrix);
			case raytrail::components::Shape3DComponent::Sphere: return aabb_from_sphere(t.model_matrix);
			case raytrail::components::Shape3DComponent::Plane:  return aabb_from_plane(t.model_matrix);
			}
			return {};
		}

		// A primitive's material as the tracer shades it, in linear space.
		struct Surface {
			Vector3 base_color{ 1.0f, 1.0f, 1.0f };
			float   roughness = 1.0f;
			float   metallic = 0.0f;
			Vector3 emission{ 0.0f, 0.0f, 0.0f };
			float   transmission = 0.0f;
			float   ior = 1.0f;
			float   tint_strength = 1.0f;
		};

		// The entity's MaterialComponent, or else a plain diffuse surface in the
		// shape colour / model tint.
		inline Surface surface_of(raytrail::Registry& registry, raytrail::entity::entity_id e, const raytrail::Color& fallback) {
			Surface s;
			if (const auto* mat = registry.try_get_component<raytrail::components::MaterialComponent>(e)) {
				s.base_color = to_linear(mat->albedo);
				s.roughness = mat->roughness;
				s.metallic = mat->metallic;
				s.emission = Vector3Scale(s.base_color, mat->emission_power);
				s.transmission = mat->transmission;
				s.ior = mat->ior;
				s.tint_strength = mat->tint_strength;
			} else {
				s.base_color = to_linear(fallback);
			}
			return s;
		}

	} // namespace detail

	// ============================================================
	// BVHNode
	// ============================================================
	struct BVHNode {
		AABB     bounds;

		// 0 = leaf, > 0 = index of the left child (right child is always left+1)
		uint32_t left_child = 0;

		// Leaf data — "triangle" == primitive entity for now.
		uint32_t first_triangle_index = 0;
		uint32_t triangle_count = 0; // 0 means internal node

		bool is_leaf()    const { return triangle_count > 0; }
		uint32_t right_child() const { return left_child + 1; }
	};

	// ============================================================
	// BVH
	// ============================================================
	class BVH {
	public:
		// ----------------------------------------------------------
		// Build
		// Scans the registry for every entity with Shape3DComponent or Model3DComponent,
		// then partitions them with the Surface Area Heuristic.
		// ----------------------------------------------------------
		void build(raytrail::Registry& registry) {
			m_nodes.clear();
			m_prim_indices.clear();
			m_prims.clear();

			for (auto [e, t] : registry.view<raytrail::components::TransformComponent>()) {
				auto* shape = registry.try_get_component<raytrail::components::Shape3DComponent>(e);
				auto* model = registry.try_get_component<raytrail::components::Model3DComponent>(e);
				if (!shape && !model) continue;

				// Everything a ray test needs, read from the entity once here:
				// traversal then never touches the registry (each lookup hashed a
				// type and probed a map) nor inverts a matrix per test.
				Prim prim;
				prim.entity = e;
				prim.world = t.model_matrix;
				prim.inv_world = MatrixInvert(t.model_matrix);
				if (shape) {
					prim.aabb = detail::compute_aabb(t, *shape);
					const Matrix& m = t.model_matrix;
					switch (shape->type) {
					case raytrail::components::Shape3DComponent::Sphere: {
						// The unit sphere through the WORLD matrix, as on the GPU, so a
						// child sphere follows its parent. Uniform scale (the usual case)
						// is a plain world-space sphere; uneven scale makes an ellipsoid,
						// intersected in local space.
						const Vector3 c0 = { m.m0, m.m1, m.m2 }, c1 = { m.m4, m.m5, m.m6 }, c2 = { m.m8, m.m9, m.m10 };
						const float s0 = Vector3DotProduct(c0, c0);
						const float tol = 1e-5f * s0;
						const bool uniform = std::abs(s0 - Vector3DotProduct(c1, c1)) <= tol &&
							std::abs(s0 - Vector3DotProduct(c2, c2)) <= tol &&
							std::abs(Vector3DotProduct(c0, c1)) + std::abs(Vector3DotProduct(c0, c2)) +
							std::abs(Vector3DotProduct(c1, c2)) <= tol;
						prim.kind = uniform ? Prim::Kind::Sphere : Prim::Kind::Ellipsoid;
						prim.centre = { m.m12, m.m13, m.m14 };
						prim.radius = std::sqrt(s0);
						break;
					}
					case raytrail::components::Shape3DComponent::Plane:
						// The world plane through the entity's world origin, spanned by
						// its local x and z axes (a child plane follows its parent).
						prim.kind = Prim::Kind::Plane;
						prim.centre = { m.m12, m.m13, m.m14 };
						prim.plane_normal = Vector3Normalize(Vector3CrossProduct({ m.m8, m.m9, m.m10 }, { m.m0, m.m1, m.m2 }));
						prim.plane_x = Vector3Normalize({ m.m0, m.m1, m.m2 });
						prim.plane_z = Vector3Normalize({ m.m8, m.m9, m.m10 });
						break;
					case raytrail::components::Shape3DComponent::Cube:
						prim.kind = Prim::Kind::Cube;
						break;
					}
				} else {
					prim.aabb = detail::aabb_from_model(t, *model);
					prim.blas = raytrail::assets::internal_get_model_bvh(model->model);
					prim.kind = prim.blas ? Prim::Kind::Model : Prim::Kind::None; // not loaded: never hit
				}
				prim.surface = detail::surface_of(registry, e, shape ? shape->color : model->tint);
				m_prims.push_back(prim);
			}

			if (m_prims.empty()) return;

			// Build an index array so we can sort without touching the prim data
			m_prim_indices.resize(m_prims.size());
			std::iota(m_prim_indices.begin(), m_prim_indices.end(), 0u);

			m_nodes.reserve(m_prims.size() * 2);

			// THE FIX: Push the Root Node at Index 0 before starting recursion!
			m_nodes.push_back({});
			subdivide(0, 0, static_cast<uint32_t>(m_prim_indices.size()));
		}

		// ----------------------------------------------------------
		// Traverse
		// Returns the closest HitPayload within max_dist, or nullopt. Uses only
		// what build() captured: rebuild after the scene changes.
		// ----------------------------------------------------------
		std::optional<HitPayload> traverse(
			const Vector3& origin,
			const Vector3& dir,
			const Vector3& inv_dir,
			float           max_dist) const {
			detail::NoCost none;
			return traverse(origin, dir, inv_dir, max_dist, none);
		}

		// The same query, telling `cost` (a BvhListener) what it does: the
		// nodes it enters and the shapes and triangles it tests (the BVH Cost
		// debug view counts them), or every step (the BVH walk).
		template <class Cost>
		std::optional<HitPayload> traverse(
			const Vector3& origin,
			const Vector3& dir,
			const Vector3& inv_dir,
			float           max_dist,
			Cost&           cost) const {
			if (m_nodes.empty()) return std::nullopt;

			PrimHit  best{ max_dist };
			uint32_t best_prim = UINT32_MAX;

			// Explicit stack — avoids recursion overhead, keeps hot data in registers
			uint32_t stack[64];
			int      top = 0;
			stack[top++] = 0; // push root

			while (top > 0) {
				const uint32_t index = stack[--top];
				const BVHNode& node = m_nodes[index];

				if (node.bounds.intersect(origin, inv_dir, best.t) == FLT_MAX) {
					cost.popped(false, index, false);
					continue; // whole subtree is behind us or farther than best hit
				}
				cost.popped(false, index, true);
				cost.node();

				if (node.is_leaf()) {
					for (uint32_t i = node.first_triangle_index;
						i < node.first_triangle_index + node.triangle_count; ++i) {
						PrimHit found;
						cost.testing(m_prim_indices[i]);
						const bool hit = test_primitive(m_prim_indices[i], origin, dir, best.t, found, cost);
						cost.tested(m_prim_indices[i], hit, hit ? found.t : FLT_MAX);
						if (hit) {
							best = found;
							best_prim = m_prim_indices[i];
						}
					}
				} else {
					// Visit the nearer child first so we find a close hit quickly
					// and prune more of the tree on subsequent nodes.
					float tL = m_nodes[node.left_child].bounds.intersect(origin, inv_dir, best.t);
					float tR = m_nodes[node.right_child()].bounds.intersect(origin, inv_dir, best.t);
					cost.opened(false, index, tL, tR);

					if (tL != FLT_MAX && tR != FLT_MAX) {
						// Both children are candidates — push far one first
						if (tL <= tR) {
							stack[top++] = node.right_child();
							stack[top++] = node.left_child;
						} else {
							stack[top++] = node.left_child;
							stack[top++] = node.right_child();
						}
					} else if (tL != FLT_MAX) stack[top++] = node.left_child;
					else if (tR != FLT_MAX) stack[top++] = node.right_child();
				}
			}

			if (best_prim == UINT32_MAX) return std::nullopt;
			return hit_payload(best_prim, best, origin, dir);
		}

		// ----------------------------------------------------------
		// Without the BVH (the BVH technique switched off): the same queries,
		// testing every primitive in turn, as a ray would with no BVH at all.
		// A model still walks its own BVH of triangles. They find what the
		// BVH's queries find (a tie between two surfaces may go the other way):
		// the BVH only spares the tests. In the order the GPU keeps them (its
		// leaves'), so that a model's walk starts from the same best hit, and
		// both backends count the same work.
		// ----------------------------------------------------------
		std::optional<HitPayload> traverse_all(const Vector3& origin, const Vector3& dir, float max_dist) const {
			detail::NoCost none;
			return traverse_all(origin, dir, max_dist, none);
		}

		template <class Cost>
		std::optional<HitPayload> traverse_all(const Vector3& origin, const Vector3& dir, float max_dist, Cost& cost) const {
			PrimHit  best{ max_dist };
			uint32_t best_prim = UINT32_MAX;
			for (const uint32_t i : m_prim_indices) {
				PrimHit found;
				if (test_primitive(i, origin, dir, best.t, found, cost)) {
					best = found;
					best_prim = i;
				}
			}
			if (best_prim == UINT32_MAX) return std::nullopt;
			return hit_payload(best_prim, best, origin, dir);
		}

		bool occluded_all(const Vector3& origin, const Vector3& dir, float max_dist, bool& glass) const {
			glass = false;
			detail::NoCost none;
			for (const uint32_t i : m_prim_indices) {
				PrimHit found;
				if (!test_primitive(i, origin, dir, max_dist, found, none)) continue;
				if (m_prims[i].surface.transmission <= 0.0f) return true;
				glass = true;
			}
			return false;
		}

		// ----------------------------------------------------------
		// Occlusion (shadow rays)
		// True when an opaque surface lies closer than max_dist. It stops at the
		// first one found, in whatever order, so it does less work than finding
		// the nearest hit. Glass doesn't block: `glass` says whether any was in
		// the way, the only case where the caller needs the nearest-first walk.
		// ----------------------------------------------------------
		bool occluded(const Vector3& origin, const Vector3& dir, const Vector3& inv_dir, float max_dist, bool& glass) const {
			detail::NoCost none;
			return occluded(origin, dir, inv_dir, max_dist, glass, none);
		}

		// The same query, telling `listener` (a BvhListener) what it does.
		template <class Listener>
		bool occluded(const Vector3& origin, const Vector3& dir, const Vector3& inv_dir, float max_dist, bool& glass,
			Listener& listener) const {
			glass = false;
			if (m_nodes.empty()) return false;

			uint32_t stack[64];
			int      top = 0;
			stack[top++] = 0;

			while (top > 0) {
				const uint32_t index = stack[--top];
				const BVHNode& node = m_nodes[index];
				if (node.bounds.intersect(origin, inv_dir, max_dist) == FLT_MAX) {
					listener.popped(false, index, false);
					continue;
				}
				listener.popped(false, index, true);
				listener.node();

				if (node.is_leaf()) {
					for (uint32_t i = node.first_triangle_index;
						i < node.first_triangle_index + node.triangle_count; ++i) {
						const uint32_t prim = m_prim_indices[i];
						PrimHit found;
						listener.testing(prim);
						const bool hit = test_primitive(prim, origin, dir, max_dist, found, listener);
						listener.tested(prim, hit, hit ? found.t : FLT_MAX);
						if (!hit) continue;
						if (m_prims[prim].surface.transmission <= 0.0f) return true;
						glass = true;
					}
				} else {
					// No nearest-first order to keep: each child box is tested once,
					// when it is popped.
					listener.opened_any(index);
					stack[top++] = node.right_child();
					stack[top++] = node.left_child;
				}
			}
			return false;
		}

		// Where the ray meets primitive `prim` (an index into m_prims), however
		// far: FLT_MAX if it doesn't. The BVH walk asks it of a shape whose test
		// failed, to tell a miss from a hit beyond the best one.
		float distance_to(uint32_t prim, const Vector3& origin, const Vector3& dir) const {
			if (prim >= m_prims.size()) return FLT_MAX;
			PrimHit found;
			detail::NoCost none;
			return test_primitive(prim, origin, dir, FLT_MAX, found, none) ? found.t : FLT_MAX;
		}

		bool empty() const { return m_nodes.empty(); }

	public:
		// ----------------------------------------------------------
		// Internal primitive record: the entity, its bounds, and what a ray
		// test needs (captured by build()).
		// ----------------------------------------------------------
		struct Prim {
			enum class Kind : uint8_t { None, Sphere, Ellipsoid, Plane, Cube, Model };

			raytrail::entity::entity_id entity = 0;
			AABB                  aabb;
			Kind                  kind = Kind::None;
			Matrix                world{};        // the entity's world matrix
			Matrix                inv_world{};    // and its inverse
			Vector3               centre{};       // sphere centre / point on the plane
			float                 radius = 0.0f;  // uniform sphere
			Vector3               plane_normal{}; // plane
			Vector3               plane_x{}, plane_z{}; // and its own axes along it, unit (its square's)
			const TriangleBVH*    blas = nullptr; // model
			detail::Surface       surface;        // material, in linear space
		};

		std::vector<BVHNode>  m_nodes;
		std::vector<uint32_t> m_prim_indices; // sorted during build, stable after
		std::vector<Prim>     m_prims;



	private:
		// Where a ray meets a primitive: how far, and the surface's normal there,
		// pointing out of it (a plane's faces the ray). A model gives which of its
		// triangles instead.
		struct PrimHit {
			float    t = FLT_MAX;
			Vector3  normal{};
			uint32_t triangle = 0;
		};

		// A normal of a primitive's own space in the world, not of length 1: through
		// the inverse transpose, so that uneven scale keeps it off the surface.
		static Vector3 normal_to_world(const Prim& prim, const Vector3& n) {
			const Matrix& inv = prim.inv_world;
			return { n.x * inv.m0 + n.y * inv.m1 + n.z * inv.m2, n.x * inv.m4 + n.y * inv.m5 + n.z * inv.m6,
				n.x * inv.m8 + n.y * inv.m9 + n.z * inv.m10 };
		}

		// A hit with its surface: worked out once, for the one that won, not for
		// every closer candidate found on the way.
		HitPayload hit_payload(uint32_t prim_idx, const PrimHit& hit, const Vector3& origin, const Vector3& dir) const {
			const Prim& prim = m_prims[prim_idx];
			HitPayload p{};
			p.entity = prim.entity;
			p.hit_distance = hit.t;
			p.hit_point = Vector3Add(origin, Vector3Scale(dir, hit.t));
			p.lift = RAY_LIFT;
			if (prim.kind == Prim::Kind::Model) {
				const Vector3 point = Vector3Transform(p.hit_point, prim.inv_world);
				const Vector3 to = Vector3Subtract(Vector3Transform(Vector3Add(p.hit_point, dir), prim.inv_world), point);
				const TriangleFacing f = triangle_facing(prim.blas->m_triangles[hit.triangle], point, to);
				const Vector3 own = normal_to_world(prim, f.own);
				const float   scale = 1.0f / Vector3Length(own); // of a height over the triangle, in the world
				p.front_face = f.front;
				p.own_normal = Vector3Scale(own, scale);
				p.normal = in_sight(Vector3Normalize(normal_to_world(prim, f.mixed)), dir);
				p.lift += f.height * scale;
			} else {
				p.front_face = Vector3DotProduct(dir, hit.normal) < 0.0f;
				p.normal = p.own_normal = p.front_face ? hit.normal : Vector3Scale(hit.normal, -1.0f);
			}
			p.base_color = prim.surface.base_color;
			p.roughness = prim.surface.roughness;
			p.metallic = prim.surface.metallic;
			p.emission = prim.surface.emission;
			p.transmission = prim.surface.transmission;
			p.ior = prim.surface.ior;
			p.tint_strength = prim.surface.tint_strength;
			return p;
		}

		// ----------------------------------------------------------
		// Build helpers
		// ----------------------------------------------------------

		void subdivide(uint32_t node_idx, uint32_t first, uint32_t count, int depth = 0) {

			// Compute the bounding box for this set
			for (uint32_t i = first; i < first + count; ++i)
				m_nodes[node_idx].bounds.grow(m_prims[m_prim_indices[i]].aabb);

			// Leaf: 4 or fewer primitives, or as deep as the tree may be
			if (count <= 4 || depth >= SCENE_BVH_MAX_DEPTH) {
				m_nodes[node_idx].first_triangle_index = first;
				m_nodes[node_idx].triangle_count = count;
				return;
			}

			// ---- SAH: find best axis + split ----
			int      best_axis = -1;
			uint32_t best_split = 0;
			float    best_cost = FLT_MAX;

			for (int axis = 0; axis < 3; ++axis) {
				// Sort indices along this axis
				std::sort(m_prim_indices.begin() + first,
					m_prim_indices.begin() + first + count,
					[&](uint32_t a, uint32_t b) {
						auto ca = m_prims[a].aabb.centroid();
						auto cb = m_prims[b].aabb.centroid();
						return (&ca.x)[axis] < (&cb.x)[axis];
					});

				// Left-to-right and right-to-left prefix AABBs
				std::vector<AABB> left_box(count), right_box(count);
				AABB run{};
				for (uint32_t i = 0; i < count; ++i) {
					run.grow(m_prims[m_prim_indices[first + i]].aabb);
					left_box[i] = run;
				}
				run = {};
				for (int i = (int)count - 1; i >= 0; --i) {
					run.grow(m_prims[m_prim_indices[first + i]].aabb);
					right_box[i] = run;
				}

				// Evaluate each candidate split position
				float parent_sa = m_nodes[node_idx].bounds.surface_area();
				if (parent_sa <= 0.0f) parent_sa = 1.0f; // guard for degenerate boxes

				for (uint32_t split = 1; split < count; ++split) {
					float cost = (left_box[split - 1].surface_area() * split
						+ right_box[split].surface_area() * (count - split))
						/ parent_sa;

					if (cost < best_cost) {
						best_cost = cost;
						best_axis = axis;
						best_split = split;
					}
				}
			}

			// If a leaf is cheaper than any split, make one
			constexpr float LEAF_PRIM_COST = 1.0f;
			if (best_axis < 0 || best_cost >= count * LEAF_PRIM_COST) {
				m_nodes[node_idx].first_triangle_index = first;
				m_nodes[node_idx].triangle_count = count;
				return;
			}

			// Re-sort on the winning axis (last sort was on the last axis tried)
			std::sort(m_prim_indices.begin() + first,
				m_prim_indices.begin() + first + count,
				[&](uint32_t a, uint32_t b) {
					auto ca = m_prims[a].aabb.centroid();
					auto cb = m_prims[b].aabb.centroid();
					return (&ca.x)[best_axis] < (&cb.x)[best_axis];
				});

			// Allocate both children simultaneously so they are contiguous in memory
			uint32_t left_child_idx = static_cast<uint32_t>(m_nodes.size());
			m_nodes.push_back({}); // Allocate Left Child
			m_nodes.push_back({}); // Allocate Right Child

			// Assign the left child index to the current node
			m_nodes[node_idx].left_child = left_child_idx;

			// Recurse using the newly allocated node indices
			subdivide(left_child_idx, first, best_split, depth + 1);
			subdivide(left_child_idx + 1, first + best_split, count - best_split, depth + 1);
		}

		// ----------------------------------------------------------
		// Primitive intersection: the hit closer than max_dist, if there is one. A
		// shape counts as one test in `cost`; a model, through its triangle BVH.
		// ----------------------------------------------------------
		template <class Cost>
		bool test_primitive(
			uint32_t       prim_idx,
			const Vector3& origin,
			const Vector3& dir,
			float          max_dist,
			PrimHit&       out,
			Cost&          cost) const {
			const Prim& prim = m_prims[prim_idx];
			float t_hit = FLT_MAX;
			if (prim.kind != Prim::Kind::Model && prim.kind != Prim::Kind::None) cost.primitive();

			switch (prim.kind) {
			case Prim::Kind::Sphere: {
				if (!intersect_sphere(origin, dir, prim.centre, prim.radius, t_hit) || t_hit >= max_dist) return false;
				const Vector3 hp = Vector3Add(origin, Vector3Scale(dir, t_hit));
				out.normal = Vector3Normalize(Vector3Subtract(hp, prim.centre));
				break;
			}
			case Prim::Kind::Ellipsoid: {
				// The unit sphere in local space.
				const Matrix& inv = prim.inv_world;
				const Vector3 lo = Vector3Transform(origin, inv);
				Vector3 ld = Vector3Subtract(Vector3Transform(Vector3Add(origin, dir), inv), lo);
				const float scale = Vector3Length(ld); // a world distance d spans d*scale locally
				if (scale <= 0.0f) return false;
				ld = Vector3Scale(ld, 1.0f / scale);
				const float b = 2.0f * Vector3DotProduct(lo, ld);
				const float c = Vector3DotProduct(lo, lo) - 1.0f;
				const float disc = b * b - 4.0f * c;
				if (disc < 0.0f) return false;
				const float sq = std::sqrt(disc);
				float tl = (-b - sq) * 0.5f;
				if (tl < 0.001f) tl = (-b + sq) * 0.5f;
				if (tl < 0.001f) return false;
				t_hit = tl / scale;
				if (t_hit >= max_dist) return false;
				// Normal: the local hit point through the inverse transpose.
				const Vector3 lh = Vector3Add(lo, Vector3Scale(ld, tl));
				out.normal = Vector3Normalize(normal_to_world(prim, lh));
				break;
			}
			case Prim::Kind::Plane: {
				const Vector3& pn = prim.plane_normal;
				if (!intersect_plane(origin, dir, prim.centre, pn, t_hit) || t_hit >= max_dist) return false;
				// Within its square (detail::PLANE_HALF_EXTENT), as its box reaches.
				const Vector3 d = Vector3Subtract(Vector3Add(origin, Vector3Scale(dir, t_hit)), prim.centre);
				if (std::abs(Vector3DotProduct(d, prim.plane_x)) > detail::PLANE_HALF_EXTENT ||
					std::abs(Vector3DotProduct(d, prim.plane_z)) > detail::PLANE_HALF_EXTENT) return false;
				out.normal = Vector3DotProduct(pn, dir) < 0.0f ? pn : Vector3Scale(pn, -1.0f);
				break;
			}
			case Prim::Kind::Cube:
				if (!intersect_obb(origin, dir, prim.world, prim.inv_world, t_hit, out.normal) || t_hit >= max_dist) return false;
				break;
			case Prim::Kind::Model: {
				// Two-level BVH: the ray into the model's space, then its triangles.
				const Matrix& inv = prim.inv_world;
				const Vector3 lo = Vector3Transform(origin, inv);
				const Vector3 ld_raw = Vector3Subtract(Vector3Transform(Vector3Add(origin, dir), inv), lo);
				const float scale = Vector3Length(ld_raw); // a world distance d spans d*scale locally
				const Vector3 ld = Vector3Normalize(ld_raw);
				float t_local;
				// The best hit so far, in model units, prunes the triangle walk.
				if (!prim.blas->intersect(lo, ld, t_local, out.triangle, max_dist * scale, cost)) return false;
				// The exact world distance, from the hit point brought back to world space.
				const Vector3 world_hit = Vector3Transform(Vector3Add(lo, Vector3Scale(ld, t_local)), prim.world);
				t_hit = Vector3Distance(origin, world_hit);
				if (t_hit >= max_dist) return false;
				break;
			}
			case Prim::Kind::None:
				return false;
			}

			out.t = t_hit;
			return true;
		}
	};


} // namespace raytrail::raytracing