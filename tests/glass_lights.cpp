// Headless tests for the light that comes through glass from what a ray can also hit:
// what glows, and the sky's map. A shadow ray crosses glass in a straight line, tinted,
// and a bounce crosses it too, refracted: both find that light, which must count once.
// Behind a flat pane, where both go the same way, every technique must find what the
// bounces alone do, whatever glows and with hard shadows; and so must they for the light
// that glass reflects, which no shadow ray can bring. Curved glass bends the bounces and
// not the shadow rays, which are the ones that count: a ball's shadow is light all over,
// and shows the bright spot it focuses only without them. No window, no GPU (raster_check
// compares its tracer with this one).

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/path_record.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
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
			std::printf("[glass_lights] FAILED: %s\n", what.c_str());
			s_failures++;
		}
	}

	constexpr float kGlow = 3.0f;

	struct Shape {
		Type type = Type::Plane;
		Vector3 position{}, rotation{}, scale{ 1.0f, 1.0f, 1.0f };
		enum Is { Matte, Glossy, Glass, Tinted, Lamp } is = Matte;
	};

	// Shapes in the dark, or under a sky's map, and a ray that looks at them.
	struct Scene {
		raytrail::Registry reg;
		RaytracerSystem tracer;
		raytrail::raytracing::Ray ray{};

		Scene(const std::vector<Shape>& shapes, const Vector3& eye, const Vector3& at, const std::string& sky = {}) {
			for (const Shape& s : shapes) {
				auto e = reg.create_entity();
				TransformComponent t;
				t.position = s.position;
				t.rotation = s.rotation;
				t.scale = s.scale;
				e.add_component(t);
				const raytrail::Color color = s.is == Shape::Tinted ? raytrail::Color{ 160, 200, 255 }
					: s.is == Shape::Matte || s.is == Shape::Glossy ? raytrail::Color{ 200, 200, 200 } : raytrail::Color{ 255, 255, 255 };
				e.add_component(Shape3DComponent{ s.type, color, false });
				MaterialComponent m;
				m.albedo = color;
				m.roughness = s.is == Shape::Matte ? 0.8f : s.is == Shape::Glossy ? 0.35f : 0.0f;
				m.emission_power = s.is == Shape::Lamp ? kGlow : 0.0f;
				m.transmission = s.is == Shape::Glass || s.is == Shape::Tinted ? 1.0f : 0.0f;
				e.add_component(m);
			}
			raytrail::systems::transform_update(reg);
			raytrail::scene::Environment env;
			env.map = sky;
			env.intensity = sky.empty() ? 0.0f : 1.0f;
			env.ambient = 0.0f;
			raytrail::scene::set_environment(reg, env);
			tracer.max_bounces = 8;
			tracer.firefly_clamp = 0.0f;
			tracer.prepare_cpu_scene(reg);
			ray = { eye, Vector3Subtract(at, eye) };
		}
	};

	// A mean of samples, and its standard error.
	struct Mean {
		double value = 0.0, error = 0.0;
	};
	Mean light(Scene& s, int n) {
		double sum = 0.0, squares = 0.0;
		for (int k = 0; k < n; ++k) {
			const double x = s.tracer.inspect_ray(s.ray, k).radiance.x;
			sum += x;
			squares += x * x;
		}
		Mean m;
		m.value = sum / n;
		m.error = std::sqrt(std::max(0.0, squares / n - m.value * m.value) / n);
		return m;
	}

	// A dark blue sky with a wide sun (a map, which is sampled as a light), high in the sky.
	std::string write_sky() {
		const std::string path = "glass_lights_sky.hdr";
		constexpr int W = 64, H = 32;
		std::ofstream f(path, std::ios::binary);
		f << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << H << " +X " << W << "\n";
		for (int y = 0; y < H; ++y) {
			for (int x = 0; x < W; ++x) {
				const bool sun = y >= 3 && y < 11 && x >= 18 && x < 30;
				const unsigned char rgbe[4] = { 128, 128, 128, static_cast<unsigned char>(sun ? 131 : 126) }; // 4, or an eighth
				f.write(reinterpret_cast<const char*>(rgbe), 4);
			}
		}
		return path;
	}

}

