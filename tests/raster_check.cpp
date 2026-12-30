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
// reflections (a metal's of the sky included), glass.
//
// Then one model at a time, on a floor under a sun, with its shadow: models that a
// rasterizer shows wrong unless it takes care. One without normals; an open one,
// whose inside is seen and which the sun shines into; a mirrored one, its triangles
// the other way round; and one seen from inside. The open one again, from files that
// count in larger units and in smaller ones, makes the same picture.
//
// Then planes, which end where their scale says, to a ray as in a view: small ones on
// a floor whose edges are in sight, others that show their backs, with the sun on one
// side or the other, and a floor that runs to the horizon.
//
// Then a cube and a ball with the eye in them: a lamp there too; the sun outside, which
// doesn't get in; and glass, which hides nothing.
//
// Then the tracers alone, for where the rays that leave a surface start (ray_starts.cpp,
// for the GPU's): closed rooms under a bright sky are black inside, and a scene is as
// bright a thousand times bigger. And for how they sample the light of what glows
// (plane_lights.cpp, hard_shadows.cpp and, behind glass, glass_lights.cpp, for the GPU's):
// they draw the same random numbers, so they make the same picture, noise and all; and it's
// about as bright with hard shadows as with soft ones. And for those numbers (spread_samples.cpp,
// for the GPU's): with something of everything that takes them, spread evenly, independent, and
// one on each side of the line, the same picture; and spread, less noise, whenever it starts.
//
// Then the noise filter (noise_filter.cpp, for what it does to a picture by itself), on the
// samples of each tracer. Turned off it leaves no trace, and off, on or on one side of the
// split screen is only another way to show the same samples. On, the picture is nearer to the
// finished one, in the view, in RT Play and in an exported file. The GPU's filter is the one
// that filter_noise describes, each side of a comparison by itself; and what it takes the
// image's own samples to have seen is what they saw.
//
// Last, what the view shows of how it draws (render::Shown): a cube's face, from outside
// and from inside, and a plane's back, in the colours of their two triangles, and as far
// as they are. And that the GPU's time comes back.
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
#include <raytrail/render/gpu_timer.hpp>
#include <raytrail/render/noise_filter.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace raytrail::components;
using raytrail::scene::Environment;
using raytrail::systems::RaytracerSystem;

