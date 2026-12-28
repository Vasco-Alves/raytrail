// Dev tool: checks that the real-time views light a scene as the path tracer
// does. It draws a few small scenes with render::render_world and with the path
// tracer, on the CPU and on the GPU, and compares the colours at points of each.
// The views have their own copy of the tracer's formulas (lighting.fs), and the
// GPU's tracer another (raytracer.comp), so a change to one side alone shows here:
// run it after touching the BRDF, a light's units or falloff, how a colour becomes
// light, or the tone curve, on any of them.
//
// Each scene twice: with spheres, and with coarse balls of triangles in their
// place, turned and squashed. A model looks smooth because the normals of its
// vertices are mixed over each triangle: by the GPU itself in the views, and by the
// tracer where a ray meets it.
//
// The scenes hold what both can work out: a row of balls too far apart to light
// one another, nothing between them and their light. There the two agree to a
// level or two of 255, and under an HDR sky to a few (nine harmonics stand for
// all of it: render/sky_light.hpp). What takes following rays isn't here:
// shadows on other objects, reflections (a metal's of the sky included), glass.
//
// The views need a GL 3.3 context, so it opens a hidden window and, as
// shader_check, stays out of CTest. It prints each scene's largest difference,
// and RASTER_CHECK_OK (exit code 0) when all are within their tolerance.

#include <raylib.h>
#include <raymath.h>

#include <raytrail/assets/assets.hpp>
#include <raytrail/core/engine.hpp>
#include <raytrail/core/vfs.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/render/renderer.hpp>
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
using raytrail::scene::Environment;
using raytrail::systems::RaytracerSystem;

namespace {

	constexpr int kWidth = 480, kHeight = 64;
	constexpr float kSpacing = 6.0f; // between the balls' centres, their radius being 1
	constexpr float kEye = 60.0f;    // the camera's distance: far, so that it sees them all alike

	struct Ball {
		raytrail::Color color;
		float roughness = 1.0f, metallic = 0.0f, emission = 0.0f;
		bool material = true; // false: the shape's colour alone, without a MaterialComponent
	};

	struct Scene {
		const char* name;
		std::vector<Ball> balls;
		// Lit by its sky, or else by a lamp at `from` or a sun shining from that way.
		enum Light { Sky, Lamp, Sun } light = Sky;
		Vector3 from = {};
		float intensity = 1.0f; // the lamp's or the sun's
		Environment sky = {};
		float exposure = 0.6f;
		float tolerance = 3.0f; // levels of 255, per channel
	};

	raytrail::Entity add(const char* name, Vector3 position, Vector3 rotation = {}, Vector3 scale = { 1.0f, 1.0f, 1.0f }) {
		auto e = raytrail::get_registry().create_entity();
		TransformComponent t;
		t.position = position;
		t.rotation = rotation;
		t.scale = scale;
		e.add_component(t);
		e.add_component(TagComponent{ name });
		return e;
	}

	float ball_x(size_t i, size_t count) { return (static_cast<float>(i) - 0.5f * static_cast<float>(count - 1)) * kSpacing; }

