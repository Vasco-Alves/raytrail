// Headless tests for the light of what glows with hard shadows. One shadow ray, toward its
// centre, stands for all of it then, so its light must be by how big the shape itself looks
// (outline in raytracer_system.cpp), and not the sphere around it, with which a cube lit
// from 1.4 to 6 times as much as with soft shadows, by how it was turned, and a bar some
// thirty times. Shapes of all kinds, turned, stretched, skewed and mirrored, are measured
// against what they light exactly; and the light of a floor, against the soft shadows'.
// Nothing need be at that centre: inside a glowing ball there's light everywhere. Last,
// how a model's outlines are measured (outline.hpp). The CPU tracer: raster_check asks the
// GPU's the same, and of models. No window, no GPU.

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/outline.hpp>
#include <raytrail/render/path_record.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace raytrail::components;
using raytrail::raytracing::measure_outline;
using raytrail::raytracing::outline_area;
using raytrail::raytracing::PathRecord;
using raytrail::raytracing::ShadowSample;
using raytrail::raytracing::TriangleBVH;
using raytrail::systems::RaytracerSystem;
using Type = Shape3DComponent::Type;

namespace {

	int s_failures = 0;

	void check(bool ok, const std::string& what) {
		if (!ok) {
			std::printf("[hard_shadows] FAILED: %s\n", what.c_str());
			s_failures++;
		}
	}

	constexpr float kGlow = 3.0f, kRoughness = 0.8f;

	struct Shape {
		Type type = Type::Cube;
		Vector3 position{}, rotation{}, scale{ 1.0f, 1.0f, 1.0f };
		Vector3 parent_scale{ 1.0f, 1.0f, 1.0f }; // its parent's: with a turn of its own, it skews the shape
	};

	// A lamp over a floor, in the dark.
	struct Scene {
		raytrail::Registry reg;
		RaytracerSystem tracer;
		Matrix lamp{};

		explicit Scene(const Shape& s, bool soft = false) {
			const auto add = [&](const Shape& shape, float emission) {
				auto parent = reg.create_entity(), e = reg.create_entity();
				TransformComponent p, t;
				p.position = shape.position;
				p.scale = shape.parent_scale;
				p.add_child(e.get_id());
				parent.add_component(p);
				t.rotation = shape.rotation;
				t.scale = shape.scale;
				t.parent = parent.get_id();
				e.add_component(t);
				e.add_component(Shape3DComponent{ shape.type, { 255, 255, 255 }, false });
				MaterialComponent m;
				m.albedo = { 255, 255, 255 };
				m.roughness = kRoughness;
				m.emission_power = emission;
				e.add_component(m);
				return e.get_id();
			};
			const auto id = add(s, kGlow);
			add({ Type::Plane, {}, {}, { 40.0f, 1.0f, 40.0f } }, 0.0f);
			raytrail::systems::transform_update(reg);
			lamp = reg.try_get_component<TransformComponent>(id)->model_matrix;
			raytrail::scene::Environment dark;
			dark.intensity = 0.0f;
			dark.ambient = 0.0f;
			raytrail::scene::set_environment(reg, dark);
			tracer.enable_soft_shadows = soft;
			tracer.enable_indirect = false;
			tracer.prepare_cpu_scene(reg);
		}

		// What a point of the floor shows to an eye a little over it.
		PathRecord look(const Vector3& at, int sample = 0) {
			const Vector3 eye = Vector3Add(at, { 0.03f, 0.1f, 0.05f });
			return tracer.inspect_ray({ eye, Vector3Subtract(at, eye) }, sample);
		}
		double light(const Vector3& at, int samples) {
			double sum = 0.0;
			for (int k = 0; k < samples; ++k) sum += look(at, k).radiance.x;
			return sum / samples;
		}
		// What its shadow ray counts the lamp with there: the irradiance, but for the
		// floor's slant and the lamp's own light.
		double counted(const Vector3& at) {
			const PathRecord r = look(at);
			double sum = 0.0;
			for (const ShadowSample& s : r.vertices.at(0).shadows) {
				const auto floor = raytrail::raytracing::make_shading({ 0.0f, 1.0f, 0.0f }, Vector3Normalize({ 0.03f, 0.1f, 0.05f }),
					{ 1.0f, 1.0f, 1.0f }, kRoughness, 0.0f);
				sum += s.radiance.x / (raytrail::raytracing::brdf_eval(floor, s.direction, floor.alpha).x * kGlow * s.direction.y);
			}
			return sum;
		}
	};