namespace {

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
		int samples = 128;      // traced per pixel, when it's lit by its sky
	};

	// A place whose colour is compared.
	struct Point {
		std::string name;
		Vector3 at;
	};

	// How a scene is looked at, and at what.
	struct View {
		int width, height;
		Vector3 eye, target;
		float fov;
		std::vector<Point> points;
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

	constexpr int kAround = 16, kDown = 10; // the coarse ball's faces, around it and from pole to pole

	// A vertex of the coarse ball, whose radius is 1: the row-th from its upper pole down.
	Vector3 vertex(int row, int column) {
		const float theta = PI * static_cast<float>(row) / kDown, phi = 2.0f * PI * static_cast<float>(column) / kAround;
		return { std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
	}

	// The middle of one of its faces, on a ball standing on the floor.
	Vector3 face(int row, int column) {
		Vector3 sum = { 0.0f, 4.0f, 0.0f };
		for (const int r : { row, row + 1 })
			for (const int c : { column, column + 1 }) sum = Vector3Add(sum, vertex(r, c));
		return Vector3Scale(sum, 0.25f);
	}

	// The triangles of its faces from that row down, two for each (one by the poles):
	// each corner's vertex, counted row by row.
	std::vector<int> corners(int first_row) {
		std::vector<int> all;
		for (int i = first_row; i < kDown; ++i) {
			for (int j = 0; j < kAround; ++j) {
				const int a = i * kAround + j, b = i * kAround + (j + 1) % kAround;
				if (i > 0) all.insert(all.end(), { a, b, a + kAround });
				if (i + 1 < kDown) all.insert(all.end(), { b, b + kAround, a + kAround });
			}
		}
		return all;
	}

	// The ball, written as an OBJ file and loaded. Its vertices have the round ball's
	// normals there, or none; from the fifth row down, it's a bowl. The units its file
	// counts in say how long its radius is.
	raytrail::assets::ModelId obj_ball(const std::string& path, bool normals, int first_row = 0, float radius = 1.0f) {
		std::ofstream file(path);
		file.precision(9); // so that what is read is what was written
		for (int i = 0; i <= kDown; ++i) {
			for (int j = 0; j < kAround; ++j) {
				const Vector3 p = vertex(i, j);
				file << "v " << radius * p.x << ' ' << radius * p.y << ' ' << radius * p.z << '\n';
				if (normals) file << "vn " << p.x << ' ' << p.y << ' ' << p.z << '\n';
			}
		}
		const std::vector<int> all = corners(first_row);
		for (size_t c = 0; c < all.size(); ++c) {
			file << (c % 3 == 0 ? "f " : " ") << all[c] + 1;
			if (normals) file << "//" << all[c] + 1;
			if (c % 3 == 2) file << '\n';
		}
		file.close();
		return raytrail::assets::load_model(path.c_str());
	}

	// The same as a glTF file, without normals: there its triangles share their vertices.
	raytrail::assets::ModelId gltf_ball(const std::string& path) {
		std::vector<Vector3> vertices;
		for (int i = 0; i <= kDown; ++i)
			for (int j = 0; j < kAround; ++j) vertices.push_back(vertex(i, j));
		std::vector<std::uint16_t> indices;
		for (const int c : corners(0)) indices.push_back(static_cast<std::uint16_t>(c));
		const size_t first = vertices.size() * sizeof(Vector3), second = indices.size() * sizeof(std::uint16_t);
		std::ofstream data(path + ".bin", std::ios::binary);
		data.write(reinterpret_cast<const char*>(vertices.data()), static_cast<std::streamsize>(first));
		data.write(reinterpret_cast<const char*>(indices.data()), static_cast<std::streamsize>(second));
		data.close();
		std::ofstream file(path);
		file << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
			<< R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"uri":")"
			<< std::filesystem::path(path).filename().string() << R"(.bin","byteLength":)" << first + second
			<< R"(}],"bufferViews":[{"buffer":0,"byteLength":)" << first << R"(},{"buffer":0,"byteOffset":)" << first
			<< R"(,"byteLength":)" << second << R"(}],"accessors":[{"bufferView":0,"componentType":5126,"count":)" << vertices.size()
			<< R"(,"type":"VEC3","min":[-1,-1,-1],"max":[1,1,1]},{"bufferView":1,"componentType":5123,"count":)" << indices.size()
			<< R"(,"type":"SCALAR"}]})";
		file.close();
		return raytrail::assets::load_model(path.c_str());
	}

	// An attic: a closed room under a gable roof, its eaves 35 degrees sharp.
	raytrail::assets::ModelId obj_attic(const std::string& path) {
		std::ofstream(path) << "v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv 0 0.7 -1\nv 0 0.7 1\n"
			"f 1 2 3\nf 1 3 4\nf 1 4 6\nf 1 6 5\nf 2 5 6\nf 2 6 3\nf 1 5 2\nf 4 3 6\n";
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

	// One model, a ball or part of it, standing on a floor.
	struct Stand {
		Scene scene; // its light: it has no balls
		raytrail::assets::ModelId model;
		Vector3 scale;
		View view;
	};

	void build(const Stand& stand) {
		build(stand.scene, {});
		Shape3DComponent floor;
		floor.type = Shape3DComponent::Plane;
		floor.color = { 200, 200, 200 };
		add("Floor", {}, {}, { 10.0f, 1.0f, 10.0f }).add_component(floor);
		auto e = add("Model", { 0.0f, 1.0f, 0.0f }, {}, stand.scale);
		e.add_component(Model3DComponent{ stand.model, { 220, 160, 90 } });
		MaterialComponent m;
		m.albedo = { 220, 160, 90 };
		m.roughness = 1.0f;
		e.add_component(m);
		raytrail::systems::transform_update(raytrail::get_registry());
	}

	// A shape, matte, or of glass, or that glows.
	void add_shape(const char* name, Shape3DComponent::Type type, raytrail::Color color, Vector3 at, Vector3 rotation, Vector3 scale,
		float transmission = 0.0f, float emission = 0.0f, float roughness = -1.0f, float metallic = 0.0f) {
		auto e = add(name, at, rotation, scale);
		Shape3DComponent shape;
		shape.type = type;
		shape.color = color;
		e.add_component(shape);
		MaterialComponent m;
		m.albedo = color;
		m.roughness = roughness >= 0.0f ? roughness : transmission > 0.0f ? 0.0f : 1.0f;
		m.metallic = metallic;
		m.transmission = transmission;
		m.emission_power = emission;
		e.add_component(m);
	}

	// The point that lies this way from the origin, on a cube or a ball round it, 2 units
	// from it to each side.
	Vector3 on_shape(Shape3DComponent::Type type, Vector3 way) {
		const float length = type == Shape3DComponent::Sphere ? Vector3Length(way)
			: std::max({ std::abs(way.x), std::abs(way.y), std::abs(way.z) });
		return Vector3Scale(way, 2.0f / length);
	}

	// A plane, as far from its middle to each side as its scale says.
	struct Flat {
		const char* name;
		raytrail::Color color;
		Vector3 at, rotation;
		float half_x, half_z;
	};

	// The planes, under the scene's light. The points of `view` are the first one's, given
	// by hand; by the middle of each side of the others go two more, one a little inside
	// it and one as far outside.
	void build(const Scene& scene, const std::vector<Flat>& planes, View& view) {
		build(scene, {});
		std::vector<raytrail::Entity> made;
		for (const Flat& plane : planes) {
			Shape3DComponent shape;
			shape.type = Shape3DComponent::Plane;
			shape.color = plane.color;
			made.push_back(add(plane.name, plane.at, plane.rotation, { plane.half_x, 1.0f, plane.half_z }));
			made.back().add_component(shape);
		}
		raytrail::systems::transform_update(raytrail::get_registry());
		for (size_t i = 1; i < planes.size(); ++i) {
			const Matrix m = made[i].get_component<TransformComponent>().model_matrix;
			const std::pair<const char*, Vector3> sides[] = { { "left", { -1, 0, 0 } }, { "right", { 1, 0, 0 } }, { "far", { 0, 0, -1 } }, { "near", { 0, 0, 1 } } };
			for (const auto& [side, middle] : sides) {
				const std::string which = std::string(planes[i].name) + "'s " + side + " side";
				view.points.push_back({ "inside " + which, Vector3Transform(Vector3Scale(middle, 0.75f), m) });
				view.points.push_back({ "outside " + which, Vector3Transform(Vector3Scale(middle, 1.25f), m) });
			}
		}
	}

	// The scene as the Scene View and a game's raster view draw it, the top row first.
	Image draw(const Scene& scene, const View& view, const CameraComponent& camera, const TransformComponent& eye) {
		RenderTexture2D target = LoadRenderTexture(view.width, view.height);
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
	Image trace(RaytracerSystem& tracer, const Scene& scene, const View& view, const CameraComponent& camera, const TransformComponent& eye) {
		const bool by_sky = scene.light == Scene::Sky;
		tracer.resize(view.width, view.height);
		tracer.exposure = scene.exposure;
		tracer.enable_indirect = tracer.enable_reflections = by_sky;
		tracer.preview_samples = by_sky ? scene.samples : 8;
		tracer.reset_accumulation(&raytrail::get_registry());
		while (tracer.get_sample_count() < tracer.preview_samples)
			tracer.on_update(raytrail::get_registry(), camera, eye);
		return LoadImageFromTexture(*tracer.get_texture());
	}

	// The mean colour of the 5 x 5 pixels around that place of the image. (Between two
	// pixels, as many of the balls' points are, it's the second, whatever the rounding.)
	Vector3 level(const Image& image, const Vector2& place) {
		const int cx = static_cast<int>(std::floor(place.x + 0.01f)), cy = static_cast<int>(std::floor(place.y + 0.01f));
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

	// Draws the scene that was built, traces it with each tracer and compares them at
	// the view's points. False when some are too far apart.
	bool agrees(const std::vector<RaytracerSystem*>& tracers, const Scene& scene, const char* shapes, const View& view) {
		CameraComponent camera;
		camera.target = view.target;
		camera.fov = view.fov;
		TransformComponent eye;
		eye.position = view.eye;
		const Camera3D seen = { view.eye, view.target, { 0.0f, 1.0f, 0.0f }, view.fov, CAMERA_PERSPECTIVE };
		const Image drawn = draw(scene, view, camera, eye);
		bool all = true;
		for (RaytracerSystem* tracer : tracers) {
			const Image traced = trace(*tracer, scene, view, camera, eye);
			float worst = 0.0f;
			char where[160] = "";
			for (const Point& point : view.points) {
				const Vector2 place = GetWorldToScreenEx(point.at, seen, view.width, view.height);
				const Vector3 a = level(drawn, place), b = level(traced, place);
				const float d = std::max({ std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.z - b.z) });
				if (d <= worst) continue;
				worst = d;
				std::snprintf(where, sizeof(where), ", at %s: %.0f %.0f %.0f drawn, %.0f %.0f %.0f traced", point.name.c_str(),
					a.x, a.y, a.z, b.x, b.y, b.z);
			}
			UnloadImage(traced);
			const bool ok = worst <= scene.tolerance;
			std::printf("%-6s %-35s %-7s %s %5.1f levels apart at most (%.0f allowed)%s\n", ok ? "ok" : "FAILED", scene.name, shapes,
				tracer->current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU", worst, scene.tolerance, where);
			all = all && ok;
		}
		UnloadImage(drawn);
		return all;
	}

	// The scene that was built, traced: its mean level, and that of its brightest pixel.
	struct Brightness {
		float mean = 0.0f;
		int most = 0;
	};
	Image trace(RaytracerSystem& tracer, const Scene& scene, const View& view) {
		CameraComponent camera;
		camera.target = view.target;
		camera.fov = view.fov;
		TransformComponent eye;
		eye.position = view.eye;
		return trace(tracer, scene, view, camera, eye);
	}
	Image draw(const Scene& scene, const View& view) {
		CameraComponent camera;
		camera.target = view.target;
		camera.fov = view.fov;
		TransformComponent eye;
		eye.position = view.eye;
		return draw(scene, view, camera, eye);
	}
	Brightness brightness(const Image& image) {
		Brightness b;
		for (int y = 0; y < image.height; ++y) {
			for (int x = 0; x < image.width; ++x) {
				const ::Color c = GetImageColor(image, x, y);
				b.mean += static_cast<float>(c.r + c.g + c.b) / static_cast<float>(3 * image.width * image.height);
				b.most = std::max({ b.most, static_cast<int>(c.r), static_cast<int>(c.g), static_cast<int>(c.b) });
			}
		}
		return b;
	}
	Brightness brightness(RaytracerSystem& tracer, const Scene& scene, const View& view) {
		const Image image = trace(tracer, scene, view);
		const Brightness b = brightness(image);
		UnloadImage(image);
		return b;
	}

	// How much of two pictures is over a level apart, from 0 to 1.
	float apart(const Image& a, const Image& b) {
		int count = 0;
		for (int y = 0; y < a.height; ++y) {
			for (int x = 0; x < a.width; ++x) {
				const ::Color p = GetImageColor(a, x, y), q = GetImageColor(b, x, y);
				if (std::max({ std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b) }) > 1) ++count;
			}
		}
		return static_cast<float>(count) / static_cast<float>(a.width * a.height);
	}

	// How far two pictures are from each other, in levels.
	float distance(const Image& a, const Image& b) {
		double sum = 0.0;
		for (int y = 0; y < a.height; ++y) {
			for (int x = 0; x < a.width; ++x) {
				const ::Color p = GetImageColor(a, x, y), q = GetImageColor(b, x, y);
				const double r = p.r - q.r, g = p.g - q.g, d = p.b - q.b;
				sum += r * r + g * g + d * d;
			}
		}
		return static_cast<float>(std::sqrt(sum / (3.0 * a.width * a.height)));
	}

	// How many of two pictures' pixels are not the same, in the columns from one to another.
	int different(const Image& a, const Image& b, int from, int to) {
		int count = 0;
		for (int y = 0; y < a.height; ++y)
			for (int x = from; x < to; ++x)
				if (!ColorIsEqual(GetImageColor(a, x, y), GetImageColor(b, x, y))) ++count;
		return count;
	}

	// Some columns of what the noise filter works from.
	raytrail::render::NoisyImage columns(const raytrail::render::NoisyImage& all, int from, int to) {
		raytrail::render::NoisyImage part = all;
		part.width = to - from;
		const auto cut = [&](const auto& whole, auto& some) {
			some.clear();
			for (int y = 0; y < all.height; ++y)
				some.insert(some.end(), whole.begin() + y * all.width + from, whole.begin() + y * all.width + to);
		};
		cut(all.light, part.light);
		cut(all.own_albedo, part.own_albedo);
		cut(all.own_seen, part.own_seen);
		cut(all.albedo, part.albedo);
		cut(all.seen, part.seen);
		cut(all.faces, part.faces);
		cut(all.ground, part.ground);
		cut(all.ground_squares, part.ground_squares);
		return part;
	}

	// Draws an image filtered on the CPU from its column `from` on, as the tracers show theirs.
	void draw_filtered(Image& picture, int from, const raytrail::render::NoisyImage& noisy, float exposure) {
		const std::vector<Vector3> light = raytrail::render::filter_noise(noisy);
		const auto level_of = [exposure](float v) {
			const float c = v * exposure, curve = c * (2.51f * c + 0.03f) / (c * (2.43f * c + 0.59f) + 0.14f);
			return static_cast<unsigned char>(std::sqrt(std::clamp(curve, 0.0f, 1.0f)) * 255.0f + 0.5f);
		};
		for (int y = 0; y < noisy.height; ++y) {
			for (int x = 0; x < noisy.width; ++x) {
				const Vector3& c = light[static_cast<size_t>(y) * noisy.width + x];
				ImageDrawPixel(&picture, from + x, y, { level_of(c.x), level_of(c.y), level_of(c.z), 255 });
			}
		}
	}

	// The noise filter on the scene that was built, traced by the GPU and by the CPU.
	bool filters_noise(const Scene& scene, const View& view, const std::string& file) {
		using Compare = RaytracerSystem::Compare;
		using raytrail::systems::RenderBackend;
		auto& reg = raytrail::get_registry();
		CameraComponent camera;
		camera.target = view.target;
		camera.fov = view.fov;
		TransformComponent eye;
		eye.position = view.eye;
		bool all = true;
		std::string who;
		const auto tell = [&](bool ok, const char* format, auto... values) {
			std::printf("%-6s the noise filter, %s: ", ok ? "ok" : "FAILED", who.c_str());
			std::printf(format, values...);
			std::printf("\n");
			all = all && ok;
		};
		Image finished{}, by_gpu{};
		for (const RenderBackend backend : { RenderBackend::GPU, RenderBackend::CPU }) {
			who = backend == RenderBackend::GPU ? "GPU" : "CPU";
			// Two tracers from their first sample, so that they take the same: one never filters.
			RaytracerSystem plain, tracer;
			for (RaytracerSystem* t : { &plain, &tracer }) {
				t->current_backend = backend;
				t->on_start(view.width, view.height);
				t->aperture = 0.05f;
				t->focus_distance = 6.5f;
				t->play_samples_per_frame = scene.samples;
			}
			tracer.noise_filter = true;
			std::vector<Image> pictures;
			const auto keep = [&](const Image& image) {
				pictures.push_back(image);
				return image;
			};
			const Image noisy = keep(trace(plain, scene, view)), clean = keep(trace(tracer, scene, view));
			if (!tracer.can_filter()) {
				tell(false, "%s", "it can't");
				break;
			}

			// The same samples, shown another way.
			const int middle = view.width / 2;
			const auto restarts = tracer.get_restart_count();
			const auto show = [&](bool filter, Compare compare) {
				tracer.noise_filter = filter;
				tracer.compare = compare;
				tracer.on_update(reg, camera, eye);
				return keep(LoadImageFromTexture(*tracer.get_texture()));
			};
			const Image off = show(false, Compare::None), split = show(false, Compare::Filter), other = show(true, Compare::Filter), on = show(true, Compare::None);
			// (The CPU rounds the tone curve its own way.)
			const int left = backend == RenderBackend::GPU ? different(off, noisy, 0, view.width) : static_cast<int>(apart(off, noisy) * view.width * view.height);
			tell(left == 0, "turned off, %d pixels are not as if it had never been on", left);
			const int wrong = different(split, off, 0, middle) + different(split, clean, middle, view.width)
				+ different(other, clean, 0, middle) + different(other, off, middle, view.width) + different(on, clean, 0, view.width);
			tell(wrong == 0 && tracer.get_restart_count() == restarts, "on one side, on the other and on again, %d pixels are not the same samples', and it started over %d times",
				wrong, static_cast<int>(tracer.get_restart_count() - restarts));

			if (!finished.data) {
				Scene many = scene;
				many.samples = 512;
				finished = trace(plain, many, view);
			}
			const auto nearer = [&](const char* where, const Image& without, const Image& with) {
				const float before = distance(without, finished), after = distance(with, finished);
				tell(after < 0.5f * before, "%s is %.2f levels from the finished picture, and %.2f without it", where, after, before);
			};
			nearer("the view", noisy, clean);

			// A frame of a game; and the view without accumulating, a sample at a time.
			for (RaytracerSystem* t : { &plain, &tracer }) {
				t->render_realtime_frame(reg, camera, eye);
				keep(LoadImageFromTexture(*t->get_texture()));
			}
			nearer("a frame of RT Play", pictures[pictures.size() - 2], pictures.back());
			for (RaytracerSystem* t : { &plain, &tracer }) {
				t->accumulate = false;
				for (int i = 0; i < 3; ++i) t->on_update(reg, camera, eye);
				keep(LoadImageFromTexture(*t->get_texture()));
				t->accumulate = true;
			}
			nearer("a sample alone", pictures[pictures.size() - 2], pictures.back());

			// It filters again only with an eighth more samples: after 18, at 20. If 19 turn out to
			// be all there will be, as when the setting comes down to them, they all count.
			tracer.compare = Compare::None;
			tracer.preview_samples = 40;
			tracer.reset_accumulation(&reg);
			while (tracer.get_sample_count() < 19) tracer.on_update(reg, camera, eye);
			tracer.preview_samples = 19;
			tracer.on_update(reg, camera, eye);
			const Image last = keep(LoadImageFromTexture(*tracer.get_texture()));
			show(false, Compare::None);
			const int stale = different(last, show(true, Compare::None), 0, view.width);
			tell(stale == 0 && tracer.get_sample_count() == 19, "cut short at %d samples, %d pixels are filtered from fewer", tracer.get_sample_count(), stale);

			// Against the filter on the CPU, each side of a comparison of techniques by itself;
			// and the file that is exported.
			tracer.compare = Compare::Nee;
			const Image sides = keep(trace(tracer, scene, view));
			const raytrail::render::NoisyImage from = tracer.noisy_image();
			Image twin = GenImageColor(view.width, view.height, BLACK);
			draw_filtered(twin, 0, columns(from, 0, middle), scene.exposure);
			draw_filtered(twin, middle, columns(from, middle, view.width), scene.exposure);
			keep(twin);
			const float by = distance(sides, twin), part = apart(sides, twin);
			tell(by < 0.5f && part < 0.005f, "%.3f levels from what filter_noise makes of the same, %.2f%% of it more than one", by, 100.0f * part);
			const bool saved = tracer.export_to_png(file);
			const Image exported = keep(LoadImage(file.c_str()));
			const int lost = saved && exported.width == view.width && exported.height == view.height ? different(sides, exported, 0, view.width) : -1;
			tell(lost == 0, "%d pixels of the exported file are not the view's", lost);

			if (!by_gpu.data) {
				by_gpu = ImageCopy(clean);
			} else {
				const float share = apart(by_gpu, clean), brighter = brightness(clean).mean - brightness(by_gpu).mean;
				tell(share < 0.02f && std::abs(brighter) < 0.1f, "%.2f%% of the tracers' pictures apart, %.4f levels their means", 100.0f * share, brighter);
			}
			for (const Image& picture : pictures) UnloadImage(picture);
			plain.on_stop();
			tracer.on_stop();
		}
		UnloadImage(finished);
		UnloadImage(by_gpu);
		return all;
	}

	// The filter's guides follow the image's own samples from one mirror or glass to the next,
	// by the same random numbers. In the scene that was built, with nothing else but the sky
	// and what glows, they see all of its light: with none but what the bounces find; and with
	// numbers drawn at each mirror for a light that it only shows by its reflection.
	bool guides_follow(const Scene& scene, const View& view) {
		struct Way {
			const char* name;
			bool nee, bounces;
		};
		bool all = true;
		for (const auto backend : { raytrail::systems::RenderBackend::GPU, raytrail::systems::RenderBackend::CPU }) {
			for (const Way& way : { Way{ "with no light drawn", false, true }, Way{ "with its light drawn", true, true }, Way{ "without global illumination", true, false } }) {
				RaytracerSystem tracer;
				tracer.current_backend = backend;
				tracer.on_start(view.width, view.height);
				tracer.exposure = scene.exposure;
				tracer.noise_filter = true;
				tracer.techniques.nee = way.nee;
				tracer.techniques.mis = false;
				tracer.enable_indirect = way.bounces;
				tracer.max_bounces = 8;
				tracer.preview_samples = scene.samples;
				CameraComponent camera;
				camera.target = view.target;
				camera.fov = view.fov;
				TransformComponent eye;
				eye.position = view.eye;
				tracer.reset_accumulation(&raytrail::get_registry());
				while (tracer.get_sample_count() < tracer.preview_samples) tracer.on_update(raytrail::get_registry(), camera, eye);
				const raytrail::render::NoisyImage image = tracer.noisy_image();
				size_t lost = 0;
				for (size_t i = 0; i < image.light.size(); ++i) {
					const Vector4 &light = image.light[i], &seen = image.own_seen[i];
					const float most = std::max({ light.x, light.y, light.z }), off = std::max({ std::abs(light.x - seen.x), std::abs(light.y - seen.y), std::abs(light.z - seen.z) });
					if (off > 0.01f * most + 1e-4f) ++lost;
				}
				const float part = image.light.empty() ? 1.0f : static_cast<float>(lost) / static_cast<float>(image.light.size());
				const bool ok = part < 0.01f;
				std::printf("%-6s the noise filter's guides, %s, %s: %.2f%% of the pixels saw another light than their guides\n", ok ? "ok" : "FAILED",
					backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU", way.name, 100.0f * part);
				all = all && ok;
				tracer.on_stop();
			}
		}
		return all;
	}

	// A shape's square face, 2 units each side, that the eye has in front, along z.
	struct Face {
		const char* name;
		Shape3DComponent::Type type;
		Vector3 rotation; // the shape's, which is at the origin
		float z, eye_z;
	};

	// That face, drawn to show its triangles, and its distances.
	bool shows_how_it_draws(const Face& face) {
		auto& reg = raytrail::get_registry();
		reg.clear();
		add_shape(face.name, face.type, raytrail::Color::white, {}, face.rotation, { 1.0f, 1.0f, 1.0f });
		raytrail::systems::transform_update(reg);
		CameraComponent camera;
		camera.target = { 0.0f, 0.0f, face.z };
		camera.fov = 70.0f;
		TransformComponent eye;
		eye.position = { 0.0f, 0.0f, face.eye_z };
		const Camera3D seen = { eye.position, { 0.0f, 0.0f, face.z }, { 0.0f, 1.0f, 0.0f }, camera.fov, CAMERA_PERSPECTIVE };
		constexpr int kSide = 200;
		RenderTexture2D target = LoadRenderTexture(kSide, kSide);
		raytrail::render::GpuTimer timer;
		const auto draw = [&](raytrail::render::Shown shown) {
			timer.begin();
			BeginTextureMode(target);
			raytrail::render::clear_world(raytrail::Color::black);
			raytrail::render::render_world(&eye, &camera, 0.6f, 0.0f, shown);
			EndTextureMode();
			timer.end();
			Image image = LoadImageFromTexture(target.texture);
			ImageFlipVertical(&image);
			return image;
		};
		const auto at = [&](const Image& image, float x, float y) {
			return level(image, GetWorldToScreenEx({ x, y, face.z }, seen, kSide, kSide));
		};
		const auto apart = [](Vector3 a, Vector3 b) { return std::max({ std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.z - b.z) }); };

		// It's two triangles, whichever way it's cut: by the middle of its four sides there
		// are two colours, each twice.
		const Image triangles = draw(raytrail::render::Shown::Triangles);
		const Vector3 up = at(triangles, 0.0f, 0.7f), down = at(triangles, 0.0f, -0.7f), left = at(triangles, -0.7f, 0.0f), right = at(triangles, 0.7f, 0.0f);
		const bool one_cut = apart(up, left) < 3.0f && apart(down, right) < 3.0f, other_cut = apart(up, right) < 3.0f && apart(down, left) < 3.0f;
		const bool two = (one_cut || other_cut) && apart(up, down) > 10.0f;
		// The whole face is as far along the way the camera looks, its corners too.
		const Image distances = draw(raytrail::render::Shown::Distances);
		const float expected = 255.0f / (1.0f + (face.eye_z - face.z) / 10.0f);
		const float middle = at(distances, 0.0f, 0.0f).x, corner = at(distances, 0.8f, 0.8f).x;
		const bool far = std::abs(middle - expected) < 1.0f && std::abs(corner - expected) < 1.0f;
		// (The images were read back, so the GPU has finished: only the driver may still be at it.)
		float ms = timer.ms();
		for (int i = 0; i < 200 && ms < 0.0f; ++i) {
			WaitTime(0.005);
			ms = timer.ms();
		}
		std::printf("%-6s %s: its two triangles, each in its colour\n", two ? "ok" : "FAILED", face.name);
		std::printf("%-6s %s: how far it is, %.0f in its middle, %.0f by its corner (%.0f expected)\n", far ? "ok" : "FAILED", face.name, middle, corner, expected);
		std::printf("%-6s %s: the GPU's time for it, %.3f ms\n", ms > 0.0f ? "ok" : "FAILED", face.name, ms);
		UnloadImage(triangles);
		UnloadImage(distances);
		UnloadRenderTexture(target);
		timer.unload();
		return two && far && ms > 0.0f;
	}

	// A row of balls: five points of each, and one between it and the next, where the
	// sky shows.
	View row(const std::vector<Ball>& balls) {
		constexpr int kWidth = 480, kHeight = 64;
		const float pixels_per_unit = kWidth / ((balls.size() - 1) * kSpacing + 4.0f);
		View view = { kWidth, kHeight, { 0.0f, 0.0f, kEye }, {}, 2.0f * std::atan(0.5f * kHeight / pixels_per_unit / kEye) * RAD2DEG, {} };
		for (size_t i = 0; i < balls.size(); ++i) {
			const float x = ball_x(i, balls.size());
			const std::string ball = " of ball " + std::to_string(i + 1);
			view.points.push_back({ "the middle" + ball, { x, 0.0f, 0.0f } });
			view.points.push_back({ "the top" + ball, { x, 0.6f, 0.0f } });
			view.points.push_back({ "the bottom" + ball, { x, -0.6f, 0.0f } });
			view.points.push_back({ "the left" + ball, { x - 0.6f, 0.0f, 0.0f } });
			view.points.push_back({ "the right" + ball, { x + 0.6f, 0.0f, 0.0f } });
			if (i + 1 < balls.size()) view.points.push_back({ "the sky after ball " + std::to_string(i + 1), { x + 0.5f * kSpacing, 0.0f, 0.0f } });
		}
		return view;
	}

}

int main() {
	SetTraceLogLevel(LOG_WARNING);
	raytrail::AppConfig config;
	config.title = "raster_check";
	config.width = config.height = 64;
	config.hidden = true;
	if (!raytrail::init(config)) {
		std::printf("RASTER_CHECK_FAIL: no window, so no GL context\n");
		return 1;
	}
	raytrail::vfs::mount("engine", RAYTRAIL_ENGINE_ASSETS);
	raytrail::render::init();

	// The models' files (a folder for each run: two can go at once, on two GPUs)
	const std::filesystem::path folder = std::filesystem::temp_directory_path()
		/ ("raytrail_raster_check_" + std::to_string(std::random_device{}()));
	std::filesystem::create_directories(folder);
	bool ok = true;
	{
		RaytracerSystem on_cpu, on_gpu;
		on_cpu.current_backend = raytrail::systems::RenderBackend::CPU;
		std::vector<RaytracerSystem*> tracers;
		for (RaytracerSystem* tracer : { &on_cpu, &on_gpu }) {
			tracer->on_start(64, 64); // (each view has its size)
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
		const raytrail::assets::ModelId ball = obj_ball((folder / "ball.obj").string(), true);
		const raytrail::assets::ModelId plain = obj_ball((folder / "plain.obj").string(), false);
		const raytrail::assets::ModelId shared = gltf_ball((folder / "shared.gltf").string());
		const raytrail::assets::ModelId bowl = obj_ball((folder / "bowl.obj").string(), true, kDown / 2);
		const raytrail::assets::ModelId attic = obj_attic((folder / "attic.obj").string());
		const float million = 1048576.0f, thousand = 1024.0f; // powers of two: not even the rounding is another
		const raytrail::assets::ModelId tiny = obj_ball((folder / "tiny.obj").string(), true, kDown / 2, 1.0f / million);
		const raytrail::assets::ModelId huge = obj_ball((folder / "huge.obj").string(), true, kDown / 2, thousand);
		const raytrail::assets::ModelId models[] = { ball, plain, shared, bowl, attic, tiny, huge };
		for (const raytrail::assets::ModelId model : models) {
			if (model.handle) continue;
			std::printf("FAILED: a model of %s didn't load\n", folder.string().c_str());
			ok = false;
		}
		for (const raytrail::assets::ModelId model : { raytrail::assets::ModelId{}, ball }) {
			for (const Scene& scene : scenes) {
				build(scene, model);
				ok = agrees(tracers, scene, model.handle ? "models" : "spheres", row(scene.balls)) && ok;
			}
		}

		// One model at a time, on a floor. The sun shines from the left and the front.
		const Vector3 sun = { -0.75f, 0.55f, 0.3f };
		const auto stand_view = [](Vector3 eye, std::vector<Point> points) {
			return View{ 320, 240, eye, { 0.5f, 0.6f, 0.0f }, 32.0f, std::move(points) };
		};
		const std::vector<Point> on_ball = { { "a face to the sun", face(3, 6) }, { "a face to the eye", face(3, 3) },
			{ "a face near the top", face(1, 3) }, { "a face to the right", face(4, 1) }, { "a face below", face(6, 4) },
			{ "the lit floor", { -1.4f, 0.0f, 0.6f } }, { "its shadow", { 1.5f, 0.0f, -0.4f } } };
		const std::vector<Point> in_bowl = { { "the inside, lit", face(6, 14) }, { "the inside, in the shade", face(6, 9) },
			{ "the outside", face(6, 4) }, { "the lit floor", { -1.4f, 0.0f, 0.6f } }, { "its shadow", { 1.2f, 0.0f, -0.3f } },
			{ "its shadow, by its base", { 0.6f, 0.0f, 0.2f } } };
		const std::vector<Point> by_contact = { { "a face to the eye", face(3, 2) }, { "a face to the sun", face(3, 4) },
			{ "a face in the shade", face(5, 0) }, { "the lit floor", { 0.6f, 0.0f, 1.8f } },
			{ "its shadow", { 1.5f, 0.0f, -0.4f } }, { "its shadow, by its base", { 0.55f, 0.0f, 0.0f } } };
		const Stand stands[] = {
			{ { .name = "a model without normals", .light = Scene::Sun, .from = sun, .sky = night }, plain, { 1, 1, 1 }, stand_view({ 0.0f, 4.0f, 6.0f }, on_ball) },
			{ { .name = "a glTF without normals", .light = Scene::Sun, .from = sun, .sky = night }, shared, { 1, 1, 1 }, stand_view({ 0.0f, 4.0f, 6.0f }, on_ball) },
			{ { .name = "an open model", .light = Scene::Sun, .from = sun, .sky = night }, bowl, { 1, 1, 1 }, stand_view({ 1.5f, 5.0f, 5.0f }, in_bowl) },
			{ { .name = "an open model, mirrored", .light = Scene::Sun, .from = sun, .sky = night }, bowl, { 1, 1, -1 }, stand_view({ 1.5f, 5.0f, 5.0f }, in_bowl) },
			{ { .name = "a mirrored model", .light = Scene::Sun, .from = sun, .sky = night }, ball, { 1, 1, -1 }, stand_view({ 5.0f, 2.5f, 4.5f }, by_contact) },
			{ { .name = "a model from inside", .light = Scene::Lamp, .from = { 0.3f, 1.3f, 0.2f }, .intensity = 0.5f, .sky = night }, ball, { 1, 1, 1 },
				View{ 320, 240, { 0.0f, 1.0f, 0.8f }, { 0.0f, 0.9f, 0.0f }, 60.0f,
					{ { "a face ahead", face(4, 11) }, { "a face to the left", face(5, 9) }, { "a face to the right", face(4, 14) }, { "a face below", face(7, 12) } } } },
		};
		for (const Stand& stand : stands) {
			build(stand);
			ok = agrees(tracers, stand.scene, "model", stand.view) && ok;
		}

		// The open one again, from files that count in other units and as big on its floor: the
		// same picture, with the rim's shadow in it.
		{
			Stand open = stands[2];
			std::vector<RaytracerSystem*> all_of_them = tracers;
			all_of_them.push_back(nullptr); // the real-time views
			for (RaytracerSystem* tracer : all_of_them) {
				const auto picture = [&](raytrail::assets::ModelId model, float scale) {
					open.model = model;
					open.scale = { scale, scale, scale };
					build(open);
					return tracer ? trace(*tracer, open.scene, open.view) : draw(open.scene, open.view);
				};
				const Image as_it_is = picture(bowl, 1.0f);
				for (const auto& [units, model, scale] : { std::tuple{ "a million times larger", tiny, million }, std::tuple{ "a thousand times smaller", huge, 1.0f / thousand } }) {
					const Image other = picture(model, scale);
					const float part = apart(as_it_is, other);
					const bool same = part < 0.001f;
					std::printf("%-6s a model from a file in units %s: %s %.3f%% of its picture apart\n", same ? "ok" : "FAILED", units,
						!tracer ? "the views," : tracer->current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU", 100.0f * part);
					ok = same && ok;
					UnloadImage(other);
				}
				UnloadImage(as_it_is);
			}
		}

		// Planes. Under the same sun: a table top, turned, and a board that stands facing the
		// eye, over a floor with three of its sides in sight; and a floor to the horizon.
		const raytrail::Color grey = { 200, 200, 200 };
		const std::vector<Flat> on_a_floor = { { "the floor", grey, {}, {}, 8.0f, 12.0f },
			{ "the table top", { 220, 130, 60 }, { -1.7f, 1.0f, 0.4f }, { 0.0f, 30.0f, 0.0f }, 1.3f, 0.8f },
			{ "the board", { 90, 140, 220 }, { 2.2f, 1.4f, -1.0f }, { 75.0f, -20.0f, 0.0f }, 1.1f, 0.7f } };
		View down_at_it = { 480, 360, { 0.0f, 6.0f, 11.0f }, { 0.0f, 0.3f, -2.0f }, 45.0f,
			{ { "the floor by its far side", { 1.0f, 0.0f, -11.4f } }, { "past its far side", { 1.0f, 0.0f, -13.0f } },
				{ "the floor by its left side", { -7.6f, 0.0f, -6.0f } }, { "past its left side", { -8.6f, 0.0f, -6.0f } },
				{ "the floor by its right side", { 7.6f, 0.0f, -6.0f } }, { "past its right side", { 8.6f, 0.0f, -6.0f } } } };
		// Their backs: the first two's to the sun as well, and the third's in the shade.
		const std::vector<Flat> from_behind = { { "the floor", grey, {}, {}, 8.0f, 12.0f },
			{ "the table top", { 220, 130, 60 }, { -1.7f, 1.0f, 0.4f }, { 180.0f, 30.0f, 0.0f }, 1.3f, 1.1f },
			{ "the board", { 90, 140, 220 }, { 2.2f, 1.4f, -1.0f }, { -105.0f, -20.0f, 0.0f }, 1.1f, 0.7f },
			{ "the wall", { 120, 200, 120 }, { -4.4f, 1.1f, -2.8f }, { -90.0f, 45.0f, 0.0f }, 1.3f, 0.8f } };
		View down_at_them = { 480, 360, down_at_it.eye, down_at_it.target, down_at_it.fov,
			{ { "the lit floor", { 0.0f, 0.0f, 3.0f } }, { "the table top's shadow", { 0.2f, 0.0f, 0.4f } },
				{ "the board's shadow", { 4.1f, 0.0f, -1.8f } } } };
		const std::vector<Flat> to_the_horizon = { { "the floor", grey, {}, {}, 1000.0f, 1000.0f } };
		View along_it = { 480, 360, { 0.0f, 2.0f, 0.0f }, { 0.0f, 1.0f, -10.0f }, 45.0f,
			{ { "the floor close by", { 0.0f, 0.0f, -8.0f } }, { "the floor 100 units away", { 0.0f, 0.0f, -100.0f } },
				{ "the sky over the horizon", { 0.0f, 4.0f, -100.0f } } } };
		for (const auto& [name, planes, view] : { std::tuple{ "planes on a floor", &on_a_floor, &down_at_it },
				std::tuple{ "planes from behind", &from_behind, &down_at_them },
				std::tuple{ "a floor to the horizon", &to_the_horizon, &along_it } }) {
			const Scene scene = { .name = name, .light = Scene::Sun, .from = sun, .sky = night };
			build(scene, *planes, *view);
			ok = agrees(tracers, scene, "planes", *view) && ok;
		}

		// A cube and a ball round the eye, 2 units from the origin to each side. With a lamp in
		// it; and with the sun outside, looking where its map alone would let some in, as it has
		// a margin and the walls no thickness.
		const struct { const char* name; Shape3DComponent::Type type; Vector3 scale, gap; } around_the_eye[] = {
			{ "in a cube", Shape3DComponent::Cube, { 2.0f, 2.0f, 2.0f }, { -1.98f, -2.0f, 0.2f } },
			{ "in a mirrored cube", Shape3DComponent::Cube, { -2.0f, 2.0f, 2.0f }, { -1.98f, -2.0f, 0.2f } },
			{ "in a ball", Shape3DComponent::Sphere, { 2.0f, 2.0f, 2.0f }, { -0.97f, -0.9f, -1.5f } },
			{ "in a mirrored ball", Shape3DComponent::Sphere, { 2.0f, 2.0f, -2.0f }, { -0.97f, -0.9f, -1.5f } } };
		for (const auto& [name, type, scale, gap] : around_the_eye) {
			const std::string shut = std::string(name) + ", the sun outside";
			const Scene by_a_lamp = { .name = name, .light = Scene::Lamp, .from = { -0.3f, 0.9f, 0.4f }, .intensity = 2.0f, .sky = night };
			const Scene in_the_dark = { .name = shut.c_str(), .light = Scene::Sun, .from = sun, .intensity = 3.0f, .sky = night };
			const View all_round = { 320, 240, { 0.9f, 0.3f, 1.0f }, { -0.6f, 0.1f, -0.9f }, 90.0f,
				{ { "a place ahead", on_shape(type, { -0.3f, 0.1f, -1.0f }) }, { "one to the left", on_shape(type, { -1.0f, 0.1f, -0.4f }) },
					{ "one below", on_shape(type, { -0.3f, -1.0f, -0.5f }) }, { "one above", on_shape(type, { -0.35f, 1.0f, -0.5f }) } } };
			const View at_the_gap = { 320, 240, { -1.0f, -1.0f, 0.5f }, gap, 40.0f, { { "the gap", gap } } };
			for (const auto& [scene, view] : { std::pair{ &by_a_lamp, &all_round }, std::pair{ &in_the_dark, &at_the_gap } }) {
				build(*scene, {});
				add_shape("Around", type, { 220, 180, 140 }, {}, {}, scale);
				raytrail::systems::transform_update(raytrail::get_registry());
				ok = agrees(tracers, *scene, "shapes", *view) && ok;
			}
		}

		// Glass: a ball with the eye in its middle, so that no ray bends in it, and two panes
		// beyond, their backs to the eye. One glows, and isn't glass then: it hides the floor.
		// (The tracer loses a little to reflections, and the views don't.)
		const Scene glass = { .name = "in a glass ball", .light = Scene::Sun, .from = sun, .intensity = 2.0f, .sky = night, .tolerance = 14.0f };
		build(glass, {});
		add_shape("Floor", Shape3DComponent::Plane, grey, {}, {}, { 10.0f, 1.0f, 10.0f });
		add_shape("Ball", Shape3DComponent::Sphere, raytrail::Color::white, { 0.0f, 2.0f, 0.0f }, {}, { 1.0f, 1.0f, 1.0f }, 1.0f);
		add_shape("Pane", Shape3DComponent::Plane, raytrail::Color::white, { 0.0f, 2.0f, -3.0f }, { -90.0f, 0.0f, 0.0f }, { 0.5f, 1.0f, 0.5f }, 1.0f);
		add_shape("Sign", Shape3DComponent::Plane, { 90, 160, 255 }, { 1.5f, 1.2f, -3.5f }, { -90.0f, 0.0f, 0.0f }, { 0.5f, 1.0f, 0.3f }, 1.0f, 0.5f);
		add_shape("Board", Shape3DComponent::Plane, { 220, 130, 60 }, { 0.0f, 2.0f, -6.0f }, { 90.0f, 0.0f, 0.0f }, { 1.8f, 1.0f, 1.2f });
		raytrail::systems::transform_update(raytrail::get_registry());
		const View ahead = { 320, 240, { 0.0f, 2.0f, 0.0f }, { 0.0f, 2.0f, -6.0f }, 60.0f,
			{ { "the board, past the pane", { 0.0f, 2.0f, -6.0f } }, { "the board, by its side", { 1.4f, 2.0f, -6.0f } },
				{ "what glows", { 1.5f, 1.2f, -3.5f } }, { "the floor", { -2.0f, 0.0f, -4.5f } } } };
		ok = agrees(tracers, glass, "shapes", ahead) && ok;

		// Closed rooms with nothing in them that glows, under a bright sky.
		const Scene bright = { .name = "a closed room", .sky = gradient, .exposure = 2.0f };
		for (const auto& [name, model, turn, size] : { std::tuple{ "a cube", false, Vector3{}, 1.0f }, std::tuple{ "a cube, turned, a tenth the size", false, Vector3{ 25, 40, 10 }, 0.1f },
				std::tuple{ "a cube, ten times bigger", false, Vector3{}, 10.0f }, std::tuple{ "an attic", true, Vector3{}, 1.0f } }) {
			build(bright, {});
			if (model) add("Room", {}, turn, { size, size, size }).add_component(Model3DComponent{ attic, raytrail::Color::white });
			else add_shape("Room", Shape3DComponent::Cube, raytrail::Color::white, {}, turn, { size, size, size });
			raytrail::systems::transform_update(raytrail::get_registry());
			const View inside = { 160, 120, Vector3Scale({ 0.1f, 0.25f, 0.3f }, size), Vector3Scale({ -0.3f, 0.05f, -0.6f }, size), 100.0f, {} };
			for (RaytracerSystem* tracer : tracers) {
				const Brightness b = brightness(*tracer, bright, inside);
				std::printf("%-6s closed, %s: %s its brightest pixel at %d (0 expected)\n", b.most == 0 ? "ok" : "FAILED", name,
					tracer->current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU", b.most);
				ok = b.most == 0 && ok;
			}
		}
		// A ball, a glass one and a box on a slab, as they are and a thousand times bigger. And a
		// coin alone, to whose own space the eye is thirty times as far as in the world.
		for (const bool coin : { false, true }) {
			for (RaytracerSystem* tracer : tracers) {
				float means[2] = {};
				for (const int i : { 0, 1 }) {
					const float size = i == 0 ? 1.0f : 1000.0f;
					const auto put = [&](const char* name, Shape3DComponent::Type type, Vector3 at, Vector3 turn, Vector3 scale, float glass = 0.0f) {
						add_shape(name, type, raytrail::Color::white, Vector3Scale(at, size), turn, Vector3Scale(scale, size), glass);
					};
					build(bright, {});
					if (coin) {
						put("Coin", Shape3DComponent::Sphere, { 0.0f, -0.5f, 0.0f }, { 25.0f, 40.0f, 10.0f }, { 1.4f, 0.03f, 1.4f });
					} else {
						put("Slab", Shape3DComponent::Cube, { 0.0f, -1.5f, 0.0f }, {}, { 3.0f, 0.5f, 3.0f });
						put("Ball", Shape3DComponent::Sphere, { -1.0f, -0.3f, 0.0f }, {}, { 0.7f, 0.7f, 0.7f });
						put("Egg", Shape3DComponent::Sphere, { 0.2f, -0.5f, -1.2f }, { 20.0f, 30.0f, 10.0f }, { 0.7f, 0.4f, 0.5f });
						put("Glass", Shape3DComponent::Sphere, { 0.3f, -0.6f, 0.9f }, {}, { 0.4f, 0.4f, 0.4f }, 1.0f);
						put("Box", Shape3DComponent::Cube, { 1.3f, -0.5f, 0.0f }, { 0.0f, 30.0f, 0.0f }, { 0.5f, 0.5f, 0.5f });
					}
					raytrail::systems::transform_update(raytrail::get_registry());
					means[i] = brightness(*tracer, { .name = "a scene", .sky = gradient }, { 160, 120, Vector3Scale({ 2.4f, 1.9f, 3.1f }, size),
						Vector3Scale({ 0.0f, -0.5f, 0.0f }, size), 45.0f, {} }).mean;
				}
				const bool same = std::abs(means[1] - means[0]) < (coin ? 0.03f : 0.3f);
				std::printf("%-6s %s, and a thousand times bigger: %s %.2f and %.2f, their mean levels\n", same ? "ok" : "FAILED", coin ? "a coin" : "a scene",
					tracer->current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU", means[0], means[1]);
				ok = same && ok;
			}
		}

		// What glows, alone in the dark over a floor with a ball and a box on it. Two of the
		// lamps are among glass: a pane and a ball between them and the floor, which the light
		// goes through, and a wall that reflects it. The tracers
		// are compared with few samples, whose noise shows how each ray was drawn; hard
		// shadows and soft ones, with many: the tone curve darkens what has noise.
		const Scene few = { .name = "a lamp", .sky = night, .exposure = 2.0f, .samples = 4 }, many = { .name = "a lamp", .sky = night, .samples = 256 };
		const struct { const char* name; Shape3DComponent::Type type; bool model; Vector3 turn, scale; float glow, hard_by = 0.05f; bool glass = false; } lamps[] = {
			{ "a panel", Shape3DComponent::Plane, false, { 170.0f, 30.0f, 20.0f }, { 0.8f, 1.0f, 0.4f }, 12.0f },
			// (The bounces find it often. And no point of it lights as all of it does.)
			{ "a large panel", Shape3DComponent::Plane, false, { 10.0f, 30.0f, -5.0f }, { 1.8f, 1.0f, 2.4f }, 2.0f, 0.15f },
			{ "a cube", Shape3DComponent::Cube, false, { 25.0f, 40.0f, 10.0f }, { 0.35f, 0.35f, 0.35f }, 12.0f },
			{ "an egg", Shape3DComponent::Sphere, false, { 25.0f, 40.0f, 10.0f }, { 0.6f, 0.2f, 0.4f }, 16.0f },
			{ "a bowl", Shape3DComponent::Cube, true, { 150.0f, 40.0f, 0.0f }, { 0.4f, 0.4f, 0.4f }, 14.0f },
			{ "a panel", Shape3DComponent::Plane, false, { 170.0f, 30.0f, 5.0f }, { 1.2f, 1.0f, 0.9f }, 4.0f, 0.05f, true },
			{ "a ball", Shape3DComponent::Sphere, false, {}, { 0.7f, 0.7f, 0.7f }, 4.0f, 0.05f, true },
		};
		for (const auto& lamp : lamps) {
			const std::string name = std::string(lamp.name) + " that glows" + (lamp.glass ? ", behind glass" : "");
			build(few, {});
			add_shape("Floor", Shape3DComponent::Plane, grey, {}, {}, { 10.0f, 1.0f, 10.0f });
			add_shape("Ball", Shape3DComponent::Sphere, { 200, 80, 60 }, { -0.9f, 0.5f, 0.6f }, {}, { 0.5f, 0.5f, 0.5f });
			add_shape("Box", Shape3DComponent::Cube, raytrail::Color::white, { 1.0f, 0.5f, 0.4f }, { 0.0f, 25.0f, 0.0f }, { 0.4f, 0.5f, 0.4f });
			if (lamp.model) {
				auto e = add("Lamp", { 0.0f, 2.4f, 0.0f }, lamp.turn, lamp.scale);
				e.add_component(Model3DComponent{ bowl, raytrail::Color::white });
				MaterialComponent m;
				m.emission_power = lamp.glow;
				e.add_component(m);
			} else {
				add_shape("Lamp", lamp.type, raytrail::Color::white, { 0.0f, 2.4f, 0.0f }, lamp.turn, lamp.scale, 0.0f, lamp.glow);
			}
			if (lamp.glass) {
				add_shape("Pane", Shape3DComponent::Cube, raytrail::Color::white, { -1.2f, 1.2f, 0.9f }, { 0.0f, 0.0f, 8.0f }, { 1.0f, 0.02f, 1.0f }, 1.0f);
				add_shape("Lens", Shape3DComponent::Sphere, raytrail::Color::white, { 0.7f, 0.9f, 1.4f }, {}, { 0.6f, 0.6f, 0.6f }, 1.0f);
				add_shape("Wall", Shape3DComponent::Cube, raytrail::Color::white, { 0.0f, 1.2f, -1.0f }, {}, { 2.5f, 1.2f, 0.02f }, 1.0f);
			}
			raytrail::systems::transform_update(raytrail::get_registry());
			const View around = { 160, 100, { 2.5f, 2.4f, 6.0f }, { 0.0f, 1.0f, 0.0f }, 40.0f, {} };
			float means[2] = {};
			for (const bool soft : { true, false }) {
				std::vector<Image> pictures;
				for (RaytracerSystem* tracer : tracers) {
					tracer->enable_soft_shadows = soft;
					pictures.push_back(trace(*tracer, few, around));
					means[soft ? 1 : 0] = brightness(*tracer, many, around).mean;
					tracer->enable_soft_shadows = true;
				}
				if (pictures.size() > 1) {
					const float part = apart(pictures[0], pictures[1]), by = brightness(pictures[1]).mean - brightness(pictures[0]).mean;
					const bool same = part < 0.01f && std::abs(by) < 0.05f; // (each graphics card rounds a level its own way)
					std::printf("%-6s %s, %s shadows: %.2f%% of the tracers' pictures apart, %.4f levels their means\n", same ? "ok" : "FAILED",
						name.c_str(), soft ? "soft" : "hard", 100.0f * part, by);
					ok = same && ok;
				}
				for (const Image& picture : pictures) UnloadImage(picture);
			}
			const bool alike = std::abs(means[0] - means[1]) < lamp.hard_by * means[1];
			std::printf("%-6s %s: a mean level of %.1f with hard shadows, and %.1f with soft ones\n", alike ? "ok" : "FAILED", name.c_str(), means[0], means[1]);
			ok = alike && ok;
		}

		// Everything that is drawn at random: a point of a lamp, of a sun, of what glows and of an
		// HDR sky, where matte, glossy and glass surfaces send the light on, a point of the lens and
		// whether a path goes on. (The lamp and the sun are of a size here.)
		{
			Scene scene = { .name = "random numbers", .light = Scene::Sky, .sky = map, .samples = 5 };
			build(scene, {});
			LightComponent l;
			l.intensity = 8.0f;
			l.radius = 0.4f;
			add("Lamp", { -2.0f, 3.0f, 2.0f }).add_component(l);
			DirectionalLightComponent s;
			s.angular_radius = 4.0f;
			add("Sun", { 0.0f, 20.0f, 0.0f }, { 50.0f, 30.0f, 0.0f }).add_component(s);
			add_shape("Floor", Shape3DComponent::Plane, grey, {}, {}, { 10.0f, 1.0f, 10.0f });
			add_shape("Glows", Shape3DComponent::Sphere, raytrail::Color::white, { 1.7f, 1.6f, -0.6f }, {}, { 0.4f, 0.4f, 0.4f }, 0.0f, 4.0f);
			add_shape("Metal", Shape3DComponent::Sphere, { 255, 200, 120 }, { -1.2f, 0.7f, 0.0f }, {}, { 0.7f, 0.7f, 0.7f }, 0.0f, 0.0f, 0.3f, 1.0f);
			add_shape("Glass", Shape3DComponent::Sphere, raytrail::Color::white, { 0.5f, 0.6f, 1.0f }, {}, { 0.6f, 0.6f, 0.6f }, 1.0f, 0.0f, 0.1f);
			raytrail::systems::transform_update(raytrail::get_registry());
			const View around = { 160, 100, { 2.5f, 2.4f, 6.0f }, { 0.0f, 0.8f, 0.0f }, 40.0f, {} };
			using Compare = RaytracerSystem::Compare;
			for (RaytracerSystem* tracer : tracers) {
				tracer->aperture = 0.05f;
				tracer->focus_distance = 6.5f;
			}
			for (const auto& [name, spread, compared] : { std::tuple{ "spread evenly", true, Compare::None },
					std::tuple{ "independent", false, Compare::None }, std::tuple{ "one way on each side", true, Compare::Spread } }) {
				std::vector<Image> pictures;
				for (RaytracerSystem* tracer : tracers) {
					tracer->techniques.spread = spread;
					tracer->compare = compared;
					pictures.push_back(trace(*tracer, scene, around));
				}
				if (pictures.size() > 1) {
					const float part = apart(pictures[0], pictures[1]), by = brightness(pictures[1]).mean - brightness(pictures[0]).mean;
					const bool same = part < 0.02f && std::abs(by) < 0.1f; // (glass bends a ray's rounding too)
					std::printf("%-6s random numbers %s: %.2f%% of the tracers' pictures apart, %.4f levels their means\n", same ? "ok" : "FAILED",
						name, 100.0f * part, by);
					ok = same && ok;
				}
				for (const Image& picture : pictures) UnloadImage(picture);
			}
			// Two renders, each from where the tracer was: how far apart their noise puts them.
			scene.samples = 64;
			for (RaytracerSystem* tracer : tracers) {
				float noise[2] = {};
				tracer->compare = Compare::None;
				for (const bool spread : { true, false }) {
					tracer->techniques.spread = spread;
					const Image one = trace(*tracer, scene, around), another = trace(*tracer, scene, around);
					noise[spread ? 1 : 0] = distance(one, another);
					UnloadImage(one);
					UnloadImage(another);
				}
				const bool less = noise[1] < 0.9f * noise[0];
				std::printf("%-6s random numbers spread evenly, %s: two renders of %d samples are %.2f levels apart, and %.2f with independent ones\n",
					less ? "ok" : "FAILED", tracer->current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU", scene.samples, noise[1], noise[0]);
				ok = less && ok;
				tracer->techniques.spread = true;
				tracer->aperture = 0.0f;
			}

			// The noise filter on that scene, with a mirror in it and a clear glass ball; and with
			// those alone, over a floor that is a mirror too. (It runs on the GPU, whoever traces.)
			if (tracers.size() > 1) {
				add_shape("Mirror", Shape3DComponent::Sphere, { 230, 230, 240 }, { -0.4f, 0.45f, 1.9f }, {}, { 0.45f, 0.45f, 0.45f }, 0.0f, 0.0f, 0.0f, 1.0f);
				add_shape("Clear", Shape3DComponent::Sphere, raytrail::Color::white, { 1.5f, 0.45f, 1.6f }, {}, { 0.45f, 0.45f, 0.45f }, 1.0f);
				raytrail::systems::transform_update(raytrail::get_registry());
				scene.samples = 5;
				ok = filters_noise(scene, around, (folder / "filtered.png").string()) && ok;

				build(scene, {});
				add_shape("Floor", Shape3DComponent::Plane, { 200, 205, 220 }, {}, {}, { 10.0f, 1.0f, 10.0f }, 0.0f, 0.0f, 0.0f, 1.0f);
				add_shape("Glows", Shape3DComponent::Sphere, raytrail::Color::white, { 1.7f, 1.6f, -0.6f }, {}, { 0.4f, 0.4f, 0.4f }, 0.0f, 4.0f);
				add_shape("Mirror", Shape3DComponent::Sphere, { 255, 200, 120 }, { -1.2f, 0.7f, 0.0f }, {}, { 0.7f, 0.7f, 0.7f }, 0.0f, 0.0f, 0.0f, 1.0f);
				add_shape("Glass", Shape3DComponent::Sphere, raytrail::Color::white, { 0.5f, 0.6f, 1.0f }, {}, { 0.6f, 0.6f, 0.6f }, 1.0f, 0.0f, 0.1f);
				add_shape("Tinted", Shape3DComponent::Cube, { 120, 220, 160 }, { -0.4f, 0.5f, 2.0f }, { 0.0f, 30.0f, 0.0f }, { 0.4f, 0.4f, 0.4f }, 1.0f);
				raytrail::systems::transform_update(raytrail::get_registry());
				ok = guides_follow(scene, around) && ok;
			}
		}

		const Face faces[] = { { "a cube's face", Shape3DComponent::Cube, {}, 1.0f, 5.0f },
			{ "a cube's face, from inside", Shape3DComponent::Cube, {}, -1.0f, 0.9f },
			{ "a plane's back", Shape3DComponent::Plane, { -90.0f, 0.0f, 0.0f }, 0.0f, 4.0f } };
		for (const Face& face : faces) ok = shows_how_it_draws(face) && ok;

		raytrail::get_registry().clear();
		for (const raytrail::assets::ModelId model : models) raytrail::assets::release(model);
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		for (RaytracerSystem* tracer : { &on_cpu, &on_gpu }) tracer->on_stop();
	}

	raytrail::render::shutdown();
	CloseWindow();
	std::printf(ok ? "RASTER_CHECK_OK\n" : "RASTER_CHECK_FAIL\n");
	return ok ? 0 : 1;
}