int main() {
	std::printf("[glass_lights] running...\n");
	const std::string sky = write_sky();

	// On a small plate, or the light it sends back would come again off the glass over it.
	const Shape plate{ Type::Plane, {}, {}, { 0.05f, 1.0f, 0.05f } }, glossy{ Type::Plane, {}, {}, { 0.05f, 1.0f, 0.05f }, Shape::Glossy };
	const Shape panel{ Type::Plane, { 0.3f, 2.0f, 0.5f }, {}, { 1.6f, 1.0f, 1.2f }, Shape::Lamp };
	const Shape cube{ Type::Cube, { 0.2f, 2.4f, 0.3f }, { 20.0f, 30.0f, 0.0f }, { 0.8f, 0.8f, 0.8f }, Shape::Lamp };
	const Shape ball{ Type::Sphere, { 0.2f, 2.4f, 0.3f }, {}, { 1.0f, 1.0f, 1.0f }, Shape::Lamp };
	const Shape pane{ Type::Cube, { 0.0f, 0.8f, 0.0f }, {}, { 3.0f, 0.01f, 3.0f }, Shape::Glass };
	const Shape slanted{ Type::Cube, { 0.0f, 0.8f, 0.0f }, { 0.0f, 0.0f, 20.0f }, { 3.0f, 0.01f, 3.0f }, Shape::Glass };
	const Shape tinted{ Type::Cube, { 0.0f, 0.8f, 0.0f }, {}, { 3.0f, 0.04f, 3.0f }, Shape::Tinted };
	// A lamp behind a lid, whose light comes only off a wall of glass beside it.
	const Shape strip{ Type::Plane, { 0.0f, 1.0f, 0.0f }, {}, { 0.15f, 1.0f, 3.0f }, Shape::Lamp };
	const Shape lid{ Type::Plane, { 0.0f, 0.5f, 0.0f }, {}, { 0.08f, 1.0f, 6.0f } };
	const Shape wall{ Type::Cube, { 0.16f, 0.5f, 0.0f }, {}, { 0.01f, 0.499f, 6.0f }, Shape::Glass };

	const Vector3 eye{ 0.3f, 0.4f, 0.2f }, here{};
	const struct { const char* name; std::vector<Shape> shapes; const char* sky; Vector3 eye, at; double hard = 0.15; /* how near hard shadows must be: 0, not tried */ } scenes[] = {
		{ "a panel behind a pane of glass", { panel, plate, pane }, "", eye, here },
		{ "a cube behind it", { cube, plate, pane }, "", eye, here },
		{ "a ball behind it", { ball, plate, pane }, "", eye, here },
		{ "a panel behind a slanted pane", { panel, plate, slanted }, "", eye, here },
		{ "a panel behind a tinted one", { panel, plate, tinted }, "", eye, here },
		{ "a panel behind a pane, over a glossy plate", { panel, glossy, pane }, "", { -0.1f, 0.6f, -0.15f }, here, 0.0 },
		{ "the sun of a sky's map, through a pane", { plate, pane }, sky.c_str(), eye, here },
		{ "a panel that only glass reflects", { strip, plate, lid, wall }, "", { -0.3f, 0.4f, 0.2f }, here },
		{ "a panel seen through a pane", { panel, pane }, "", { 0.3f, 0.1f, 0.4f }, { 0.35f, 2.0f, 0.5f } },
	};
	using Set = void (*)(RaytracerSystem&);
	const struct { const char* name; Set set; bool soft = true; } ways[] = {
		{ "with every technique", [](RaytracerSystem&) {} },
		{ "without multiple importance sampling", [](RaytracerSystem& t) { t.techniques.mis = false; } },
		{ "with uniform bounces", [](RaytracerSystem& t) { t.techniques.cosine = false; } },
		{ "with hard shadows", [](RaytracerSystem& t) { t.enable_soft_shadows = false; }, false },
	};
	for (const auto& at : scenes) {
		Scene alone(at.shapes, at.eye, at.at, at.sky);
		alone.tracer.techniques.nee = false;
		const Mean bounces = light(alone, 24000);
		std::printf("[glass_lights] %-43s %.4f +- %.4f by the bounces alone;", at.name, bounces.value, bounces.error);
		check(bounces.error < 0.05 * bounces.value, std::string(at.name) + ": the bounces alone find it");
		for (const auto& way : ways) {
			if (!way.soft && at.hard == 0.0) continue; // (one ray can't stand for a highlight)
			Scene s(at.shapes, at.eye, at.at, at.sky);
			way.set(s.tracer);
			const Mean m = light(s, 6000);
			std::printf(" %.4f +- %.4f", m.value, m.error);
			char text[96];
			std::snprintf(text, sizeof text, ", %s: %.4f, not %.4f", way.name, m.value, bounces.value);
			// (A hard shadow's ray stands for all that glows, as seen from its centre.)
			check(std::abs(m.value - bounces.value) <= 4.0 * std::hypot(m.error, bounces.error) + (way.soft ? 0.01 : at.hard) * bounces.value, std::string(at.name) + text);
		}
		std::printf("\n");
	}

	// Along the paths themselves: of a lamp that a bounce comes to through a pane, the shadow
	// ray has taken all or, with multiple importance sampling, a share; of what glass
	// reflects, nothing.
	for (const bool mis : { false, true }) {
		int through = 0, reflected = 0;
		bool right = true;
		for (const auto& shapes : { std::vector<Shape>{ panel, plate, pane }, std::vector<Shape>{ strip, plate, lid, wall } }) {
			Scene s(shapes, { -0.3f, 0.4f, 0.2f }, here);
			s.tracer.techniques.mis = mis;
			for (int k = 0; k < 3000; ++k) {
				const PathRecord path = s.tracer.inspect_ray(s.ray, k);
				const auto& v = path.vertices;
				if (v.size() < 3 || v[0].hit != PathVertex::Hit::Surface || v.back().hit != PathVertex::Hit::Emitter) continue;
				bool straight = true;
				for (size_t i = 1; i + 1 < v.size(); ++i) straight = straight && v[i].next == PathVertex::Next::Refract;
				++(straight ? through : reflected);
				right = right && (!straight ? v.back().counted && v.back().mis == 1.0f : mis ? v.back().mis > 0.0f && v.back().mis < 1.0f : !v.back().counted);
			}
		}
		std::printf("[glass_lights] %d paths come to a lamp through glass, and %d off it\n", through, reflected);
		check(right && through > 500 && reflected > 50, std::string("each counts what no shadow ray took, ") + (mis ? "with" : "without") + " multiple importance sampling");
	}

	// Under a ball of glass, where it focuses a small lamp far over it.
	{
		const Shape bulb{ Type::Sphere, { 0.0f, 8.0f, 0.0f }, {}, { 0.8f, 0.8f, 0.8f }, Shape::Lamp }, lens{ Type::Sphere, { 0.0f, 1.0f, 0.0f }, {}, { 0.5f, 0.5f, 0.5f }, Shape::Glass };
		const Vector3 low{ 0.9f, 0.2f, 0.0f }; // an eye that looks from under the ball
		const auto lit = [&](bool ball_there, bool nee, int n) {
			std::vector<Shape> shapes{ bulb, plate };
			if (ball_there) shapes.push_back(lens);
			Scene s(shapes, low, here);
			s.tracer.techniques.nee = nee;
			return light(s, n);
		};
		const Mean open = lit(false, true, 6000), shadow = lit(true, true, 6000), spot = lit(true, false, 40000);
		std::printf("[glass_lights] a lamp gives %.4f; under a ball of glass, %.4f +- %.4f, and %.4f +- %.4f by the bounces alone\n",
			open.value, shadow.value, shadow.error, spot.value, spot.error);
		check(shadow.value > 0.8 * open.value && shadow.value < 1.02 * open.value, "a ball of glass casts a light shadow, with no bright spot in it");
		check(spot.value - 4.0 * spot.error > 2.0 * open.value, "and focuses the lamp for the bounces alone");
	}

	std::error_code ignored;
	std::filesystem::remove(sky, ignored);
	if (s_failures == 0) {
		std::printf("[glass_lights] all checks passed\n");
		return 0;
	}
	std::printf("[glass_lights] %d check(s) FAILED\n", s_failures);
	return 1;
}
