// Headless tests for the sky's light as the rasterized views take it
// (render/sky_light.hpp): the gradient's irradiance against the integral it
// stands for, a uniform map's, a map's sun (found where it is, with its
// texels' light, and only when it is one), its light never in the harmonics
// (its texels and only them left out), the turn into a map's frame against the
// map's own lookup, and the demo's sky, Kloofendal 48d, whose sun is 48
// degrees up and holds half its light. No window, no GPU.

#include <raytrail/render/environment_map.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/render/sky_light.hpp>
#include <raytrail/scene/environment.hpp>

#include <raymath.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using raytrail::render::EnvironmentMap;
using raytrail::render::MapLight;
using raytrail::render::SkyIrradiance;

namespace {

	int s_failures = 0;
	constexpr double kPi = 3.14159265358979323846;

	void check(bool ok, const char* what) {
		if (!ok) {
			std::printf("[sky_light] FAILED: %s\n", what);
			s_failures++;
		}
	}

	bool within(const Vector3& a, const Vector3& b, float tolerance) {
		return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance && std::abs(a.z - b.z) <= tolerance;
	}

	float degrees_between(const Vector3& a, const Vector3& b) {
		return std::acos(std::clamp(Vector3DotProduct(Vector3Normalize(a), Vector3Normalize(b)), -1.0f, 1.0f)) * RAD2DEG;
	}