	// Triangles, their corners one after another.
	using Triangles = std::vector<Vector3>;

	// A surface closed on itself both ways, or from pole to pole: `at` gives its corners.
	template <typename At>
	Triangles surface(int rows, int columns, At&& at) {
		Triangles mesh;
		for (int i = 0; i < rows; ++i)
			for (int j = 0; j < columns; ++j)
				mesh.insert(mesh.end(), { at(i, j), at(i, j + 1), at(i + 1, j), at(i, j + 1), at(i + 1, j + 1), at(i + 1, j) });
		return mesh;
	}
	Triangles ball(int rows, int columns) {
		return surface(rows, columns, [&](int i, int j) {
			const float theta = PI * static_cast<float>(i) / static_cast<float>(rows), phi = 2.0f * PI * static_cast<float>(j) / static_cast<float>(columns);
			return Vector3{ std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
		});
	}
	Triangles ring(float thickness) {
		return surface(48, 12, [&](int i, int j) {
			const float around = 2.0f * PI * static_cast<float>(i) / 48.0f, across = 2.0f * PI * static_cast<float>(j) / 12.0f;
			const float r = 1.0f + thickness * std::cos(across);
			return Vector3{ r * std::cos(around), thickness * std::sin(across), r * std::sin(around) };
		});
	}
	Triangles box(const Vector3& half) {
		Triangles mesh;
		for (int axis = 0; axis < 3; ++axis) {
			for (const float side : { -1.0f, 1.0f }) {
				const auto corner = [&](float u, float v) {
					const float c[3] = { side, u, v };
					return Vector3{ half.x * c[(3 - axis) % 3], half.y * c[(4 - axis) % 3], half.z * c[(5 - axis) % 3] };
				};
				mesh.insert(mesh.end(), { corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, -1), corner(1, 1), corner(-1, 1) });
			}
		}
		return mesh;
	}

	// The irradiance of a surface at `from` that faces the middle of a convex mesh, which a
	// matrix takes to the world and which shines with a radiance of 1: each triangle's is a
	// sum over its sides, each by the angle it spans (Lambert's formula). The near side of
	// the mesh and its far one look the same, so half of them all.
	double facing(const Triangles& mesh, const Matrix& m, const Vector3& from) {
		const Vector3 n = Vector3Normalize(Vector3Subtract({ m.m12, m.m13, m.m14 }, from));
		double sum = 0.0;
		for (size_t i = 0; i < mesh.size(); i += 3) {
			Vector3 v[3];
			for (size_t k = 0; k < 3; ++k) v[k] = Vector3Normalize(Vector3Subtract(Vector3Transform(mesh[i + k], m), from));
			double one = 0.0;
			for (size_t k = 0; k < 3; ++k) {
				const Vector3 across = Vector3CrossProduct(v[k], v[(k + 1) % 3]);
				const double sine = Vector3Length(across);
				if (sine > 0.0) one += 0.5 * std::atan2(sine, static_cast<double>(Vector3DotProduct(v[k], v[(k + 1) % 3]))) * Vector3DotProduct(across, n) / sine;
			}
			sum += std::abs(one);
		}
		return 0.5 * sum;
	}

