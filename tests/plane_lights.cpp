// Headless tests for planes that glow, which are lights as a glowing cube or ball is:
// shadow rays aim at them (sample_plane in raytracer_system.cpp). What a panel gives a
// point under its centre has an exact answer, and one next to its edge too, so the CPU
// tracer's shadow rays are measured against them. Anywhere else a fine grid over the
// panel gives it: with the panel as it is, seen from behind, turned, mirrored, stretched,
// skewed by its parent and half under the floor, every way to estimate the image finds
// that light. Then what a path shows of it, a shadow ray that ends on the panel; that
// nothing breaks, nor shines too much, next to the panel or in its own plane; and that a
// glowing floor, which the bounces find anyway, is left to them. No window, no GPU
// (raytracer.comp has its own copy of those functions).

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
#include <initializer_list>
#include <string>

using namespace raytrail::components;
using raytrail::raytracing::PathRecord;
using raytrail::raytracing::PathVertex;
using raytrail::raytracing::ShadowSample;
using raytrail::systems::RaytracerSystem;

namespace {

	int s_failures = 0;

	void check(bool ok, const std::string& what) {
		if (!ok) {
			std::printf("[plane_lights] FAILED: %s\n", what.c_str());
			s_failures++;
		}
	}

	constexpr float kGlow = 3.0f; // the light of everything that glows here, white
	constexpr float kRoughness = 0.6f;
	const raytrail::Color kGrey{ 200, 200, 200 }, kWhite{ 255, 255, 255 };

	// A shape to put in a scene: grey, or white and glowing.
	struct Shape {
		Vector3 position{}, rotation{}, scale{ 1.0f, 1.0f, 1.0f };
		Shape3DComponent::Type type = Shape3DComponent::Plane;
		bool glows = true;
		Vector3 parent_scale{ 1.0f, 1.0f, 1.0f }; // its parent's: with a turn of its own, it skews the shape
	};

	raytrail::entity::entity_id add(raytrail::Registry& reg, const Shape& s) {
		auto parent = reg.create_entity(), e = reg.create_entity();
		TransformComponent p, t;
		p.scale = s.parent_scale;
		p.add_child(e.get_id());
		parent.add_component(p);
		t.position = s.position;
		t.rotation = s.rotation;
		t.scale = s.scale;
		t.parent = parent.get_id();
		e.add_component(t);
		const raytrail::Color color = s.glows ? kWhite : kGrey;
		e.add_component(Shape3DComponent{ s.type, color, false });
		MaterialComponent m;
		m.albedo = color;
		m.roughness = kRoughness;
		m.metallic = 0.0f;
		m.emission_power = s.glows ? kGlow : 0.0f;
		e.add_component(m);
		return e.get_id();
	}

	// A panel in the world: its centre and its half sides, not always square to each other.
	struct Panel {
		Vector3 center{}, side{}, other{};
		Vector3 quarter() const { return Vector3CrossProduct(side, other); } // normal to it, as long as a quarter's area
	};

	// A surface seen from `eye`, and the light it gets: a black sky, and only what glows.
	struct Scene {
		raytrail::Registry reg;
		RaytracerSystem tracer;
		Panel panel;
		raytrail::raytracing::Ray ray{};
		raytrail::raytracing::Shading shading{};
		Vector3 point{};

		// The first shape is the panel.
		Scene(std::initializer_list<Shape> shapes, const Vector3& at, const Vector3& normal, const Vector3& eye) : point(at) {
			raytrail::entity::entity_id first = raytrail::entity::null;
			for (const Shape& s : shapes) {
				const auto id = add(reg, s);
				if (first == raytrail::entity::null) first = id;
			}
			raytrail::systems::transform_update(reg);
			const Matrix m = reg.try_get_component<TransformComponent>(first)->model_matrix;
			panel = { { m.m12, m.m13, m.m14 }, { m.m0, m.m1, m.m2 }, { m.m8, m.m9, m.m10 } };
			raytrail::scene::Environment dark;
			dark.intensity = 0.0f;
			dark.ambient = 0.0f;
			raytrail::scene::set_environment(reg, dark);
			tracer.max_bounces = 4;
			tracer.prepare_cpu_scene(reg);
			ray = { eye, Vector3Subtract(at, eye) };
			shading = raytrail::raytracing::make_shading(normal, Vector3Normalize(Vector3Subtract(eye, at)),
				raytrail::raytracing::to_linear(kGrey), kRoughness, 0.0f);
		}
	};

