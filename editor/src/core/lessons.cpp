#include "editor/core/lessons.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <system_error>
#include <utility>

namespace editor::lessons {

	namespace {

		using nlohmann::json;
		using raytrail::systems::DebugView;
		using Compare = Setup::Compare;

		// What is wrong, and where: each level the parse climbs out of puts its
		// place in front ("step 2, setup: ...").
		struct ParseError {
			std::string message;
		};

		[[noreturn]] void fail(std::string message) { throw ParseError{ std::move(message) }; }

		std::string in_quotes(const std::string& s) { return "\"" + s + "\""; }

		std::string number(double v) {
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%g", v);
			return buf;
		}

		bool get_bool(const json& j, const std::string& key) {
			if (!j.is_boolean()) fail(in_quotes(key) + " is not true or false");
			return j.get<bool>();
		}

		float get_number(const json& j, const std::string& key, float lo, float hi) {
			if (!j.is_number()) fail(in_quotes(key) + " is not a number");
			const double v = j.get<double>();
			if (!(v >= lo && v <= hi)) fail(in_quotes(key) + " is " + number(v) + ", not from " + number(lo) + " to " + number(hi));
			return static_cast<float>(v);
		}

		int get_int(const json& j, const std::string& key, int lo, int hi) {
			if (!j.is_number_integer()) fail(in_quotes(key) + " is not a whole number");
			const long long v = j.get<long long>();
			if (v < lo || v > hi) fail(in_quotes(key) + " is " + std::to_string(v) + ", not from " + std::to_string(lo) + " to " + std::to_string(hi));
			return static_cast<int>(v);
		}

		std::string get_string(const json& j, const std::string& key) {
			if (!j.is_string()) fail(in_quotes(key) + " is not a string");
			return j.get<std::string>();
		}

		Vector3 get_vec3(const json& j, const std::string& key) {
			if (!j.is_array() || j.size() != 3 || !j[0].is_number() || !j[1].is_number() || !j[2].is_number())
				fail(in_quotes(key) + " is not [x, y, z]");
			return { j[0].get<float>(), j[1].get<float>(), j[2].get<float>() };
		}

		// A paragraph, or a list of them.
		std::vector<std::string> get_paragraphs(const json& j, const std::string& key) {
			if (j.is_string()) return { j.get<std::string>() };
			if (!j.is_array()) fail(in_quotes(key) + " is not a string or a list of strings");
			std::vector<std::string> out;
			for (const json& p : j) {
				if (!p.is_string()) fail(in_quotes(key) + " has an item that is not a string");
				out.push_back(p.get<std::string>());
			}
			return out;
		}

		template <typename E, size_t N>
		E get_name(const json& j, const std::string& key, const std::pair<const char*, E> (&names)[N]) {
			const std::string name = get_string(j, key);
			for (const auto& [n, e] : names)
				if (name == n) return e;
			std::string choices;
			for (size_t i = 0; i < N; ++i) choices += (i == 0 ? "" : i + 1 == N ? " or " : ", ") + in_quotes(names[i].first);
			fail(in_quotes(key) + " is " + in_quotes(name) + ", not " + choices);
		}

		const std::pair<const char*, DebugView> kViews[] = {
			{ "image", DebugView::Image }, { "normals", DebugView::Normals }, { "albedo", DebugView::Albedo },
			{ "bvh_cost", DebugView::BvhCost }, { "bounces", DebugView::Bounces },
			{ "light_by_bounce", DebugView::LightByBounce }, { "noise", DebugView::Noise },
		};

		const std::pair<const char*, Compare> kCompares[] = {
			{ "off", Compare::None }, { "nee", Compare::Nee }, { "cosine", Compare::Cosine },
			{ "roulette", Compare::Roulette }, { "mis", Compare::Mis }, { "bvh", Compare::Bvh },
		};

		const std::pair<const char*, bool> kModes[] = { { "render", true }, { "edit", false } };

		// An object of true/false flags, each one of `flags`.
		void get_flags(const json& j, const std::string& key, std::initializer_list<std::pair<const char*, std::optional<bool>*>> flags) {
			if (!j.is_object()) fail(in_quotes(key) + " is not an object");
			for (const auto& [name, value] : j.items()) {
				const auto it = std::find_if(flags.begin(), flags.end(), [&](const auto& f) { return name == f.first; });
				if (it == flags.end()) {
					std::string known;
					for (const auto& f : flags) known += (known.empty() ? "" : ", ") + in_quotes(f.first);
					fail(in_quotes(key) + " has an unknown key " + in_quotes(name) + " (it knows " + known + ")");
				}
				*it->second = get_bool(value, name);
			}
		}

