// Headless tests for rotations and picking:
// - the Euler angles a rotation is shown with stay near those it had: a turn
//   about y past 90 degrees stays a turn about y, x and z don't jump to 180;
// - the way an entity faces takes all three of its angles: a directional light
//   turned to (180, 44.2, 180) shines as one turned to (0, 135.8, 0);
// - a click in the Scene View lands on what it should (editor/core/picking.hpp):
//   a cube standing on a floor, not the floor under it; and on what is small, or a
//   model whose file counts in tiny units, as on anything else;
// - a plane ends where its scale says, to a click and to the path tracer's rays alike.

#include "editor/core/picking.hpp"

#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/systems/transform_system.hpp>

#include <raylib.h>
#include <raymath.h>

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <random>
#include <utility>
#include <vector>

using namespace raytrail::components;

namespace {

	int s_failures = 0;

	void check(bool ok, const char* what) {
		std::printf("%s %s\n", ok ? "[ok]  " : "[FAIL]", what);
		if (!ok) ++s_failures;
	}

	bool close3(Vector3 a, Vector3 b, float tol) {
		return std::abs(a.x - b.x) <= tol && std::abs(a.y - b.y) <= tol && std::abs(a.z - b.z) <= tol;
	}

	Quaternion from_degrees(Vector3 e) { return QuaternionFromEuler(e.x * DEG2RAD, e.y * DEG2RAD, e.z * DEG2RAD); }

	// The same rotation: q and -q are.
	bool same_rotation(Quaternion a, Quaternion b) {
		const float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
		return std::abs(d) > 1.0f - 1e-5f;
	}

	raytrail::entity::entity_id add_shape(raytrail::Registry& reg, Shape3DComponent::Type type, Vector3 position, Vector3 rotation,
		Vector3 scale) {
		auto e = reg.create_entity();
		TransformComponent t;
		t.position = position;
		t.rotation = rotation;
		t.scale = scale;
		e.add_component(t);
		Shape3DComponent shape;
		shape.type = type;
		e.add_component(shape);
		return e.get_id();
	}

	Ray ray_to(Vector3 from, Vector3 to) { return { from, Vector3Normalize(Vector3Subtract(to, from)) }; }

	// How the Scene View picked before: a box round each entity, 0.75 of its scale
	// each way, the nearest box crossed.
	raytrail::entity::entity_id old_pick(raytrail::Registry& reg, const Ray& ray) {
		float best = FLT_MAX;
		raytrail::entity::entity_id hit = raytrail::entity::null;
		for (auto [e, t] : reg.view<TransformComponent>()) {
			if (!reg.try_get_component<Shape3DComponent>(e)) continue;
			const Vector3 p = { t.model_matrix.m12, t.model_matrix.m13, t.model_matrix.m14 };
			const Vector3 s = { Vector3Length({ t.model_matrix.m0, t.model_matrix.m4, t.model_matrix.m8 }),
				Vector3Length({ t.model_matrix.m1, t.model_matrix.m5, t.model_matrix.m9 }),
				Vector3Length({ t.model_matrix.m2, t.model_matrix.m6, t.model_matrix.m10 }) };
			const BoundingBox box = { Vector3Subtract(p, Vector3Scale(s, 0.75f)), Vector3Add(p, Vector3Scale(s, 0.75f)) };
			const RayCollision c = GetRayCollisionBox(ray, box);
			if (c.hit && c.distance < best) {
				best = c.distance;
				hit = e;
			}
		}
		return hit;
	}

}

