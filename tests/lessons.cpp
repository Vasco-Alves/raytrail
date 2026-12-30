// Headless tests for the lessons (editor/learn/lessons.hpp). The course shipped in
// editor/assets/lessons loads without an error, every lesson in it: it reads, has a
// summary for the course's map, its scene opens, its first step sets
// the camera, the pixel each step inspects is on the image (at three shapes of it),
// in front of the camera, and its camera ray lands on something, and the camera's
// ray to each point a step inspects reaches that point. The steps' setups add up,
// so a step is the same however it is reached. And the format's mistakes are
// caught, each named with where it is: a lesson's, a figure's and the course's.
// A translation puts its words over a lesson's and nothing else, its mistakes named
// too; each language the editor has (editor/assets/lang) translates the whole
// course, every word, keeping the paragraphs, formulas, bold, code, links and targets;
// and a course loaded takes another language's words, and back, keeping the rest.
// Each code exercise (editor/learn/code_exercise.hpp) can be solved: its solution passes
// every check and draws its picture, and the code it starts with doesn't; in every
// language, its code the same.
// What a figure eases (editor/ui/ease.hpp) arrives, and soon: the editor only rests
// once nothing moves.

#include "editor/learn/lessons.hpp"
#include "editor/ui/ease.hpp"
#include "editor/ui/link_address.hpp"
#include "editor/panels/path_view.hpp" // PathProjector

#include <nlohmann/json.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>