		Camera get_camera(const json& j) {
			if (!j.is_object()) fail("\"camera\" is not an object");
			Camera c;
			bool position = false, target = false;
			for (const auto& [key, value] : j.items()) {
				if (key == "position") { c.position = get_vec3(value, key); position = true; }
				else if (key == "target") { c.target = get_vec3(value, key); target = true; }
				else if (key == "fov") c.fov = get_number(value, key, 5.0f, 150.0f);
				else fail("\"camera\" has an unknown key " + in_quotes(key));
			}
			if (!position || !target) fail("\"camera\" needs a \"position\" and a \"target\"");
			return c;
		}

		Inspect get_inspect(const json& j) {
			if (j.is_boolean()) {
				if (j.get<bool>()) fail("\"inspect\" is true: give the pixel, { \"at\": [x, y, z] }, or the point, { \"point\": [x, y, z] }");
				return {};
			}
			if (!j.is_object()) fail("\"inspect\" is not { \"at\": [x, y, z] }, { \"point\": [x, y, z] } or false");
			Inspect in;
			for (const auto& [key, value] : j.items()) {
				const bool pixel = key == "at";
				if (!pixel && key != "point") fail("\"inspect\" has an unknown key " + in_quotes(key));
				if (in.kind != Inspect::Kind::None) fail("\"inspect\" has both \"at\" and \"point\": one or the other");
				in.at = get_vec3(value, key);
				in.kind = pixel ? Inspect::Kind::Pixel : Inspect::Kind::Point;
			}
			if (in.kind == Inspect::Kind::None) fail("\"inspect\" needs \"at\" or \"point\"");
			return in;
		}

		Setup get_setup(const json& j) {
			if (!j.is_object()) fail("it is not an object");
			Setup s;
			for (const auto& [key, value] : j.items()) {
				if (key == "mode") s.render = get_name(value, key, kModes);
				else if (key == "camera") s.camera = get_camera(value);
				else if (key == "view") s.view = get_name(value, key, kViews);
				else if (key == "light_bounce") s.light_bounce = get_number(value, key, 0.0f, 16.0f);
				else if (key == "light_bounce_only") s.light_bounce_only = get_bool(value, key);
				else if (key == "cost_scale") s.cost_scale = get_int(value, key, 1, 100000);
				else if (key == "noise_scale") s.noise_scale = get_number(value, key, 0.1f, 1000.0f) / 100.0f;
				else if (key == "samples") s.samples = get_int(value, key, 1, 500);
				else if (key == "max_bounces") s.max_bounces = get_int(value, key, 1, 16);
				else if (key == "features")
					get_flags(value, key, { { "gi", &s.gi }, { "soft_shadows", &s.soft_shadows },
						{ "reflections", &s.reflections }, { "refraction", &s.refraction } });
				else if (key == "techniques")
					get_flags(value, key, { { "nee", &s.nee }, { "cosine", &s.cosine }, { "roulette", &s.roulette },
						{ "mis", &s.mis }, { "bvh", &s.bvh } });
				else if (key == "compare") s.compare = get_name(value, key, kCompares);
				else if (key == "compare_split") s.compare_split = get_number(value, key, 0.0f, 1.0f);
				else if (key == "sky") s.sky = get_number(value, key, 0.0f, 2.0f);
				else if (key == "ambient") s.ambient = get_number(value, key, 0.0f, 1.0f);
				else if (key == "inspect") s.inspect = get_inspect(value);
				else if (key == "path_steps") s.path_steps = get_int(value, key, 0, 1000);
				else if (key == "path_samples") {
					const int n = get_int(value, key, 0, 128);
					if (n > 0 && n < 4) fail("\"path_samples\" is " + std::to_string(n) + ": 0 for none, or from 4 to 128");
					s.path_samples = n;
				}
				else if (key == "play") s.play = get_bool(value, key);
				else if (key == "trail_view") s.trail_view = get_bool(value, key);
				else if (key == "walk_bvh") s.walk_bvh = get_bool(value, key);
				else fail("unknown key " + in_quotes(key));
			}
			return s;
		}

		Step get_step(const json& j) {
			if (!j.is_object()) fail("it is not an object");
			Step step;
			for (const auto& [key, value] : j.items()) {
				if (key == "title") step.title = get_string(value, key);
				else if (key == "text") step.text = get_paragraphs(value, key);
				else if (key == "try") step.try_this = get_paragraphs(value, key);
				else if (key == "setup") {
					try {
						step.setup = get_setup(value);
					} catch (const ParseError& e) {
						fail("setup: " + e.message);
					}
				}
				else fail("unknown key " + in_quotes(key));
			}
			if (step.title.empty()) fail("it has no \"title\"");
			if (step.text.empty()) fail("it has no \"text\"");
			return step;
		}

	} // namespace

