#pragma once

// What a click in the Scene View lands on: the entity a ray from the camera
// meets first, each by its own surface. Header-only, so the transforms test
// can try it without a window.

#include <raytrail/assets/assets.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/render/bvh.hpp>

#include <raylib.h>
#include <raymath.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <utility>

namespace editor {

	// Where a ray in an entity's own space first meets one of the unit
	// primitives Raytrail draws: a cube from -1 to 1, a ball of radius 1, a
	// square from -1 to 1 lying at y = 0. The ray's direction isn't a unit
	// vector there (the world's, turned and stretched with the entity), so
	// t is the same along it as along the world's ray. FLT_MAX where it
	// meets none ahead.
	inline float primitive_hit(raytrail::components::Shape3DComponent::Type type, Vector3 o, Vector3 d) {
		using Shape = raytrail::components::Shape3DComponent;
		constexpr float kAhead = 1e-4f;
		if (type == Shape::Sphere) {
			const float a = Vector3DotProduct(d, d), b = Vector3DotProduct(o, d), c = Vector3DotProduct(o, o) - 1.0f;
			const float disc = b * b - a * c;
			if (a <= 0.0f || disc < 0.0f) return FLT_MAX;
			const float sq = std::sqrt(disc);
			const float t1 = (-b - sq) / a, t2 = (-b + sq) / a;
			return t1 > kAhead ? t1 : t2 > kAhead ? t2 : FLT_MAX;
		}
		if (type == Shape::Plane) {
			if (std::abs(d.y) < 1e-12f) return FLT_MAX;
			const float t = -o.y / d.y;
			if (t <= kAhead) return FLT_MAX;
			return std::abs(o.x + d.x * t) <= 1.0f && std::abs(o.z + d.z * t) <= 1.0f ? t : FLT_MAX;
		}
		// A cube: between each pair of opposite faces in turn.
		const float oo[3] = { o.x, o.y, o.z }, dd[3] = { d.x, d.y, d.z };
		float t_in = -FLT_MAX, t_out = FLT_MAX;
		for (int i = 0; i < 3; ++i) {
			if (std::abs(dd[i]) < 1e-12f) {
				if (oo[i] < -1.0f || oo[i] > 1.0f) return FLT_MAX;
				continue;
			}
			float a = (-1.0f - oo[i]) / dd[i], b = (1.0f - oo[i]) / dd[i];
			if (a > b) std::swap(a, b);
			t_in = std::max(t_in, a);
			t_out = std::min(t_out, b);
		}
		if (t_in > t_out) return FLT_MAX;
		return t_in > kAhead ? t_in : t_out > kAhead ? t_out : FLT_MAX;
	}

	// The same for a model, by its triangles. Their tree takes a direction of length 1,
	// and this one is far from it where the model is made much larger than its file says.
	inline float model_hit(const raytrail::raytracing::TriangleBVH& model, Vector3 o, Vector3 d) {
		const float length = Vector3Length(d);
		float t = FLT_MAX;
		uint32_t triangle = 0;
		return model.intersect(o, Vector3Scale(d, 1.0f / length), t, triangle) ? t / length : FLT_MAX;
	}

	// The entity a ray from the camera meets first: a shape or a model by its
	// own surface (a model by its triangles, through the BVH the path tracer
	// keeps for it), a light or a camera by a ball round it a little bigger
	// than its gizmo, growing with the distance so that it can be clicked from
	// afar. (It was a box round each, 0.75 of its scale each way: a floor's,
	// 0.75 thick, took the clicks on whatever stood on it, and a cube's was
	// smaller than the cube.) raytrail::entity::null when it meets none.
	inline raytrail::entity::entity_id pick_entity(raytrail::Registry& reg, const Ray& ray) {
		using namespace raytrail::components;
		float best = FLT_MAX;
		raytrail::entity::entity_id hit = raytrail::entity::null;
		for (auto [e, t] : reg.view<TransformComponent>()) {
			float d = FLT_MAX;
			const auto* shape = reg.try_get_component<Shape3DComponent>(e);
			const auto* model = reg.try_get_component<Model3DComponent>(e);
			if (shape || model) {
				if (MatrixDeterminant(t.model_matrix) == 0.0f) continue; // squashed flat: nothing to click
				const Matrix inv = MatrixInvert(t.model_matrix);
				const Vector3 o = Vector3Transform(ray.position, inv);
				const Vector3 dir = Vector3Subtract(Vector3Transform(Vector3Add(ray.position, ray.direction), inv), o);
				if (shape) {
					d = primitive_hit(shape->type, o, dir);
				} else if (const auto* blas = raytrail::assets::internal_get_model_bvh(model->model)) {
					d = model_hit(*blas, o, dir);
				}
			} else if (reg.try_get_component<LightComponent>(e) || reg.try_get_component<DirectionalLightComponent>(e) ||
				reg.try_get_component<CameraComponent>(e)) {
				const Vector3 at = t.world_position();
				const float gizmo = reg.try_get_component<DirectionalLightComponent>(e) ? 0.55f : 0.35f;
				const float r = std::max(gizmo, 0.02f * Vector3Distance(ray.position, at));
				const RayCollision c = GetRayCollisionSphere(ray, at, r);
				if (c.hit && c.distance > 0.0f) d = c.distance;
			}
			if (d < best) {
				best = d;
				hit = e;
			}
		}
		return hit;
	}

} // namespace editor