	TriangleBVH model_of(const Triangles& mesh) {
		std::vector<float> vertices;
		for (const Vector3& p : mesh) vertices.insert(vertices.end(), { p.x, p.y, p.z });
		::Mesh one{};
		one.vertexCount = static_cast<int>(mesh.size());
		one.triangleCount = one.vertexCount / 3;
		one.vertices = vertices.data();
		::Model model{};
		model.transform = MatrixIdentity();
		model.meshCount = 1;
		model.meshes = &one;
		TriangleBVH bvh;
		bvh.build_from_model(model);
		return bvh;
	}

}

int main() {
	std::printf("[hard_shadows] running...\n");

	const Vector3 over = { 0.0f, 3.0f, 0.0f }, turn = { 25.0f, 40.0f, 10.0f }, one = { 1.0f, 1.0f, 1.0f };
	const Triangles cube = box(one), round = ball(60, 120);
	const struct { const char* name; Shape shape; } lamps[] = {
		{ "a cube", { Type::Cube, over, {}, { 0.6f, 0.6f, 0.6f } } },
		{ "a cube, turned", { Type::Cube, over, turn, { 0.6f, 0.6f, 0.6f } } },
		{ "a thin panel", { Type::Cube, over, turn, { 0.8f, 0.004f, 0.8f } } },
		{ "a bar", { Type::Cube, over, { 0.0f, 20.0f, 80.0f }, { 0.02f, 0.9f, 0.02f } } },
		{ "a brick", { Type::Cube, over, turn, { 0.5f, 0.25f, 1.0f } } },
		{ "a cube, skewed by its parent", { Type::Cube, over, turn, { 0.6f, 0.6f, 0.6f }, { 0.6f, 1.4f, 1.1f } } },
		{ "a cube, mirrored", { Type::Cube, over, turn, { -0.6f, 0.4f, 0.6f }, { 1.2f, 1.0f, 0.7f } } },
		{ "a ball", { Type::Sphere, over, turn, { 0.6f, 0.6f, 0.6f } } },
		{ "an egg", { Type::Sphere, over, turn, { 0.8f, 0.25f, 0.5f } } },
		{ "an egg, skewed by its parent", { Type::Sphere, over, turn, { 0.8f, 0.4f, 0.6f }, { 0.5f, 1.4f, 1.0f } } },
	};
	// All over the floor, from under the lamp to a few times as far.
	std::vector<Vector3> places;
	for (int i = 0; i < 60; ++i) {
		const float r = 0.13f * static_cast<float>(i), a = 2.4f * static_cast<float>(i);
		places.push_back({ r * std::cos(a), 0.0f, r * std::sin(a) });
	}

	// --- How big it counts as ---
	for (const auto& lamp : lamps) {
		Scene s(lamp.shape);
		double counted = 0.0, exact = 0.0, most = 0.0, worst = 0.0;
		for (const Vector3& at : places) {
			const double c = s.counted(at), e = facing(lamp.shape.type == Type::Cube ? cube : round, s.lamp, at);
			counted += c;
			exact += e;
			most = std::max(most, e);
			worst = std::max(worst, std::abs(c - e));
		}
		std::printf("[hard_shadows] %-29s x%.3f what it lights, all over the floor; %.0f%% off at most\n", lamp.name, counted / exact, 100.0 * worst / most);
		check(std::abs(counted / exact - 1.0) < 0.05, std::string(lamp.name) + ": its light is by how big it looks");
		check(worst < 0.15 * most, std::string(lamp.name) + ": and so it is everywhere");
	}

	// --- The light it gives, with soft shadows and with hard ones ---
	for (const auto& lamp : { lamps[1], lamps[4], lamps[7] }) {
		Scene hard(lamp.shape), soft(lamp.shape, true);
		double h = 0.0, s = 0.0;
		bool still = true;
		for (const Vector3 at : { Vector3{ 0.5f, 0.0f, 0.3f }, Vector3{ -2.0f, 0.0f, 1.0f }, Vector3{ 1.0f, 0.0f, -4.0f } }) {
			const float first = hard.look(at).radiance.x;
			for (int k = 1; k < 20; ++k) still = still && hard.look(at, k).radiance.x == first;
			h += first;
			s += soft.light(at, 20000);
		}
		std::printf("[hard_shadows] %-29s lights the floor x%.3f as much as with soft shadows\n", lamp.name, h / s);
		check(std::abs(h / s - 1.0) < 0.06, std::string(lamp.name) + ": as much light with hard shadows as with soft ones");
		check(still, std::string(lamp.name) + ": and the same at each sample");
	}

	// --- Inside what glows: from the centre, there being nothing of it on the way ---
	for (const Type type : { Type::Cube, Type::Sphere }) {
		Scene s({ type, over, {}, { 30.0f, 30.0f, 30.0f } });
		int dark = 0;
		for (const Vector3& at : places) dark += s.look(at).radiance.x > 0.0f ? 0 : 1;
		check(dark == 0, std::string("inside a glowing ") + (type == Type::Cube ? "cube" : "ball") + ", " + std::to_string(dark) + " dark places");
	}

	// --- Models: their outlines, measured ---
	{
		const Vector4 c = measure_outline(model_of(cube)), b = measure_outline(model_of(ball(12, 24))), tiny = measure_outline(model_of(box({ 1e-3f, 1e-3f, 1e-3f })));
		std::printf("[hard_shadows] measured: a cube %.3f %.3f %.3f, a box by %.2f; a ball %.3f %.3f %.3f, by %.2f\n", c.x, c.y, c.z, c.w, b.x, b.y, b.z, b.w);
		const auto near = [](float a, float b) { return std::abs(a - b) < 0.04f; };
		check(near(c.x, 4.0f / PI) && near(c.y, 4.0f / PI) && near(c.z, 4.0f / PI) && near(c.w, 1.0f), "a cube of triangles: a cube's outlines");
		check(near(b.x, 1.0f) && near(b.y, 1.0f) && near(b.z, 1.0f) && near(b.w, 0.0f), "a ball of triangles: a ball's outlines");
		check(near(1e6f * tiny.x, 4.0f / PI) && near(tiny.w, 1.0f), "a model in tiny units");
		check(measure_outline(TriangleBVH{}).x == 0.0f, "a model with nothing in it");
		// Of others, whichever way one looks, about what one sees.
		std::mt19937 rng{ 3 };
		std::normal_distribution<float> pick(0.0f, 1.0f);
		const struct { const char* name; TriangleBVH model; } models[] = { { "a ring", model_of(ring(0.12f)) }, { "a panel", model_of(box({ 1.0f, 0.02f, 0.6f })) }, { "a bar", model_of(box({ 0.03f, 1.0f, 0.03f })) } };
		for (const auto& m : models) {
			const Vector4 a = measure_outline(m.model);
			double told = 0.0, seen = 0.0, most = 0.0, worst = 0.0;
			for (int k = 0; k < 60; ++k) {
				const Vector3 dir = Vector3Normalize({ pick(rng), pick(rng), pick(rng) });
				const float x = a.x * std::abs(dir.x), y = a.y * std::abs(dir.y), z = a.z * std::abs(dir.z);
				const double t = std::sqrt(Lerp(x * x + y * y + z * z, (x + y + z) * (x + y + z), a.w)), e = outline_area(m.model, dir) / PI;
				told += t;
				seen += e;
				most = std::max(most, e);
				worst = std::max(worst, std::abs(t - e));
			}
			std::printf("[hard_shadows] %-29s x%.3f as large as it looks, from all around; %.0f%% off at most\n", m.name, told / seen, 100.0 * worst / most);
			check(std::abs(told / seen - 1.0) < 0.12 && worst < 0.25 * most, std::string(m.name) + ": about as large as it looks");
		}
	}

	if (s_failures == 0) {
		std::printf("[hard_shadows] all checks passed\n");
		return 0;
	}
	std::printf("[hard_shadows] %d check(s) FAILED\n", s_failures);
	return 1;
}