#include <raymath.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <sstream>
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

	// The error of a lesson whose second step has this figure.
	std::string figure_error(const std::string& figure) {
		const std::string text = R"({ "title": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x" },
			{ "title": "B", "text": "y", "figure": )" + figure + " } ] }";
		return error_of(text.c_str());
	}

	// One of the errors says all these.
	bool said(const std::vector<std::string>& errors, std::initializer_list<const char*> parts) {
		for (const std::string& e : errors) {
			bool all = true;
			for (const char* p : parts) all = all && contains(e, p);
			if (all) return true;
		}
		return false;
	}

	std::string together(const std::vector<std::string>& errors) {
		std::string all;
		for (const std::string& e : errors) all += (all.empty() ? " -> " : "; ") + e;
		return all;
	}

	// Where a folder of this run's own goes: the tests of two builds can run at once.
	std::filesystem::path own_folder(const std::string& name) {
		static const std::string run = std::to_string(std::random_device{}());
		return std::filesystem::temp_directory_path() / ("raytrail_" + name + "_" + run);
	}

	void write_file(const std::filesystem::path& path, const char* text) {
		std::ofstream out(path, std::ios::binary);
		out << text;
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
			{ R"({ "inspect": true })", { "\"inspect\"", "\"at\"", "\"point\"" } },
			{ R"({ "inspect": { "at": [ 0, 0, 0 ], "point": [ 0, 0, 0 ] } })", { "\"inspect\"", "one or the other" } },
			{ R"({ "inspect": { "pixel": [ 0, 0, 0 ] } })", { "\"inspect\"", "\"pixel\"" } },
			{ R"({ "cost_scale": 0 })", { "\"cost_scale\"", "from 1 to 100000" } },
			{ R"({ "noise_scale": 0.01 })", { "\"noise_scale\"", "from 0.1 to 1000" } },
			{ R"({ "noise_filter": "yes" })", { "\"noise_filter\"", "true or false" } },
			{ R"({ "sky": 3 })", { "\"sky\"", "from 0 to 2" } },
			{ R"({ "ambient": -1 })", { "\"ambient\"", "from 0 to 1" } },
			{ R"({ "walk_bvh": "yes" })", { "\"walk_bvh\"", "true or false" } },
			{ R"({ "inspect": { "at": [ 1, 2 ] } })", { "\"at\"", "[x, y, z]" } },
			{ R"({ "path_samples": 2 })", { "\"path_samples\"" } },
			{ R"({ "camera": { "position": [ 0, 1, 2 ] } })", { "\"camera\"", "\"target\"" } },
			{ R"({ "features": { "glossy": true } })", { "\"features\"", "\"glossy\"", "\"gi\"" } },
			{ R"({ "compare": "nees" })", { "\"compare\"", "\"nees\"" } },
			{ R"({ "compare_split": 1.5 })", { "\"compare_split\"", "from 0 to 1" } },
			{ R"({ "triangles": "wire" })", { "\"triangles\"", "\"wire\"", "\"each\"" } },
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
		check(error_of(R"({ "title": "T", "steps": [ { "title": "A", "text": "x" } ] })").empty(), "a lesson without a scene parses: a page lesson");
		const std::string no_lab = error_of(R"({ "title": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x", "page": true, "setup": { "sky": 0 } } ] })");
		check(contains(no_lab, "step 1") && contains(no_lab, "\"page\"") && contains(no_lab, "\"setup\""), "a step that's a page has no lab to set up: " + no_lab);
		const std::string all_page = error_of(R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "page": true } ] })");
		check(contains(all_page, "\"page\"") && contains(all_page, "\"scene\""), "nor is there a page to tell apart in a lesson without a scene: " + all_page);
		const std::string unseen = error_of(R"({ "title": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x", "page": true } ] })");
		check(contains(unseen, "\"scene\"") && contains(unseen, "never seen"), "a scene that no step shows is a mistake: " + unseen);
		check(contains(error_of(R"({ "titel": "T", "scene": "s.json", "steps": [ { "title": "A", "text": "x" } ] })"), "\"titel\""),
			"an unknown key of the lesson is named");
	}

	void test_figures() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "scene": "s.json", "steps": [
			{ "title": "A", "text": "x", "figure": { "kind": "ray_sphere", "show": [ "point", "hits" ] } },
			{ "title": "B", "text": "y", "figure": { "kind": "ray_sphere" } },
			{ "title": "C", "text": "z" }
		] })"), error);
		check(lesson.has_value(), "steps with figures parse " + error);
		if (lesson) {
			const auto& f = lesson->steps[0].figure;
			check(f && f->kind == Figure::Kind::RaySphere && f->shows("point") && f->shows("hits") && !f->shows("sphere"),
				"a figure is of its kind, and shows the parts it names");
			check(lesson->steps[1].figure && lesson->steps[1].figure->show.empty(), "a figure may show no parts besides its own");
			check(!lesson->steps[2].figure, "a step without a figure has none");
		}

		const struct {
			const char* figure;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "kind": "ray_cone" })", { "step 2", "\"figure\"", "\"ray_cone\"", "\"ray_sphere\"" } },
			{ R"({ "show": [ "point" ] })", { "\"figure\"", "\"kind\"" } },
			{ R"({ "kind": "ray_sphere", "show": [ "spheres" ] })", { "\"spheres\"", "\"sphere\"", "\"hits\"" } },
			{ R"({ "kind": "ray_sphere", "show": "point" })", { "\"show\"", "list" } },
			{ R"({ "kind": "ray_sphere", "parts": [] })", { "\"figure\"", "\"parts\"" } },
			{ R"("ray_sphere")", { "\"figure\"", "object" } },
		};
		for (const auto& m : mistakes) {
			const std::string e = figure_error(m.figure);
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a figure's mistake is caught and named: ") + m.figure + " -> " + e);
		}
	}

	// Exercises (a figure's goal, a step's task), images, references and links, and
	// lessons without a scene.
	void test_exercises_and_media() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [
			{ "title": "A", "text": "x", "task": "Put P at $({x}, {y})$.", "figure": { "kind": "point", "goal": { "place": "random" } } },
			{ "title": "B", "text": "y", "task": "Make them meet.", "figure": { "kind": "dot", "goal": { "perpendicular": true } } },
			{ "title": "C", "text": "A [link](https://example.com).", "task": "Make it 5.", "figure": { "kind": "length", "goal": { "length": 5 } },
			  "image": { "file": "images/a.png", "caption": "Seen *here*." } },
			{ "title": "D", "text": "z", "task": "Halve it.", "code": "code/half.lua" }
		], "references": [ { "title": "A book", "by": "Someone", "url": "https://example.com/book" },
		                   { "title": "A video", "url": "https://example.com/video", "watch": true } ] })"), error);
		check(lesson.has_value(), "a page lesson with exercises, an image and references parses " + error);
		if (lesson) {
			check(!lesson->has_scene(), "a lesson without a scene is a page lesson");
			const auto& f0 = lesson->steps[0].figure;
			check(f0 && f0->goal == "place" && f0->random && f0->target.empty(), "a random goal has no target of its own");
			const auto& f1 = lesson->steps[1].figure;
			check(f1 && f1->kind == Figure::Kind::Dot && f1->goal == "perpendicular", "a goal that is a flag");
			const auto& f2 = lesson->steps[2].figure;
			check(f2 && f2->goal == "length" && f2->target.size() == 1 && f2->target[0] == 5.0f, "a goal with a number");
			check(lesson->steps[2].image && lesson->steps[2].image->file == "images/a.png", "a step's image");
			check(lesson->steps[3].code && lesson->steps[3].code->file == "code/half.lua" && lesson->steps[3].task == "Halve it.",
				"a step's code exercise, with its task and no figure");
			check(lesson->references.size() == 2 && lesson->references[1].watch && !lesson->references[0].watch &&
				lesson->references[0].by == "Someone", "a lesson's references, to read and to watch");
		}

		const auto reads = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [ { "title": "A", "text": [ "x",
			{ "glsl": [ "float half(float x) {", "    return 0.5 * x;", "}" ], "from": "a/half.glsl" }, { "glsl": "discard;" }, "y" ] } ] })"), error);
		check(reads && reads->steps[0].text.size() == 4 && !reads->steps[0].text[0].code && reads->steps[0].text[1].code && reads->steps[0].text[2].code &&
			reads->steps[0].text[1].text == "float half(float x) {\n    return 0.5 * x;\n}" && reads->steps[0].text[1].from == "a/half.glsl" &&
			reads->steps[0].text[2].text == "discard;" && reads->steps[0].text[2].from.empty() && reads->steps[0].text[3].text == "y",
			"code to read among a step's paragraphs " + error);

		const struct {
			const char* lesson;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": [ "x", 3 ] } ] })", { "step 1", "\"text\"", "\"glsl\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": [ { "lua": "x = 1" } ] } ] })", { "step 1", "\"text\"", "\"glsl\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": [ { "glsl": "x", "file": "a" } ] } ] })", { "step 1", "\"file\"", "\"from\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": [ { "glsl": [ "x", 3 ] } ] } ] })", { "step 1", "\"glsl\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "figure": { "kind": "point", "goal": { "make": [ 1, 2 ] } }, "task": "t" } ] })",
				{ "step 1", "\"make\"", "\"place\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "figure": { "kind": "point", "goal": { "place": [ 1 ] } }, "task": "t" } ] })",
				{ "\"place\"", "[x, y]" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "figure": { "kind": "dot", "goal": { "perpendicular": false } }, "task": "t" } ] })",
				{ "\"perpendicular\"", "true" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "figure": { "kind": "point", "goal": { "place": "random" } } } ] })",
				{ "step 1", "\"goal\"", "\"task\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t" } ] })", { "step 1", "\"task\"", "\"goal\"", "\"code\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "code": "code/half.lua", "figure": { "kind": "dot" } } ] })",
				{ "step 1", "\"code\"", "\"figure\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "code": 3 } ] })", { "step 1", "\"code\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "setup": { "samples": 4 } } ] })", { "step 1", "\"setup\"", "\"scene\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "image": { "file": "a.gif" } } ] })", { "\"image\"", "PNG" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "image": { "caption": "c" } } ] })", { "\"image\"", "\"file\"" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "See [this](file:///etc/passwd)." } ] })", { "step 1", "link", "web address" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x" } ], "references": [ { "title": "R", "url": "ftp://x" } ] })",
				{ "reference 1", "\"url\"", "web address" } },
			{ R"({ "title": "T", "steps": [ { "title": "A", "text": "x" } ], "references": [ { "url": "https://x" } ] })",
				{ "reference 1", "\"title\"" } },
		};
		for (const auto& m : mistakes) {
			const std::string e = error_of(m.lesson);
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named -> ") + e);
		}

		// A link's address with parentheses of its own, in pairs, is whole: the page
		// shows the words alone and opens the whole address (a reference to Wikipedia's
		// Normal_(geometry) showed a ")" more and opened Normal_(geometry).
		const auto address = [](const std::string& text) {
			const size_t at = text.find("](") + 2, end = editor::ui::link_address_end(text, at);
			return end == std::string::npos ? std::string("(open)") : text.substr(at, end - at);
		};
		check(address("[Normal (geometry)](https://en.wikipedia.org/wiki/Normal_(geometry)) and on") ==
			"https://en.wikipedia.org/wiki/Normal_(geometry)", "a link's address keeps its own parentheses");
		check(address("A [link](https://example.com) (and more).") == "https://example.com",
			"a link ends at its own \")\", not at a later one");
		check(address("[a](https://x.org/a_(b)_(c)) d") == "https://x.org/a_(b)_(c)", "parentheses in pairs, more than once");
		check(address("[a](https://x.org/a_(b") == "(open)", "a link that doesn't close isn't one");
		const std::string whole = error_of(R"({ "title": "T", "steps": [ { "title": "A", "text": "See [this](file:///a_(b))." } ] })");
		check(contains(whole, "\"file:///a_(b)\""), "a link's whole address is checked, parentheses and all: " + whole);
	}

	// The figures of space and transforms: goals of three, four and five numbers, and
	// their mistakes.
	void test_space_goals() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [
			{ "title": "A", "text": "x", "task": "t", "figure": { "kind": "space", "show": [ "box" ], "goal": { "place": [ 1, 2, 3 ] } } },
			{ "title": "B", "text": "x", "task": "t", "figure": { "kind": "matrix", "goal": { "matrix": [ 0, -1, 1, 0 ] } } },
			{ "title": "C", "text": "x", "task": "t", "figure": { "kind": "transform", "show": [ "rotate", "translate" ], "goal": { "match": [ 90, 1, 1, 2, -1 ] } } },
			{ "title": "D", "text": "x", "task": "t", "figure": { "kind": "projection", "show": [ "pixels" ], "goal": { "pixel": "random" } } }
		] })"), error);
		check(lesson.has_value(), "goals of three, four and five numbers parse " + error);
		if (lesson) {
			const auto& s = lesson->steps;
			check(s[0].figure && s[0].figure->kind == Figure::Kind::Space && s[0].figure->target == std::vector<float>{ 1, 2, 3 },
				"a point in space to place");
			check(s[1].figure && s[1].figure->target == std::vector<float>{ 0, -1, 1, 0 }, "a matrix to make, row by row");
			check(s[2].figure && s[2].figure->target.size() == 5 && s[2].figure->shows("translate"), "an F to fit: its turn, stretches and move");
			check(s[3].figure && s[3].figure->random && s[3].figure->goal == "pixel", "a random pixel to land on");
		}

		const struct {
			const char* figure;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "kind": "space", "goal": { "place": [ 1, 2 ] } })", { "\"place\"", "[x, y, z]" } },
			{ R"({ "kind": "matrix", "goal": { "matrix": [ 1, 0, 0 ] } })", { "\"matrix\"", "[a, b, c, d]" } },
			{ R"({ "kind": "transform", "goal": { "match": 3 } })", { "\"match\"", "[angle, sx, sy, tx, ty]" } },
			{ R"({ "kind": "cross", "goal": { "area": [ 1, 2 ] } })", { "\"area\"", "a number" } },
			{ R"({ "kind": "frames", "goal": { "pixel": 3 } })", { "\"pixel\"", "\"land\"" } },
			{ R"({ "kind": "projection", "show": [ "rotate" ] })", { "\"rotate\"", "\"ray\"", "\"focal\"" } },
		};
		for (const auto& m : mistakes) {
			const std::string text = R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "figure": )" +
				std::string(m.figure) + " } ] }";
			const std::string e = error_of(text.c_str());
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named: ") + m.figure + " -> " + e);
		}
	}

	// The ray tracing part's figures and exercises, and the lens a step sets up.
	void test_ray_tracing_goals() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [
			{ "title": "A", "text": "x", "task": "t", "figure": { "kind": "normal", "show": [ "normal", "colour", "inside" ], "goal": { "face": [ 0, 1 ] } } },
			{ "title": "B", "text": "x", "task": "t", "figure": { "kind": "closest", "show": [ "hits", "search" ], "goal": { "first": "random" } } },
			{ "title": "C", "text": "x", "task": "t", "figure": { "kind": "pixel_samples", "show": [ "samples", "pattern" ], "goal": { "cover": 8 } } },
			{ "title": "D", "text": "x", "figure": { "kind": "scatter", "show": [ "uniform", "lambert", "histogram", "acne" ] } },
			{ "title": "E", "text": "x", "task": "t", "figure": { "kind": "gamma", "show": [ "corrected", "value" ], "goal": { "gamma": 0.25 } } },
			{ "title": "F", "text": "x", "task": "t", "figure": { "kind": "reflect", "show": [ "normal", "formula", "fuzz" ], "goal": { "bank": [ 1, 2 ] } } },
			{ "title": "G", "text": "x", "task": "t", "figure": { "kind": "refract", "show": [ "angles", "ior" ], "goal": { "bend": 25 } } },
			{ "title": "H", "text": "x", "task": "t", "figure": { "kind": "refract", "show": [ "inside", "schlick" ], "goal": { "critical": true } } },
			{ "title": "I", "text": "x", "task": "t", "figure": { "kind": "camera", "show": [ "axes", "cross", "image", "fov", "roll" ], "goal": { "look": [ 0, 0, -1 ] } } },
			{ "title": "J", "text": "x", "task": "t", "figure": { "kind": "lens", "show": [ "rays", "objects", "aperture", "focus" ], "goal": { "balance": true } } }
		] })"), error);
		check(lesson.has_value(), "the ray tracing figures and their goals parse " + error);
		if (lesson) {
			const auto& s = lesson->steps;
			check(s[0].figure && s[0].figure->kind == Figure::Kind::Normal && s[0].figure->target == std::vector<float>{ 0, 1 } &&
				s[0].figure->shows("inside"), "a way for the circle to face, from where the ray lands");
			check(s[1].figure && s[1].figure->kind == Figure::Kind::Closest && s[1].figure->random, "a random circle to meet first");
			check(s[2].figure && s[2].figure->kind == Figure::Kind::PixelSamples && s[2].figure->target == std::vector<float>{ 8 },
				"a number of samples to cover");
			check(s[3].figure && s[3].figure->kind == Figure::Kind::Scatter && s[3].figure->goal.empty() && s[3].figure->shows("acne"),
				"a figure that sets no exercise");
			check(s[4].figure && s[4].figure->kind == Figure::Kind::Gamma && s[4].figure->target == std::vector<float>{ 0.25f }, "a share of light to show");
			check(s[5].figure && s[5].figure->kind == Figure::Kind::Reflect && s[5].figure->target.size() == 2, "a point to bank the ray through");
			check(s[6].figure && s[6].figure->kind == Figure::Kind::Refract && s[6].figure->goal == "bend", "an angle in the glass");
			check(s[7].figure && s[7].figure->goal == "critical" && s[7].figure->target.empty(), "the critical angle, a flag");
			check(s[8].figure && s[8].figure->kind == Figure::Kind::Camera && s[8].figure->target.size() == 3, "a way for the camera to look");
			check(s[9].figure && s[9].figure->kind == Figure::Kind::Lens && s[9].figure->goal == "balance", "a focus to balance the blur");
		}

		const struct {
			const char* figure;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "kind": "scatter", "goal": { "face": [ 0, 1 ] } })", { "\"scatter\"", "no exercise" } },
			{ R"({ "kind": "normal", "goal": { "face": 1 } })", { "\"face\"", "[x, y]" } },
			{ R"({ "kind": "camera", "goal": { "look": [ 0, 1 ] } })", { "\"look\"", "[x, y, z]" } },
			{ R"({ "kind": "refract", "goal": { "critical": 41.8 } })", { "\"critical\"", "true" } },
			{ R"({ "kind": "lens", "show": [ "blur" ] })", { "\"blur\"", "\"rays\"", "\"focus\"" } },
			{ R"({ "kind": "closest", "goal": { "bank": [ 1, 2 ] } })", { "\"bank\"", "\"first\"" } },
		};
		for (const auto& m : mistakes) {
			const std::string text = R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "figure": )" +
				std::string(m.figure) + " } ] }";
			const std::string e = error_of(text.c_str());
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named: ") + m.figure + " -> " + e);
		}

		// The lens a step sets up: its radius and the distance in focus, added up as the
		// other settings are, and a pinhole when a lesson starts.
		const auto lens = parse(nlohmann::json::parse(R"({ "title": "T", "scene": "s.json", "steps": [
			{ "title": "A", "text": "x", "setup": { "camera": { "position": [ 0, 1, 5 ], "target": [ 0, 1, 0 ] }, "aperture": 0.15, "focus_distance": 7.8 } },
			{ "title": "B", "text": "y", "setup": { "focus_distance": 11.8 } }
		] })"), error);
		check(lens.has_value(), "a step's lens parses " + error);
		if (lens) {
			const Setup a = setup_at(*lens, 0), b = setup_at(*lens, 1);
			check(a.aperture && std::abs(*a.aperture - 0.15f) < 1e-6f && a.focus_distance && std::abs(*a.focus_distance - 7.8f) < 1e-6f,
				"a step sets the lens's radius and its focus");
			check(b.aperture && std::abs(*b.aperture - 0.15f) < 1e-6f && b.focus_distance && std::abs(*b.focus_distance - 11.8f) < 1e-6f,
				"the next step keeps the radius and moves the focus");
			check(lesson_defaults().aperture == 0.0f, "a lesson starts with a pinhole, all sharp");
		}
		for (const char* bad : { R"({ "aperture": 0.8 })", R"({ "focus_distance": 0 })" }) {
			const std::string e = setup_error(bad);
			check(!e.empty() && (contains(e, "\"aperture\"") || contains(e, "\"focus_distance\"")), std::string("a lens out of range is caught: ") + bad + " -> " + e);
		}
	}

	// A code exercise for the courses these tests write.
	constexpr char kHalf[] = "--- start\nfunction half(x)\n  return x\nend\n--- solution\nfunction half(x)\n  return x / 2 -- so\nend\n"
		"--- checks\n-- Of four\nhalf(4) --> 2\n-- if 4: The same.\n";

	// A course written to a folder of its own: what loads, and what is said about
	// what doesn't.
	void test_course_format() {
		namespace fs = std::filesystem;
		const fs::path dir = own_folder("lessons_test");
		std::error_code ec;
		fs::remove_all(dir, ec);
		fs::create_directories(dir / "scenes", ec);
		write_file(dir / "scenes" / "s.json", R"({ "version": 1, "entities": [] })");
		const char* lesson = R"({ "title": "T", "scene": "scenes/s.json", "steps": [ { "title": "A", "text": "x" } ] })";
		write_file(dir / "a.json", lesson);
		write_file(dir / "b.json", lesson);

		const auto load = [&](const char* course, std::vector<std::string>& errors) {
			write_file(dir / "course.json", course);
			errors.clear();
			return load_course(dir, errors);
		};

		std::vector<std::string> errors;
		Course course = load(R"({ "parts": [ { "title": "P", "summary": "S", "lessons": [ "a.json", "missing.json" ] } ] })", errors);
		check(course.parts.size() == 1 && course.parts[0].lessons.size() == 1 && course.lessons.size() == 1 &&
			course.lessons[0].id == "a" && course.parts[0].summary == "S", "a course's part holds the lessons that load, in order");
		check(said(errors, { "missing.json", "isn't there" }), "a lesson listed but missing is named");
		check(said(errors, { "b.json", "course.json" }), "a lesson file the course doesn't list is named");

		course = load(R"({ "parts": [ { "title": "P", "lessons": [ "a.json" ] }, { "title": "Q", "lessons": [ "b.json" ] } ] })", errors);
		check(errors.empty() && course.parts.size() == 2 && course.parts[1].lessons.size() == 1 && course.parts[1].lessons[0] == 1 &&
			course.lessons[1].id == "b", "a course of two parts, every lesson in it, loads without a word");

		course = load(R"({ "parts": [ { "title": "P", "lessons": [ "a.json", "a.json" ] } ] })", errors);
		check(course.parts.empty() && said(errors, { "part 1", "\"a.json\"", "twice" }), "a lesson in the course twice is named");
		load(R"({ "parts": [ { "title": "P", "lesons": [ "a.json" ] } ] })", errors);
		check(said(errors, { "part 1", "\"lesons\"" }), "an unknown key of a part is named");
		load(R"({ "parts": [ { "lessons": [ "a.json" ] } ] })", errors);
		check(said(errors, { "part 1", "\"title\"" }), "a part needs a title");
		load(R"({ "chapters": [] })", errors);
		check(said(errors, { "course.json", "\"chapters\"" }), "an unknown key of the course is named");

		// A step's code exercise is read from its own file.
		constexpr char kBoth[] = R"({ "parts": [ { "title": "P", "lessons": [ "a.json", "b.json" ] } ] })";
		write_file(dir / "b.json", R"({ "title": "T", "steps": [ { "title": "A", "text": "x" },
			{ "title": "B", "text": "y", "task": "t", "code": "code/half.lua" } ] })");
		course = load(kBoth, errors);
		check(course.lessons.size() == 1 && said(errors, { "b.json", "step 2", "\"code/half.lua\"" }), "a code exercise that isn't there is named");
		fs::create_directories(dir / "code", ec);
		write_file(dir / "code" / "half.lua", "--- start\nx = 1\n--- solution\nx = 2\n");
		load(kBoth, errors);
		check(said(errors, { "b.json", "step 2", "\"code/half.lua\"", "checks" }), "and so is one that's wrong, with why" + together(errors));
		write_file(dir / "code" / "half.lua", kHalf);
		course = load(kBoth, errors);
		check(errors.empty() && course.lessons.size() == 2 && course.lessons[1].steps[1].code && course.lessons[1].steps[1].code->checks.size() == 1 &&
			course.lessons[1].steps[1].code->id() == "half", "a code exercise is loaded with its lesson");
		// Its task goes with its checks; code to play with has neither.
		constexpr char kPlay[] = "--- start\nfunction pixel(u, v) return u end\n--- picture\n";
		constexpr char kNoTask[] = R"({ "title": "U", "steps": [ { "title": "B", "text": "y", "code": "code/half.lua" } ] })";
		constexpr char kTask[] = R"({ "title": "U", "steps": [ { "title": "B", "text": "y", "task": "t", "code": "code/half.lua" } ] })";
		write_file(dir / "b.json", kNoTask);
		course = load(kBoth, errors);
		check(course.lessons.size() == 1 && said(errors, { "b.json", "step 1", "checks", "\"task\"" }), "an exercise with no task is named" + together(errors));
		write_file(dir / "code" / "half.lua", kPlay);
		course = load(kBoth, errors);
		check(errors.empty() && course.lessons.size() == 2 && !course.lessons[1].steps[0].code->has_goal(), "code to play with, and no task" + together(errors));
		write_file(dir / "b.json", kTask);
		course = load(kBoth, errors);
		check(course.lessons.size() == 1 && said(errors, { "b.json", "step 1", "\"task\"", "play" }), "a task for code to play with is named" + together(errors));
		write_file(dir / "code" / "half.lua", kHalf);
		write_file(dir / "code" / "spare.lua", kHalf);
		load(kBoth, errors);
		check(errors.size() == 1 && said(errors, { "code/spare.lua", "no lesson" }), "one that no lesson has is named");
		fs::remove(dir / "course.json", ec);
		errors.clear();
		load_course(dir, errors);
		check(said(errors, { "course.json", "isn't" }), "a folder without course.json says so");
		fs::remove_all(dir, ec);
	}

	// The course in another language: its words over the lessons' own, from a folder
	// named for it; what is wrong in a translation is said, and its lesson stays in English.
	void test_translation_format() {
		namespace fs = std::filesystem;
		const fs::path dir = own_folder("lessons_translation_test");
		std::error_code ec;
		fs::remove_all(dir, ec);
		fs::create_directories(dir / "scenes", ec);
		fs::create_directories(dir / "es", ec);
		write_file(dir / "scenes" / "s.json", R"({ "version": 1, "entities": [] })");
		write_file(dir / "a.json", R"({ "title": "One", "summary": "S", "scene": "scenes/s.json", "steps": [
			{ "title": "A", "text": [ "x", "y" ], "try": [ "t" ], "setup": { "samples": 7 } },
			{ "title": "B", "text": "z", "figure": { "kind": "point", "goal": { "place": [ 1, 2 ] } }, "task": "Put P at ({x}, {y})." } ] })");
		write_file(dir / "b.json", R"({ "title": "Two", "steps": [ { "title": "C", "text": "w" } ] })");
		write_file(dir / "course.json", R"({ "parts": [ { "title": "P", "summary": "S", "lessons": [ "a.json", "b.json" ] } ] })");
		write_file(dir / "es" / "course.json", R"({ "parts": [ { "title": "Parte", "summary": "Resumen" } ] })");

		const auto load = [&](const char* words, std::vector<std::string>& errors) {
			write_file(dir / "es" / "a.json", words);
			errors.clear();
			return load_course(dir, errors, "es");
		};

		std::vector<std::string> errors;
		Course course = load(R"({ "title": "Uno", "summary": "R", "steps": [
			{ "title": "A1", "text": [ "x1", "y1" ], "try": [ "t1" ] },
			{ "title": "B1", "text": "z1", "task": "Pon P en ({x}, {y})." } ] })", errors);
		check(course.lessons.size() == 2, "a course with a translation loads");
		if (course.lessons.size() != 2) return;
		const Lesson& a = course.lessons[0];
		check(errors.empty() && a.title == "Uno" && a.summary == "R" && a.steps[0].title == "A1" && a.steps[0].text[1].text == "y1" &&
			a.steps[0].try_this[0] == "t1" && a.steps[1].text[0].text == "z1" && a.steps[1].task == "Pon P en ({x}, {y}).",
			"a lesson's words, in the language");
		check(a.scene == "scenes/s.json" && a.steps[0].setup.samples == 7 && a.steps[1].figure && a.steps[1].figure->goal == "place",
			"the rest is the lesson's own: its scene, its setups, its figures");
		check(course.parts[0].title == "Parte" && course.parts[0].summary == "Resumen", "the parts' words, from the translation's course.json");
		check(course.lessons[1].title == "Two", "a lesson with no translation stays in English");

		course = load(R"({ "title": "Uno", "steps": [ { "title": "A1" } ] })", errors);
		check(course.lessons[0].title == "One" && said(errors, { "es/a.json", "steps" }),
			"a translation with a step too few is named, and its lesson stays in English");
		course = load(R"({ "title": "Uno", "scene": "x.json" })", errors);
		check(course.lessons[0].title == "One" && said(errors, { "es/a.json", "\"scene\"" }), "a translation has only words: a scene in it is named");
		load(R"({ "steps": [ { "task": "x" }, { "title": "B1" } ] })", errors);
		check(said(errors, { "es/a.json", "step 1", "\"task\"" }), "a task where the step has none is named");
		load(R"({ "steps": [ { "image": { "caption": "c" } }, { "title": "B1" } ] })", errors);
		check(said(errors, { "es/a.json", "step 1", "\"image\"" }), "an image's caption where the step has no image is named");

		// The code among a step's words is there too, the same but for its comments.
		write_file(dir / "b.json", R"({ "title": "Two", "steps": [ { "title": "C", "text": [ "w", { "glsl": [ "// half", "x * 0.5;" ], "from": "a.fs" } ] } ] })");
		write_file(dir / "es" / "a.json", "{}");
		const auto quoted = [&](const char* words) {
			write_file(dir / "es" / "b.json", words);
			errors.clear();
			return load_course(dir, errors, "es").lessons[1].steps[0];
		};
		const Step half_code = quoted(R"({ "steps": [ { "title": "C1", "text": [ "w1", { "glsl": "x*0.5; // la mitad", "from": "a.fs" } ] } ] })");
		check(errors.empty() && half_code.text.size() == 2 && half_code.text[1].text == "x*0.5; // la mitad", "code among a step's words, with its comments in the language" + together(errors));
		check(quoted(R"({ "steps": [ { "title": "C1", "text": [ "w1", { "glsl": "x * 0.6;", "from": "a.fs" } ] } ] })").title == "C" &&
			said(errors, { "es/b.json", "step 1", "x * 0.6 ;" }), "code that isn't the step's is named, and its lesson stays in English" + together(errors));
		quoted(R"({ "steps": [ { "title": "C1", "text": [ "w1" ] } ] })");
		check(said(errors, { "es/b.json", "step 1", "code 0 times" }), "and so is code left out" + together(errors));
		fs::remove(dir / "es" / "b.json", ec);

		// A code exercise's other words are in a file of its own, the same code in it.
		write_file(dir / "b.json", R"({ "title": "Two", "steps": [ { "title": "C", "text": "w", "task": "t", "code": "code/half.lua" } ] })");
		fs::create_directories(dir / "code", ec);
		fs::create_directories(dir / "es" / "code", ec);
		write_file(dir / "code" / "half.lua", kHalf);
		write_file(dir / "es" / "a.json", "{}");
		const auto code = [&](const std::string& words) {
			write_file(dir / "es" / "code" / "half.lua", words.c_str());
			errors.clear();
			const Course c = load_course(dir, errors, "es");
			return c.lessons.size() == 2 && c.lessons[1].steps[0].code ? *c.lessons[1].steps[0].code : CodeExercise{};
		};
		std::string half = kHalf;
		half.replace(half.find("Of four"), 7, "De cuatro");
		half.replace(half.find("so\n"), 2, "eso");
		const CodeExercise translated = code(half);
		check(errors.empty() && translated.checks.size() == 1 && translated.checks[0].name == "De cuatro" && contains(translated.solution, "-- eso") &&
			translated.file == "code/half.lua", "a code exercise in the language" + together(errors));
		const CodeExercise other = code(std::string(half).replace(half.find("x / 2"), 5, "x / 3"));
		check(other.checks.size() == 1 && other.checks[0].name == "Of four" && said(errors, { "es/code/half.lua", "solution" }),
			"one whose code is another is named, and stays in English" + together(errors));
		write_file(dir / "es" / "code" / "spare.lua", kHalf);
		code(half);
		check(errors.size() == 1 && said(errors, { "es/code/spare.lua", "no lesson" }), "and so is one no lesson has" + together(errors));

		write_file(dir / "es" / "c.json", "{}");
		course = load(R"({ "title": "Uno" })", errors);
		check(course.lessons[0].title == "Uno" && said(errors, { "es/c.json", "no lesson" }), "a translation of no lesson is named; the rest still loads");
		write_file(dir / "es" / "course.json", R"({ "parts": [ { "title": "Parte" }, { "title": "Otra" } ] })");
		course = load(R"({ "title": "Uno" })", errors);
		check(course.parts[0].title == "P" && said(errors, { "es/course.json", "parts" }), "a course.json with a part too many is named");
		errors.clear();
		course = load_course(dir, errors, "en");
		check(course.lessons[0].title == "One" && course.parts[0].title == "P", "in English, the lessons' own words");
		fs::remove_all(dir, ec);
	}

	// The marks of rich text a translation keeps in a step's words: its formulas ($),
	// bold (**) and code (`), its links' addresses and a task's {targets}.
	struct Marks {
		int formulas = 0, bold = 0, code = 0;
		std::multiset<std::string> links, targets;
	};

	void add_marks(Marks& m, const std::string& s) {
		for (size_t i = 0; i < s.size(); ++i) {
			if (s[i] == '$') ++m.formulas;
			else if (s[i] == '`') ++m.code;
			else if (s.compare(i, 2, "**") == 0) ++m.bold, ++i;
		}
		for (size_t at = s.find("]("); at != std::string::npos; at = s.find("](", at + 2)) {
			const size_t close = editor::ui::link_address_end(s, at + 2);
			if (close != std::string::npos) m.links.insert(s.substr(at + 2, close - at - 2));
		}
		for (const char* target : { "{x}", "{y}", "{z}", "{k}", "{length}", "{name}", "{matrix}", "{pixel}" })
			for (size_t at = s.find(target); at != std::string::npos; at = s.find(target, at + 1)) m.targets.insert(target);
	}

	Marks marks_of(const Step& step) {
		Marks m;
		for (const Paragraph& p : step.text)
			if (!p.code) add_marks(m, p.text);
		for (const std::string& t : step.try_this) add_marks(m, t);
		add_marks(m, step.task);
		if (step.image) add_marks(m, step.image->caption);
		return m;
	}

	// Each language the editor has (assets/lang) translates the whole course: every
	// lesson, and every word of each, with its paragraphs and the marks in them.
	void test_shipped_translations() {
		namespace fs = std::filesystem;
		using nlohmann::json;
		const fs::path dir = RAYTRAIL_LESSONS_DIR;
		std::vector<std::string> errors;
		const Course english = load_course(dir, errors);
		int languages = 0;
		std::error_code ec;
		for (const auto& entry : fs::directory_iterator(dir.parent_path() / "lang", ec)) {
			if (entry.path().extension() != ".json") continue;
			++languages;
			const std::string code = entry.path().stem().string();
			std::vector<std::string> errs;
			const Course course = load_course(dir, errs, code);
			for (const std::string& e : errs) check(false, code + ": the course loads: " + e);
			if (course.lessons.size() != english.lessons.size() || course.parts.size() != english.parts.size()) {
				check(false, code + ": the course loads whole");
				continue;
			}

			const auto read = [&](const std::string& name) {
				json j;
				if (std::ifstream in(dir / code / name); in) {
					try {
						in >> j;
					} catch (const json::exception&) {
					}
				}
				return j;
			};
			std::vector<std::string> problems;
			const json parts = read("course.json");
			for (size_t i = 0; i < english.parts.size(); ++i) {
				const json p = parts.contains("parts") && i < parts["parts"].size() ? parts["parts"][i] : json::object();
				if (!p.contains("title") || (!english.parts[i].summary.empty() && !p.contains("summary")))
					problems.push_back("course.json: part " + std::to_string(i + 1) + "'s words");
			}
			for (size_t i = 0; i < english.lessons.size(); ++i) {
				const Lesson& en = english.lessons[i];
				const Lesson& tr = course.lessons[i];
				const json words = read(en.file);
				if (!words.is_object()) {
					problems.push_back(en.file + ": no translation");
					continue;
				}
				const auto missing = [&](const std::string& what) { problems.push_back(en.file + ": " + what + " isn't translated"); };
				if (!words.contains("title")) missing("its title");
				if (!en.summary.empty() && !words.contains("summary")) missing("its summary");
				const json steps = words.contains("steps") ? words["steps"] : json::array();
				for (size_t s = 0; s < en.steps.size(); ++s) {
					const json w = s < steps.size() ? steps[s] : json::object();
					const Step& a = en.steps[s];
					const Step& b = tr.steps[s];
					const std::string step = "step " + std::to_string(s + 1);
					if (!w.contains("title")) missing(step + "'s title");
					if (!w.contains("text")) missing(step + "'s text");
					if (!a.try_this.empty() && !w.contains("try")) missing(step + "'s things to try");
					if (!a.task.empty() && !w.contains("task")) missing(step + "'s task");
					if (a.image && !a.image->caption.empty() && !(w.contains("image") && w["image"].contains("caption"))) missing(step + "'s caption");
					if (a.code && !fs::exists(dir / code / a.code->file, ec)) missing(step + "'s " + a.code->file);
					if (a.code && b.code) {
						for (size_t c = 0; c < a.code->checks.size() && c < b.code->checks.size(); ++c)
							if (a.code->checks[c].name == b.code->checks[c].name) missing(a.code->file + ", its check \"" + a.code->checks[c].name + "\"");
					}
					const auto changed = [&](const std::string& what, size_t was, size_t is) {
						problems.push_back(en.file + ": " + step + ", " + what + ": " + std::to_string(was) + " in English, " + std::to_string(is));
					};
					if (a.text.size() != b.text.size()) changed("paragraphs", a.text.size(), b.text.size());
					if (a.try_this.size() != b.try_this.size()) changed("things to try", a.try_this.size(), b.try_this.size());
					const Marks ma = marks_of(a), mb = marks_of(b);
					if (ma.formulas != mb.formulas) changed("$ (formulas)", ma.formulas, mb.formulas);
					if (ma.bold != mb.bold) changed("** (bold)", ma.bold, mb.bold);
					if (ma.code != mb.code) changed("` (code)", ma.code, mb.code);
					if (ma.links != mb.links) problems.push_back(en.file + ": " + step + ", the links go elsewhere");
					if (ma.targets != mb.targets) problems.push_back(en.file + ": " + step + ", the task's {targets} differ");
				}
			}
			check(problems.empty(), code + ": the course is translated, every lesson (" + std::to_string(english.lessons.size()) +
				") and every word, keeping the paragraphs, formulas, bold, code, links and targets");
			for (size_t i = 0; i < problems.size() && i < 30; ++i) std::printf("       %s\n", problems[i].c_str());
			if (problems.size() > 30) std::printf("       ... and %d more\n", static_cast<int>(problems.size()) - 30);
		}
		check(languages > 0, "the editor's languages are in editor/assets/lang");
	}

	// The language changed while a lesson is being taken: the course takes the other
	// language's words, and nothing else, so the lesson stays where it was.
	void test_easing() {
		bool arrives = true;
		float longest = 0.0f;
		for (const float dt : { 0.001f, 1.0f / 240.0f, 1.0f / 60.0f, 0.1f })
			for (const float rate : { 3.0f, 7.0f })
				for (const float target : { 0.0f, 1.0f, -2.5f, 23.0f, 1600.0f }) {
					float v = target == 0.0f ? 1.0f : 0.0f, t = 0.0f;
					for (; v != target && t < 6.0f; t += dt) v = editor::ui::approach(v, target, dt, rate);
					arrives = arrives && v == target;
					longest = std::max(longest, t);
				}
		char what[96];
		std::snprintf(what, sizeof what, "an eased value arrives at any frame rate (the slowest in %.1f s)", longest);
		check(arrives, what);
	}

	void test_take_words() {
		std::vector<std::string> errors;
		const std::filesystem::path dir = RAYTRAIL_LESSONS_DIR;
		const Course english = load_course(dir, errors);
		const Course spanish = load_course(dir, errors, "es");
		if (english.lessons.size() < 3 || english.parts.size() < 2 || spanish.lessons.size() != english.lessons.size()) {
			check(false, "the course loads in English and in Spanish, to take words from one to the other");
			return;
		}
		Course course = english;
		take_words(course, spanish);
		bool words = true, rest = true;
		for (size_t p = 0; p < course.parts.size(); ++p)
			words = words && course.parts[p].title == spanish.parts[p].title && course.parts[p].summary == spanish.parts[p].summary &&
				course.parts[p].lessons == english.parts[p].lessons;
		for (size_t i = 0; i < course.lessons.size(); ++i) {
			const Lesson& l = course.lessons[i];
			const Lesson& s = spanish.lessons[i];
			const Lesson& e = english.lessons[i];
			words = words && l.title == s.title && l.summary == s.summary;
			rest = rest && l.id == e.id && l.scene == e.scene && l.references.size() == e.references.size() &&
				l.steps.size() == e.steps.size();
			for (size_t k = 0; k < l.steps.size(); ++k) {
				const Step& a = l.steps[k];
				const Step& b = s.steps[k];
				const Step& c = e.steps[k];
				words = words && a.title == b.title && a.text == b.text && a.try_this == b.try_this && a.task == b.task &&
					(!a.image || (b.image && a.image->caption == b.image->caption)) &&
					(!a.code || (b.code && a.code->start == b.code->start && (a.code->checks.empty() || a.code->checks[0].name == b.code->checks[0].name)));
				rest = rest && a.has_setup == c.has_setup && a.figure.has_value() == c.figure.has_value() &&
					(!a.figure || (a.figure->kind == c.figure->kind && a.figure->goal == c.figure->goal && a.figure->target == c.figure->target)) &&
					a.image.has_value() == c.image.has_value() && (!a.image || a.image->file == c.image->file) &&
					a.code.has_value() == c.code.has_value() && (!a.code || a.code->file == c.code->file);
			}
		}
		check(course.lessons[0].title != english.lessons[0].title && course.parts[0].title != english.parts[0].title,
			"the course's words change with the language");
		check(words, "a course takes the other language's words: the parts', the lessons' and each step's");
		check(rest, "and keeps the rest: each lesson's scene, its steps' figures, exercises, setups and images");

		take_words(course, english);
		bool back = true;
		for (size_t p = 0; p < course.parts.size(); ++p)
			back = back && course.parts[p].title == english.parts[p].title && course.parts[p].summary == english.parts[p].summary;
		for (size_t i = 0; i < course.lessons.size(); ++i) {
			const Lesson& l = course.lessons[i];
			const Lesson& e = english.lessons[i];
			back = back && l.title == e.title && l.summary == e.summary;
			for (size_t k = 0; k < l.steps.size(); ++k)
				back = back && l.steps[k].title == e.steps[k].title && l.steps[k].text == e.steps[k].text &&
					l.steps[k].try_this == e.steps[k].try_this && l.steps[k].task == e.steps[k].task;
		}
		check(back, "and back to English, every word as it was");

		// What isn't the same course in the other language keeps its words.
		Course other = spanish;
		other.lessons[0].steps.pop_back();
		other.lessons[1].id = "not_a_lesson";
		other.parts.pop_back();
		Course kept = english;
		take_words(kept, other);
		check(kept.lessons[0].title == english.lessons[0].title && kept.lessons[1].title == english.lessons[1].title &&
			kept.lessons[2].title == spanish.lessons[2].title,
			"a lesson the other course has with other steps, or doesn't have, keeps its words");
		check(kept.parts[0].title == english.parts[0].title, "and so do the parts, when the other course has other parts");
	}

	// Light's figures, the parts they show and the exercises they set.
	void test_light_goals() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [
			{ "title": "A", "text": "x", "task": "t", "figure": { "kind": "shadow", "show": [ "ray" ], "goal": { "edge": true } } },
			{ "title": "B", "text": "x", "task": "t", "figure": { "kind": "shadow", "show": [ "size", "samples", "search" ], "goal": { "share": "random" } } },
			{ "title": "C", "text": "x", "task": "t", "figure": { "kind": "lambert", "show": [ "spread", "dot" ], "goal": { "cosine": 0.5 } } },
			{ "title": "D", "text": "x", "task": "t", "figure": { "kind": "falloff", "show": [ "squares", "distance" ], "goal": { "spread": 9 } } },
			{ "title": "E", "text": "x", "task": "t", "figure": { "kind": "sky_map", "show": [ "direction", "formula", "turn", "sun", "solid_angle", "samples" ],
				"goal": { "find": [ 0, 0, -1 ] } } },
			{ "title": "F", "text": "x", "figure": { "kind": "bounce", "show": [ "direct", "path", "colour" ] } },
			{ "title": "G", "text": "x", "task": "t", "figure": { "kind": "tint", "show": [ "second" ], "goal": { "tint": [ 0.8, 0.28, 0.3 ] } } },
			{ "title": "H", "text": "x", "task": "t", "figure": { "kind": "series", "show": [ "albedo", "sum" ], "goal": { "total": "random" } } },
			{ "title": "I", "text": "x", "task": "t", "figure": { "kind": "hemisphere", "show": [ "light", "cosine", "window", "recursion", "estimate" ],
				"goal": { "gather": 0.5 } } }
		] })"), error);
		check(lesson.has_value(), "the light figures and their goals parse " + error);
		if (lesson) {
			const auto& s = lesson->steps;
			check(s[0].figure && s[0].figure->kind == Figure::Kind::Shadow && s[0].figure->goal == "edge" && s[0].figure->target.empty(),
				"a shadow's edge, a flag");
			check(s[1].figure && s[1].figure->goal == "share" && s[1].figure->random && s[1].figure->shows("search"), "a random share of a lamp");
			check(s[2].figure && s[2].figure->kind == Figure::Kind::Lambert && s[2].figure->target == std::vector<float>{ 0.5f }, "a share of sunlight");
			check(s[3].figure && s[3].figure->kind == Figure::Kind::Falloff && s[3].figure->target == std::vector<float>{ 9 }, "squares to cover");
			check(s[4].figure && s[4].figure->kind == Figure::Kind::SkyMap && s[4].figure->target.size() == 3 && s[4].figure->shows("solid_angle"),
				"a direction to find on the sky's map");
			check(s[5].figure && s[5].figure->kind == Figure::Kind::Bounce && s[5].figure->goal.empty(), "a room's bounces, no exercise");
			check(s[6].figure && s[6].figure->kind == Figure::Kind::Tint && s[6].figure->target.size() == 3, "a light for a wall to send on");
			check(s[7].figure && s[7].figure->kind == Figure::Kind::Series && s[7].figure->random, "a random total of bounces");
			check(s[8].figure && s[8].figure->kind == Figure::Kind::Hemisphere && s[8].figure->target == std::vector<float>{ 0.5f }, "light to gather");
		}

		const struct {
			const char* figure;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "kind": "bounce", "goal": { "share": 0.5 } })", { "\"bounce\"", "no exercise" } },
			{ R"({ "kind": "tint", "goal": { "tint": [ 0.5, 0.5 ] } })", { "\"tint\"", "[r, g, b]" } },
			{ R"({ "kind": "shadow", "goal": { "edge": 1 } })", { "\"edge\"", "true" } },
			{ R"({ "kind": "sky_map", "show": [ "map" ] })", { "\"map\"", "\"direction\"", "\"samples\"" } },
		};
		for (const auto& m : mistakes) {
			const std::string text = R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "figure": )" +
				std::string(m.figure) + " } ] }";
			const std::string e = error_of(text.c_str());
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named: ") + m.figure + " -> " + e);
		}
	}

	void test_noise_goals() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [
			{ "title": "A", "text": "x", "task": "t", "figure": { "kind": "monte_carlo", "show": [ "error", "stratified", "samples" ], "goal": { "shrink": "random" } } },
			{ "title": "B", "text": "x", "figure": { "kind": "estimator", "show": [ "shape", "spread" ] } },
			{ "title": "C", "text": "x", "task": "t", "figure": { "kind": "inverse_cdf", "show": [ "pdf", "samples" ], "goal": { "send": -45 } } },
			{ "title": "D", "text": "x", "task": "t", "figure": { "kind": "mis_weights", "show": [ "weights", "roughness" ], "goal": { "split": 0.5 } } },
			{ "title": "E", "text": "x", "task": "t", "figure": { "kind": "roulette", "show": [ "chance", "average", "weight" ], "goal": { "fair": "random" } } },
			{ "title": "F", "text": "x", "figure": { "kind": "noise_filter", "show": [ "shape", "paint", "light", "samples" ] } },
			{ "title": "G", "text": "x", "task": "t", "figure": { "kind": "filter_passes", "show": [ "passes" ], "goal": { "reach": "random" } } }
		] })"), error);
		check(lesson.has_value(), "the figures of Less noise and their goals parse " + error);
		if (lesson) {
			const auto& s = lesson->steps;
			check(s[0].figure && s[0].figure->kind == Figure::Kind::MonteCarlo && s[0].figure->goal == "shrink" && s[0].figure->random &&
					s[0].figure->shows("stratified"),
				"a random number of times closer to pi");
			check(s[1].figure && s[1].figure->kind == Figure::Kind::Estimator && s[1].figure->goal.empty() && s[1].figure->shows("spread"),
				"samples weighed by their density, no exercise");
			check(s[2].figure && s[2].figure->kind == Figure::Kind::InverseCdf && s[2].figure->target == std::vector<float>{ -45.0f },
				"an angle for a bounce to leave at");
			check(s[3].figure && s[3].figure->kind == Figure::Kind::MisWeights && s[3].figure->target == std::vector<float>{ 0.5f },
				"a share of the light for the shadow rays");
			check(s[4].figure && s[4].figure->kind == Figure::Kind::Roulette && s[4].figure->goal == "fair" && s[4].figure->random,
				"a random chance to make a fair bet of");
			check(s[5].figure && s[5].figure->kind == Figure::Kind::NoiseFilter && s[5].figure->goal.empty() && s[5].figure->shows("shape") &&
					s[5].figure->shows("paint") && s[5].figure->shows("light"),
				"what the noise filter goes by, no exercise");
			check(s[6].figure && s[6].figure->kind == Figure::Kind::FilterPasses && s[6].figure->goal == "reach" && s[6].figure->random,
				"a random pixel for as few passes to hear");
		}

		const struct {
			const char* figure;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "kind": "estimator", "goal": { "shape": 1 } })", { "\"estimator\"", "no exercise" } },
			{ R"({ "kind": "monte_carlo", "goal": { "shrink": [ 2, 4 ] } })", { "\"shrink\"", "a number" } },
			{ R"({ "kind": "mis_weights", "goal": { "share": 0.5 } })", { "\"share\"", "\"split\"" } },
			{ R"({ "kind": "roulette", "show": [ "bet" ] })", { "\"bet\"", "\"chance\"", "\"weight\"" } },
			{ R"({ "kind": "noise_filter", "show": [ "normals" ] })", { "\"normals\"", "\"shape\"", "\"paint\"" } },
			{ R"({ "kind": "noise_filter", "goal": { "reach": 5 } })", { "\"noise_filter\"", "no exercise" } },
			{ R"({ "kind": "filter_passes", "goal": { "passes": 3 } })", { "\"passes\"", "\"reach\"" } },
		};
		for (const auto& m : mistakes) {
			const std::string text = R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "figure": )" +
				std::string(m.figure) + " } ] }";
			const std::string e = error_of(text.c_str());
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named: ") + m.figure + " -> " + e);
		}
	}

	void test_speed_goals() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "steps": [
			{ "title": "A", "text": "x", "task": "t", "figure": { "kind": "slabs", "show": [ "shape", "slab", "slabs" ], "goal": { "through": "random" } } },
			{ "title": "B", "text": "x", "figure": { "kind": "box_3d" } },
			{ "title": "C", "text": "x", "task": "t", "figure": { "kind": "bvh", "show": [ "tree", "walk" ], "goal": { "walk": 3 } } },
			{ "title": "D", "text": "x", "figure": { "kind": "growth" } },
			{ "title": "E", "text": "x", "task": "t", "figure": { "kind": "box_chance", "goal": { "chance": 0.5 } } },
			{ "title": "F", "text": "x", "task": "t", "figure": { "kind": "cut", "show": [ "cost" ], "goal": { "cheapest": "random" } } },
			{ "title": "G", "text": "x", "task": "t", "figure": { "kind": "copies", "goal": { "take": "random" } } }
		] })"), error);
		check(lesson.has_value(), "the figures of Speed and their goals parse " + error);
		if (lesson) {
			const auto& s = lesson->steps;
			check(s[0].figure && s[0].figure->kind == Figure::Kind::Slabs && s[0].figure->goal == "through" && s[0].figure->random &&
					s[0].figure->shows("slabs"),
				"a random box to send a ray through");
			check(s[1].figure && s[1].figure->kind == Figure::Kind::Box3d && s[1].figure->goal.empty(), "a box in space, no exercise");
			check(s[2].figure && s[2].figure->kind == Figure::Kind::Bvh && s[2].figure->target == std::vector<float>{ 3 } && s[2].figure->shows("walk"),
				"a ray to walk down the tree");
			check(s[3].figure && s[3].figure->kind == Figure::Kind::Growth && s[3].figure->goal.empty(), "tests against shapes, no exercise");
			check(s[4].figure && s[4].figure->kind == Figure::Kind::BoxChance && s[4].figure->target == std::vector<float>{ 0.5f },
				"a share of the rays for a box");
			check(s[5].figure && s[5].figure->kind == Figure::Kind::Cut && s[5].figure->goal == "cheapest" && s[5].figure->random && s[5].figure->shows("cost"),
				"a random row to cut");
			check(s[6].figure && s[6].figure->kind == Figure::Kind::Copies && s[6].figure->goal == "take" && s[6].figure->random,
				"a random ray to take into the model's space");
		}

		const struct {
			const char* figure;
			std::vector<const char*> says;
		} mistakes[] = {
			{ R"({ "kind": "box_3d", "goal": { "through": 1 } })", { "\"box_3d\"", "no exercise" } },
			{ R"({ "kind": "bvh", "goal": { "walk": [ 1, 2 ] } })", { "\"walk\"", "a number" } },
			{ R"({ "kind": "cut", "goal": { "lowest": "random" } })", { "\"lowest\"", "\"cheapest\"" } },
			{ R"({ "kind": "slabs", "show": [ "sides" ] })", { "\"sides\"", "\"shape\"", "\"slabs\"" } },
			{ R"({ "kind": "copies", "show": [ "tree" ] })", { "\"copies\"" } },
		};
		for (const auto& m : mistakes) {
			const std::string text = R"({ "title": "T", "steps": [ { "title": "A", "text": "x", "task": "t", "figure": )" +
				std::string(m.figure) + " } ] }";
			const std::string e = error_of(text.c_str());
			bool named = !e.empty();
			for (const char* part : m.says) named = named && contains(e, part);
			check(named, std::string("a mistake is caught and named: ") + m.figure + " -> " + e);
		}
	}

	void test_setups_add_up() {
		std::string error;
		const auto lesson = parse(nlohmann::json::parse(R"({ "title": "T", "scene": "s.json", "steps": [
			{ "title": "A", "text": "x", "setup": { "view": "normals", "samples": 10, "play": true } },
			{ "title": "B", "text": "y", "setup": { "samples": 20, "techniques": { "nee": false, "spread": false } } },
			{ "title": "C", "text": "z", "setup": { "view": "image", "inspect": { "at": [ 1, 2, 3 ] }, "compare": "nee", "noise_scale": 25, "sky": 0 } },
			{ "title": "D", "text": "w", "setup": { "inspect": { "point": [ 4, 5, 6 ] }, "walk_bvh": true, "compare": "spread", "noise_filter": true } },
			{ "title": "E", "text": "v", "setup": { "compare": "filter" } }
		] })"), error);
		check(lesson.has_value(), "a lesson of five steps parses " + error);
		if (!lesson) return;
		const Setup s0 = setup_at(*lesson, 0), s1 = setup_at(*lesson, 1), s2 = setup_at(*lesson, 2), s3 = setup_at(*lesson, 3), s4 = setup_at(*lesson, 4);
		check(s0.view == DebugView::Normals && s0.samples == 10 && s0.play, "a step sets up what it says");
		check(s1.view == DebugView::Normals && s1.samples == 20 && s1.nee == false && s1.spread == false && s1.mis == true && !s1.play,
			"the next step keeps what it doesn't change, but not play, which is the step's own");
		check(s2.view == DebugView::Image && s2.samples == 20 && s2.nee == false && s2.compare == Compare::Nee &&
			s2.inspect && s2.inspect->kind == Inspect::Kind::Pixel && s2.inspect->at.y == 2.0f &&
			s2.noise_scale && *s2.noise_scale == 0.25f && s2.sky == 0.0f, "a later step adds up every step before it");
		check(s3.inspect && s3.inspect->kind == Inspect::Kind::Point && s3.inspect->at.z == 6.0f && s3.walk_bvh == true &&
			s3.sky == 0.0f && s3.compare == Compare::Spread && s3.spread == false,
			"a point inspected, the BVH walked and the random numbers compared, over what the steps before set");
		check(s2.noise_filter == false && s3.noise_filter == true && s4.noise_filter == true && s4.compare == Compare::Filter,
			"the noise filter is off until a step turns it on, and compares with the image without it");
		check(s0.compare == Compare::None && s0.nee == true && s0.spread == true && s0.gi == true && s0.inspect &&
			s0.inspect->kind == Inspect::Kind::None && s0.walk_bvh == false && s0.render == true &&
			!s0.sky && !s0.ambient,
			"what no step sets comes from the lesson's defaults (the sky from the lesson's scene)");
		check(setup_at(*lesson, 0).view == DebugView::Normals && setup_at(*lesson, 0).nee == true,
			"a step is the same however it is reached: back to the first, nothing of the later ones");

		// A page between two steps in the lab.
		const auto mixed = parse(nlohmann::json::parse(R"({ "title": "T", "scene": "s.json", "steps": [
			{ "title": "A", "text": "x", "setup": { "compare": "triangles", "triangles": "each" } },
			{ "title": "B", "text": "y", "page": true },
			{ "title": "C", "text": "z", "setup": { "compare_split": 0.25 } }
		] })"), error);
		check(mixed && mixed->in_lab(0) && !mixed->in_lab(1) && mixed->in_lab(2) && !mixed->in_lab(3), "a step that's a page isn't in the lab, the others are");
		if (!mixed) return;
		const Setup last = setup_at(*mixed, 2);
		check(last.compare == Compare::Triangles && last.triangles == raytrail::render::Shown::Triangles && last.compare_split == 0.25f
			&& lesson_defaults().triangles == raytrail::render::Shown::Lit, "and what was set up before the page goes on after it");
	}

	void test_shipped_lessons() {
		using raytrail::components::CameraComponent;
		using raytrail::components::TransformComponent;

		std::vector<std::string> errors;
		const Course course = load_course(RAYTRAIL_LESSONS_DIR, errors);
		const std::vector<Lesson>& lessons = course.lessons;
		for (const std::string& e : errors) check(false, "the course loads: " + e);
		check(lessons.size() >= 2, "the lessons shipped load: " + std::to_string(lessons.size()));
		bool parts_full = !course.parts.empty();
		for (const Part& part : course.parts) parts_full = parts_full && !part.lessons.empty() && !part.summary.empty();
		check(parts_full, "every part of the course has lessons, and a summary for the map");
		bool summaries = true;
		for (const Lesson& lesson : lessons) summaries = summaries && !lesson.summary.empty();
		check(summaries, "every lesson has a summary, for the map");

		struct Size {
			int w, h;
		};
		const Size sizes[] = { { 160, 90 }, { 120, 90 }, { 240, 100 } }; // 16:9, 4:3, 2.4:1
		int pages = 0;
		for (const Lesson& lesson : lessons) {
			// Its exercises must be ones a reader can do: every step with a goal says it
			// in its task.
			bool tasks = true;
			for (const Step& step : lesson.steps)
				tasks = tasks && ((step.figure && !step.figure->goal.empty()) || (step.code && step.code->has_goal())) == !step.task.empty();
			check(tasks, lesson.file + ": every exercise with its task");
			// A page lesson: no scene to check.
			if (!lesson.has_scene()) {
				++pages;
				continue;
			}
			raytrail::Registry reg;
			const bool loaded = raytrail::scene_manager::load(reg, lesson.scene_path.generic_string());
			check(loaded, lesson.file + ": its scene opens");
			if (!loaded) continue;
			raytrail::systems::transform_update(reg);
			raytrail::systems::RaytracerSystem rt;
			rt.prepare_cpu_scene(reg);
			int first = 0;
			while (!lesson.in_lab(first)) ++first; // (there is one: see parse)
			check(lesson.steps[first].setup.camera.has_value(), lesson.file + ": the first step in the lab sets the camera");

			int inspected = 0;
			bool on_image = true, lands = true, reaches = true;
			for (int i = 0; i < static_cast<int>(lesson.steps.size()); ++i) {
				const Setup s = setup_at(lesson, i);
				if (!lesson.in_lab(i) || !s.inspect || s.inspect->kind == Inspect::Kind::None || !s.camera) continue;
				++inspected;
				CameraComponent camera;
				camera.target = s.camera->target;
				camera.fov = s.camera->fov;
				TransformComponent eye;
				eye.position = s.camera->position;
				if (s.inspect->kind == Inspect::Kind::Point) {
					// The camera's ray to the point: the first surface it meets is the point.
					const Vector3 to = Vector3Subtract(s.inspect->at, eye.position);
					const auto record = rt.inspect_ray({ eye.position, Vector3Normalize(to) }, 0);
					const bool hit = !record.vertices.empty() &&
						record.vertices[0].hit != raytrail::raytracing::PathVertex::Hit::Sky;
					const float off = hit ? Vector3Distance(record.vertices[0].position, s.inspect->at) : -1.0f;
					if (!hit || off > 0.01f * Vector3Length(to)) {
						reaches = false;
						std::printf("       step %d: the camera's ray to the point lands %.3f away from it\n", i + 1, off);
					}
				}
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
			check(reaches, lesson.file + ": the camera's ray reaches every point inspected");
		}
		std::printf("       (%d page lessons, %d in the lab)\n", pages, static_cast<int>(lessons.size()) - pages);
	}

	// The letters in `code` that the code's font can't write (ui::code_font: it has ASCII, and
	// Latin letters, but draws Ó without its accent).
	std::string strange_letters(const std::string& code) {
		std::string strange;
		for (size_t i = 0; i < code.size(); ++i) {
			const unsigned char c = static_cast<unsigned char>(code[i]);
			if (c < 0x80) continue;
			if ((c != 0xC2 && c != 0xC3) || code.compare(i, 2, "\xC3\x93") == 0) strange += code.substr(i, 4) + " "; // U+0080 to U+00FF
			++i;
		}
		return strange;
	}

	// Every code exercise shipped, in every language: the reader can solve it, and starts
	// with something left to do; its picture draws; and the font has its letters. Code to
	// play with has nothing to solve: it runs, and draws, as it is.
	void test_shipped_exercises() {
		namespace fs = std::filesystem;
		std::error_code ec;
		std::vector<std::string> languages{ "en" };
		for (const auto& entry : fs::directory_iterator(fs::path(RAYTRAIL_LESSONS_DIR).parent_path() / "lang", ec))
			if (entry.path().extension() == ".json") languages.push_back(entry.path().stem().string());

		std::map<std::string, std::string> ids; // what each keeps the reader's code under
		int count = 0;
		for (const std::string& language : languages) {
			std::vector<std::string> errors;
			const Course course = load_course(RAYTRAIL_LESSONS_DIR, errors, language);
			for (const Lesson& lesson : course.lessons) {
				for (const Step& step : lesson.steps) {
					if (!step.code) continue;
					++count;
					const CodeExercise& ex = *step.code;
					const std::string name = language + ", " + ex.file + ": ";
					if (const auto& [at, added] = ids.emplace(ex.id(), ex.file); !added) check(at->second == ex.file, name + "its name is its own");

					CodeRun solution(ex, ex.has_goal() ? ex.solution : ex.start);
					std::string failed;
					for (size_t i = 0; i < ex.checks.size(); ++i)
						if (solution.results()[i].state != CodeResult::State::Passed) failed += " \"" + ex.checks[i].name + "\" gives " + solution.results()[i].given;
					const std::string stopped = solution.error() ? " " + solution.error()->text : "";
					if (ex.has_goal()) {
						check(solution.solved(), name + "its solution passes every check" + failed + stopped);
						const CodeRun start(ex, ex.start);
						check(!start.error() && !start.solved(), name + "the code it starts with runs, and doesn't pass them all (" +
							std::to_string(start.passed()) + " of " + std::to_string(ex.checks.size()) + ")");
					} else {
						check(!solution.error(), name + "code to play with, and it runs" + stopped);
					}

					if (ex.draws) {
						bool drawn = solution.draws();
						for (int y = 0; y < 27 && drawn; ++y)
							for (int x = 0; x < 48 && drawn; ++x) {
								float rgb[3];
								drawn = solution.pixel((x + 0.5) * 2.0 / 27.0 - 48.0 / 27.0, (y + 0.5) * 2.0 / 27.0 - 1.0, rgb);
							}
						check(drawn, name + "its picture draws" + (solution.pixel_error() ? ": " + solution.pixel_error()->text : ""));
						CodeRun first(ex, ex.start);
						const CodeRun::Probe middle = solution.probe(0.0, 0.0), blank = first.probe(0.0, 0.0);
						check(!middle.error && !middle.answers.empty() && !blank.error, name + "and the mouse on it has something to say, from the start");
					}
					std::string text = ex.given + ex.start + ex.solution;
					for (const CodeCheck& c : ex.checks) text += c.call + c.answer;
					const std::string strange = strange_letters(text);
					check(strange.empty(), name + "the code's font has its letters " + strange);
				}
			}
		}
		check(count > 0, "the course has code exercises: " + std::to_string(count) + ", all languages counted");
	}

	// The code to read among the steps' words, in every language: it fits on the page, and
	// what it says is Raytrail's is in its file, line by line, as it says.
	void test_shipped_code() {
		namespace fs = std::filesystem;
		const fs::path root = fs::path(RAYTRAIL_LESSONS_DIR).parent_path().parent_path().parent_path(); // the repository's
		constexpr size_t kLongest = 62; // letters in a line: what fits at the letters' own size
		std::map<std::string, std::string> files;
		int count = 0, quoted = 0;
		for (const std::string language : { "en", "es" }) {
			std::vector<std::string> errors;
			for (const Lesson& lesson : load_course(RAYTRAIL_LESSONS_DIR, errors, language).lessons) {
				for (size_t s = 0; s < lesson.steps.size(); ++s) {
					for (const Paragraph& p : lesson.steps[s].text) {
						if (!p.code) continue;
						++count;
						const std::string name = language + ", " + lesson.file + ", step " + std::to_string(s + 1) + ", code: ";
						// Its pieces, between the comments that say some lines are left out.
						std::vector<std::string> pieces{ "" };
						std::istringstream lines(p.text);
						size_t longest = 0;
						for (std::string line; std::getline(lines, line);) {
							longest = std::max(longest, line.size());
							const size_t first = line.find_first_not_of(' ');
							if (first != std::string::npos && line.substr(first) == "// ...") pieces.emplace_back();
							else pieces.back() += line + "\n";
						}
						check(longest <= kLongest && p.text.find('\t') == std::string::npos && strange_letters(p.text).empty(),
							name + "its lines fit (the longest, " + std::to_string(longest) + " letters) and the font has their letters");
						if (p.from.empty()) continue;
						++quoted;
						if (!files.contains(p.from)) {
							std::ifstream in(root / p.from, std::ios::binary);
							files[p.from] = editor::lessons::bare_code(std::string(std::istreambuf_iterator<char>(in), {}), editor::ui::CodeLanguage::Glsl);
						}
						std::string missing;
						for (const std::string& piece : pieces) {
							const std::string bare = editor::lessons::bare_code(piece, editor::ui::CodeLanguage::Glsl);
							if (!contains(files[p.from], bare)) missing += "\n       " + bare;
						}
						check(missing.empty(), name + "it's in " + p.from + missing);
					}
				}
			}
		}
		check(quoted > 0, "the lessons quote code: " + std::to_string(count) + " times, Raytrail's own in " + std::to_string(quoted) + ", both languages counted");
	}

} // namespace

int main() {
	test_format();
	test_figures();
	test_exercises_and_media();
	test_space_goals();
	test_ray_tracing_goals();
	test_light_goals();
	test_noise_goals();
	test_speed_goals();
	test_setups_add_up();
	test_course_format();
	test_translation_format();
	test_shipped_lessons();
	test_shipped_exercises();
	test_shipped_code();
	test_shipped_translations();
	test_take_words();
	test_easing();
	std::printf("\n%s (%d failed)\n", g_failures == 0 ? "lessons: all passed" : "lessons: FAILED", g_failures);
	return g_failures == 0 ? 0 : 1;
}