	// A ball of radius 1 with few faces, 16 around and 10 from pole to pole, each of
	// its vertices with the round ball's normal there: written as a file and loaded.
	raytrail::assets::ModelId coarse_ball(const std::string& path) {
		constexpr int kAround = 16, kDown = 10;
		std::ofstream file(path);
		for (int i = 0; i <= kDown; ++i) {
			for (int j = 0; j < kAround; ++j) {
				const float theta = PI * static_cast<float>(i) / kDown, phi = 2.0f * PI * static_cast<float>(j) / kAround;
				const Vector3 p = { std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
				file << "v " << p.x << ' ' << p.y << ' ' << p.z << "\nvn " << p.x << ' ' << p.y << ' ' << p.z << '\n';
			}
		}
		const auto triangle = [&](int a, int b, int c) {
			file << 'f';
			for (const int k : { a, b, c }) file << ' ' << k + 1 << "//" << k + 1;
			file << '\n';
		};
		for (int i = 0; i < kDown; ++i) {
			for (int j = 0; j < kAround; ++j) {
				const int a = i * kAround + j, b = i * kAround + (j + 1) % kAround;
				if (i > 0) triangle(a, b, a + kAround);
				if (i + 1 < kDown) triangle(b, b + kAround, a + kAround);
			}
		}
		file.close();
		return raytrail::assets::load_model(path.c_str());
	}

	// With `model`, that one in the spheres' place.
	void build(const Scene& scene, raytrail::assets::ModelId model) {
		auto& reg = raytrail::get_registry();
		reg.clear();
		raytrail::scene::set_environment(reg, scene.sky);
		for (size_t i = 0; i < scene.balls.size(); ++i) {
			const Ball& b = scene.balls[i];
			const Vector3 at = { ball_x(i, scene.balls.size()), 0.0f, 0.0f };
			auto e = model.handle ? add("Ball", at, { 25.0f, 40.0f, 15.0f }, { 1.05f, 0.9f, 1.2f }) : add("Ball", at);
			if (model.handle) {
				e.add_component(Model3DComponent{ model, b.color });
			} else {
				Shape3DComponent shape;
				shape.type = Shape3DComponent::Sphere;
				shape.color = b.color;
				e.add_component(shape);
			}
			if (!b.material) continue;
			MaterialComponent m;
			m.albedo = b.color;
			m.roughness = b.roughness;
			m.metallic = b.metallic;
			m.emission_power = b.emission;
			e.add_component(m);
		}
		if (scene.light == Scene::Lamp) {
			LightComponent l;
			l.color = raytrail::Color{ 255, 200, 150 };
			l.intensity = scene.intensity;
			l.radius = 0.0f;
			add("Lamp", scene.from).add_component(l);
		} else if (scene.light == Scene::Sun) {
			DirectionalLightComponent l;
			l.color = raytrail::Color{ 255, 240, 200 };
			l.intensity = scene.intensity;
			l.angular_radius = 0.0f;
			// It shines along its z axis: turned about x and then y, away from there.
			const Vector3 d = Vector3Normalize(scene.from);
			add("Sun", Vector3Scale(d, 20.0f), { std::asin(d.y) * RAD2DEG, std::atan2(-d.x, -d.z) * RAD2DEG, 0.0f }).add_component(l);
		}
		raytrail::systems::transform_update(reg);
	}

	// The scene as the Scene View and a game's raster view draw it, the top row first.
	Image draw(const Scene& scene, const CameraComponent& camera, const TransformComponent& eye) {
		RenderTexture2D target = LoadRenderTexture(kWidth, kHeight);
		raytrail::render::render_shadows({ 0.0f, 0.0f, 0.0f }); // around the balls: they shadow themselves
		BeginTextureMode(target);
		raytrail::render::clear_world(raytrail::Color::magenta); // (the sky covers it)
		raytrail::render::draw_sky(raytrail::scene::environment(raytrail::get_registry()), eye, camera, scene.exposure);
		raytrail::render::render_world(&eye, &camera, scene.exposure);
		EndTextureMode();
		Image image = LoadImageFromTexture(target.texture);
		ImageFlipVertical(&image); // a render texture is stored bottom-up
		UnloadRenderTexture(target);
		return image;
	}

	// The same, traced. The lights' scenes by their light alone, which takes no
	// chance; the sky's light is found by the bounces, many of them.
	Image trace(RaytracerSystem& tracer, const Scene& scene, const CameraComponent& camera, const TransformComponent& eye) {
		const bool by_sky = scene.light == Scene::Sky;
		tracer.exposure = scene.exposure;
		tracer.enable_indirect = tracer.enable_reflections = by_sky;
		tracer.preview_samples = by_sky ? 128 : 8;
		tracer.reset_accumulation(&raytrail::get_registry());
		while (tracer.get_sample_count() < tracer.preview_samples)
			tracer.on_update(raytrail::get_registry(), camera, eye);
		return LoadImageFromTexture(*tracer.get_texture());
	}

	// The mean colour of the 5 x 5 pixels around a point of the balls' plane.
	Vector3 level(const Image& image, float x, float y, float pixels_per_unit) {
		const int cx = static_cast<int>(std::lround(0.5f * kWidth + x * pixels_per_unit - 0.5f));
		const int cy = static_cast<int>(std::lround(0.5f * kHeight - y * pixels_per_unit - 0.5f));
		Vector3 sum{};
		for (int dy = -2; dy <= 2; ++dy) {
			for (int dx = -2; dx <= 2; ++dx) {
				const ::Color c = GetImageColor(image, cx + dx, cy + dy);
				sum.x += c.r;
				sum.y += c.g;
				sum.z += c.b;
			}
		}
		return { sum.x / 25.0f, sum.y / 25.0f, sum.z / 25.0f };
	}

	// Draws the scene, traces it with each tracer and compares them at five points of
	// every ball and between them, where the sky shows. False when some are too far
	// apart.
	bool agrees(std::vector<RaytracerSystem*> tracers, const Scene& scene, raytrail::assets::ModelId model) {
		build(scene, model);
		const float pixels_per_unit = kWidth / ((scene.balls.size() - 1) * kSpacing + 4.0f);
		CameraComponent camera;
		camera.target = { 0.0f, 0.0f, 0.0f };
		camera.fov = 2.0f * std::atan(0.5f * kHeight / pixels_per_unit / kEye) * RAD2DEG;
		TransformComponent eye;
		eye.position = { 0.0f, 0.0f, kEye };
		const Image drawn = draw(scene, camera, eye);
		bool all = true;
		for (RaytracerSystem* tracer : tracers) {
			const Image traced = trace(*tracer, scene, camera, eye);
			float worst = 0.0f;
			char where[160] = "";
			const auto compare = [&](const char* point, size_t ball, float x, float y) {
				const Vector3 a = level(drawn, x, y, pixels_per_unit), b = level(traced, x, y, pixels_per_unit);
				const float d = std::max({ std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.z - b.z) });
				if (d <= worst) return;
				worst = d;
				std::snprintf(where, sizeof(where), "%s ball %d: %.0f %.0f %.0f drawn, %.0f %.0f %.0f traced", point,
					static_cast<int>(ball) + 1, a.x, a.y, a.z, b.x, b.y, b.z);
			};
			for (size_t i = 0; i < scene.balls.size(); ++i) {
				const float x = ball_x(i, scene.balls.size());
				compare("the middle of", i, x, 0.0f);
				compare("the top of", i, x, 0.6f);
				compare("the bottom of", i, x, -0.6f);
				compare("the left of", i, x - 0.6f, 0.0f);
				compare("the right of", i, x + 0.6f, 0.0f);
				if (i + 1 < scene.balls.size()) compare("the sky after", i, x + 0.5f * kSpacing, 0.0f);
			}
			UnloadImage(traced);
			const bool ok = worst <= scene.tolerance;
			std::printf("%-6s %-22s %-7s %s %4.1f levels apart at most (%.0f allowed)%s%s\n", ok ? "ok" : "FAILED", scene.name,
				model.handle ? "models" : "spheres", tracer->current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU",
				worst, scene.tolerance, where[0] ? ", at " : "", where);
			all = all && ok;
		}
		UnloadImage(drawn);
		return all;
	}

}

