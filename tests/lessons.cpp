// Headless tests for the lessons (editor/core/lessons.hpp). Every lesson shipped in
// editor/assets/lessons reads without an error, its scene opens, its first step sets
// the camera, and the pixel each step inspects is on the image (at three shapes of
// it), in front of the camera, and its camera ray lands on something. The steps'
// setups add up, so a step is the same however it is reached. And the format's
// mistakes are caught, each named with where it is.

#include "editor/core/lessons.hpp"
#include "editor/panels/path_view.hpp" // PathProjector

#include <nlohmann/json.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>

#include <cstdio>
#include <string>
#include <vector>

namespace {

	using namespace editor::lessons;
	using raytrail::systems::DebugView;
	using Compare = raytrail::systems::RaytracerSystem::Compare;

	int g_failures = 0;

	void check(bool ok, const std::string& what) {
		std::printf("%s %s\n", ok ? "[ok]  " : "[FAIL]", what.c_str());
		if (!ok) ++g_failures;
	}

	bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

	// The error a lesson's text gives ("" when it parses).
	std::string error_of(const char* text) {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(text), error);
		return lesson ? std::string() : error;
	}

	// The error of a lesson whose second step has this setup.
	std::string setup_error(const std::string& setup) {
		const std::string text = R"({ "title": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x" },
			{ "title": "B", "text": "y", "setup": )" + setup + " } ] }";
		return error_of(text.c_str());
	}

	void test_format() {
		check(error_of(R"({ "title": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x" } ] })").empty(),
			"a lesson with a title, a scene and a step parses");

		const struct {
			const char* setup;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "veiw": "normals" })", { "step 2", "setup", "\"veiw\"" } },
			{ R"({ "view": "normal" })", { "step 2", "\"normal\"", "\"normals\"" } },
			{ R"({ "samples": 0 })", { "\"samples\"", "from 1 to 500" } },
			{ R"({ "samples": 2.5 })", { "\"samples\"", "whole number" } },
			{ R"({ "trail_view": "yes" })", { "\"trail_view\"", "true or false" } },
			{ R"({ "inspect": true })", { "\"inspect\"", "\"at\"" } },
			{ R"({ "inspect": { "at": [ 1, 2 ] } })", { "\"at\"", "[x, y, z]" } },
			{ R"({ "path_samples": 2 })", { "\"path_samples\"" } },
			{ R"({ "camera": { "position": [ 0, 1, 2 ] } })", { "\"camera\"", "\"target\"" } },
			{ R"({ "features": { "glossy": true } })", { "\"features\"", "\"glossy\"", "\"gi\"" } },
			{ R"({ "compare": "nees" })", { "\"compare\"", "\"nees\"" } },
			{ R"({ "compare_split": 1.5 })", { "\"compare_split\"", "from 0 to 1" } },
		};
		for (const auto& m : mistakes) {
			const std::string e = setup_error(m.setup);
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named: ") + m.setup + " -> " + e);
		}

		const std::string untitled = error_of(R"({ "title": "T", "scene": "s.json", "steps": [ { "text": "x" } ] })");
		check(contains(untitled, "step 1") && contains(untitled, "\"title\""), "a step needs a title: " + untitled);
		const std::string textless = error_of(R"({ "title": "T", "scene": "s.json", "steps": [ { "title": "A" } ] })");
		check(contains(textless, "\"text\""), "a step needs its text: " + textless);
		check(contains(error_of(R"({ "title": "T", "scene": "s.json", "steps": [] })"), "\"steps\""), "a lesson needs steps");
		check(contains(error_of(R"({ "title": "T", "steps": [ { "title": "A", "text": "x" } ] })"), "\"scene\""), "a lesson needs a scene");
		check(contains(error_of(R"({ "titel": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x" } ] })"), "\"titel\""),
			"an unknown key of the lesson is named");
	}

	void test_setups_add_up() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "scene": "s.json", "steps": [
			{ "title": "A", "text": "x", "setup": { "view": "normals", "samples": 10, "play": true } },
			{ "title": "B", "text": "y", "setup": { "samples": 20, "techniques": { "nee": false } } },
			{ "title": "C", "text": "z", "setup": { "view": "image", "inspect": { "at": [ 1, 2, 3 ] }, "compare": "nee" } }
		] })"), error);
		check(lesson.has_value(), "a lesson of three steps parses " + error);
		if (!lesson) return;
		const Setup s0 = setup_at(*lesson, 0), s1 = setup_at(*lesson, 1), s2 = setup_at(*lesson, 2);
		check(s0.view == DebugView::Normals && s0.samples == 10 && s0.play, "a step sets up what it says");
		check(s1.view == DebugView::Normals && s1.samples == 20 && s1.nee == false && !s1.play,
			"the next step keeps what it doesn't change, but not play, which is the step's own");
		check(s2.view == DebugView::Image && s2.samples == 20 && s2.nee == false && s2.compare == Compare::Nee &&
			s2.inspect && s2.inspect->on && s2.inspect->at.y == 2.0f, "a later step adds up every step before it");
		check(s0.compare == Compare::None && s0.nee == true && s0.gi == true && s0.inspect && !s0.inspect->on &&
			s0.render == true, "what no step sets comes from the lesson's defaults");
		check(setup_at(*lesson, 0).view == DebugView::Normals && setup_at(*lesson, 0).nee == true,
			"a step is the same however it is reached: back to the first, nothing of the later ones");
	}

	void test_shipped_lessons() {
		using raytrail::components::CameraComponent;
		using raytrail::components::TransformComponent;

		std::vector<std::string> errors;
		const std::vector<Lesson> lessons = load_dir(RAYTRAIL_LESSONS_DIR, errors);
		for (const std::string& e : errors) check(false, "a lesson loads: " + e);
		check(lessons.size() >= 2, "the lessons shipped load: " + std::to_string(lessons.size()));

		struct Size {
			int w, h;
		};
		const Size sizes[] = { { 160, 90 }, { 120, 90 }, { 240, 100 } }; // 16:9, 4:3, 2.4:1
		for (const Lesson& lesson : lessons) {
			raytrail::Registry reg;
			const bool loaded = raytrail::scene_manager::load(reg, lesson.scene_path.generic_string());
			check(loaded, lesson.file + ": its scene opens");
			if (!loaded) continue;
			raytrail::systems::transform_update(reg);
			raytrail::systems::RaytracerSystem rt;
			rt.prepare_cpu_scene(reg);
			check(lesson.steps.front().setup.camera.has_value(), lesson.file + ": the first step sets the camera");

			int inspected = 0;
			bool on_image = true, lands = true;
			for (int i = 0; i < static_cast<int>(lesson.steps.size()); ++i) {
				const Setup s = setup_at(lesson, i);
				if (!s.inspect || !s.inspect->on || !s.camera) continue;
				++inspected;
				CameraComponent camera;
				camera.target = s.camera->target;
				camera.fov = s.camera->fov;
				TransformComponent eye;
				eye.position = s.camera->position;
				for (const Size& size : sizes) {
					const editor::PathProjector proj(camera, eye, { 0.0f, 0.0f }, { static_cast<float>(size.w), static_cast<float>(size.h) });
					const Vector2 p = proj.screen(s.inspect->at);
					const bool inside = proj.depth(s.inspect->at) > 0.1f && p.x >= 0.0f && p.x < size.w && p.y >= 0.0f && p.y < size.h;
					if (!inside) {
						on_image = false;
						std::printf("       step %d: the point is off a %dx%d image, at (%.1f, %.1f)\n", i + 1, size.w, size.h, p.x, p.y);
						continue;
					}
					const auto probe = rt.probe_pixel(camera, eye, static_cast<int>(p.x), static_cast<int>(p.y), size.w, size.h, 1);
					if (!probe.hit) {
						lands = false;
						std::printf("       step %d: the camera ray of its pixel on a %dx%d image finds the sky\n", i + 1, size.w, size.h);
					}
				}
			}
			check(on_image, lesson.file + ": every point inspected is on the image, in front of the camera (" +
				std::to_string(inspected) + " steps inspect one)");
			check(lands, lesson.file + ": every pixel inspected sees a surface");
		}
	}

} // namespace

int main() {
	test_format();
	test_setups_add_up();
	test_shipped_lessons();
	std::printf("\n%s (%d failed)\n", g_failures == 0 ? "lessons: all passed" : "lessons: FAILED", g_failures);
	return g_failures == 0 ? 0 : 1;
}