	// A mean of samples, and its standard error; `noise`, one sample's spread.
	struct Mean {
		double value = 0.0, error = 0.0, noise = 0.0;
	};
	template <typename Sample>
	Mean mean_of(int n, Sample&& sample) {
		double sum = 0.0, squares = 0.0;
		for (int k = 0; k < n; ++k) {
			const double x = sample(k);
			sum += x;
			squares += x * x;
		}
		Mean m;
		m.value = sum / n;
		m.noise = std::sqrt(std::max(0.0, squares / n - m.value * m.value));
		m.error = m.noise / std::sqrt(static_cast<double>(n));
		return m;
	}

	// The light the surface sends back along the ray (grey and white: a channel is all of it).
	Mean light(Scene& s, int n) {
		return mean_of(n, [&](int k) { return static_cast<double>(s.tracer.inspect_ray(s.ray, k).radiance.x); });
	}

	// What its shadow rays alone bring: the irradiance (`cosine`: each direction by its
	// cosine), or the solid angle the light fills.
	Mean gathered(Scene& s, int n, bool cosine) {
		return mean_of(n, [&](int k) {
			double sum = 0.0;
			const PathRecord r = s.tracer.inspect_ray(s.ray, k); // (kept: GCC 11 wouldn't, in the loop's own line)
			for (const ShadowSample& sh : r.vertices.at(0).shadows) {
				const double f = raytrail::raytracing::brdf_eval(s.shading, sh.direction, s.shading.alpha).x;
				sum += sh.radiance.x / (f * kGlow * (cosine ? 1.0 : Vector3DotProduct(s.shading.n, sh.direction)));
			}
			return sum;
		});
	}

	// The same as light(), added up over a fine grid of the panel, with nothing in between.
	double expected(const Scene& s) {
		constexpr int N = 400;
		const Vector3 quarter = s.panel.quarter();
		double sum = 0.0;
		for (int i = 0; i < N; ++i) {
			for (int j = 0; j < N; ++j) {
				const Vector3 at = Vector3Add(s.panel.center, Vector3Add(Vector3Scale(s.panel.side, 2.0f * (i + 0.5f) / N - 1.0f),
					Vector3Scale(s.panel.other, 2.0f * (j + 0.5f) / N - 1.0f)));
				const Vector3 to = Vector3Subtract(at, s.point);
				const float d2 = Vector3DotProduct(to, to);
				const Vector3 l = Vector3Scale(to, 1.0f / std::sqrt(d2));
				const float cosine = Vector3DotProduct(s.shading.n, l);
				if (cosine <= 0.0f) continue;
				sum += raytrail::raytracing::brdf_eval(s.shading, l, s.shading.alpha).x * cosine * std::abs(Vector3DotProduct(quarter, l)) / d2;
			}
		}
		return kGlow * sum * 4.0 / (static_cast<double>(N) * N);
	}

	// A rectangle of half sides a and b, facing a point h under its centre: the irradiance
	// there for a radiance of 1, and the solid angle it fills.
	double panel_irradiance(double a, double b, double h) {
		const double p = std::hypot(a, h), q = std::hypot(b, h);
		return 2.0 * (a / p * std::atan(b / p) + b / q * std::atan(a / q));
	}
	double panel_solid_angle(double a, double b, double h) {
		return 4.0 * std::atan(a * b / (h * std::sqrt(a * a + b * b + h * h)));
	}
	// A wall 2b wide and c high, standing on the floor: the irradiance at a point of the
	// floor, d in front of the middle of its foot.
	double wall_irradiance(double b, double c, double d) {
		const double r = std::hypot(c, d);
		return std::atan(b / d) - d / r * std::atan(b / r);
	}

	// Within four standard errors, which must be small for that to mean anything.
	void check_near(const Mean& m, double exact, const std::string& what) {
		char text[96];
		std::snprintf(text, sizeof text, ": %.5f +- %.5f, not %.5f", m.value, m.error, exact);
		check(m.error < 0.02 * exact && std::abs(m.value - exact) <= 4.0 * m.error + 0.002 * exact, what + text);
	}

