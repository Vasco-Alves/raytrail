// Headless tests for where the rays that leave a surface start (HitPayload::leave in
// raytracing_math.hpp) and what they count: every hit ahead of them, however near. Too
// far off, or leaving out the nearest hits, and in the corner of a closed room they get
// past the other wall: a thin line of the light outside shows along its edges. Too near,
// and rounding has them meet the surface they leave: dark dots. So closed rooms under a
// bright sky and a sun must be black inside, made of any shape and at any size; shapes
// that bulge everywhere must never hide the light from themselves, a hand or ten
// kilometres across, thin or not, here or far from the origin, and seen from near or from
// afar; and a scene must look the same at any size, its glass too. The CPU tracer:
// raster_check asks the GPU's the same. No window, no GPU.

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/bvh.hpp>
#include <raytrail/render/path_record.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

using namespace raytrail::components;
using raytrail::raytracing::PathRecord;
using raytrail::raytracing::PathVertex;
using raytrail::systems::RaytracerSystem;
using Type = Shape3DComponent::Type;

namespace {

	int s_failures = 0;

	void check(bool ok, const std::string& what) {
		if (!ok) {
			std::printf("[ray_starts] FAILED: %s\n", what.c_str());
			s_failures++;
		}
	}

	struct Shape {
		Type type = Type::Cube;
		Vector3 position{}, rotation{}, scale{ 1.0f, 1.0f, 1.0f };
		Vector3 parent_scale{ 1.0f, 1.0f, 1.0f }; // its parent's: with a turn of its own, it skews the shape
		bool glass = false;
	};

	// Shapes under a bright sky and a sun, from an eye among them: `size` times as big, and
	// moved to `at`.
	struct Scene {
		raytrail::Registry reg;
		RaytracerSystem tracer;
		CameraComponent camera;
		TransformComponent eye;

		Scene(const std::vector<Shape>& shapes, const Vector3& from, const Vector3& to, float fov, float size, const Vector3& at = {}) {
			for (const Shape& s : shapes) {
				auto parent = reg.create_entity(), e = reg.create_entity();
				TransformComponent p, t;
				p.position = Vector3Add(Vector3Scale(s.position, size), at);
				p.scale = s.parent_scale;
				p.add_child(e.get_id());
				parent.add_component(p);
				t.rotation = s.rotation;
				t.scale = Vector3Scale(s.scale, size);
				t.parent = parent.get_id();
				e.add_component(t);
				const raytrail::Color color = s.glass ? raytrail::Color{ 255, 255, 255 } : raytrail::Color{ 200, 200, 200 };
				e.add_component(Shape3DComponent{ s.type, color, false });
				MaterialComponent m;
				m.albedo = color;
				m.roughness = s.glass ? 0.0f : 0.9f;
				m.transmission = s.glass ? 1.0f : 0.0f;
				e.add_component(m);
			}
			auto sun = reg.create_entity();
			TransformComponent t;
			t.rotation = { 50.0f, 30.0f, 0.0f };
			sun.add_component(t);
			sun.add_component(DirectionalLightComponent{});
			raytrail::systems::transform_update(reg);
			raytrail::scene::Environment sky;
			sky.ambient = 0.0f;
			raytrail::scene::set_environment(reg, sky);
			tracer.max_bounces = 5;
			tracer.prepare_cpu_scene(reg);
			camera.target = Vector3Add(Vector3Scale(to, size), at);
			camera.fov = fov;
			eye.position = Vector3Add(Vector3Scale(from, size), at);
		}

		static constexpr int W = 40, H = 25, N = 4;
		template <typename Path>
		void each_path(Path&& path) {
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x)
					for (int s = 0; s < N; ++s) path(x, y, s);
		}
		Vector3 light(int x, int y, int s) { return tracer.sample_pixel(camera, eye, x, y, W, H, s); }
	};

	std::string named(const char* what, float size, const Vector3& at = {}) {
		char text[160];
		std::snprintf(text, sizeof(text), "%s, x%g%s", what, size, Vector3Length(at) > 0.0f ? ", far from the origin" : "");
		return text;
	}

	std::mt19937 s_rng{ 5 };
	Vector3 pick_direction() {
		std::uniform_real_distribution<float> pick(-1.0f, 1.0f);
		for (;;) {
			const Vector3 v = { pick(s_rng), pick(s_rng), pick(s_rng) };
			const float l = Vector3Length(v);
			if (l > 0.05f && l < 1.0f) return Vector3Scale(v, 1.0f / l);
		}
	}

}

