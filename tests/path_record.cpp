// Headless tests for the path inspector (RaytracerSystem::inspect_pixel): on a
// small scene traced by the CPU backend, checks that a recorded path adds up
// to its sample (the sum over its vertices of throughput x emitted light),
// that the sky, surfaces, light samples and shadow rays are where they should
// be, and that inspecting is deterministic. At a point (inspect_ray), that
// every sample of a ray reaches the same point and leaves it through its lobe
// (the cosine for a diffuse surface, around the mirror direction for a
// metal). The sky's HDR map: a .hdr read back as written, laid out as the
// shaders read it, and the sky and the ambient fill the CPU tracer finds under
// it. Then the editor's view of a path (editor/panels/path_view.hpp): the
// steps a path plays back in, the playback's clock, the projection that draws
// paths over the image (every sample's camera ray lands inside its pixel, the
// first samples spread over it) and its inverse, and what samples say about
// their mean. No window, no GPU.

#include "editor/panels/path_view.hpp"

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/environment_map.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/camera_system.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>
#include <set>
#include <utility>

using namespace raytrail::components;
using raytrail::raytracing::PathRecord;
using raytrail::raytracing::PathVertex;
using raytrail::raytracing::ShadowSample;

namespace {

	int s_failures = 0;

	void check(bool ok, const char* what) {
		if (!ok) {
			std::printf("[path_record] FAILED: %s\n", what);
			s_failures++;
		}
	}

	bool near(const Vector3& a, const Vector3& b) {
		const auto close = [](float x, float y) { return std::abs(x - y) <= 1e-4f * std::max(1.0f, std::abs(y)) + 1e-6f; };
		return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z);
	}

	bool nearf(float a, float b) { return std::abs(a - b) <= 1e-5f; }

	raytrail::entity::entity_id add_shape(raytrail::Registry& reg, Shape3DComponent::Type type, Vector3 position, Vector3 scale,
		raytrail::Color color, float roughness, float metallic, float emission = 0.0f) {
		auto e = reg.create_entity();
		TransformComponent t;
		t.position = position;
		t.scale = scale;
		e.add_component(t);
		Shape3DComponent shape;
		shape.type = type;
		shape.color = color;
		e.add_component(shape);
		MaterialComponent m;
		m.albedo = color;
		m.roughness = roughness;
		m.metallic = metallic;
		m.emission_power = emission;
		e.add_component(m);
		return e.get_id();
	}

	// Writes a Radiance .hdr image of `width` x `height` radiances (the top row
	// first), its pixels flat (not run-length encoded): 8-bit mantissas sharing
	// an exponent, so a channel comes back within 1/128 of its pixel's brightest.
	void write_hdr(const std::string& path, int width, int height, const std::vector<Vector3>& texels) {
		std::ofstream f(path, std::ios::binary);
		f << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << height << " +X " << width << "\n";
		for (const Vector3& c : texels) {
			unsigned char rgbe[4] = { 0, 0, 0, 0 };
			const float m = std::max({ c.x, c.y, c.z });
			if (m > 1e-32f) {
				int e = 0;
				const float scale = std::frexp(m, &e) * 256.0f / m;
				rgbe[0] = static_cast<unsigned char>(c.x * scale);
				rgbe[1] = static_cast<unsigned char>(c.y * scale);
				rgbe[2] = static_cast<unsigned char>(c.z * scale);
				rgbe[3] = static_cast<unsigned char>(e + 128);
			}
			f.write(reinterpret_cast<const char*>(rgbe), 4);
		}
	}

	// Within a relative tolerance (and a tiny absolute one, for zeros).
	bool close3(const Vector3& a, const Vector3& b, float rel) {
		const auto c = [rel](float x, float y) { return std::abs(x - y) <= rel * std::max(std::abs(x), std::abs(y)) + 1e-6f; };
		return c(a.x, b.x) && c(a.y, b.y) && c(a.z, b.z);
	}

	// The sum over the vertices of throughput x emitted.
	Vector3 recombined(const PathRecord& r) {
		Vector3 sum{};
		for (const PathVertex& v : r.vertices) {
			sum.x += v.throughput.x * v.emitted.x;
			sum.y += v.throughput.y * v.emitted.y;
			sum.z += v.throughput.z * v.emitted.z;
		}
		return sum;
	}

}