	// The directions the checks look from: up, down, round the horizon, and between.
	std::vector<Vector3> normals() {
		std::vector<Vector3> n = { { 0, 1, 0 }, { 0, -1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		for (const Vector3 d : { Vector3{ 1, 1, 0 }, Vector3{ -1, 2, 1 }, Vector3{ 0.3f, -1, -0.7f }, Vector3{ 2, 0.5f, -1 } })
			n.push_back(Vector3Normalize(d));
		return n;
	}

	// The irradiance over pi a radiance gives a normal, the long way: the
	// sphere in small patches, each patch's radiance times its cosine (clamped
	// at 0) times its solid angle.
	template <class Radiance>
	Vector3 integrate(const Radiance& radiance, const Vector3& n, int rows = 256) {
		const int cols = rows * 2;
		double e[3] = { 0.0, 0.0, 0.0 };
		for (int y = 0; y < rows; ++y) {
			const double polar = (y + 0.5) * kPi / rows;
			const double area = (2.0 * kPi / cols) * (kPi / rows) * std::sin(polar);
			for (int x = 0; x < cols; ++x) {
				const double azimuth = (x + 0.5) * 2.0 * kPi / cols;
				const Vector3 d = { static_cast<float>(std::sin(polar) * std::sin(azimuth)), static_cast<float>(std::cos(polar)),
					static_cast<float>(-std::sin(polar) * std::cos(azimuth)) };
				const double c = Vector3DotProduct(d, n);
				if (c <= 0.0) continue;
				const Vector3 l = radiance(d);
				e[0] += l.x * c * area;
				e[1] += l.y * c * area;
				e[2] += l.z * c * area;
			}
		}
		return { static_cast<float>(e[0] / kPi), static_cast<float>(e[1] / kPi), static_cast<float>(e[2] / kPi) };
	}

	// A map whose every texel is `at(direction of its centre)`.
	std::shared_ptr<EnvironmentMap> make_map(int w, int h, Vector3 (*at)(const Vector3&)) {
		std::vector<Vector3> texels(static_cast<size_t>(w) * h);
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
				texels[static_cast<size_t>(y) * w + x] = at(EnvironmentMap::direction((x + 0.5f) / w, (y + 0.5f) / h, 0.0f));
		return raytrail::render::make_environment_map(w, h, std::move(texels));
	}

	Vector3 blue_sky(const Vector3& d) {
		const float t = 0.5f + 0.5f * d.y;
		return { 0.3f * t + 0.2f, 0.5f * t + 0.2f, 0.9f * t + 0.1f };
	}

	// The solid angle a texel of row y covers in a W x H map.
	double texel_area(int w, int h, int y) {
		return (2.0 * kPi / w) * (kPi / h) * std::sin((y + 0.5) * kPi / h);
	}

} // namespace

int main() {
	std::printf("[sky_light] running...\n");

	// ---- The turn into a map's frame: what EnvironmentMap's own lookup does ----
	for (const float rotation : { 0.0f, 37.0f, -120.0f, 255.0f, 400.0f }) {
		for (const Vector3& d : normals()) {
			const Vector2 uv = EnvironmentMap::uv(d, rotation);
			const Vector3 expected = EnvironmentMap::direction(uv.x, uv.y, 0.0f);
			check(within(raytrail::render::to_map_frame(d, rotation), expected, 1e-5f),
				"to_map_frame finds the direction the map's lookup reads");
			check(within(raytrail::render::from_map_frame(raytrail::render::to_map_frame(d, rotation), rotation), d, 1e-5f),
				"from_map_frame turns it back");
		}
	}

	// ---- The gradient: exactly the integral, its intensity in ----
	{
		raytrail::scene::Environment env;
		env.horizon = { 1.0f, 0.9f, 0.7f };
		env.zenith = { 0.2f, 0.4f, 1.0f };
		env.intensity = 1.5f;
		const SkyIrradiance g = raytrail::render::gradient_irradiance(env.horizon, env.zenith, env.intensity);
		bool matches = true;
		for (const Vector3& n : normals()) {
			const Vector3 brute = integrate([&](const Vector3& d) { return raytrail::scene::sky_radiance(env, d); }, n);
			matches = matches && within(g.at(n), brute, 2e-3f);
		}
		check(matches, "the gradient's harmonics give its irradiance from every side");
		// Straight up: the horizon and five sixths of the way to the zenith.
		const Vector3 up = g.at({ 0, 1, 0 });
		check(within(up, Vector3Scale(Vector3Lerp(env.horizon, env.zenith, 5.0f / 6.0f), env.intensity), 1e-4f),
			"straight up, the gradient gives h + 5/6 (z - h)");
		// A uniform sky's: its radiance, all around.
		const SkyIrradiance flat = raytrail::render::gradient_irradiance({ 0.4f, 0.5f, 0.6f }, { 0.4f, 0.5f, 0.6f }, 1.0f);
		check(within(flat.at({ 0.6f, -0.8f, 0.0f }), { 0.4f, 0.5f, 0.6f }, 1e-5f), "a uniform sky gives its radiance from any side");
	}

	// ---- A uniform map: no sun, its radiance from every side ----
	{
		const auto map = make_map(64, 32, [](const Vector3&) { return Vector3{ 0.5f, 0.7f, 1.2f }; });
		const MapLight light = raytrail::render::map_light(*map);
		check(!light.sun.found, "a uniform map has no sun");
		bool all_sides = true;
		for (const Vector3& n : normals()) all_sides = all_sides && within(light.sky.at(n), { 0.5f, 0.7f, 1.2f }, 2e-3f);
		check(all_sides, "a uniform map gives its radiance from every side");
	}

	// ---- A blue sky with a small sun ----
	{
		const int w = 256, h = 128;
		const auto base = make_map(w, h, blue_sky);
		std::vector<Vector3> texels = base->texels;
		const Vector3 sun_radiance = { 20000.0f, 19000.0f, 17000.0f };
		const int sx = 170, sy = 40; // a 2x2 block, 33.75 degrees up
		double sun_light[3] = { 0.0, 0.0, 0.0 }, sun_dc[3] = { 0.0, 0.0, 0.0 };
		Vector3 sun_dir = { 0, 0, 0 };
		for (int y = sy; y < sy + 2; ++y) {
			for (int x = sx; x < sx + 2; ++x) {
				texels[static_cast<size_t>(y) * w + x] = sun_radiance;
				const double a = texel_area(w, h, y);
				sun_light[0] += sun_radiance.x * a;
				sun_light[1] += sun_radiance.y * a;
				sun_light[2] += sun_radiance.z * a;
				sun_dc[0] += sun_radiance.x * 0.282095 * a;
				sun_dc[1] += sun_radiance.y * 0.282095 * a;
				sun_dc[2] += sun_radiance.z * 0.282095 * a;
				sun_dir = Vector3Add(sun_dir, Vector3Scale(EnvironmentMap::direction((x + 0.5f) / w, (y + 0.5f) / h, 0.0f),
					static_cast<float>(a)));
			}
		}
		const auto map = raytrail::render::make_environment_map(w, h, std::move(texels));
		const MapLight light = raytrail::render::map_light(*map);
		check(light.sun.found, "a small, bright patch holding most of the light is a sun");
		check(light.sun.texels == 4, "the sun is its four texels, none of the sky around");
		check(degrees_between(light.sun.direction, sun_dir) < 0.05f, "the sun is where its texels are");
		check(within(light.sun.irradiance, { static_cast<float>(sun_light[0]), static_cast<float>(sun_light[1]),
			static_cast<float>(sun_light[2]) }, 1e-3f * static_cast<float>(sun_light[0])), "its light is its texels' radiance times their solid angle");

		// Never in the harmonics: they are those of the same map with the sun's
		// texels black, to the last coefficient. So its light, there in full as
		// the sun, isn't there again in the sky's.
		{
			std::vector<Vector3> dark = map->texels;
			for (int y = sy; y < sy + 2; ++y)
				for (int x = sx; x < sx + 2; ++x) dark[static_cast<size_t>(y) * w + x] = { 0.0f, 0.0f, 0.0f };
			const MapLight without = raytrail::render::map_light(*raytrail::render::make_environment_map(w, h, std::move(dark)));
			bool same = !without.sun.found;
			for (int k = 0; k < 9; ++k) same = same && within(light.sky.coefficients[k], without.sky.coefficients[k], 1e-6f);
			check(same, "the sky's harmonics leave the sun's texels out, and only them");
			// The sun's texels would put more in the first harmonic than all the sky does.
			check(sun_dc[1] > 2.0 * without.sky.coefficients[0].y, "(the sun would outweigh the sky in them)");
		}
		// Without it, the sky is the blue sky's (but for the four texels it took).
		const MapLight plain = raytrail::render::map_light(*base);
		check(!plain.sun.found, "the blue sky alone has no sun");
		bool same_sky = true;
		for (const Vector3& n : normals()) same_sky = same_sky && within(light.sky.at(n), plain.sky.at(n), 2e-3f);
		check(same_sky, "without its sun, the sky's light is the blue sky's");
		// And the blue sky's harmonics hold its light: the integral, from every side.
		bool smooth = true;
		for (const Vector3& n : normals())
			smooth = smooth && within(plain.sky.at(n), integrate([](const Vector3& d) { return blue_sky(d); }, n), 5e-3f);
		check(smooth, "a smooth sky's harmonics give its irradiance from every side");

		// Turned with the sky, the sun stays on its texels: the map's lookup there finds them.
		bool on_it = true;
		for (const float rotation : { 0.0f, 64.0f, -30.0f, 255.0f }) {
			const Vector3 world = raytrail::render::from_map_frame(light.sun.direction, rotation);
			on_it = on_it && map->radiance(world, rotation).x > 1000.0f;
		}
		check(on_it, "turned with the sky, the sun's direction looks at its texels");
	}

	// ---- A bright texel that isn't a sun: too little of the light ----
	{
		const int w = 256, h = 128;
		std::vector<Vector3> texels(static_cast<size_t>(w) * h, Vector3{ 1.0f, 1.0f, 1.0f });
		texels[static_cast<size_t>(64) * w + 10] = { 150.0f, 150.0f, 150.0f }; // past 100 times the sky, but under 1% of the light
		const auto map = raytrail::render::make_environment_map(w, h, std::move(texels));
		const MapLight light = raytrail::render::map_light(*map);
		check(!light.sun.found, "a bright texel with under a tenth of the light is no sun");
		// It stays in the sky's light: the first harmonic holds all the map's light.
		double dc = 0.0;
		for (int y = 0; y < h; ++y) dc += 0.282095 * texel_area(w, h, y) * w;
		dc += 0.282095 * texel_area(w, h, 64) * 149.0;
		check(std::abs(light.sky.coefficients[0].x - dc) < 1e-4 * dc, "and it stays in the sky's light");
	}

	// ---- The demo's sky: Kloofendal 48d's sun, where reading the file finds it ----
	{
		const auto map = raytrail::render::load_environment_map(RAYTRAIL_DEMO_SKY);
		check(map != nullptr, "the demo's sky reads");
		if (map) {
			const MapLight light = raytrail::render::map_light(*map);
			check(light.sun.found, "the demo's sky has a sun");
			const Vector3 d = light.sun.direction;
			const float up = std::asin(d.y) * RAD2DEG, round = std::atan2(d.x, -d.z) * RAD2DEG;
			std::printf("[sky_light] Kloofendal 48d's sun: %.2f deg up, %.2f deg round, %d texels, light (%.3f, %.3f, %.3f)\n",
				up, round, light.sun.texels, light.sun.irradiance.x, light.sun.irradiance.y, light.sun.irradiance.z);
			check(std::abs(up - 47.9f) < 0.5f && std::abs(round - 34.3f) < 0.5f, "it is 48 degrees up, 34 round (unturned)");
			// Half the map's light (luminance times solid angle: 8.72 in all).
			const float sun = raytrail::raytracing::luminance(light.sun.irradiance);
			check(sun > 4.0f && sun < 4.8f, "it holds about half the map's light");
			// The demo's scene turns it 64 degrees: 30 degrees round the other way,
			// where its Sun light shines from.
			const Vector3 world = raytrail::render::from_map_frame(d, 64.0f);
			check(std::abs(std::atan2(world.x, -world.z) * RAD2DEG + 29.7f) < 0.5f, "turned 64 degrees, it shines from where the demo's Sun light does");
		}
	}

	if (s_failures == 0) {
		std::printf("[sky_light] PASSED\n");
		return 0;
	}
	std::printf("[sky_light] %d check(s) FAILED\n", s_failures);
	return 1;
}