int main() {
	std::printf("[ray_starts] running...\n");
	const Vector3 far_away = { 1000.0f, 300.0f, -600.0f };

	// --- Closed rooms: no light gets in ---
	{
		const Vector3 in = { 0.5f, 0.1f, 0.6f }, to = { -0.5f, -0.3f, -0.7f };
		const Vector3 turn = { 25.0f, 40.0f, 10.0f };
		const std::vector<Shape> planes = {
			{ Type::Plane, { 0.0f, -1.0f, 0.0f } }, { Type::Plane, { 0.0f, 1.0f, 0.0f }, { 180.0f, 0.0f, 0.0f } },
			{ Type::Plane, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 90.0f } }, { Type::Plane, { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -90.0f } },
			{ Type::Plane, { 0.0f, 0.0f, 1.0f }, { 90.0f, 0.0f, 0.0f } }, { Type::Plane, { 0.0f, 0.0f, -1.0f }, { -90.0f, 0.0f, 0.0f } },
		};
		const struct { const char* name; std::vector<Shape> shapes; } rooms[] = {
			{ "a cube", { { Type::Cube } } },
			{ "a cube, turned", { { Type::Cube, {}, turn } } },
			{ "a cube, skewed: corners sharper than a right angle", { { Type::Cube, {}, turn, { 1.0f, 1.0f, 1.0f }, { 0.8f, 1.4f, 1.1f } } } },
			{ "a ball", { { Type::Sphere, {}, {}, { 1.5f, 1.5f, 1.5f } } } },
			{ "six planes", planes },
		};
		for (const auto& room : rooms) {
			for (const float size : { 0.1f, 1.0f, 10.0f, 1000.0f }) {
				Scene s(room.shapes, Vector3Scale(in, 0.5f), Vector3Scale(to, 0.5f), 90.0f, size);
				int lit = 0, paths = 0;
				s.each_path([&](int x, int y, int k) {
					const Vector3 c = s.light(x, y, k);
					++paths;
					if (!(c.x == 0.0f && c.y == 0.0f && c.z == 0.0f)) ++lit;
				});
				if (lit > 0) std::printf("[ray_starts] inside %s: %d paths of %d found light\n", named(room.name, size).c_str(), lit, paths);
				check(lit == 0, "a closed room is black: " + named(room.name, size));
			}
		}
	}

	// --- An attic, a model: its eaves are 35 degrees sharp ---
	{
		const Vector3 v[6] = { { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 1.0f }, { 0.0f, 0.7f, -1.0f }, { 0.0f, 0.7f, 1.0f } };
		std::vector<float> vertices;
		for (const int i : { 0, 1, 2, 0, 2, 3, 0, 3, 5, 0, 5, 4, 1, 4, 5, 1, 5, 2, 0, 4, 1, 3, 2, 5 })
			vertices.insert(vertices.end(), { v[i].x, v[i].y, v[i].z });
		::Mesh mesh{};
		mesh.vertexCount = static_cast<int>(vertices.size() / 3);
		mesh.triangleCount = mesh.vertexCount / 3;
		mesh.vertices = vertices.data();
		::Model model{};
		model.transform = MatrixIdentity();
		model.meshCount = 1;
		model.meshes = &mesh;
		raytrail::raytracing::TriangleBVH triangles;
		triangles.build_from_model(model);
		for (const float size : { 0.1f, 1.0f, 10.0f, 1000.0f }) {
			// A cube whose primitive is made the model (as in bvh_walk.cpp: assets need a window).
			raytrail::Registry reg;
			auto e = reg.create_entity();
			TransformComponent t;
			t.scale = { size, size, size };
			e.add_component(t);
			e.add_component(Shape3DComponent{});
			raytrail::systems::transform_update(reg);
			raytrail::raytracing::BVH bvh;
			bvh.build(reg);
			bvh.m_prims[0].kind = raytrail::raytracing::BVH::Prim::Kind::Model;
			bvh.m_prims[0].blas = &triangles;
			// Paths from the middle, their bounces any way the surface lets them go.
			int out = 0;
			for (int path = 0; path < 6000; ++path) {
				raytrail::raytracing::Ray ray = { { 0.1f * size, 0.25f * size, 0.2f * size }, pick_direction() };
				for (int bounce = 0; bounce < 6; ++bounce) {
					const auto hit = bvh.traverse_all(ray.origin, ray.direction, FLT_MAX);
					if (!hit) {
						++out;
						break;
					}
					ray = { hit->leave(ray), Vector3Normalize(Vector3Add(hit->own_normal, Vector3Scale(pick_direction(), 0.999f))) };
				}
			}
			if (out > 0) std::printf("[ray_starts] inside an attic, x%g: %d paths of 6000 got out\n", size, out);
			check(out == 0, "no path gets out of a closed attic: " + named("35 degree eaves", size));
		}
	}

	// --- Alone under the sky, a shape that bulges everywhere hides nothing from itself ---
	{
		const Vector3 from = { 2.4f, 1.9f, 3.1f }, turn = { 25.0f, 40.0f, 10.0f };
		const struct { const char* name; Shape shape; } bulging[] = {
			{ "a cube", { Type::Cube, {}, turn } },
			{ "a skewed cube", { Type::Cube, {}, turn, { 0.8f, 0.9f, 0.7f }, { 0.6f, 1.4f, 1.1f } } },
			{ "a ball", { Type::Sphere } },
			{ "an ellipsoid", { Type::Sphere, {}, turn, { 1.2f, 0.5f, 0.9f } } },
			{ "a thin ellipsoid", { Type::Sphere, {}, turn, { 1.2f, 0.05f, 0.9f } } },
			{ "a plane", { Type::Plane, {}, { 20.0f, 0.0f, 15.0f } } },
		};
		const struct { Vector3 at; float away; } places[] = { { {}, 1.0f }, { far_away, 1.0f }, { {}, 20.0f } };
		for (const auto& b : bulging) {
			for (const auto& [at, away] : places) {
				for (const float size : { 0.1f, 1.0f, 100.0f, 1000.0f, 10000.0f }) {
					if (at.x > 0.0f && size < 1.0f) continue; // a hand's size a kilometre away: a float can't tell it apart
					Scene s({ b.shape }, Vector3Scale(from, away), {}, 40.0f / away, size, at);
					int hits = 0, again = 0, hidden = 0;
					s.each_path([&](int x, int y, int k) {
						const PathRecord r = s.tracer.inspect_pixel(s.camera, s.eye, x, y, Scene::W, Scene::H, k);
						if (r.vertices.front().hit != PathVertex::Hit::Surface) return;
						++hits;
						if (r.vertices.size() > 1 && r.vertices[1].hit != PathVertex::Hit::Sky) ++again;
						for (const auto& shadow : r.vertices.front().shadows)
							if (shadow.visibility.x < 1.0f) ++hidden;
					});
					const std::string name = named(b.name, size, at) + (away > 1.0f ? ", from afar" : "");
					if (again + hidden > 0)
						std::printf("[ray_starts] %s: of %d paths, %d met it again and %d had its own shadow\n", name.c_str(), hits, again, hidden);
					check(hits > 300 && again == 0 && hidden == 0, "no ray meets the surface it leaves: " + name);
				}
			}
		}
	}

	// --- A scene looks the same at any size ---
	{
		const std::vector<Shape> shapes = {
			{ Type::Cube, { 0.0f, -1.5f, 0.0f }, {}, { 3.0f, 0.5f, 3.0f } },
			{ Type::Sphere, { -0.9f, -0.2f, 0.3f }, {}, { 0.7f, 0.7f, 0.7f }, { 1.0f, 1.0f, 1.0f }, true },
			{ Type::Cube, { 0.8f, -0.4f, 0.2f }, { 0.0f, 30.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, { 1.0f, 1.0f, 1.0f }, true },
			{ Type::Sphere, { 0.1f, -0.6f, -1.2f }, {}, { 0.4f, 0.4f, 0.4f } },
		};
		const Vector3 from = { 2.4f, 1.9f, 3.1f }, to = { 0.0f, -0.4f, 0.0f };
		std::vector<float> as_it_is;
		for (const bool moved : { false, true }) {
			const Vector3 at = moved ? far_away : Vector3{};
			for (const float size : { 1.0f, 100.0f, 1000.0f, 10000.0f }) {
				Scene s(shapes, from, to, 40.0f, size, at);
				size_t i = 0;
				int other = 0;
				const bool first = as_it_is.empty();
				if (first) as_it_is.resize(static_cast<size_t>(Scene::W * Scene::H * Scene::N));
				s.each_path([&](int x, int y, int k) {
					const Vector3 c = s.light(x, y, k);
					const float all = c.x + c.y + c.z;
					if (first) as_it_is[i] = all;
					else if (!(std::abs(all - as_it_is[i]) <= 0.05f * std::max(all, as_it_is[i]) + 1e-3f)) ++other;
					++i;
				});
				if (!first) std::printf("[ray_starts] %s: %d samples of %d differ\n", named("the scene", size, at).c_str(), other, static_cast<int>(i));
				check(other <= static_cast<int>(i) / 200, "it looks the same: " + named("the scene", size, at));
			}
		}
	}

	// --- An eye on a plane, or on a box, sees past it ---
	{
		const std::vector<Shape> shapes = {
			{ Type::Plane, {}, {}, { 50.0f, 1.0f, 50.0f } },
			{ Type::Cube, { 0.0f, -1.0f, 9.0f } },
			{ Type::Sphere, { 0.0f, 0.0f, 0.0f } },
		};
		Scene s(shapes, { 0.0f, 0.0f, 9.0f }, {}, 40.0f, 1.0f);
		const PathRecord r = s.tracer.inspect_pixel(s.camera, s.eye, Scene::W / 2, Scene::H / 2, Scene::W, Scene::H);
		check(r.vertices.front().hit == PathVertex::Hit::Surface && std::abs(r.vertices.front().distance - 8.0f) < 0.05f,
			"an eye on a surface sees what is in front of it");
	}

	if (s_failures > 0) {
		std::printf("[ray_starts] %d test(s) FAILED\n", s_failures);
		return 1;
	}
	std::printf("[ray_starts] all tests passed\n");
	return 0;
}