int main() {
	std::printf("[path_record] running...\n");

	// A local registry: the engine's own exists only after raytrail::init (a window).
	raytrail::Registry reg;

	const auto ground = add_shape(reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f },
		raytrail::Color{ 200, 200, 200 }, 1.0f, 0.0f);
	const auto ball = add_shape(reg, Shape3DComponent::Sphere, { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f },
		raytrail::Color{ 230, 180, 90 }, 0.3f, 1.0f);
	add_shape(reg, Shape3DComponent::Cube, { -2.5f, 0.5f, -1.0f }, { 0.5f, 0.5f, 0.5f }, raytrail::Color{ 255, 200, 120 }, 1.0f, 0.0f, 5.0f);
	{
		auto lamp = reg.create_entity();
		TransformComponent t;
		t.position = { 2.0f, 4.0f, 2.0f };
		lamp.add_component(t);
		LightComponent l;
		l.intensity = 10.0f;
		l.radius = 0.2f;
		lamp.add_component(l);

		auto sun = reg.create_entity();
		TransformComponent st;
		st.rotation = { 50.0f, 30.0f, 0.0f };
		sun.add_component(st);
		sun.add_component(DirectionalLightComponent{});
	}
	raytrail::systems::transform_update(reg);

	raytrail::systems::RaytracerSystem rt;
	rt.max_bounces = 5;
	rt.prepare_cpu_scene(reg);

	CameraComponent camera;
	camera.target = { 0.0f, 0.6f, 0.0f };
	camera.fov = 50.0f;
	TransformComponent eye;
	eye.position = { 0.0f, 2.0f, 6.0f };
	raytrail::systems::transform_update(reg);

	const int w = 64, h = 36;

	// Every recorded path adds up to its sample, and starts at the eye.
	int paths = 0, bounced = 0;
	for (int y = 0; y < h; y += 5) {
		for (int x = 0; x < w; x += 7) {
			for (int k = 0; k < 4; ++k) {
				const PathRecord r = rt.inspect_pixel(camera, eye, x, y, w, h, k);
				++paths;
				check(!r.empty(), "a path has at least one vertex");
				if (r.empty()) continue;
				check(near(recombined(r), r.radiance), "throughput x emitted over the vertices adds up to the sample");
				check(near(r.vertices[0].ray_origin, eye.position), "the path starts at the eye");
				check(near(r.vertices[0].throughput, { 1.0f, 1.0f, 1.0f }), "the camera ray carries a weight of 1");
				if (r.vertices.size() > 1) ++bounced;
			}
		}
	}
	check(bounced > paths / 4, "many paths bounce at least once");

	// The top row looks at the sky: one vertex, the sky's colour.
	{
		const PathRecord r = rt.inspect_pixel(camera, eye, w / 2, 0, w, h, 0);
		check(r.vertices.size() == 1 && r.vertices[0].hit == PathVertex::Hit::Sky, "the top row sees the sky");
		if (!r.empty()) check(near(r.vertices[0].emitted, r.radiance), "the sky's radiance is the sample");
	}

	// The bottom row lands on the ground, which samples the lamp (shadow ray toward it).
	{
		const PathRecord r = rt.inspect_pixel(camera, eye, w / 2, h - 1, w, h, 0);
		check(!r.empty() && r.vertices[0].hit == PathVertex::Hit::Surface && r.vertices[0].entity == ground,
			"the bottom row lands on the ground");
		bool lamp = false;
		if (!r.empty()) {
			for (const ShadowSample& sh : r.vertices[0].shadows) {
				if (sh.light != ShadowSample::Light::Point) continue;
				lamp = true;
				const Vector3 to_lamp = Vector3Normalize(Vector3Subtract({ 2.0f, 4.0f, 2.0f }, sh.origin));
				check(Vector3DotProduct(to_lamp, sh.direction) > 0.99f, "the lamp's shadow ray points at the lamp");
			}
		}
		check(lamp, "the ground samples the lamp");
	}

	// Switched off, the lamp and the sun light nothing: no shadow ray goes to them
	// (the glowing cube's still do), and the ground gets less light. Back on,
	// the same sample again.
	{
		const PathRecord on = rt.inspect_pixel(camera, eye, w / 2, h - 1, w, h, 0);
		auto set_lights = [&](bool enabled) {
			for (auto [e, l] : reg.view<LightComponent>()) { (void)e; l.enabled = enabled; }
			for (auto [e, dl] : reg.view<DirectionalLightComponent>()) { (void)e; dl.enabled = enabled; }
			rt.prepare_cpu_scene(reg);
		};
		set_lights(false);
		int to_lights = 0, to_emitters = 0;
		for (int y = 0; y < h; y += 5) {
			for (int x = 0; x < w; x += 7) {
				const PathRecord r = rt.inspect_pixel(camera, eye, x, y, w, h, 0);
				for (const PathVertex& v : r.vertices) {
					for (const ShadowSample& sh : v.shadows) {
						if (sh.light == ShadowSample::Light::Point || sh.light == ShadowSample::Light::Directional) ++to_lights;
						if (sh.light == ShadowSample::Light::Emitter) ++to_emitters;
					}
				}
			}
		}
		check(to_lights == 0, "no shadow ray goes to a light switched off");
		check(to_emitters > 0, "the emitters are still sampled");
		const PathRecord off = rt.inspect_pixel(camera, eye, w / 2, h - 1, w, h, 0);
		check(!off.empty() && !on.empty() && off.vertices[0].emitted.x + off.vertices[0].emitted.y + off.vertices[0].emitted.z
			< on.vertices[0].emitted.x + on.vertices[0].emitted.y + on.vertices[0].emitted.z, "the ground gets less light without them");
		set_lights(true);
		const PathRecord again = rt.inspect_pixel(camera, eye, w / 2, h - 1, w, h, 0);
		check(again.vertices.size() == on.vertices.size() && near(again.radiance, on.radiance), "back on, the same sample again");
	}

	// The middle of the image lands on the metal ball, which leaves specularly.
	{
		const PathRecord r = rt.inspect_pixel(camera, eye, w / 2, h / 2, w, h, 0);
		check(!r.empty() && r.vertices[0].entity == ball, "the centre lands on the ball");
		if (!r.empty() && r.vertices[0].next != PathVertex::Next::None)
			check(r.vertices[0].next == PathVertex::Next::Specular, "a metal leaves through its specular lobe");
	}

	// Inspecting is deterministic and changes nothing.
	{
		const PathRecord a = rt.inspect_pixel(camera, eye, 20, 25, w, h, 3);
		const PathRecord b = rt.inspect_pixel(camera, eye, 20, 25, w, h, 3);
		check(a.vertices.size() == b.vertices.size() && near(a.radiance, b.radiance), "the same sample traces the same path");
		const PathRecord c = rt.inspect_pixel(camera, eye, 20, 25, w, h, 4);
		check(!near(c.radiance, a.radiance) || c.vertices.size() != a.vertices.size() ||
			!near(c.vertices[0].ray_direction, a.vertices[0].ray_direction), "another sample takes another path");
	}

	// The accumulation's restarts are counted (the inspector re-traces on them).
	{
		const uint64_t before = rt.get_restart_count();
		rt.reset_accumulation();
		check(rt.get_restart_count() == before + 1, "restarting the accumulation is counted");
		rt.prepare_cpu_scene(reg);
		check(rt.get_restart_count() == before + 2, "and so is building the scene");
	}

	// ---- A point: the samples of one ray (inspect_ray) ----

	// Every sample of a ray reaches the same point and parts at its bounce;
	// a diffuse surface draws the bounces by the cosine, whose mean is 2/3.
	{
		const raytrail::raytracing::Ray to_ground = { eye.position, Vector3Subtract({ 1.5f, 0.0f, 2.0f }, eye.position) };
		const PathRecord first = rt.inspect_ray(to_ground, 0);
		check(!first.empty() && first.vertices[0].hit == PathVertex::Hit::Surface && first.vertices[0].entity == ground,
			"the ray lands on the ground");
		check(first.x == -1 && first.y == -1, "a ray's record names no pixel");
		if (!first.empty()) {
			const PathVertex& p = first.vertices[0];
			bool same_point = true, adds_up = true, above = true;
			int bounces = 0, diffuse = 0, early = 0;
			double cosines = 0.0;
			std::set<std::pair<long, long>> directions;
			for (int k = 0; k < 4000; ++k) {
				const PathRecord r = rt.inspect_ray(to_ground, k);
				if (r.empty()) { same_point = false; continue; }
				same_point = same_point && near(r.vertices[0].position, p.position) && r.vertices[0].entity == p.entity;
				adds_up = adds_up && near(recombined(r), r.radiance);
				if (r.vertices.size() < 2) continue;
				++bounces;
				const Vector3 d = r.vertices[1].ray_direction;
				const float c = Vector3DotProduct(d, p.normal);
				above = above && c > 0.0f;
				if (k < 64) {
					++early;
					directions.insert({ std::lround(d.x * 1e4f), std::lround(d.z * 1e4f) });
				}
				if (r.vertices[0].next == PathVertex::Next::Diffuse) {
					++diffuse;
					cosines += c;
				}
			}
			check(same_point, "every sample of a ray reaches the same point");
			check(adds_up, "a ray's paths add up to their samples too");
			check(above, "the bounces leave above the surface");
			check(early > 48 && static_cast<int>(directions.size()) == early, "each sample leaves in its own direction");
			check(diffuse > bounces * 9 / 10, "a rough white surface mostly bounces diffusely");
			const double mean_cos = diffuse > 0 ? cosines / diffuse : 0.0;
			check(std::abs(mean_cos - 2.0 / 3.0) < 0.02, "diffuse bounces follow the cosine (their mean cosine is 2/3)");
			std::printf("[path_record] mean cosine of %d diffuse bounces: %.4f (2/3 expected)\n", diffuse, mean_cos);
		}
		const PathRecord again = rt.inspect_ray(to_ground, 7), once = rt.inspect_ray(to_ground, 7);
		check(again.vertices.size() == once.vertices.size() && near(again.radiance, once.radiance), "a ray's sample k is always the same path");
	}

	// A metal bounces through its specular lobe, around the mirror direction.
	{
		const raytrail::raytracing::Ray to_ball = { eye.position, Vector3Subtract({ 0.0f, 1.0f, 0.0f }, eye.position) };
		const PathRecord first = rt.inspect_ray(to_ball, 0);
		check(!first.empty() && first.vertices[0].entity == ball, "the ray lands on the ball");
		if (!first.empty()) {
			const PathVertex& p = first.vertices[0];
			const Vector3 mirror = Vector3Reflect(p.ray_direction, p.normal);
			int bounces = 0, specular = 0;
			double alignment = 0.0;
			for (int k = 0; k < 500; ++k) {
				const PathRecord r = rt.inspect_ray(to_ball, k);
				if (r.vertices.size() < 2) continue;
				++bounces;
				if (r.vertices[0].next == PathVertex::Next::Specular) ++specular;
				alignment += Vector3DotProduct(r.vertices[1].ray_direction, mirror);
			}
			check(bounces > 400 && specular == bounces, "a metal bounces through its specular lobe");
			check(bounces > 0 && alignment / bounces > 0.9, "around the mirror direction");
		}
	}

	// ---- The editor's view of a path (path_view.hpp) ----

	// The playback's steps: the camera ray first, then the ray that reaches each
	// vertex, followed by that vertex's shadow rays when it sent any.
	{
		using Kind = editor::PathStep::Kind;
		int shadow_steps = 0;
		for (int y = 0; y < h; y += 5) {
			for (int x = 0; x < w; x += 7) {
				const PathRecord r = rt.inspect_pixel(camera, eye, x, y, w, h, 1);
				const std::vector<editor::PathStep> steps = editor::path_steps(r);
				size_t expected = r.vertices.size();
				for (const PathVertex& v : r.vertices) expected += v.shadows.empty() ? 0 : 1;
				check(steps.size() == expected, "a step per ray, and one per vertex that sent shadow rays");
				bool ordered = !steps.empty() && steps[0].kind == Kind::Ray && steps[0].vertex == 0;
				int vertex = -1;
				for (const editor::PathStep& s : steps) {
					if (s.kind == Kind::Ray) {
						ordered = ordered && s.vertex == vertex + 1;
						vertex = s.vertex;
					} else {
						ordered = ordered && s.vertex == vertex && !r.vertices[vertex].shadows.empty();
						++shadow_steps;
					}
				}
				check(ordered, "the steps go ray by ray, each vertex's shadow rays after the ray that reached it");
			}
		}
		check(shadow_steps > 0, "some steps are shadow rays");
		check(editor::path_steps(PathRecord{}).empty(), "an empty path has no steps");
	}

	// The playback's clock.
	{
		const int n = 5;
		editor::PathPlayback p;
		check(p.at_end(n) && !p.playing() && p.current(n) == n - 1 && p.reveal(n - 1, n) == 1.0f,
			"the playback starts on the whole path");
		p.play(n);
		check(p.playing() && p.current(n) == -1 && p.reveal(0, n) == 0.0f, "playing the whole path starts it over");
		p.update(0.3f, n); // speed 1: 0.3 s into the first step
		check(nearf(p.reveal(0, n), 0.3f / editor::PathPlayback::kGrow) && p.reveal(1, n) == 0.0f && p.current(n) == 0,
			"a step grows in during the first part of its time");
		p.update(0.4f, n);
		check(p.reveal(0, n) == 1.0f && p.reveal(1, n) == 0.0f && p.current(n) == 0, "then it stays a moment");
		p.speed = 2.0f;
		p.update(0.5f, n);
		check(p.current(n) == 1 && p.reveal(1, n) == 1.0f, "the speed is in steps per second");
		p.update(10.0f, n);
		check(!p.playing() && p.at_end(n), "a playback stops on the whole path");

		// By hand: whole steps, the camera ray at least.
		p.prev(n);
		check(nearf(p.position(n), 4.0f) && !p.at_end(n), "one step back from the whole path");
		p.first(n);
		check(nearf(p.position(n), 1.0f) && p.current(n) == 0, "the first step is the camera ray");
		p.prev(n);
		check(nearf(p.position(n), 1.0f), "nothing comes before the first step");
		p.next(n);
		p.next(n);
		check(nearf(p.position(n), 3.0f) && p.current(n) == 2, "one step on at a time");
		p.play(n);
		p.update(0.25f, n);
		check(p.playing() && p.current(n) == 3 && p.reveal(3, n) > 0.0f && p.reveal(3, n) < 1.0f,
			"playing goes on from where it stood");
		p.next(n);
		check(!p.playing() && nearf(p.position(n), 4.0f), "a step by hand pauses, and finishes the step coming in");
		p.update(1.0f, n);
		check(nearf(p.position(n), 4.0f), "paused, the clock stands still");

		// The path changes under it: the position holds, within the new path.
		check(p.at_end(3) && nearf(p.position(3), 3.0f) && p.reveal(2, 3) == 1.0f, "a shorter path shows whole");
		check(!p.at_end(9) && nearf(p.position(9), 4.0f), "a longer one shows as far as before");
		p.last();
		check(p.at_end(9) && p.reveal(8, 9) == 1.0f, "the whole path stays whole when the path grows");
		p.play(9);
		p.update(0.1f, 9);
		p.restart();
		check(p.playing() && p.current(9) == -1, "a restart plays on, from the start");

		// A timeline moving the playback: whole steps or not, nothing at 0.
		editor::PathPlayback seek;
		seek.seek(2.5f, n);
		check(!seek.playing() && !seek.at_end(n) && nearf(seek.position(n), 2.5f) && seek.current(n) == 2,
			"a seek shows that much of the path");
		seek.seek(0.0f, n);
		check(seek.current(n) == -1 && seek.reveal(0, n) == 0.0f, "a seek to 0 shows nothing yet");
		seek.seek(static_cast<float>(n), n);
		check(seek.at_end(n), "a seek to the end shows the whole path");

		editor::PathPlayback none;
		none.play(0);
		check(!none.playing() && none.current(0) == -1, "an empty path doesn't play");
		none.next(0);
		none.prev(0);
		none.first(0);
		check(none.position(0) == 0.0f && none.current(0) == -1, "nor steps");
	}

	// The projection that draws paths over the image is the tracer's camera run
	// backwards: every sample's camera ray lands inside its pixel.
	{
		const editor::PathProjector proj(camera, eye, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
		const auto landing = [&](const PathRecord& r) {
			const PathVertex& v = r.vertices[0];
			// Any point along a ray to the sky projects to the same place.
			return proj.screen(v.hit == PathVertex::Hit::Sky ? Vector3Add(v.ray_origin, v.ray_direction) : v.position);
		};
		int rays = 0, inside = 0;
		for (int y = 0; y < h; y += 3) {
			for (int x = 0; x < w; x += 4) {
				for (int k = 0; k < 8; ++k) {
					const PathRecord r = rt.inspect_pixel(camera, eye, x, y, w, h, k);
					if (r.empty()) continue;
					const Vector2 s = landing(r);
					const float tol = 2e-3f;
					++rays;
					if (s.x >= x - tol && s.x <= x + 1 + tol && s.y >= y - tol && s.y <= y + 1 + tol) ++inside;
				}
			}
		}
		check(rays > 0 && inside == rays, "every camera ray lands inside its pixel on the image");

		// A pixel's first samples spread over it (the image's anti-aliasing).
		const int px = w / 2, py = h - 3;
		std::set<std::pair<long, long>> spots;
		int quarters[4] = {};
		for (int k = 0; k < 16; ++k) {
			const PathRecord r = rt.inspect_pixel(camera, eye, px, py, w, h, k);
			if (r.empty()) continue;
			const Vector2 s = landing(r);
			const float fx = s.x - static_cast<float>(px), fy = s.y - static_cast<float>(py);
			spots.insert({ std::lround(fx * 1000.0f), std::lround(fy * 1000.0f) });
			quarters[(fx >= 0.5f ? 1 : 0) + (fy >= 0.5f ? 2 : 0)]++;
		}
		check(spots.size() == 16, "a pixel's first 16 samples aim at 16 different points of it");
		check(quarters[0] >= 2 && quarters[1] >= 2 && quarters[2] >= 2 && quarters[3] >= 2, "covering all four of its quarters");

		// And forwards, as a point is picked: the ray through a point of the
		// image lands on that point.
		bool round_trip = true;
		for (float sy = 0.25f; sy < static_cast<float>(h); sy += 4.7f) {
			for (float sx = 0.5f; sx < static_cast<float>(w); sx += 5.3f) {
				const Vector2 back = proj.screen(Vector3Add(proj.eye, proj.direction({ sx, sy })));
				round_trip = round_trip && std::abs(back.x - sx) < 1e-3f && std::abs(back.y - sy) < 1e-3f;
			}
		}
		check(round_trip, "the ray through a point of the image lands on that point");
	}

	// The image plane the Trail View draws the render camera with, and the cut at
	// the eye that keeps its rays in front of it.
	{
		const editor::PathProjector proj(camera, eye, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
		bool on_plane = true;
		for (const Vector2 s : { Vector2{ 0.0f, 0.0f }, Vector2{ static_cast<float>(w), 0.0f }, Vector2{ static_cast<float>(w), static_cast<float>(h) },
			Vector2{ 0.0f, static_cast<float>(h) }, Vector2{ 20.5f, 9.25f } }) {
			const Vector3 p = proj.plane_point(s, 2.5f);
			const Vector2 back = proj.screen(p);
			on_plane = on_plane && std::abs(back.x - s.x) < 1e-3f && std::abs(back.y - s.y) < 1e-3f && std::abs(proj.depth(p) - 2.5f) < 1e-4f;
		}
		check(on_plane, "the image plane's points show where they belong on the image, at the plane's depth");
		Vector3 a = Vector3Subtract(proj.eye, Vector3Scale(proj.fwd, 2.0f)), b = Vector3Add(proj.eye, Vector3Scale(proj.fwd, 3.0f));
		const Vector3 b0 = b;
		check(proj.clip(a, b) && std::abs(proj.depth(a) - editor::PathProjector::kNear) < 1e-4f && near(b, b0),
			"a segment through the eye is cut where it passes behind it");
		Vector3 c = Vector3Subtract(proj.eye, proj.fwd), d = Vector3Subtract(proj.eye, Vector3Scale(proj.fwd, 4.0f));
		check(!proj.clip(c, d), "a segment all behind the eye is dropped");
	}

	// What the inspector draws, in the world (build_path_overlay): as much of
	// a path as its playback shows, and a point's lobe.
	{
		using editor::PathOverlay;
		PathRecord r; // a path that bounces off two surfaces, the first sampling the lights
		for (int k = 0; k < 256 && (r.vertices.size() < 3 || r.vertices[0].shadows.empty()); ++k)
			r = rt.inspect_pixel(camera, eye, w / 2, h - 3, w, h, k);
		check(r.vertices.size() >= 3 && !r.vertices[0].shadows.empty(), "a path that bounces and samples the lights");
		if (r.vertices.size() >= 3) {
			const std::vector<editor::PathStep> steps = editor::path_steps(r);
			const int n = static_cast<int>(steps.size());
			editor::PathPlayback playback;
			editor::PathOverlayInput in;
			in.record = &r;
			in.steps = &steps;
			in.playback = &playback;
			in.eye = eye.position;

			size_t shadows = 0, surfaces = 0;
			for (const PathVertex& v : r.vertices) {
				shadows += v.shadows.size();
				if (v.hit != PathVertex::Hit::Sky) ++surfaces;
			}
			const PathOverlay whole = editor::build_path_overlay(in);
			check(whole.lines.size() == r.vertices.size() + shadows, "the whole path draws every ray and shadow ray");
			check(whole.markers.size() == surfaces && whole.markers[0].number == 1, "and numbers every vertex it lands on");
			check(near(whole.lines.back().a, r.vertices.back().ray_origin), "the path's rays come last, over its shadow rays");

			playback.first(n);
			const PathOverlay first = editor::build_path_overlay(in);
			check(first.lines.size() == 1 && near(first.lines[0].a, r.vertices[0].ray_origin) && first.markers.size() == 1
				&& first.markers[0].hot, "its first step: the camera ray alone, and its vertex in bold");
			check(first.vertices.size() == surfaces, "a view knows where the whole path lands, whatever the playback shows");
			size_t placed = 0;
			for (const ShadowSample& sh : r.vertices[0].shadows)
				if (sh.light == ShadowSample::Light::Point || sh.light == ShadowSample::Light::Emitter) ++placed;
			bool at_lamp = false;
			for (const Vector3& p : first.lights) at_lamp = at_lamp || Vector3Distance(p, { 2.0f, 4.0f, 2.0f }) < 0.6f;
			check(first.lights.size() == placed && at_lamp, "and where the lights its first vertex looks for are");

			// Halfway through the bounce to the second vertex: half of that ray.
			int bounce = 0;
			while (bounce < n && !(steps[bounce].kind == editor::PathStep::Kind::Ray && steps[bounce].vertex == 1)) ++bounce;
			while (playback.position(n) < static_cast<float>(bounce)) playback.next(n);
			playback.play(n);
			playback.update(0.5f * editor::PathPlayback::kGrow, n); // half grown: eased, that is half the length
			const PathOverlay half = editor::build_path_overlay(in);
			const PathVertex& v1 = r.vertices[1];
			check(!half.lines.empty() && near(half.lines.back().b, Vector3Lerp(v1.ray_origin, v1.position, 0.5f)),
				"a ray growing in shows the part of it grown so far");
			check(half.markers.size() == 1, "and the vertex it heads for isn't numbered until it arrives");
			check(half.focused && near(half.focus_from, v1.ray_origin) && near(half.focus_to, half.lines.back().b),
				"the ray growing in is the one a camera follows");
			check(!whole.focused, "nothing to follow once the whole path shows");

			// Every ray drawn says which ray it is, for the mouse to point at.
			size_t path_ids = 0, shadow_ids = 0;
			for (const PathOverlay::Line& l : whole.lines) {
				if (l.id.kind == editor::RayId::Kind::Path && l.id.sample == -1) ++path_ids;
				if (l.id.kind == editor::RayId::Kind::Shadow) ++shadow_ids;
			}
			check(path_ids == r.vertices.size() && shadow_ids == shadows, "every ray drawn says which ray of the path it is");

			// A selected ray is drawn again on top, with a glow under it; the
			// one under the mouse too (here a faint sample's, then opaque).
			std::vector<PathRecord> faint;
			for (int k = 0; k < 4; ++k) faint.push_back(rt.inspect_pixel(camera, eye, w / 2, h - 3, w, h, k));
			const editor::PathPlayback all;
			editor::PathOverlayInput sel = in;
			sel.playback = &all;
			sel.samples = &faint;
			sel.selected_ray = { editor::RayId::Kind::Path, -1, 1 };
			sel.hovered_ray = { editor::RayId::Kind::Path, 2, 0 };
			const PathOverlay lit = editor::build_path_overlay(sel);
			sel.selected_ray = sel.hovered_ray = {};
			const PathOverlay plain = editor::build_path_overlay(sel);
			check(lit.lines.size() == plain.lines.size() + 4, "the rays selected and under the mouse are drawn again");
			if (lit.lines.size() >= 4) {
				const PathOverlay::Line& glow = lit.lines[lit.lines.size() - 2];
				const PathOverlay::Line& ray = lit.lines.back();
				check(glow.halo && !ray.halo && ray.id == editor::RayId{ editor::RayId::Kind::Path, -1, 1 }
					&& near(ray.a, r.vertices[1].ray_origin) && near(ray.b, r.vertices[1].position) && ray.width > 2.0f,
					"the selected ray last, wider, over a glow");
				const PathOverlay::Line& hover = lit.lines[lit.lines.size() - 3];
				check(hover.id.sample == 2 && hover.id.vertex == 0 && hover.colour.a == 255, "a faint ray under the mouse shows opaque");
			}

			// A lesson's depth for the faint samples holds even at the playback's
			// end, which would otherwise show them whole.
			const auto faint_rays = [](const PathOverlay& o, int& deepest) {
				size_t count = 0;
				deepest = -1;
				for (const PathOverlay::Line& l : o.lines) {
					if (l.id.kind != editor::RayId::Kind::Path || l.id.sample < 0) continue;
					++count;
					deepest = std::max(deepest, l.id.vertex);
				}
				return count;
			};
			int deepest_all = -1, deepest_capped = -1;
			const size_t all_rays = faint_rays(plain, deepest_all);
			sel.sample_depth = 0;
			const size_t capped_rays = faint_rays(editor::build_path_overlay(sel), deepest_capped);
			sel.sample_depth = -1;
			check(deepest_all >= 1 && deepest_capped == 0 && capped_rays == faint.size() && capped_rays < all_rays,
				"a depth for the samples shows their camera rays alone, at the playback's end too");

			// A vertex selected: the rays that bring it light (its shadow rays and
			// its bounce ray) drawn again on top, and its dot with a glow ring.
			sel.selected_ray = { editor::RayId::Kind::Vertex, -1, 0 };
			const PathOverlay point_lit = editor::build_path_overlay(sel);
			const size_t brings = r.vertices[0].shadows.size() + (r.vertices.size() > 1 ? 1 : 0);
			check(point_lit.lines.size() == plain.lines.size() + 2 * brings, "a vertex selected: the rays that bring it light, again");
			bool bounce_lit = false, shadows_lit = true;
			for (size_t j = plain.lines.size(); j < point_lit.lines.size(); ++j) {
				const editor::RayId& id = point_lit.lines[j].id;
				if (id.kind == editor::RayId::Kind::Path) bounce_lit = bounce_lit || (id.vertex == 1 && id.sample == -1);
				else shadows_lit = shadows_lit && id.kind == editor::RayId::Kind::Shadow && id.vertex == 0;
			}
			check((r.vertices.size() < 2 || bounce_lit) && shadows_lit, "its shadow rays and the bounce ray that leaves it");
			check(!point_lit.markers.empty() && point_lit.markers[0].glow == 200 && point_lit.markers[0].hot
				&& (point_lit.markers.size() < 2 || point_lit.markers[1].glow == 0), "and its dot, bold, with a glow");
			sel.selected_ray = {};

			// What arrives at each vertex of the path, and what it sends back: its
			// own light (its lights' and the ambient fill) plus what its bounce ray
			// brings back, weighed by the bounce.
			bool arrives = true, sends = true;
			for (int i = 0; i + 1 < static_cast<int>(r.vertices.size()); ++i) {
				const editor::ArrivingLight a = editor::arriving_light(r, i);
				const PathVertex& v = r.vertices[static_cast<size_t>(i)];
				if (v.hit != PathVertex::Hit::Surface || v.roulette_stop) continue;
				Vector3 lights{};
				for (const ShadowSample& s : v.shadows) lights = Vector3Add(lights, s.radiance);
				arrives = arrives && near(Vector3Add(a.lights, a.ambient), v.emitted) && near(a.lights, lights);
				const float survival = v.survival > 0.0f ? v.survival : 1.0f;
				const Vector3 weighed = Vector3Scale(Vector3Multiply(v.weight, a.bounce_in), 1.0f / survival);
				sends = sends && near(a.bounce, weighed) && near(Vector3Add(v.emitted, a.bounce), a.sent_back);
			}
			check(arrives, "a surface's own light: its lights' and the ambient fill");
			check(sends, "it sends back its own light plus the bounce ray's, times the bounce weight");
			check(near(editor::arriving_light(r, 0).sent_back, editor::radiance_along(r, 0)), "all of it: the radiance along the ray that reached it");

			// What a ray brings back: the camera ray, the whole sample; a bounce,
			// what the vertices after it add; and the radiance along it, that
			// before the path's weight on it.
			check(near(editor::brought_back(r, 0), r.radiance), "the camera ray brings back the whole sample");
			check(near(Vector3Add(editor::brought_back(r, 1), Vector3Multiply(r.vertices[0].throughput, r.vertices[0].emitted)), r.radiance),
				"a bounce brings back what the vertices after it add");
			check(near(editor::radiance_along(r, 0), r.radiance), "the radiance along the camera ray is the sample (its weight is 1)");
			check(near(Vector3Multiply(editor::radiance_along(r, 1), r.vertices[1].throughput), editor::brought_back(r, 1)),
				"a ray brings back its radiance times its weight");
		}

		// Light by bounce: the image is the sum of its bounces, bounce k is the
		// light vertex k of the inspector's path adds, and "up to a bounce" is
		// the bounces before it too. Sample by sample, the same paths.
		{
			using raytrail::systems::DebugView;
			const float clamp_before = rt.firefly_clamp;
			rt.firefly_clamp = 0.0f; // the clamp isn't linear: sums of bounces wouldn't add up under it
			const auto added = [](const PathRecord& r, int k) {
				return k < static_cast<int>(r.vertices.size())
					? Vector3Multiply(r.vertices[static_cast<size_t>(k)].throughput, r.vertices[static_cast<size_t>(k)].emitted) : Vector3{};
			};
			bool sums = true, layers = true, up_to = true, fading = true, deep = false;
			for (int y = 2; y < h; y += 6) {
				for (int x = 3; x < w; x += 9) {
					for (int k = 0; k < 3; ++k) {
						rt.debug_view = DebugView::Image;
						const Vector3 image = rt.sample_pixel(camera, eye, x, y, w, h, k);
						const PathRecord rec = rt.inspect_pixel(camera, eye, x, y, w, h, k);
						deep = deep || rec.vertices.size() > 2;
						rt.debug_view = DebugView::LightByBounce;
						rt.light_bounce_only = true;
						Vector3 sum{};
						for (int b = 0; b <= rt.max_bounces; ++b) {
							rt.light_bounce = static_cast<float>(b);
							const Vector3 layer = rt.sample_pixel(camera, eye, x, y, w, h, k);
							sum = Vector3Add(sum, layer);
							layers = layers && near(layer, added(rec, b));
						}
						sums = sums && near(sum, image);
						rt.light_bounce_only = false;
						rt.light_bounce = 1.0f;
						up_to = up_to && near(rt.sample_pixel(camera, eye, x, y, w, h, k), Vector3Add(added(rec, 0), added(rec, 1)));
						// Between two whole bounces (the animation going from one to
						// the next), the next one fades in.
						rt.light_bounce = 1.25f;
						fading = fading && near(rt.sample_pixel(camera, eye, x, y, w, h, k),
							Vector3Add(Vector3Add(added(rec, 0), added(rec, 1)), Vector3Scale(added(rec, 2), 0.25f)));
						rt.light_bounce_only = true;
						fading = fading && near(rt.sample_pixel(camera, eye, x, y, w, h, k),
							Vector3Add(Vector3Scale(added(rec, 1), 0.75f), Vector3Scale(added(rec, 2), 0.25f)));
						rt.light_bounce_only = false;
						rt.light_bounce = 1.0f;
					}
				}
			}
			rt.debug_view = DebugView::Image;
			rt.light_bounce = 1.0f;
			rt.firefly_clamp = clamp_before;
			check(deep, "some of those paths bounce twice or more");
			check(sums, "the image is the sum of its bounces");
			check(layers, "bounce k is the light vertex k of the inspector's path adds");
			check(up_to, "up to a bounce: every bounce before it too");
			check(rt.max_bounces >= 2 && fading, "between two bounces, the next one fades in: up to 1.25 and 1.25 alone");

			// The same split from the inspector's records, averaged over samples.
			std::vector<PathRecord> pixel;
			Vector3 mean{};
			for (int k = 0; k < 16; ++k) {
				pixel.push_back(rt.inspect_pixel(camera, eye, w / 2, h - 3, w, h, k));
				mean = Vector3Add(mean, Vector3Scale(pixel.back().radiance, 1.0f / 16.0f));
			}
			const std::vector<Vector3> split = editor::light_by_bounce(pixel);
			Vector3 total{};
			for (const Vector3& l : split) total = Vector3Add(total, l);
			check(!split.empty() && near(total, mean), "a pixel's light by bounce adds up to its samples' mean");
		}

		// The ray under the mouse: the nearest within reach, the one drawn last
		// when two are as near, none past the reach or on a line that draws no ray.
		{
			const editor::PathProjector proj(camera, eye, { 0.0f, 0.0f }, { 640.0f, 360.0f });
			const auto at = [&](float x, float y) { return Vector3Add(proj.eye, Vector3Scale(proj.direction({ x, y }), 3.0f)); };
			const Vector3 a = at(100.0f, 100.0f), b = at(300.0f, 100.0f), c = at(100.0f, 300.0f);
			const editor::RayId faint_ray{ editor::RayId::Kind::Path, 3, 1 }, path_ray{ editor::RayId::Kind::Path, -1, 1 },
				shadow_ray{ editor::RayId::Kind::Shadow, -1, 0, 1 };
			PathOverlay o;
			o.lines.push_back({ a, b, ::Color{ 255, 220, 80, 170 }, 1.25f, shadow_ray });
			o.lines.push_back({ a, b, ::Color{ 255, 255, 255, 255 }, 2.0f, path_ray });
			o.lines.push_back({ a, c, ::Color{ 255, 255, 255, 60 }, 1.0f, faint_ray });
			o.lines.push_back({ b, c, ::Color{ 200, 170, 255, 230 }, 1.5f }); // a point's normal: no ray
			check(editor::ray_at(o, proj, { 200.0f, 103.0f }, 6.0f) == path_ray, "of two rays as near, the one drawn last");
			check(editor::ray_at(o, proj, { 102.0f, 200.0f }, 6.0f) == faint_ray, "the nearest ray");
			check(!editor::ray_at(o, proj, { 200.0f, 115.0f }, 6.0f), "none past the reach");
			check(!editor::ray_at(o, proj, { 200.0f, 200.0f }, 6.0f), "none on a line that draws no ray");

			// The path shown comes first: a faint ray takes it only when clearly
			// nearer, even drawn after it.
			PathOverlay close;
			close.lines.push_back({ a, b, ::Color{ 255, 255, 255, 255 }, 2.0f, path_ray });
			close.lines.push_back({ at(100.0f, 102.0f), at(300.0f, 102.0f), ::Color{ 255, 255, 255, 60 }, 1.0f, faint_ray });
			check(editor::ray_at(close, proj, { 200.0f, 102.0f }, 6.0f) == path_ray, "a faint ray a little nearer than the path's doesn't take it");
			check(editor::ray_at(close, proj, { 200.0f, 107.0f }, 6.0f) == faint_ray, "one clearly nearer does");

			// A numbered vertex comes before the rays that meet there.
			o.markers.push_back({ b, 2, false });
			check(editor::ray_at(o, proj, { 297.0f, 101.0f }, 6.0f) == editor::RayId{ editor::RayId::Kind::Vertex, -1, 1 },
				"a vertex's dot before the rays meeting there");
			check(editor::ray_at(o, proj, { 285.0f, 101.0f }, 6.0f) == path_ray, "a ray, a little way from it");
		}

		// A point's samples share their first ray (the path draws it), and each
		// draws a dot of the lobe on its first bounce.
		const raytrail::raytracing::Ray to_ground = { eye.position, Vector3Subtract({ 1.5f, 0.0f, 2.0f }, eye.position) };
		const PathRecord p = rt.inspect_ray(to_ground, 0);
		std::vector<PathRecord> fan;
		size_t bounced = 0;
		for (int k = 0; k < 24; ++k) {
			fan.push_back(rt.inspect_ray(to_ground, k));
			if (fan.back().vertices.size() >= 2) ++bounced;
		}
		const std::vector<editor::PathStep> steps = editor::path_steps(p);
		const editor::PathPlayback whole_path;
		editor::PathOverlayInput in;
		in.record = &p;
		in.samples = &fan;
		in.steps = &steps;
		in.playback = &whole_path;
		in.point = true;
		in.eye = eye.position;
		const PathOverlay o = editor::build_path_overlay(in);
		size_t lobe_dots = 0;
		for (const PathOverlay::Dot& d : o.dots) lobe_dots += d.radius > 2.0f ? 1 : 0;
		int from_eye = 0;
		for (const PathOverlay::Line& l : o.lines) from_eye += near(l.a, to_ground.origin) ? 1 : 0;
		check(lobe_dots == bounced, "a point's lobe: a dot on each sample's first bounce");
		check(o.labels.size() == 1, "and its normal, labelled");
		check(from_eye == 1, "the ray to the point is drawn once, with the path");
	}

	// The Trail View's camera: following a ray, blending between orbits.
	{
		check(nearf(editor::angle_delta(0.1f, 2.0f * PI - 0.1f), -0.2f), "the short way round goes back across 0");
		editor::OrbitCamera a, b;
		a.yaw = 0.2f; a.distance = 2.0f;
		b.yaw = 0.6f; b.distance = 8.0f; b.target = { 2.0f, 0.0f, 0.0f };
		const editor::OrbitCamera h = editor::blend_orbit(a, b, 0.5f);
		check(nearf(h.yaw, 0.4f) && std::abs(h.distance - 4.0f) < 1e-4f && nearf(h.target.x, 1.0f), "halfway between two orbits");
		check(std::abs(Vector3Distance(b.eye(), b.target) - b.distance) < 1e-4f, "an orbit's eye is its distance from its target");

		const Vector3 from = { 0.0f, 1.0f, 0.0f }, to = { 4.0f, 1.0f, 0.0f };
		const editor::OrbitCamera f = editor::follow_camera(from, to);
		const Vector3 e = f.eye();
		const Vector3 along = Vector3Normalize(Vector3Subtract(to, from));
		const Vector3 off = Vector3Subtract(e, Vector3Add(from, Vector3Scale(along, Vector3DotProduct(Vector3Subtract(e, from), along))));
		check(std::abs(Vector3DotProduct(Vector3Subtract(f.target, from), along) - 2.4f) < 1e-4f
			&& Vector3Length(Vector3CrossProduct(Vector3Subtract(f.target, from), along)) < 1e-4f,
			"a followed ray's camera aims at its last stretch, on the ray");
		check(Vector3Length(off) > 0.5f * f.distance && e.y > from.y, "and looks at it from the side, from above");
		const editor::OrbitCamera sky = editor::follow_camera(from, { 0.0f, 201.0f, 0.0f });
		check(sky.distance < 10.0f, "a ray off to the sky is followed for its first stretch");

		// Flown as the Scene View's camera flies (raytrail::camera), from the
		// orbit's eye, and back.
		editor::OrbitCamera c;
		c.target = { 1.0f, 2.0f, -3.0f };
		c.yaw = 2.5f; c.pitch = -0.4f; c.distance = 7.0f;
		TransformComponent fly_t;
		CameraComponent fly_c;
		fly_t.position = c.eye();
		fly_t.rotation = editor::fly_rotation(c);
		raytrail::camera::update_editor_camera(fly_t, fly_c, 0.016f); // no input: it only aims the camera
		const Vector3 aim = Vector3Normalize(Vector3Subtract({ fly_c.target.x, fly_c.target.y, fly_c.target.z }, fly_t.position));
		check(near(fly_t.position, c.eye()) && near(aim, Vector3Normalize(Vector3Subtract(c.target, c.eye()))),
			"the fly camera at an orbit's eye, with its rotation, looks at its target");
		const editor::OrbitCamera back = editor::orbit_from_fly(fly_t.position, fly_t.rotation, c.distance);
		check(near(back.target, c.target) && nearf(editor::angle_delta(c.yaw, back.yaw), 0.0f) && nearf(back.pitch, c.pitch)
			&& nearf(back.distance, c.distance), "and back, the orbit it was");
		const editor::OrbitCamera steep = editor::orbit_from_fly(fly_t.position, { -89.0f, 30.0f, 0.0f }, 2.0f);
		check(nearf(steep.pitch, editor::OrbitCamera::kMaxPitch) && near(steep.eye(), fly_t.position),
			"looking down further than an orbit goes keeps to its pitch, the eye where it was");

		// What it frames: the render camera's eye and the path near the picked
		// surface, with some of the scene around that, and the lights near it; a
		// bounce that lands far off, or a light there, stays out of the frame.
		const Vector3 framing_eye = { 0.0f, 2.0f, 6.0f };
		const std::vector<editor::FramedPoint> framed = editor::framed_points(framing_eye, { 0.0f, 0.0f, -1.0f },
			{ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.5f, -1.0f }, { 2.0f, 0.0f, -60.0f } }, { { -2.0f, 4.0f, -1.0f }, { 0.0f, 80.0f, 0.0f } });
		check(framed.size() == 4 && near(framed[0].p, framing_eye) && near(framed[1].p, {}) && near(framed[2].p, { 1.0f, 0.5f, -1.0f }),
			"the Trail View frames the eye and the path near the picked surface, not a bounce far off");
		check(framed.size() == 4 && near(framed[3].p, { -2.0f, 4.0f, -1.0f }), "and the lights near that surface, not one far off");
		check(framed.size() == 4 && framed[0].around == 0.0f && framed[1].around > 0.5f && framed[2].around == 0.0f,
			"with some of the scene around it");
		const std::vector<editor::FramedPoint> ahead = editor::framed_points(framing_eye, { 0.0f, 0.0f, -1.0f }, {}, {});
		check(ahead.size() == 2 && near(ahead[0].p, framing_eye) && near(ahead[1].p, { 0.0f, 2.0f, 1.0f }),
			"and for a pixel of sky, the eye and a few units ahead");

		// And from where: whatever the view's shape, they all show inside it.
		float widest = 0.0f, last_distance = 0.0f;
		for (const float aspect : { 3.0f, 1.6f, 1.0f, 0.7f, 0.4f }) {
			const editor::OrbitCamera o = editor::framing_orbit(framed, 1.2f, 0.5f, 45.0f, aspect);
			TransformComponent from_t;
			CameraComponent from_c;
			from_t.position = o.eye();
			from_c.target = { o.target.x, o.target.y, o.target.z };
			from_c.fov = 45.0f;
			const Vector2 size = { 1000.0f * aspect, 1000.0f };
			const editor::PathProjector seen(from_c, from_t, { 0.0f, 0.0f }, size);
			const Vector3 into = Vector3Normalize(Vector3Subtract(o.target, o.eye()));
			const Vector3 across = Vector3Normalize(Vector3CrossProduct(into, { 0.0f, 1.0f, 0.0f }));
			const Vector3 up = Vector3CrossProduct(across, into);
			bool inside = true;
			for (const editor::FramedPoint& p : framed) {
				for (const Vector3& side : { across, up, Vector3Negate(across), Vector3Negate(up) }) {
					const Vector3 edge = Vector3Add(p.p, Vector3Scale(side, p.around));
					const Vector2 at = seen.screen(edge);
					inside = inside && seen.depth(edge) > 0.0f && at.x > 0.0f && at.x < size.x && at.y > 0.0f && at.y < size.y;
				}
			}
			check(inside, "what the Trail View frames is inside a view of any shape");
			if (widest == 0.0f) widest = o.distance;
			check(o.distance >= last_distance, "a narrower view stands no nearer");
			last_distance = o.distance;
		}
		check(last_distance > 1.5f * widest, "and a narrow one, further back");
	}

	// What samples say about their mean (Monte Carlo).
	{
		const std::vector<Vector3> grey = { { 1.0f, 1.0f, 1.0f }, { 2.0f, 2.0f, 2.0f }, { 3.0f, 3.0f, 3.0f }, { 4.0f, 4.0f, 4.0f } };
		const editor::SampleStats s = editor::sample_stats(grey);
		check(near(s.mean, { 2.5f, 2.5f, 2.5f }), "the samples' mean");
		check(std::abs(s.sigma - std::sqrt(5.0f / 3.0f)) < 1e-4f, "their spread, the sample standard deviation");
		check(std::abs(s.std_error - s.sigma / 2.0f) < 1e-5f, "the mean's standard error, sigma / sqrt(N)");
		check(s.running.size() == 4 && nearf(s.running[0], 1.0f) && nearf(s.running[1], 1.5f) && nearf(s.running[3], 2.5f),
			"the mean after each sample");
		const editor::SampleStats one = editor::sample_stats({ { 1.0f, 0.0f, 0.0f } });
		check(one.sigma == 0.0f && one.std_error == 0.0f && one.running.size() == 1, "one sample has no spread to measure");
		check(editor::sample_stats({}).running.empty(), "no samples, no statistics");
	}

	// The techniques (Raytracer Settings > Techniques): how the image is
	// estimated. On a scene lit only by what a bounce ray can find (a
	// spherical emitter, which next event estimation samples exactly; the sky
	// off), every way converges to the same mean; and the paths show each
	// technique: no shadow rays without next event estimation, the uniform
	// density, no roulette. Then the split screen, the compared side's.
	{
		using Techniques = raytrail::systems::RaytracerSystem::Techniques;
		using Compare = raytrail::systems::RaytracerSystem::Compare;
		raytrail::Registry lab_reg;
		add_shape(lab_reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 200, 200, 200 }, 1.0f, 0.0f);
		add_shape(lab_reg, Shape3DComponent::Sphere, { 0.6f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, raytrail::Color{ 120, 170, 230 }, 1.0f, 0.0f);
		add_shape(lab_reg, Shape3DComponent::Sphere, { -1.6f, 1.2f, -0.5f }, { 0.8f, 0.8f, 0.8f }, raytrail::Color{ 255, 220, 160 }, 1.0f, 0.0f, 3.0f);
		raytrail::systems::transform_update(lab_reg);
		raytrail::systems::RaytracerSystem lab;
		lab.max_bounces = 4;
		lab.firefly_clamp = 0.0f; // the clamp cuts the rare bright samples a technique may need
		// The scene measured, with the sky's intensity given (the scene's, as the
		// tracer takes it when it builds) and no ambient fill.
		raytrail::Registry* lab_scene = &lab_reg;
		const auto use_scene = [&](raytrail::Registry& reg, float sky) {
			lab_scene = &reg;
			raytrail::scene::Environment env;
			env.intensity = sky;
			env.ambient = 0.0f;
			raytrail::scene::set_environment(reg, env);
			lab.prepare_cpu_scene(reg);
		};
		use_scene(lab_reg, 1.0f);

		// The mean luminance of `n` samples of each of a few pixels of the
		// floor, its standard error, and the noise: one sample's spread within
		// a pixel. `sky`: its intensity (0: the emitter's light only; the sky
		// comes by the bounces either way).
		struct Estimate { double mean = 0.0, error = 0.0, noise = 0.0; };
		const auto estimate = [&](const Techniques& t, int n, float sky) {
			lab.techniques = t;
			use_scene(*lab_scene, sky);
			double sum = 0.0, variance = 0.0;
			int pixels = 0;
			for (int y = 25; y < h; y += 5) {
				for (int x = 6; x < w; x += 13) {
					double s1 = 0.0, s2 = 0.0;
					for (int k = 0; k < n; ++k) {
						const double l = raytrail::raytracing::luminance(lab.sample_pixel(camera, eye, x, y, w, h, k));
						s1 += l;
						s2 += l * l;
					}
					const double m = s1 / n;
					sum += m;
					variance += std::max(0.0, s2 / n - m * m);
					++pixels;
				}
			}
			Estimate e;
			e.mean = sum / pixels;
			e.error = std::sqrt(variance / n) / pixels;
			e.noise = std::sqrt(variance / pixels);
			return e;
		};
		const auto agree = [](const Estimate& a, const Estimate& b) {
			return std::abs(a.mean - b.mean) <= 4.0 * std::sqrt(a.error * a.error + b.error * b.error);
		};
		Techniques no_nee, uniform, no_roulette, independent;
		no_nee.nee = false;
		uniform.cosine = false;
		no_roulette.roulette = false;
		independent.spread = false;
		// The emitter's light only: next event estimation is what finds it at once.
		const Estimate dark = estimate(Techniques{}, 256, 0.0f), e_nee = estimate(no_nee, 256, 0.0f);
		// Under the sky, light from every side: the cosine sends the bounces where it counts most.
		const Estimate sky = estimate(Techniques{}, 256, 1.0f), e_uniform = estimate(uniform, 256, 1.0f);
		const Estimate e_roulette = estimate(no_roulette, 256, 1.0f), e_independent = estimate(independent, 256, 1.0f);
		std::printf("[path_record] the same light by each technique (mean +- error, noise): %.4f +- %.4f, %.3f with NEE, "
			"%.4f +- %.4f, %.3f without (the emitter only); %.4f +- %.4f, %.3f by the cosine, %.4f +- %.4f, %.3f uniform, "
			"%.4f +- %.4f, %.3f without the roulette, %.4f +- %.4f, %.3f with independent random numbers (under the sky)\n",
			dark.mean, dark.error, dark.noise, e_nee.mean, e_nee.error, e_nee.noise, sky.mean, sky.error, sky.noise, e_uniform.mean, e_uniform.error, e_uniform.noise, e_roulette.mean,
			e_roulette.error, e_roulette.noise, e_independent.mean, e_independent.error, e_independent.noise);
		check(dark.mean > 0.0 && agree(dark, e_nee), "without next event estimation, the same light (the emitter found by the bounces)");
		check(e_nee.noise > 2.0 * dark.noise, "and far noisier");
		check(agree(sky, e_uniform), "uniform diffuse bounces: the same light");
		check(e_uniform.noise > sky.noise, "and noisier");
		check(agree(sky, e_roulette), "without the roulette: the same light");
		check(agree(sky, e_independent) && std::abs(e_independent.noise - sky.noise) < 0.05 * sky.noise,
			"with independent random numbers: the same light, and each sample as noisy (spread_samples.cpp: it's their mean that isn't)");

		// What the paths show.
		bool shadows_off = true, emitter_counted = false, uniform_pdf = true, uniform_seen = false, no_stops = true, stops = false;
		const int lab_pixels[3][2] = { { w / 2, h - 6 }, { w / 2 - 10, h - 9 }, { w / 2 + 8, h - 12 } };
		for (int q = 0; q < 3 * 96; ++q) {
			const int px = lab_pixels[q % 3][0], py = lab_pixels[q % 3][1], k = q / 3;
			lab.techniques = no_nee;
			const PathRecord a = lab.inspect_pixel(camera, eye, px, py, w, h, k);
			for (size_t i = 0; i < a.vertices.size(); ++i) {
				shadows_off = shadows_off && a.vertices[i].shadows.empty();
				if (i > 0 && a.vertices[i].hit == PathVertex::Hit::Emitter && a.vertices[i - 1].next == PathVertex::Next::Diffuse)
					emitter_counted = emitter_counted || a.vertices[i].counted;
			}
			lab.techniques = uniform;
			const PathRecord b = lab.inspect_pixel(camera, eye, px, py, w, h, k);
			for (const PathVertex& v : b.vertices) {
				if (v.next != PathVertex::Next::Diffuse) continue;
				uniform_seen = true;
				uniform_pdf = uniform_pdf && std::abs(v.pdf - 0.5f / PI) < 1e-5f;
			}
			lab.techniques = no_roulette;
			for (const PathVertex& v : lab.inspect_pixel(camera, eye, px, py, w, h, k).vertices)
				no_stops = no_stops && v.survival == 1.0f && !v.roulette_stop;
			lab.techniques = Techniques{};
			for (const PathVertex& v : lab.inspect_pixel(camera, eye, px, py, w, h, k).vertices)
				stops = stops || v.survival < 1.0f;
		}
		check(shadows_off, "without next event estimation, no shadow rays");
		check(emitter_counted, "and an emitter a diffuse bounce finds counts");
		check(uniform_seen && uniform_pdf, "uniform diffuse bounces: each at a density of 1 / 2pi");
		check(stops && no_stops, "the roulette plays on deep paths, and not when it's off");

		// The split screen: from the column it starts at, the compared technique the other way.
		lab.techniques = Techniques{};
		lab.compare = Compare::Nee;
		lab.compare_split = 0.5f;
		check(lab.compare_column(w) == w / 2 && !lab.techniques_at(w / 2, w).nee && lab.techniques_at(w / 2 - 1, w).nee
			&& lab.techniques_at(w / 2, w).cosine, "the split: the right side with the compared technique the other way, the rest as set");
		const PathRecord left = lab.inspect_pixel(camera, eye, w / 2 - 6, h - 6, w, h, 0);
		const PathRecord right = lab.inspect_pixel(camera, eye, w / 2 + 6, h - 6, w, h, 0);
		check(!left.empty() && !left.vertices[0].shadows.empty() && !right.empty() && right.vertices[0].shadows.empty(),
			"a pixel's path: its side's techniques");
		const raytrail::raytracing::Ray to_floor = { eye.position, Vector3Subtract({ 0.0f, 0.0f, 2.0f }, eye.position) };
		check(!lab.inspect_ray(to_floor, 0).vertices[0].shadows.empty() && lab.inspect_ray(to_floor, 0, true).vertices[0].shadows.empty(),
			"a point's, the side asked for");
		lab.compare = Compare::Triangles;
		check(lab.split_column(w) == w / 2 && lab.compare_column(w) == w && lab.techniques_at(w - 1, w) == lab.techniques
			&& lab.compared_techniques() == lab.techniques, "triangles past the split: the traced image is whole, one way");
		lab.compare = Compare::None;
		check(lab.split_column(w) == w && lab.compare_column(w) == w && lab.techniques_at(w - 1, w).nee, "no comparison, no split");

		// Multiple importance sampling (Techniques::mis): an emitter's light is
		// found both by the shadow ray aimed at it and by a bounce ray that hits
		// it, each counting a share. A glossy metal floor reflects a large
		// emitter close by: shadow rays aimed anywhere in the emitter's wide
		// cone seldom fall in the floor's narrow lobe, where the bounces go. With
		// it, without it (light sampling alone for a lobe this rough) and
		// without light sampling, the same light; with it, far less noise.
		raytrail::Registry mis_reg;
		add_shape(mis_reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 210, 210, 210 }, 0.35f, 1.0f);
		add_shape(mis_reg, Shape3DComponent::Sphere, { 0.0f, 2.2f, -2.5f }, { 3.0f, 3.0f, 3.0f }, raytrail::Color{ 255, 240, 220 }, 1.0f, 0.0f, 2.0f);
		raytrail::systems::transform_update(mis_reg);
		use_scene(mis_reg, 0.0f);
		Techniques no_mis;
		no_mis.mis = false;
		const Estimate e_mis = estimate(Techniques{}, 256, 0.0f), e_split = estimate(no_mis, 256, 0.0f), e_bounce = estimate(no_nee, 256, 0.0f);
		std::printf("[path_record] a glossy floor reflecting a large emitter (mean +- error, noise): %.4f +- %.4f, %.3f with multiple "
			"importance sampling, %.4f +- %.4f, %.3f without, %.4f +- %.4f, %.3f by the bounces alone\n", e_mis.mean, e_mis.error, e_mis.noise,
			e_split.mean, e_split.error, e_split.noise, e_bounce.mean, e_bounce.error, e_bounce.noise);
		check(e_mis.mean > 0.0 && agree(e_mis, e_split) && agree(e_mis, e_bounce), "multiple importance sampling: the same light");
		check(e_split.noise > 1.5 * e_mis.noise, "and less noise than light sampling alone");

		// What the paths show: shadow rays at the emitter keep a share of its
		// light, and the bounces that hit it count the rest; without it, a
		// bounce through a lobe this rough leaves the emitter to the shadow
		// rays. Every path still adds up to its sample.
		bool shared_shadow = false, shared_hit = false, split_hit = true, split_seen = false, sums = true;
		for (int k = 0; k < 64; ++k) {
			lab.techniques = Techniques{};
			const PathRecord a = lab.inspect_pixel(camera, eye, w / 2 + (k % 5) - 2, 27, w, h, k);
			sums = sums && near(recombined(a), a.radiance);
			for (size_t i = 0; i < a.vertices.size(); ++i) {
				for (const ShadowSample& sh : a.vertices[i].shadows)
					shared_shadow = shared_shadow || (sh.light == ShadowSample::Light::Emitter && sh.mis > 0.0f && sh.mis < 1.0f);
				if (i > 0 && a.vertices[i].hit == PathVertex::Hit::Emitter)
					shared_hit = shared_hit || (a.vertices[i].counted && a.vertices[i].mis > 0.0f && a.vertices[i].mis < 1.0f);
			}
			lab.techniques = no_mis;
			const PathRecord b = lab.inspect_pixel(camera, eye, w / 2 + (k % 5) - 2, 27, w, h, k);
			sums = sums && near(recombined(b), b.radiance);
			for (size_t i = 1; i < b.vertices.size(); ++i) {
				if (b.vertices[i].hit != PathVertex::Hit::Emitter || b.vertices[i - 1].next != PathVertex::Next::Specular) continue;
				split_seen = true;
				split_hit = split_hit && !b.vertices[i].counted && b.vertices[i].mis == 0.0f;
			}
		}
		check(shared_shadow && shared_hit, "with it, shadow rays and bounces each count a share of the emitter's light");
		check(split_seen && split_hit, "without it, an emitter a glossy bounce hits is left to the shadow rays");
		check(sums, "every path adds up to its sample, shares included");

		// An emitter that isn't a sphere: shadow rays aim inside its bounding
		// sphere but count the light only where they reach it, so light
		// sampling finds the light the bounces do (counting the whole sphere
		// would make a cube's light brighter by what its corners leave empty).
		raytrail::Registry cube_reg;
		add_shape(cube_reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 200, 200, 200 }, 1.0f, 0.0f);
		add_shape(cube_reg, Shape3DComponent::Cube, { -0.8f, 0.6f, -1.0f }, { 1.2f, 1.2f, 1.2f }, raytrail::Color{ 255, 230, 200 }, 1.0f, 0.0f, 3.0f);
		raytrail::systems::transform_update(cube_reg);
		use_scene(cube_reg, 0.0f);
		const Estimate cube_nee = estimate(Techniques{}, 256, 0.0f), cube_bounce = estimate(no_nee, 256, 0.0f);
		std::printf("[path_record] a cube emitter's light (mean +- error): %.4f +- %.4f by light sampling, %.4f +- %.4f by the bounces alone\n",
			cube_nee.mean, cube_nee.error, cube_bounce.mean, cube_bounce.error);
		check(cube_nee.mean > 0.0 && agree(cube_nee, cube_bounce), "a cube emitter: light sampling finds the light the bounces do");
		lab.techniques = Techniques{};
	}

	// The sky's map (render/environment_map.hpp): a Radiance .hdr read back as
	// written, laid out as the shaders read it (u across from -z toward +x, v
	// down from straight up), turned by the rotation; and the CPU tracer's sky
	// along a ray that leaves the scene is the map's, the ambient fill its
	// average. A sky over a dark ground, with a small bright sun.
	{
		using raytrail::render::EnvironmentMap;
		const int mw = 64, mh = 32;
		// (Values RGBE holds exactly: 8-bit mantissas of a shared power of two.)
		const Vector3 sky_texel = { 0.25f, 0.375f, 0.5f }, ground_texel = { 0.0625f, 0.046875f, 0.03125f }, sun_texel = { 896.0f, 768.0f, 640.0f };
		std::vector<Vector3> texels(static_cast<size_t>(mw) * mh);
		for (int y = 0; y < mh; ++y)
			for (int x = 0; x < mw; ++x)
				texels[static_cast<size_t>(y) * mw + x] = y < mh / 2 ? sky_texel : ground_texel;
		const int sun_x = 40, sun_y = 6; // high in the sky, a little to the right of straight ahead
		texels[static_cast<size_t>(sun_y) * mw + sun_x] = sun_texel;
		const std::string path = "rt_sky_test.hdr";
		write_hdr(path, mw, mh, texels);

		const auto map = raytrail::render::load_environment_map(path);
		check(map && map->width == mw && map->height == mh, "a .hdr map reads, at its size");
		if (map) {
			check(raytrail::render::load_environment_map(path) == map, "and is shared while it's held");
			check(close3(map->texel(3, 2), sky_texel, 0.01f) && close3(map->texel(10, 25), ground_texel, 0.01f) &&
				close3(map->texel(sun_x, sun_y), sun_texel, 0.01f), "its texels as written, in linear radiance");

			// The layout: straight up is the top row, straight ahead (-z) the middle
			// column, +x (the right) three quarters across; the rotation turns it.
			const Vector2 up = EnvironmentMap::uv({ 0.0f, 1.0f, 0.0f }, 0.0f);
			const Vector2 ahead = EnvironmentMap::uv({ 0.0f, 0.0f, -1.0f }, 0.0f);
			const Vector2 right = EnvironmentMap::uv({ 1.0f, 0.0f, 0.0f }, 0.0f);
			const Vector2 left_turned = EnvironmentMap::uv({ -1.0f, 0.0f, 0.0f }, 90.0f);
			check(nearf(up.y, 0.0f) && nearf(ahead.x, 0.5f) && nearf(ahead.y, 0.5f) && nearf(right.x, 0.75f),
				"the layout: up at the top, -z in the middle, +x three quarters across");
			check(nearf(left_turned.x, 0.5f), "turned 90 degrees against the clock, the middle of the map comes round to -x");
			bool round_trip = true;
			for (const Vector3 d : { Vector3{ 0.3f, 0.5f, -0.81f }, Vector3{ -0.7f, -0.2f, 0.68f }, Vector3{ 0.0f, -1.0f, 0.0f } }) {
				const Vector3 n = Vector3Normalize(d);
				const Vector2 st = EnvironmentMap::uv(n, 33.0f);
				round_trip = round_trip && near(EnvironmentMap::direction(st.x, st.y, 33.0f), n);
			}
			check(round_trip, "direction is uv's inverse");

			// A texel's centre gives the texel; the sun, turned with the map.
			const Vector3 sun_dir = EnvironmentMap::direction((sun_x + 0.5f) / mw, (sun_y + 0.5f) / mh, 0.0f);
			check(close3(map->radiance(sun_dir, 0.0f), map->texel(sun_x, sun_y), 1e-3f), "a texel's centre looks up that texel");
			const float quarter = PI / 2.0f; // turned against the clock seen from above: -z goes toward -x
			const Vector3 sun_turned = { sun_dir.x * std::cos(quarter) + sun_dir.z * std::sin(quarter), sun_dir.y,
				-sun_dir.x * std::sin(quarter) + sun_dir.z * std::cos(quarter) };
			check(close3(map->radiance(sun_turned, 90.0f), map->texel(sun_x, sun_y), 1e-3f), "and the sun goes round with the map");

			// Half sky, half ground (the halves cover the same solid angle), and the
			// sun adding its texel's excess times its share of the sphere.
			double weights = 0.0;
			for (int y = 0; y < mh; ++y) weights += std::sin((y + 0.5) * PI / mh) * mw;
			const float share = static_cast<float>(std::sin((sun_y + 0.5) * PI / mh) / weights);
			const Vector3 sky_t = map->texel(3, 2), ground_t = map->texel(10, 25), sun_t = map->texel(sun_x, sun_y);
			const Vector3 expected = { 0.5f * (sky_t.x + ground_t.x) + (sun_t.x - sky_t.x) * share,
				0.5f * (sky_t.y + ground_t.y) + (sun_t.y - sky_t.y) * share, 0.5f * (sky_t.z + ground_t.z) + (sun_t.z - sky_t.z) * share };
			check(close3(map->average, expected, 1e-3f), "its average weighs each texel by its solid angle");

			// The CPU tracer under it: the sky a ray finds is the map's, turned and
			// times the intensity; the ambient fill, the average.
			raytrail::Registry sky_reg;
			add_shape(sky_reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 200, 200, 200 }, 1.0f, 0.0f);
			raytrail::systems::transform_update(sky_reg);
			raytrail::scene::Environment env;
			env.map = path;
			env.rotation = 25.0f;
			env.intensity = 1.5f;
			env.ambient = 0.2f;
			raytrail::scene::set_environment(sky_reg, env);
			raytrail::systems::RaytracerSystem sky_rt;
			sky_rt.prepare_cpu_scene(sky_reg);
			check(sky_rt.environment_map() == map.get(), "the tracer takes the scene's map, the same one");
			bool sky_found = true;
			for (const Vector3 d : { Vector3{ 0.2f, 0.9f, -0.3f }, Vector3{ -0.6f, 0.3f, 0.7f }, sun_dir }) {
				const Vector3 n = Vector3Normalize(d);
				const PathRecord r = sky_rt.inspect_ray({ { 0.0f, 1.0f, 0.0f }, n }, 0);
				sky_found = sky_found && !r.empty() && r.vertices[0].hit == PathVertex::Hit::Sky &&
					close3(r.vertices[0].emitted, Vector3Scale(map->radiance(n, env.rotation), env.intensity), 1e-4f);
			}
			check(sky_found, "a ray that leaves the scene finds the map's sky, turned, times the intensity");
			{
				// Straight down onto the floor, with no light sampling: its light is the ambient fill alone.
				raytrail::systems::RaytracerSystem::Techniques no_nee;
				no_nee.nee = false;
				sky_rt.techniques = no_nee;
				const PathRecord r = sky_rt.inspect_ray({ { 0.0f, 2.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } }, 0);
				const auto s = raytrail::raytracing::make_shading({ 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
					r.empty() ? Vector3{} : r.vertices[0].base_color, 1.0f, 0.0f);
				const Vector3 fill = Vector3Scale(map->average, env.intensity * env.ambient);
				check(!r.empty() && r.vertices[0].hit == PathVertex::Hit::Surface &&
					close3(r.vertices[0].emitted, { fill.x * s.diffuse.x, fill.y * s.diffuse.y, fill.z * s.diffuse.z }, 1e-3f),
					"the ambient fill under a map: its average, times the intensity");
				sky_rt.techniques = raytrail::systems::RaytracerSystem::Techniques{};
			}

			// A map that can't be read: the gradient, as if there were none.
			env.map = "rt_no_such_sky.hdr";
			raytrail::scene::set_environment(sky_reg, env);
			sky_rt.prepare_cpu_scene(sky_reg);
			const Vector3 up_dir = { 0.0f, 1.0f, 0.0f };
			const PathRecord missing = sky_rt.inspect_ray({ { 0.0f, 1.0f, 0.0f }, up_dir }, 0);
			check(sky_rt.environment_map() == nullptr && !missing.empty() &&
				near(missing.vertices[0].emitted, raytrail::scene::sky_radiance(env, up_dir)), "a map that can't be read: the gradient shows");
		}
		std::remove(path.c_str());
	}

	// The sky's map as a light (EnvironmentMap's importance sampling, next event
	// estimation and multiple importance sampling): a floor and a glossy ball
	// under a sky with a small, very bright sun. Its draws follow its light; the
	// light it finds is the light the bounces find alone, and without multiple
	// importance sampling; and far less noisy, near what a gradient sky gives
	// (which no ray needs to aim at).
	{
		using Techniques = raytrail::systems::RaytracerSystem::Techniques;
		using raytrail::render::EnvironmentMap;
		// A blue sky over a dark ground, with a sun of `suns` x `suns` texels at
		// (sun_x, sun_y), in front of the camera and to its left, 45 degrees up.
		// (Values RGBE holds exactly.)
		const auto write_sky = [&](const std::string& path, int mw, int mh, int suns, const Vector3& sun) {
			std::vector<Vector3> texels(static_cast<size_t>(mw) * mh);
			for (int y = 0; y < mh; ++y)
				for (int x = 0; x < mw; ++x)
					texels[static_cast<size_t>(y) * mw + x] = y < mh / 2 ? Vector3{ 0.25f, 0.375f, 0.5f } : Vector3{ 0.0625f, 0.046875f, 0.03125f };
			const int sx = mw * 3 / 8, sy = mh / 4;
			for (int y = sy; y < sy + suns; ++y)
				for (int x = sx; x < sx + suns; ++x) texels[static_cast<size_t>(y) * mw + x] = sun;
			write_hdr(path, mw, mh, texels);
		};
		const std::string wide_sun = "rt_sky_wide_sun.hdr", small_sun = "rt_sky_small_sun.hdr";
		write_sky(wide_sun, 64, 32, 2, { 1024.0f, 896.0f, 768.0f });       // ~1.6 degrees of the sphere's
		write_sky(small_sun, 128, 64, 1, { 16384.0f, 14336.0f, 12288.0f }); // a sixteenth of that, as bright in all

		// Its draws follow its light: as many land around the sun as its texels'
		// share of the chances says, and the density is the draws' own, so that
		// over the draws 1 / pdf adds up to the sphere's solid angle and
		// luminance / pdf to the map's light over the sphere (Monte Carlo).
		if (const auto map = raytrail::render::load_environment_map(wide_sun); map && map->can_sample()) {
			raytrail::raytracing::RandomPairs random{ 12345u };
			const int draws = 400000;
			int near_sun = 0;
			double sum_inverse_pdf = 0.0, sum_light = 0.0;
			const int sx = 64 * 3 / 8, sy = 32 / 4;
			for (int k = 0; k < draws; ++k) {
				Vector3 d{};
				float pdf = 0.0f;
				if (!map->sample(random.bits(), 30.0f, d, pdf)) continue;
				const int t = map->texel_index(d, 30.0f);
				const int tx = t % 64, ty = t / 64;
				// (A sun texel's draws land within a texel of its centre.)
				if (tx >= sx - 1 && tx <= sx + 2 && ty >= sy - 1 && ty <= sy + 2) ++near_sun;
				sum_inverse_pdf += 1.0 / pdf;
				sum_light += raytrail::raytracing::luminance(map->radiance(d, 30.0f)) / pdf;
			}
			double sun_chance = 0.0;
			for (int y = sy; y < sy + 2; ++y)
				for (int x = sx; x < sx + 2; ++x) sun_chance += map->texel_chance[static_cast<size_t>(y) * 64 + x];
			const double around = static_cast<double>(near_sun) / draws;
			// The map's light over the sphere, by its texels (each by the solid angle it covers).
			const double sphere_light = 4.0 * PI * raytrail::raytracing::luminance(map->average);
			std::printf("[path_record] the sky's draws: %.4f around the sun (its texels' chance %.4f); over the draws, 1 / pdf "
				"%.4f (4 pi = %.4f), luminance / pdf %.4f (the map's %.4f)\n", around, sun_chance, sum_inverse_pdf / draws, 4.0 * PI,
				sum_light / draws, sphere_light);
			check(around > sun_chance - 4.0 * std::sqrt(sun_chance * (1.0 - sun_chance) / draws) && sun_chance > 0.5,
				"the sky's draws land around its sun as often as its share of the light (most of them)");
			check(std::abs(sum_inverse_pdf / draws - 4.0 * PI) < 0.03 * 4.0 * PI, "the density is the draws' own: 1 / pdf adds up to the sphere");
			check(std::abs(sum_light / draws - sphere_light) < 0.03 * sphere_light, "and light / pdf to the map's light");
			check(map->pdf(EnvironmentMap::direction((sx + 1.0f) / 64.0f, (sy + 1.0f) / 32.0f, 30.0f), 30.0f) >
				50.0f * map->pdf({ 0.0f, 0.2f, 0.98f }, 30.0f), "the density is high toward the sun, low elsewhere");
		} else {
			check(false, "a map with a sun can be sampled");
		}

		// The floor and the ball; and the floor alone, whose light is the sky's
		// alone: no shadow, no sun reflected off the ball (a caustic, which only
		// the bounces can find), so its noise is the sampling's.
		raytrail::Registry sun_reg, floor_reg;
		add_shape(sun_reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 200, 200, 200 }, 1.0f, 0.0f);
		add_shape(sun_reg, Shape3DComponent::Sphere, { 0.6f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, raytrail::Color{ 120, 170, 230 }, 0.4f, 0.0f);
		add_shape(floor_reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 200, 200, 200 }, 1.0f, 0.0f);
		raytrail::systems::transform_update(sun_reg);
		raytrail::systems::transform_update(floor_reg);
		raytrail::systems::RaytracerSystem tracer;
		tracer.max_bounces = 4;
		tracer.firefly_clamp = 0.0f; // the rare bright samples the bounces alone need
		const auto use_sky = [&](const std::string& map, raytrail::Registry& reg) {
			raytrail::scene::Environment env;
			env.map = map;
			env.ambient = 0.0f;
			raytrail::scene::set_environment(reg, env);
			tracer.prepare_cpu_scene(reg);
		};
		// The mean luminance of `n` samples of each of a few pixels of the floor
		// (the ball's shadow among them), its standard error, and the noise: one
		// sample's spread within a pixel, and that over the mean.
		struct SunEstimate { double mean = 0.0, error = 0.0, noise = 0.0, relative = 0.0; };
		const auto sun_estimate = [&](const Techniques& t, int n) {
			tracer.techniques = t;
			double sum = 0.0, variance = 0.0;
			int pixels = 0;
			for (int y = 22; y < h; y += 4) {
				for (int x = 6; x < w; x += 13) {
					double s1 = 0.0, s2 = 0.0;
					for (int k = 0; k < n; ++k) {
						const double l = raytrail::raytracing::luminance(tracer.sample_pixel(camera, eye, x, y, w, h, k));
						s1 += l;
						s2 += l * l;
					}
					const double m = s1 / n;
					sum += m;
					variance += std::max(0.0, s2 / n - m * m);
					++pixels;
				}
			}
			SunEstimate e;
			e.mean = sum / pixels;
			e.error = std::sqrt(variance / n) / pixels;
			e.noise = std::sqrt(variance / pixels);
			e.relative = e.mean > 0.0 ? e.noise / e.mean : 0.0;
			return e;
		};
		const auto sun_agree = [](const SunEstimate& a, const SunEstimate& b) {
			return std::abs(a.mean - b.mean) <= 4.0 * std::sqrt(a.error * a.error + b.error * b.error);
		};
		Techniques no_nee, no_mis;
		no_nee.nee = false;
		no_mis.mis = false;

		// The same light every way (a sun wide enough for the bounces alone to find it now and then).
		use_sky(wide_sun, sun_reg);
		const SunEstimate wide_mis = sun_estimate(Techniques{}, 512), wide_split = sun_estimate(no_mis, 512),
			wide_bounces = sun_estimate(no_nee, 4096);
		std::printf("[path_record] a floor under a sky with a sun (mean +- error, noise): %.4f +- %.4f, %.3f sampling the sky with "
			"multiple importance sampling, %.4f +- %.4f, %.3f without it, %.4f +- %.4f, %.3f by the bounces alone\n",
			wide_mis.mean, wide_mis.error, wide_mis.noise, wide_split.mean, wide_split.error, wide_split.noise,
			wide_bounces.mean, wide_bounces.error, wide_bounces.noise);
		check(wide_mis.mean > 0.0 && sun_agree(wide_mis, wide_split) && sun_agree(wide_mis, wide_bounces),
			"the sky's map sampled as a light: the same light as by the bounces alone, with or without multiple importance sampling");
		check(wide_bounces.noise > 3.0 * wide_mis.noise, "and far less noise than by the bounces alone");

		// A small sun, as a photographed one, over the floor alone: sampled, about
		// as noisy as the gradient sky (for their light); found by the bounces
		// alone, many times noisier.
		use_sky(small_sun, floor_reg);
		const SunEstimate small_mis = sun_estimate(Techniques{}, 256), small_bounces = sun_estimate(no_nee, 256);
		use_sky("", floor_reg);
		const SunEstimate gradient = sun_estimate(Techniques{}, 256);
		std::printf("[path_record] a floor's noise over its light (one sample's spread over the mean): %.3f under a small sun "
			"sampled as a light, %.3f found by the bounces alone, %.3f under the gradient sky\n", small_mis.relative,
			small_bounces.relative, gradient.relative);
		check(small_mis.relative < 2.0 * gradient.relative, "a sky with a small sun, sampled: about as noisy as the gradient");
		check(small_bounces.relative > 10.0 * small_mis.relative, "unsampled, many times noisier");

		// What the paths show: the sky's shadow rays keep a share of its light, and
		// the bounces that leave the scene count the rest; every path still adds up.
		use_sky(wide_sun, sun_reg);
		tracer.techniques = Techniques{};
		bool sky_shadow = false, sky_share = false, sky_sums = true;
		for (int k = 0; k < 64; ++k) {
			const PathRecord r = tracer.inspect_pixel(camera, eye, w / 2 + (k % 5) - 2, h - 4, w, h, k);
			sky_sums = sky_sums && near(recombined(r), r.radiance);
			for (size_t i = 0; i < r.vertices.size(); ++i) {
				for (const ShadowSample& sh : r.vertices[i].shadows)
					sky_shadow = sky_shadow || (sh.light == ShadowSample::Light::Environment && sh.mis > 0.0f && sh.mis < 1.0f);
				if (i > 0 && r.vertices[i].hit == PathVertex::Hit::Sky)
					sky_share = sky_share || (r.vertices[i].counted && r.vertices[i].mis > 0.0f && r.vertices[i].mis < 1.0f);
			}
		}
		check(sky_shadow && sky_share, "the sky's shadow rays and the bounces that leave the scene each count a share of its light");
		check(sky_sums, "every path under the sun adds up to its sample, shares included");
		std::remove(wide_sun.c_str());
		std::remove(small_sun.c_str());
	}

	// What the inspector traces to show a pixel's samples, timed for information.
	{
		const auto t0 = std::chrono::steady_clock::now();
		int rays = 0;
		for (int k = 0; k < 128; ++k) rays += static_cast<int>(rt.inspect_pixel(camera, eye, w / 2, h - 3, w, h, k).vertices.size());
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		std::printf("[path_record] 128 samples of one pixel traced in %.2f ms (%d rays and their shadow rays)\n", ms, rays);
	}

	std::printf("[path_record] %d paths checked\n", paths);
	if (s_failures == 0) {
		std::printf("[path_record] PASSED\n");
		return 0;
	}
	std::printf("[path_record] %d check(s) FAILED\n", s_failures);
	return 1;
}