int main() {
	// --- The angles a rotation is shown with ---
	{
		const Quaternion q = from_degrees({ 0.0f, 100.0f, 0.0f });
		const Vector3 raw = QuaternionToEuler(q);
		check(std::abs(raw.x * RAD2DEG) > 179.0f && std::abs(raw.z * RAD2DEG) > 179.0f,
			"QuaternionToEuler alone shows a turn of 100 about y as x and z at 180 (what the gizmo left in the Inspector)");
		check(close3(euler_near(q, { 0.0f, 80.0f, 0.0f }), { 0.0f, 100.0f, 0.0f }, 1e-3f),
			"near the angles it had, a turn of 100 about y stays (0, 100, 0)");
		check(close3(euler_near(from_degrees({ 0.0f, 10.0f, 0.0f }), { 0.0f, 350.0f, 0.0f }), { 0.0f, 370.0f, 0.0f }, 1e-3f),
			"a turn past a whole one goes on counting, 350 to 370, not back to 10");
		check(close3(euler_near(from_degrees({ 30.0f, 40.0f, 50.0f }), { 30.0f, 40.0f, 50.0f }), { 30.0f, 40.0f, 50.0f }, 1e-3f),
			"angles that need no change keep their values");

		std::mt19937 rng(7);
		std::uniform_real_distribution<float> angle(-400.0f, 400.0f);
		bool same = true;
		for (int i = 0; i < 1000; ++i) {
			const Quaternion r = from_degrees({ angle(rng), angle(rng), angle(rng) });
			const Vector3 shown = euler_near(r, { angle(rng), angle(rng), angle(rng) });
			if (!same_rotation(from_degrees(shown), r)) same = false;
		}
		check(same, "whatever angles it starts near, the angles shown are the same rotation (1000 random ones)");
	}

	// --- The transform system: a rotation written as a quaternion (the gizmo's, a
	// script's) shows as the angles nearest those it had ---
	{
		raytrail::Registry reg;
		auto e = reg.create_entity();
		TransformComponent t;
		t.rotation = { 0.0f, 80.0f, 0.0f };
		e.add_component(t);
		raytrail::systems::transform_update(reg);
		auto& tc = e.get_component<TransformComponent>();
		tc.rotation_quat = from_degrees({ 0.0f, 100.0f, 0.0f });
		raytrail::systems::transform_update(reg);
		check(close3(tc.rotation, { 0.0f, 100.0f, 0.0f }, 1e-3f), "turned on to 100 about y, the Inspector shows (0, 100, 0), not (180, 80, 180)");
	}

	// --- The way an entity faces ---
	{
		std::mt19937 rng(11);
		std::uniform_real_distribution<float> angle(-180.0f, 180.0f);
		bool as_before = true, as_turned = true;
		for (int i = 0; i < 1000; ++i) {
			TransformComponent t;
			t.rotation = { angle(rng), angle(rng), 0.0f };
			const float p = t.rotation.x * DEG2RAD, y = t.rotation.y * DEG2RAD;
			const Vector3 before = { std::cos(p) * std::sin(y), -std::sin(p), std::cos(p) * std::cos(y) };
			if (!close3(t.world_forward(), before, 1e-5f)) as_before = false;
			t.rotation.z = angle(rng);
			const Vector3 turned = Vector3RotateByQuaternion({ 0.0f, 0.0f, 1.0f }, from_degrees(t.rotation));
			if (!close3(t.world_forward(), turned, 1e-5f)) as_turned = false;
		}
		check(as_before, "with no turn about z, a light shines the way it did: pitch and yaw (1000 random ones)");
		check(as_turned, "with one, its +z axis turned by all three angles (1000 random ones)");

		TransformComponent a, b;
		a.rotation = { 180.0f, 44.2f, 180.0f };
		b.rotation = { 0.0f, 135.8f, 0.0f };
		check(close3(a.world_forward(), b.world_forward(), 1e-4f),
			"a light turned to (180, 44.2, 180) shines as one turned to (0, 135.8, 0), the same rotation");

		raytrail::Registry reg;
		auto parent = reg.create_entity();
		TransformComponent pt;
		pt.rotation = { 0.0f, 90.0f, 0.0f };
		parent.add_component(pt);
		auto child = reg.create_entity();
		TransformComponent ct;
		ct.parent = parent.get_id();
		child.add_component(ct);
		parent.get_component<TransformComponent>().add_child(child.get_id());
		raytrail::systems::transform_update(reg);
		check(close3(child.get_component<TransformComponent>().world_forward(), { 1.0f, 0.0f, 0.0f }, 1e-4f),
			"a child faces as its parent turns it: +z turned a quarter about y, along +x");
	}

	// --- Picking: the demo's floor, its cube standing on it, a ball, a lamp ---
	{
		raytrail::Registry reg;
		const auto floor = add_shape(reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, {}, { 12.0f, 1.0f, 12.0f });
		const auto cube = add_shape(reg, Shape3DComponent::Cube, { 1.6f, 0.5f, 2.4f }, { 0.0f, -10.0f, 0.0f }, { 0.5f, 0.5f, 0.5f });
		const auto ball = add_shape(reg, Shape3DComponent::Sphere, { -2.0f, 1.0f, 0.0f }, {}, { 1.0f, 1.0f, 1.0f });
		auto lamp = reg.create_entity();
		{
			TransformComponent t;
			t.position = { 0.0f, 5.0f, 0.0f };
			lamp.add_component(t);
			lamp.add_component(LightComponent{});
		}
		raytrail::systems::transform_update(reg);
		const Vector3 eye = { 0.0f, 2.0f, 9.0f }; // low, as the demo's Scene View looks

		const Ray at_cube = ray_to(eye, { 1.6f, 0.5f, 2.4f });
		check(old_pick(reg, at_cube) == floor, "the old boxes took a click on the cube for the floor (its box, 0.75 thick, was nearer)");
		check(editor::pick_entity(reg, at_cube) == cube, "a click on the cube picks the cube");

		const Matrix m = reg.try_get_component<TransformComponent>(cube)->model_matrix;
		const Ray at_corner = ray_to(eye, Vector3Transform({ 0.9f, 0.9f, 0.9f }, m));
		check(editor::pick_entity(reg, at_corner) == cube, "and one near its corner, outside the old box (0.75 of a cube that reaches 1)");

		check(editor::pick_entity(reg, ray_to(eye, { 3.5f, 0.0f, 4.5f })) == floor, "a click on the floor beside it picks the floor");
		check(editor::pick_entity(reg, ray_to(eye, { -2.0f, 1.9f, 0.0f })) == ball, "a click on the ball's top picks the ball");
		check(editor::pick_entity(reg, ray_to(eye, { 0.0f, 5.0f, 0.0f })) == lamp.get_id(), "a click on the lamp picks the lamp");
		check(editor::pick_entity(reg, ray_to(eye, { 0.0f, 9.0f, -30.0f })) == raytrail::entity::null, "a click on the sky picks nothing");
		check(editor::pick_entity(reg, ray_to(eye, { 0.0f, -1.0f, -50.0f })) == raytrail::entity::null,
			"nor one on the ground past the floor's edge (the floor ends at 12)");

		// Nothing is too small to click, except what is flat because one of its scales is 0.
		const auto speck = add_shape(reg, Shape3DComponent::Cube, { 0.0f, 3.0f, 4.0f }, { 10.0f, 20.0f, 30.0f }, { 1e-5f, 1e-5f, 1e-5f });
		const auto flat = add_shape(reg, Shape3DComponent::Cube, { 1.0f, 3.0f, 4.0f }, {}, { 1.0f, 0.0f, 1.0f });
		raytrail::systems::transform_update(reg);
		check(editor::pick_entity(reg, ray_to(eye, { 0.0f, 3.0f, 4.0f })) == speck, "a click on a speck picks the speck");
		check(editor::pick_entity(reg, ray_to(eye, { 1.0f, 3.0f, 4.0f })) != flat, "and what is squashed flat has nothing to click");
	}

	// --- A cube from a model's file, in units of its own and made as big as the shape:
	// a click meets both at the same place, along the axes too ---
	{
		std::mt19937 rng(5);
		std::uniform_real_distribution<float> any(-1.0f, 1.0f);
		bool all = true;
		for (const float unit : { 1e-6f, 1e-3f, 1.0f, 1e3f, 1e6f }) {
			std::vector<float> corners; // each of its sides in 16 by 16 squares, of two triangles
			for (int i = 0; i < 6 * 16 * 16; ++i) {
				const int axis = i % 3, row = i / 6 % 16, column = i / 96;
				for (const auto& [x, y] : { std::pair{ 0, 0 }, std::pair{ 1, 0 }, std::pair{ 1, 1 }, std::pair{ 0, 0 }, std::pair{ 1, 1 }, std::pair{ 0, 1 } }) {
					float p[3] = {};
					p[axis] = i % 6 < 3 ? -unit : unit;
					p[(axis + 1) % 3] = (static_cast<float>(column + x) / 8.0f - 1.0f) * unit;
					p[(axis + 2) % 3] = (static_cast<float>(row + y) / 8.0f - 1.0f) * unit;
					corners.insert(corners.end(), p, p + 3);
				}
			}
			::Mesh mesh{};
			mesh.vertexCount = static_cast<int>(corners.size() / 3);
			mesh.triangleCount = mesh.vertexCount / 3;
			mesh.vertices = corners.data();
			::Model file{};
			file.transform = MatrixIdentity();
			file.meshCount = 1;
			file.meshes = &mesh;
			raytrail::raytracing::TriangleBVH cube;
			cube.build_from_model(file);
			for (int i = 0; i < 3000; ++i) {
				const Vector3 to = { 0.9f * any(rng), 0.9f * any(rng), 0.9f * any(rng) }; // in the cube
				Vector3 from = Vector3Scale(Vector3Normalize({ any(rng), any(rng), any(rng) }), 5.0f);
				if (i % 2) { // along an axis, or nearly
					const float lean = i % 4 == 1 ? 0.01f : 0.0f;
					from = Vector3Add(to, { lean * any(rng), lean * any(rng), lean * any(rng) });
					(&from.x)[rng() % 3] = rng() % 2 ? 6.0f : -6.0f;
				}
				const Vector3 d = Vector3Normalize(Vector3Subtract(to, from));
				const float shape = editor::primitive_hit(Shape3DComponent::Cube, from, d);
				const float model = editor::model_hit(cube, Vector3Scale(from, unit), Vector3Scale(d, unit));
				if (shape == FLT_MAX || std::abs(shape - model) > 1e-4f) all = false;
			}
		}
		check(all, "a click finds a model where it is, whatever the units its file counts in");
	}

	// --- A plane's sides: where the click's unit square ends, and the views' mesh,
	// the path tracer's rays go past too, with the BVH and without ---
	{
		const auto ends_there = [](raytrail::Registry& reg, raytrail::entity::entity_id plane) {
			raytrail::systems::transform_update(reg);
			raytrail::raytracing::BVH bvh;
			bvh.build(reg);
			const Matrix m = reg.try_get_component<TransformComponent>(plane)->model_matrix;
			bool all = true;
			for (const float height : { 4.0f, -4.0f }) { // from over it and from under it
				const Vector3 eye = Vector3Transform({ 0.3f, height, -0.2f }, m);
				for (const float across : { -1.01f, -0.99f, 0.99f, 1.01f }) {
					for (const float along : { -0.9f, 0.0f, 0.6f }) {
						for (const Vector3 local : { Vector3{ across, 0.0f, along }, Vector3{ along, 0.0f, across } }) {
							const Vector3 at = Vector3Transform(local, m);
							const Ray ray = ray_to(eye, at);
							const Vector3 d = ray.direction;
							const Vector3 inv = { 1.0f / d.x, 1.0f / d.y, 1.0f / d.z };
							const float away = Vector3Distance(eye, at);
							const bool inside = std::abs(across) < 1.0f;
							bool glass = false;
							const auto nearest = bvh.traverse(eye, d, inv, FLT_MAX), plain = bvh.traverse_all(eye, d, FLT_MAX);
							all = all && (editor::pick_entity(reg, ray) == plane) == inside && nearest.has_value() == inside && plain.has_value() == inside
								&& bvh.occluded(eye, d, inv, 2.0f * away, glass) == inside
								&& (!inside || std::abs(nearest->hit_distance - away) < 1e-3f * away);
						}
					}
				}
			}
			return all;
		};
		const auto alone = [&](Vector3 position, Vector3 rotation, Vector3 scale) {
			raytrail::Registry reg;
			return ends_there(reg, add_shape(reg, Shape3DComponent::Plane, position, rotation, scale));
		};
		check(alone({ 1.0f, 0.8f, -2.0f }, { 0.0f, 30.0f, 0.0f }, { 1.6f, 1.0f, 0.9f }), "a table top ends at its scale, to a click and to a ray");
		check(alone({ -3.0f, 1.5f, 2.0f }, { 90.0f, 25.0f, 10.0f }, { 2.0f, 1.0f, 1.5f }), "a wall, a plane that stands");
		check(alone({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 1000.0f, 1.0f, 1000.0f }), "a floor to the horizon");
		check(alone({ 0.0f, 1.0f, 0.0f }, { 20.0f, 0.0f, 0.0f }, { -1.5f, 1.0f, 0.7f }), "a mirrored one");

		// A stretched parent leaves a turned child's axes at other than right angles.
		raytrail::Registry reg;
		auto parent = reg.create_entity();
		TransformComponent stretched;
		stretched.scale = { 3.0f, 1.0f, 0.5f };
		parent.add_component(stretched);
		const auto child = add_shape(reg, Shape3DComponent::Plane, { 0.5f, 1.0f, 0.0f }, { 10.0f, 40.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
		reg.try_get_component<TransformComponent>(child)->parent = parent.get_id();
		parent.get_component<TransformComponent>().add_child(child);
		const bool ends = ends_there(reg, child);
		const Matrix m = reg.try_get_component<TransformComponent>(child)->model_matrix;
		const float lean = Vector3DotProduct(Vector3Normalize({ m.m0, m.m1, m.m2 }), Vector3Normalize({ m.m8, m.m9, m.m10 }));
		check(ends && std::abs(lean) > 0.5f, "one that its parent's scale shears, its corners no longer square");
	}

	std::printf("\n%s (%d failed)\n", s_failures == 0 ? "transforms: all passed" : "transforms: FAILED", s_failures);
	return s_failures == 0 ? 0 : 1;
}