int main() {
	SetTraceLogLevel(LOG_WARNING);
	raytrail::AppConfig config;
	config.title = "raster_check";
	config.width = config.height = 64;
	config.hidden = true;
	if (!raytrail::init(config) || !IsWindowReady()) {
		std::printf("RASTER_CHECK_FAIL: no window, so no GL context\n");
		return 1;
	}
	raytrail::vfs::mount("engine", RAYTRAIL_ENGINE_ASSETS);
	raytrail::render::init();

	const std::string model_file = (std::filesystem::temp_directory_path() / "raytrail_raster_check.obj").string();
	bool ok = true;
	{
		RaytracerSystem on_cpu, on_gpu;
		on_cpu.current_backend = raytrail::systems::RenderBackend::CPU;
		std::vector<RaytracerSystem*> tracers;
		for (RaytracerSystem* tracer : { &on_cpu, &on_gpu }) {
			tracer->on_start(kWidth, kHeight);
			tracer->accumulate = true;
			tracer->max_bounces = 4;
			tracer->firefly_clamp = 0.0f;
			if (tracer == &on_cpu || tracer->gpu_ready()) tracers.push_back(tracer);
			else std::printf("(without the GPU's tracer: this one can't run it)\n");
		}

		// Plastics from smooth to matte, metals, and a shape without a material.
		// The first is black: it shows its highlight alone.
		const std::vector<Ball> all = { { { 0, 0, 0 }, 0.0f }, { { 200, 80, 60 }, 0.0f }, { { 60, 120, 220 }, 0.4f }, { { 220, 220, 215 }, 1.0f },
			{ { 255, 190, 90 }, 0.5f, 1.0f }, { { 240, 240, 245 }, 1.0f, 1.0f }, { { 128, 128, 128 }, 1.0f, 0.0f, 0.0f, false } };
		// Under a sky, the rough ones that aren't metal: the views reflect it blurred.
		const std::vector<Ball> matte = { { { 200, 80, 60 }, 0.8f }, { { 60, 120, 220 }, 1.0f }, { { 255, 255, 255 }, 0.9f },
			{ { 40, 40, 40 }, 1.0f }, { { 128, 128, 128 }, 1.0f, 0.0f, 0.0f, false } };
		// Dark ones, for a light from behind: what they reflect at a grazing angle.
		const std::vector<Ball> dark = { { { 0, 0, 0 }, 0.4f }, { { 0, 0, 0 }, 0.7f }, { { 0, 0, 0 }, 1.0f }, { { 60, 40, 20 }, 0.5f },
			{ { 120, 80, 40 }, 0.6f, 1.0f } };
		const std::vector<Ball> glowing = { { { 255, 150, 60 }, 1.0f, 0.0f, 0.5f }, { { 90, 160, 255 }, 0.2f, 0.0f, 1.0f },
			{ { 255, 150, 60 }, 1.0f, 1.0f, 6.0f } };

		Environment night;
		night.intensity = 0.0f;
		Environment gradient; // the default one, without its ambient fill
		gradient.ambient = 0.0f;
		Environment filled;
		filled.horizon = { 0.9f, 0.5f, 0.3f };
		filled.zenith = { 0.1f, 0.2f, 0.6f };
		filled.intensity = 0.7f;
		filled.ambient = 0.5f;
		Environment map;
		map.map = RAYTRAIL_DEMO_SKY;
		map.rotation = 64.0f;

		// (The sun's highlights on the smooth ones are about as small as a pixel, which the
		// views take one sample of and the tracer many.)
		const Scene scenes[] = {
			{ .name = "a lamp", .balls = all, .light = Scene::Lamp, .from = { 4.0f, 6.0f, 20.0f }, .intensity = 500.0f, .sky = night },
			{ .name = "a lamp close by", .balls = all, .light = Scene::Lamp, .from = { 1.0f, 0.5f, 2.2f }, .intensity = 2.0f, .sky = night },
			{ .name = "a sun", .balls = all, .light = Scene::Sun, .from = { -0.3f, 0.4f, 0.85f }, .sky = night, .exposure = 1.2f, .tolerance = 4.0f },
			{ .name = "a sun from behind", .balls = dark, .light = Scene::Sun, .from = { 1.0f, 0.2f, -0.35f }, .intensity = 3.0f, .sky = night },
			{ .name = "surfaces that glow", .balls = glowing, .sky = night, .exposure = 0.4f },
			{ .name = "the gradient sky", .balls = matte, .sky = gradient },
			{ .name = "an ambient fill", .balls = matte, .sky = filled, .exposure = 1.0f },
			{ .name = "an HDR sky and its sun", .balls = matte, .sky = map, .tolerance = 6.0f },
		};
		const raytrail::assets::ModelId ball = coarse_ball(model_file);
		if (!ball.handle) {
			std::printf("FAILED: %s didn't load\n", model_file.c_str());
			ok = false;
		}
		for (const raytrail::assets::ModelId model : { raytrail::assets::ModelId{}, ball })
			for (const Scene& scene : scenes)
				ok = agrees(tracers, scene, model) && ok;
		raytrail::get_registry().clear();
		raytrail::assets::release(ball);
		std::error_code ignored;
		std::filesystem::remove(model_file, ignored);
		for (RaytracerSystem* tracer : { &on_cpu, &on_gpu }) tracer->on_stop();
	}

	raytrail::render::shutdown();
	CloseWindow();
	std::printf(ok ? "RASTER_CHECK_OK\n" : "RASTER_CHECK_FAIL\n");
	return ok ? 0 : 1;
}