	std::optional<Lesson> parse(const nlohmann::json& j, std::string& error) {
		try {
			if (!j.is_object()) fail("the lesson is not an object");
			Lesson lesson;
			bool has_steps = false;
			for (const auto& [key, value] : j.items()) {
				if (key == "title") lesson.title = get_string(value, key);
				else if (key == "summary") lesson.summary = get_string(value, key);
				else if (key == "scene") lesson.scene = get_string(value, key);
				else if (key == "steps") {
					if (!value.is_array()) fail("\"steps\" is not a list");
					has_steps = true;
					for (size_t i = 0; i < value.size(); ++i) {
						try {
							lesson.steps.push_back(get_step(value[i]));
						} catch (const ParseError& e) {
							fail("step " + std::to_string(i + 1) + ", " + e.message);
						}
					}
				}
				else fail("unknown key " + in_quotes(key));
			}
			if (lesson.title.empty()) fail("it has no \"title\"");
			if (lesson.scene.empty()) fail("it has no \"scene\"");
			if (!has_steps || lesson.steps.empty()) fail("it has no \"steps\"");
			return lesson;
		} catch (const ParseError& e) {
			error = e.message;
		} catch (const nlohmann::json::exception& e) {
			error = e.what();
		}
		return std::nullopt;
	}

	std::vector<Lesson> load_dir(const std::filesystem::path& dir, std::vector<std::string>& errors) {
		namespace fs = std::filesystem;
		std::error_code ec;
		std::vector<fs::path> files;
		for (const auto& entry : fs::directory_iterator(dir, ec)) {
			if (entry.is_regular_file(ec) && entry.path().extension() == ".json") files.push_back(entry.path());
		}
		std::sort(files.begin(), files.end());

		std::vector<Lesson> lessons;
		for (const fs::path& path : files) {
			const std::string name = path.filename().string();
			json j;
			try {
				std::ifstream in(path);
				in >> j;
			} catch (const json::exception& e) {
				errors.push_back(name + ": not valid JSON (" + e.what() + ")");
				continue;
			}
			std::string error;
			std::optional<Lesson> lesson = parse(j, error);
			if (!lesson) {
				errors.push_back(name + ": " + error);
				continue;
			}
			lesson->file = name;
			lesson->scene_path = dir / lesson->scene;
			if (!fs::is_regular_file(lesson->scene_path, ec)) {
				errors.push_back(name + ": its scene " + in_quotes(lesson->scene) + " isn't there");
				continue;
			}
			lessons.push_back(std::move(*lesson));
		}
		return lessons;
	}

	Setup lesson_defaults() {
		Setup s;
		s.render = true;
		s.view = DebugView::Image;
		s.light_bounce = 0.0f;
		s.light_bounce_only = false;
		s.cost_scale = 50;
		s.noise_scale = 0.1f;
		s.samples = 100;
		s.max_bounces = 4;
		s.gi = s.soft_shadows = s.reflections = s.refraction = true;
		s.nee = s.cosine = s.roulette = s.mis = s.bvh = true;
		s.compare = Compare::None;
		s.compare_split = 0.5f;
		s.sky = raytrail::systems::RaytracerSystem::DEFAULT_SKY_INTENSITY;
		s.ambient = raytrail::systems::RaytracerSystem::DEFAULT_AMBIENT_STRENGTH;
		s.inspect = Inspect{};
		s.path_steps = 0;
		s.path_samples = 0;
		s.trail_view = false;
		s.walk_bvh = false;
		return s;
	}

	void merge(Setup& base, const Setup& over) {
		const auto take = [](auto& to, const auto& from) {
			if (from) to = from;
		};
		take(base.render, over.render);
		take(base.camera, over.camera);
		take(base.view, over.view);
		take(base.light_bounce, over.light_bounce);
		take(base.light_bounce_only, over.light_bounce_only);
		take(base.cost_scale, over.cost_scale);
		take(base.noise_scale, over.noise_scale);
		take(base.samples, over.samples);
		take(base.max_bounces, over.max_bounces);
		take(base.gi, over.gi);
		take(base.soft_shadows, over.soft_shadows);
		take(base.reflections, over.reflections);
		take(base.refraction, over.refraction);
		take(base.nee, over.nee);
		take(base.cosine, over.cosine);
		take(base.roulette, over.roulette);
		take(base.mis, over.mis);
		take(base.bvh, over.bvh);
		take(base.compare, over.compare);
		take(base.compare_split, over.compare_split);
		take(base.sky, over.sky);
		take(base.ambient, over.ambient);
		take(base.inspect, over.inspect);
		take(base.path_steps, over.path_steps);
		take(base.path_samples, over.path_samples);
		take(base.trail_view, over.trail_view);
		take(base.walk_bvh, over.walk_bvh);
	}

	Setup setup_at(const Lesson& lesson, int index) {
		Setup s = lesson_defaults();
		if (lesson.steps.empty()) return s;
		const int last = std::clamp(index, 0, static_cast<int>(lesson.steps.size()) - 1);
		for (int i = 0; i <= last; ++i) merge(s, lesson.steps[i].setup);
		s.play = lesson.steps[last].setup.play;
		return s;
	}

} // namespace editor::lessons