	bool finite(const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

	const Shape kFloor{ {}, {}, { 100.0f, 1.0f, 100.0f }, Shape3DComponent::Plane, false };
	const Vector3 kUp{ 0.0f, 1.0f, 0.0f }, kEye{ 0.3f, 0.4f, 0.2f }; // under the panels, looking at the floor

}

int main() {
	std::printf("[plane_lights] running...\n");

	// A panel over a point of the floor. By its shadow rays alone (without multiple
	// importance sampling the bounces leave it to them), its exact light, and the exact
	// part of the view it fills: their density is what it says it is.
	{
		const struct { const char* name; float a, b, h; } panels[] = {
			{ "a square panel", 1.0f, 1.0f, 2.0f }, { "a small one, far away", 0.2f, 0.2f, 6.0f },
			{ "a large one, close by", 4.0f, 3.0f, 0.8f }, { "a strip", 3.0f, 0.1f, 1.0f }, { "a strip the other way", 0.1f, 3.0f, 1.0f } };
		for (const auto& p : panels) {
			Scene s({ { { 0.0f, p.h, 0.0f }, {}, { p.a, 1.0f, p.b } }, kFloor }, {}, kUp, kEye);
			s.tracer.techniques.mis = false;
			const Mean lit = gathered(s, 8000, true), seen = gathered(s, 8000, false);
			const double exact = panel_irradiance(p.a, p.b, p.h), angle = panel_solid_angle(p.a, p.b, p.h);
			std::printf("[plane_lights] %s: irradiance %.5f +- %.5f (exactly %.5f), solid angle %.5f +- %.5f (%.5f)\n",
				p.name, lit.value, lit.error, exact, seen.value, seen.error, angle);
			check_near(lit, exact, std::string(p.name) + ", its light at a point under its centre");
			check_near(seen, angle, std::string(p.name) + ", the solid angle it fills there");
		}
	}

	// The panel anywhere, however its transform bends it: the light a surface sends back,
	// by every technique, is what a fine grid over the panel adds up to.
	const struct { const char* name; Shape panel; } poses[] = {
		{ "over the floor", { { 0.3f, 2.0f, 0.5f }, {}, { 1.0f, 1.0f, 0.6f } } },
		{ "seen from behind", { { 0.3f, 2.0f, 0.5f }, { 180.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.6f } } },
		{ "turned", { { -0.8f, 2.0f, 0.4f }, { 35.0f, 50.0f, -20.0f }, { 1.2f, 1.0f, 0.7f } } },
		{ "mirrored", { { -0.8f, 2.0f, 0.4f }, { 35.0f, 50.0f, -20.0f }, { -1.2f, 1.0f, 0.7f } } },
		{ "skewed by its parent", { { 0.5f, 1.0f, 0.4f }, { 20.0f, 40.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, Shape3DComponent::Plane, true, { 0.4f, 1.6f, 1.3f } } },
		{ "skewed and mirrored", { { 0.5f, 1.0f, 0.4f }, { 20.0f, 40.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, Shape3DComponent::Plane, true, { -0.4f, 1.6f, 1.3f } } },
		{ "half under the floor", { { 0.0f, 0.0f, -1.0f }, { 90.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } } },
	};
	using Set = void (*)(RaytracerSystem&);
	const struct { const char* name; int samples; Set set; } ways[] = {
		{ "with every technique", 6000, [](RaytracerSystem&) {} },
		{ "without multiple importance sampling", 6000, [](RaytracerSystem& t) { t.techniques.mis = false; } },
		{ "with uniform bounces", 6000, [](RaytracerSystem& t) { t.techniques.cosine = false; } },
		{ "without global illumination", 6000, [](RaytracerSystem& t) { t.enable_indirect = false; } },
		{ "by the bounces alone", 40000, [](RaytracerSystem& t) { t.techniques.nee = false; } },
	};
	for (const auto& pose : poses) {
		std::string line;
		double exact = 0.0;
		for (const auto& way : ways) {
			Scene s({ pose.panel, kFloor }, {}, kUp, kEye);
			if (exact == 0.0) exact = expected(s);
			way.set(s.tracer);
			const Mean m = light(s, way.samples);
			check_near(m, exact, std::string("a panel ") + pose.name + ", " + way.name);
			char text[48];
			std::snprintf(text, sizeof text, "  %.4f +- %.4f", m.value, m.error);
			line += text;
		}
		std::printf("[plane_lights] %-22s %.4f:%s\n", pose.name, exact, line.c_str());

		// What a path shows: one shadow ray, that ends on the panel (all over it) with
		// nothing in between.
		Scene s({ pose.panel, kFloor }, {}, kUp, kEye);
		const Vector3 quarter = s.panel.quarter(), normal = Vector3Normalize(quarter);
		int rays = 0, astray = 0, parts[4] = {};
		for (int k = 0; k < 400; ++k) {
			const PathRecord r = s.tracer.inspect_ray(s.ray, k);
			for (const ShadowSample& sh : r.vertices.at(0).shadows) {
				++rays;
				const Vector3 end = Vector3Subtract(Vector3Add(sh.origin, Vector3Scale(sh.direction, sh.length)), s.panel.center);
				// Where it ends, in half sides.
				const float x = Vector3DotProduct(Vector3CrossProduct(end, s.panel.other), quarter) / Vector3LengthSqr(quarter);
				const float z = Vector3DotProduct(Vector3CrossProduct(s.panel.side, end), quarter) / Vector3LengthSqr(quarter);
				const bool on_it = std::abs(Vector3DotProduct(end, normal)) < 1e-3f && std::abs(x) < 1.001f && std::abs(z) < 1.001f;
				if (sh.light != ShadowSample::Light::Emitter || sh.index != 0 || !on_it || sh.visibility.x != 1.0f || sh.range < sh.length) ++astray;
				++parts[(x > 0.0f ? 1 : 0) + (z > 0.0f ? 2 : 0)];
			}
		}
		check(rays > 100 && astray == 0, std::string("a panel ") + pose.name + ": every shadow ray ends on it");
		check(std::count_if(std::begin(parts), std::end(parts), [](int n) { return n > 10; }) >= 2, std::string("a panel ") + pose.name + ": and not always in the same place");
	}

	// Hard shadows aim at its centre: about the same light, always the same. Something
	// opaque in between: none.
	{
		const Shape panel{ { 0.0f, 2.0f, 0.0f } }, lid{ { 0.0f, 1.0f, 0.0f }, {}, { 2.0f, 1.0f, 2.0f }, Shape3DComponent::Plane, false };
		Scene s({ panel, kFloor }, {}, kUp, kEye), covered({ panel, kFloor, lid }, {}, kUp, kEye);
		s.tracer.enable_soft_shadows = false;
		const Mean hard = light(s, 200);
		const double exact = expected(s);
		std::printf("[plane_lights] hard shadows: %.4f, for %.4f\n", hard.value, exact);
		check(std::abs(hard.value - exact) < 0.15 * exact && hard.noise < 1e-3 * exact, "hard shadows: about the light of the panel, without noise");
		covered.tracer.enable_indirect = false;
		bool tried = true;
		for (int k = 0; k < 50; ++k) {
			const PathRecord r = covered.tracer.inspect_ray(covered.ray, k);
			tried = tried && r.vertices.at(0).shadows.size() == 1 && r.vertices[0].shadows[0].visibility.x == 0.0f && r.radiance.x == 0.0f;
		}
		check(tried, "a panel behind something opaque: its shadow ray is stopped, and brings no light");
	}

	// No noisier than a box as large and as thin as it, which shadow rays often miss.
	{
		const Vector3 at = { 0.0f, 1.0f, 0.0f };
		Scene panel({ { at }, kFloor }, {}, kUp, kEye);
		Scene box({ { at, {}, { 1.0f, 0.005f, 1.0f }, Shape3DComponent::Cube }, kFloor }, {}, kUp, kEye);
		const Mean p = light(panel, 4000), b = light(box, 4000);
		std::printf("[plane_lights] a panel %.4f, noise %.4f; a thin box %.4f, noise %.4f\n", p.value, p.noise, b.value, b.noise);
		check(p.noise < b.noise, "a panel is no noisier than a thin box");
	}

	// Next to a glowing wall, closer and closer, down to its own plane: no sample breaks,
	// none is over 8 times the panel's light through the BRDF (what the density allows),
	// and the light is the exact one while the point is off the wall.
	for (const float d : { 1.0f, 0.1f, 0.01f, 1e-3f, 1e-4f, 1e-5f, 0.0f, -1e-5f }) {
		const Shape wall{ { 0.0f, 1.0f, -d }, { 90.0f, 0.0f, 0.0f } };
		Scene s({ wall, kFloor }, {}, kUp, { 0.0f, 0.4f, d >= 0.0f ? 0.5f : -0.5f });
		bool sound = true;
		for (const bool mis : { true, false }) {
			s.tracer.techniques.mis = mis;
			for (int k = 0; k < 2000; ++k) {
				const PathRecord r = s.tracer.inspect_ray(s.ray, k);
				sound = sound && finite(r.radiance);
				for (const ShadowSample& sh : r.vertices.at(0).shadows) {
					const float most = 8.0f * kGlow * raytrail::raytracing::brdf_eval(s.shading, sh.direction, s.shading.alpha).x;
					sound = sound && finite(sh.radiance) && std::isfinite(sh.mis) && sh.radiance.x <= 1.001f * most;
				}
			}
		}
		check(sound, "next to a glowing wall, no sample breaks or shines too much (" + std::to_string(d) + ")");
		if (d >= 0.01f) check_near(gathered(s, 16000, true), wall_irradiance(1.0, 2.0, d), "next to a glowing wall (" + std::to_string(d) + "), its light");
	}

	// Over a glowing floor, which fills all a surface facing it sees: with multiple
	// importance sampling it's left to the bounces, with no shadow ray and in full;
	// without it, to the shadow rays. The same light, the exact one.
	{
		const Shape floor{ {}, {}, { 1000.0f, 1.0f, 1000.0f } }, plate{ { 0.0f, 1.0f, 0.0f }, {}, { 0.5f, 1.0f, 0.5f }, Shape3DComponent::Plane, false };
		const Vector3 under = { 0.0f, 1.0f, 0.0f }, down = { 0.0f, -1.0f, 0.0f }, eye = { 0.1f, 0.5f, 0.2f };
		Scene s({ floor, plate }, under, down, eye);
		bool left = true;
		for (int k = 0; k < 200; ++k) {
			const PathRecord r = s.tracer.inspect_ray(s.ray, k);
			left = left && r.vertices.at(0).shadows.empty();
			if (r.vertices.size() > 1) left = left && r.vertices[1].hit == PathVertex::Hit::Emitter && r.vertices[1].counted && r.vertices[1].mis == 1.0f;
		}
		check(left, "a floor that fills the view is left to the bounces, and counts in full");
		const Mean bounced = light(s, 20000);
		s.tracer.techniques.mis = false;
		const Mean lit = gathered(s, 16000, true), aimed = light(s, 16000);
		std::printf("[plane_lights] a glowing floor: %.4f +- %.4f by the bounces, %.4f +- %.4f by the shadow rays; irradiance %.4f +- %.4f (exactly %.4f)\n",
			bounced.value, bounced.error, aimed.value, aimed.error, lit.value, lit.error, panel_irradiance(1000.0, 1000.0, 1.0));
		check(std::abs(bounced.value - aimed.value) <= 4.0 * std::hypot(bounced.error, aimed.error) + 0.002 * aimed.value,
			"a glowing floor: the same light by the bounces and by the shadow rays");
		check_near(lit, panel_irradiance(1000.0, 1000.0, 1.0), "a glowing floor, by the shadow rays");
	}

	// A plane with no size: no light, and nothing breaks.
	for (const Vector3 scale : { Vector3{ 0.0f, 1.0f, 1.0f }, Vector3{ 1.0f, 1.0f, 0.0f }, Vector3{ 0.0f, 0.0f, 0.0f } }) {
		Scene s({ { { 0.0f, 2.0f, 0.0f }, {}, scale }, kFloor }, {}, kUp, kEye);
		bool dark = true;
		for (const bool mis : { true, false }) {
			s.tracer.techniques.mis = mis;
			for (int k = 0; k < 100; ++k) dark = dark && s.tracer.inspect_ray(s.ray, k).radiance.x == 0.0f;
		}
		check(dark, "a glowing plane with no size gives no light");
	}

	if (s_failures == 0) {
		std::printf("[plane_lights] all checks passed\n");
		return 0;
	}
	std::printf("[plane_lights] %d check(s) FAILED\n", s_failures);
	return 1;
}
