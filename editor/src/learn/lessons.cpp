#include "editor/learn/lessons.hpp"
#include "editor/ui/link_address.hpp"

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
		using raytrail::render::Shown;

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

		// A step's text: a paragraph, or a list of them, each of words or of code to read.
		std::vector<Paragraph> get_text(const json& j, const std::string& key) {
			std::vector<Paragraph> out;
			for (const json& p : j.is_array() ? j : json::array({ j })) {
				if (p.is_string()) {
					out.push_back({ p.get<std::string>() });
					continue;
				}
				if (!p.is_object() || !p.contains("glsl"))
					fail(in_quotes(key) + " has an item that is neither words, a string, nor code, { \"glsl\": [ \"a line\", \"another\" ] }");
				Paragraph& code = out.emplace_back();
				code.code = true;
				for (const auto& [k, value] : p.items()) {
					if (k == "glsl") {
						for (const std::string& line : get_paragraphs(value, k)) code.text += (code.text.empty() ? "" : "\n") + line;
					} else if (k == "from") {
						code.from = get_string(value, k);
					} else {
						fail(in_quotes(key) + " has code with an unknown key " + in_quotes(k) + " (it knows \"glsl\" and \"from\")");
					}
				}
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
			{ "roulette", Compare::Roulette }, { "mis", Compare::Mis }, { "spread", Compare::Spread },
			{ "bvh", Compare::Bvh }, { "filter", Compare::Filter }, { "triangles", Compare::Triangles },
		};

		const std::pair<const char*, Shown> kShown[] = {
			{ "image", Shown::Lit }, { "each", Shown::Triangles }, { "distances", Shown::Distances },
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

		// The figures: the parts each can show and the exercises it can set
		// (learn/figures.hpp draws them and checks the exercises).
		// A goal takes true (0 numbers), a number (1), or a list of so many numbers;
		// one that takes numbers takes "random" too.
		struct GoalKind {
			const char* name;
			int numbers;
			const char* shape; // the numbers, as the error says them
		};
		struct FigureKind {
			const char* name;
			Figure::Kind kind;
			std::vector<const char*> parts;
			std::vector<GoalKind> goals;
		};
		const FigureKind kFigures[] = {
			{ "point", Figure::Kind::Point, { "coordinates", "projections", "quadrants" }, { { "place", 2, "[x, y]" } } },
			{ "vector", Figure::Kind::Vector, { "components", "label", "copies", "origin" }, { { "make", 2, "[x, y]" } } },
			{ "vector_sum", Figure::Kind::VectorSum, { "sum", "parallelogram", "scale", "difference" }, { { "sum", 2, "[x, y]" } } },
			{ "length", Figure::Kind::Length, { "triangle", "length", "unit" }, { { "length", 1, "a number" } } },
			{ "dot", Figure::Kind::Dot, { "value", "angle", "projection" }, { { "perpendicular", 0, "true" }, { "dot", 1, "a number" } } },
			{ "line", Figure::Kind::Line, { "point", "ray", "segment", "normal" }, { { "on_line", 0, "true" } } },
			{ "circle", Figure::Kind::Circle, { "distance", "equation" }, { { "on_circle", 0, "true" } } },
			{ "ray_circle", Figure::Kind::RayCircle, { "point", "circle", "hits" }, { { "graze", 0, "true" } } },
			{ "ray_sphere", Figure::Kind::RaySphere, { "point", "sphere", "hits" }, { { "graze", 0, "true" } } },
			{ "space", Figure::Kind::Space, { "coordinates", "box", "length" }, { { "place", 3, "[x, y, z]" } } },
			{ "cross", Figure::Kind::Cross, { "parallelogram", "cross", "area", "swap" }, { { "area", 1, "a number" } } },
			{ "matrix", Figure::Kind::Matrix, { "grid", "shape", "point", "matrix" }, { { "matrix", 4, "[a, b, c, d]" } } },
			{ "transform", Figure::Kind::Transform, { "rotate", "scale", "translate", "order", "homogeneous", "vector" },
				{ { "match", 5, "[angle, sx, sy, tx, ty]" } } },
			{ "frames", Figure::Kind::Frames, { "local", "world", "child", "inverse" }, { { "land", 2, "[x, y]" } } },
			{ "projection", Figure::Kind::Projection, { "ray", "similar", "pixels", "depth", "focal" }, { { "pixel", 1, "a number" } } },
			{ "normal", Figure::Kind::Normal, { "normal", "colour", "inside" }, { { "face", 2, "[x, y]" } } },
			{ "closest", Figure::Kind::Closest, { "hits", "search" }, { { "first", 1, "a number" } } },
			{ "pixel_samples", Figure::Kind::PixelSamples, { "samples", "pattern" }, { { "cover", 1, "a number" } } },
			{ "scatter", Figure::Kind::Scatter, { "uniform", "lambert", "histogram", "acne" }, {} },
			{ "gamma", Figure::Kind::Gamma, { "corrected", "value" }, { { "gamma", 1, "a number" } } },
			{ "reflect", Figure::Kind::Reflect, { "normal", "formula", "fuzz" }, { { "bank", 2, "[x, y]" } } },
			{ "refract", Figure::Kind::Refract, { "angles", "ior", "inside", "schlick" },
				{ { "bend", 1, "a number" }, { "critical", 0, "true" } } },
			{ "camera", Figure::Kind::Camera, { "axes", "cross", "image", "fov", "roll" }, { { "look", 3, "[x, y, z]" } } },
			{ "lens", Figure::Kind::Lens, { "rays", "objects", "aperture", "focus" }, { { "balance", 0, "true" } } },
			{ "shadow", Figure::Kind::Shadow, { "ray", "size", "samples", "search" },
				{ { "edge", 0, "true" }, { "share", 1, "a number" } } },
			{ "lambert", Figure::Kind::Lambert, { "spread", "dot" }, { { "cosine", 1, "a number" } } },
			{ "falloff", Figure::Kind::Falloff, { "squares", "distance" }, { { "spread", 1, "a number" } } },
			{ "sky_map", Figure::Kind::SkyMap, { "direction", "formula", "turn", "sun", "solid_angle", "samples" },
				{ { "find", 3, "[x, y, z]" } } },
			{ "bounce", Figure::Kind::Bounce, { "direct", "path", "colour" }, {} },
			{ "tint", Figure::Kind::Tint, { "second" }, { { "tint", 3, "[r, g, b]" } } },
			{ "series", Figure::Kind::Series, { "sum", "albedo" }, { { "total", 1, "a number" } } },
			{ "hemisphere", Figure::Kind::Hemisphere, { "light", "cosine", "window", "recursion", "estimate" },
				{ { "gather", 1, "a number" } } },
			{ "monte_carlo", Figure::Kind::MonteCarlo, { "error", "stratified", "samples" }, { { "shrink", 1, "a number" } } },
			{ "estimator", Figure::Kind::Estimator, { "shape", "spread" }, {} },
			{ "inverse_cdf", Figure::Kind::InverseCdf, { "pdf", "samples" }, { { "send", 1, "a number" } } },
			{ "mis_weights", Figure::Kind::MisWeights, { "weights", "roughness" }, { { "split", 1, "a number" } } },
			{ "roulette", Figure::Kind::Roulette, { "chance", "average", "weight" }, { { "fair", 1, "a number" } } },
			{ "noise_filter", Figure::Kind::NoiseFilter, { "shape", "paint", "light", "samples" }, {} },
			{ "filter_passes", Figure::Kind::FilterPasses, { "passes" }, { { "reach", 1, "a number" } } },
			{ "slabs", Figure::Kind::Slabs, { "shape", "slab", "slabs" }, { { "through", 1, "a number" } } },
			{ "box_3d", Figure::Kind::Box3d, {}, {} },
			{ "bvh", Figure::Kind::Bvh, { "tree", "walk" }, { { "walk", 1, "a number" } } },
			{ "growth", Figure::Kind::Growth, {}, {} },
			{ "box_chance", Figure::Kind::BoxChance, {}, { { "chance", 1, "a number" } } },
			{ "cut", Figure::Kind::Cut, { "cost" }, { { "cheapest", 1, "a number" } } },
			{ "copies", Figure::Kind::Copies, {}, { { "take", 1, "a number" } } },
			{ "coverage", Figure::Kind::Coverage, { "sides", "box", "shared" }, { { "cover", 1, "a number" } } },
			{ "barycentric", Figure::Kind::Barycentric, { "mix" }, { { "weigh", 3, "[a, b, c]" } } },
			{ "perspective_mix", Figure::Kind::PerspectiveMix, {}, {} },
			{ "depth_buffer", Figure::Kind::DepthBuffer, { "distance" }, {} },
			{ "depth_steps", Figure::Kind::DepthSteps, { "surfaces" }, { { "apart", 1, "a number" } } },
			{ "journey", Figure::Kind::Journey, { "programs" }, {} },
			{ "clip", Figure::Kind::Clip, { "boxes" }, {} },
			{ "faces", Figure::Kind::Faces, {}, { { "front", 1, "a number" } } },
			{ "facets", Figure::Kind::Facets, {}, {} },
			{ "highlight", Figure::Kind::Highlight, { "curve", "halfway", "shininess" }, { { "shine", 2, "[surface, light]" } } },
			{ "shadow_map", Figure::Kind::ShadowMap, { "point", "margin", "soft" }, { { "margin", 1, "a number" } } },
		};

		// "a", "a or b", "a, b or c".
		std::string one_of(const std::vector<const char*>& names) {
			std::string s;
			for (size_t i = 0; i < names.size(); ++i)
				s += (i == 0 ? "" : i + 1 == names.size() ? " or " : ", ") + in_quotes(names[i]);
			return s;
		}

		void get_goal(const json& j, const FigureKind& kind, Figure& f) {
			if (kind.goals.empty()) fail(in_quotes(kind.name) + " sets no exercise: it takes no \"goal\"");
			std::vector<const char*> names;
			for (const GoalKind& g : kind.goals) names.push_back(g.name);
			if (!j.is_object() || j.size() != 1)
				fail("\"goal\" is not an object of one key (" + in_quotes(kind.name) + " has " + one_of(names) + ")");
			std::string name;
			json value;
			for (const auto& [k, v] : j.items()) {
				name = k;
				value = v;
			}
			const auto it = std::find_if(kind.goals.begin(), kind.goals.end(), [&](const GoalKind& g) { return name == g.name; });
			if (it == kind.goals.end())
				fail("\"goal\" is " + in_quotes(name) + ", not one " + in_quotes(kind.name) + " sets (it has " + one_of(names) + ")");
			f.goal = name;
			if (it->numbers == 0) {
				if (!value.is_boolean() || !value.get<bool>()) fail(in_quotes(name) + " is not true");
				return;
			}
			if (value.is_string() && value.get<std::string>() == "random") {
				f.random = true;
				return;
			}
			const std::string wrong = in_quotes(name) + " is not " + it->shape + " or \"random\"";
			if (it->numbers == 1) {
				if (!value.is_number()) fail(wrong);
				f.target = { value.get<float>() };
				return;
			}
			if (!value.is_array() || static_cast<int>(value.size()) != it->numbers) fail(wrong);
			for (const json& v : value) {
				if (!v.is_number()) fail(wrong);
				f.target.push_back(v.get<float>());
			}
		}

		Figure get_figure(const json& j) {
			if (!j.is_object()) fail("\"figure\" is not an object");
			const auto kind_it = j.find("kind");
			if (kind_it == j.end()) fail("\"figure\" has no \"kind\"");
			const std::string name = get_string(*kind_it, "kind");
			const FigureKind* kind = nullptr;
			for (const FigureKind& k : kFigures)
				if (name == k.name) kind = &k;
			if (!kind) {
				std::vector<const char*> known;
				for (const FigureKind& k : kFigures) known.push_back(k.name);
				fail("\"figure\" is of a kind there isn't, " + in_quotes(name) + " (there is " + one_of(known) + ")");
			}
			Figure f;
			f.kind = kind->kind;
			for (const auto& [key, value] : j.items()) {
				if (key == "kind") continue;
				if (key == "goal") {
					get_goal(value, *kind, f);
					continue;
				}
				if (key != "show") fail("\"figure\" has an unknown key " + in_quotes(key));
				if (!value.is_array()) fail("\"show\" is not a list");
				for (const json& part : value) {
					if (!part.is_string()) fail("\"show\" has an item that is not a string");
					const std::string p = part.get<std::string>();
					if (std::none_of(kind->parts.begin(), kind->parts.end(), [&](const char* n) { return p == n; }))
						fail("\"show\" has " + in_quotes(p) + ", not a part of " + in_quotes(name) + " (it has " + one_of(kind->parts) + ")");
					f.show.push_back(p);
				}
			}
			return f;
		}

		bool web_address(const std::string& url) {
			return url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0;
		}

		Image get_image(const json& j) {
			if (!j.is_object()) fail("\"image\" is not an object");
			Image image;
			for (const auto& [key, value] : j.items()) {
				if (key == "file") image.file = get_string(value, key);
				else if (key == "caption") image.caption = get_string(value, key);
				else fail("\"image\" has an unknown key " + in_quotes(key));
			}
			if (image.file.empty()) fail("\"image\" has no \"file\"");
			// PNG: the one kind of image raylib is built to read here (no JPG).
			if (std::filesystem::path(image.file).extension().string() != ".png")
				fail("\"image\" is " + in_quotes(image.file) + ", not a PNG");
			return image;
		}

		Reference get_reference(const json& j) {
			if (!j.is_object()) fail("it is not an object");
			Reference r;
			for (const auto& [key, value] : j.items()) {
				if (key == "title") r.title = get_string(value, key);
				else if (key == "by") r.by = get_string(value, key);
				else if (key == "url") r.url = get_string(value, key);
				else if (key == "watch") r.watch = get_bool(value, key);
				else fail("unknown key " + in_quotes(key));
			}
			if (r.title.empty()) fail("it has no \"title\"");
			if (!web_address(r.url)) fail("its \"url\" is not a web address (http:// or https://)");
			return r;
		}

		// Every [words](address) in a piece of rich text goes to the web.
		void check_links(const std::string& text) {
			for (size_t at = text.find("]("); at != std::string::npos; at = text.find("](", at + 2)) {
				const size_t close = ui::link_address_end(text, at + 2);
				if (close == std::string::npos) continue;
				const std::string url = text.substr(at + 2, close - at - 2);
				if (!web_address(url)) fail("a link goes to " + in_quotes(url) + ", not a web address (http:// or https://)");
			}
		}
		void check_links(const Step& step) {
			for (const Paragraph& p : step.text)
				if (!p.code) check_links(p.text);
			for (const std::string& t : step.try_this) check_links(t);
			check_links(step.task);
			if (step.image) check_links(step.image->caption);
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
						{ "mis", &s.mis }, { "spread", &s.spread }, { "bvh", &s.bvh } });
				else if (key == "noise_filter") s.noise_filter = get_bool(value, key);
				else if (key == "compare") s.compare = get_name(value, key, kCompares);
				else if (key == "compare_split") s.compare_split = get_number(value, key, 0.0f, 1.0f);
				else if (key == "triangles") s.triangles = get_name(value, key, kShown);
				else if (key == "aperture") s.aperture = get_number(value, key, 0.0f, 0.5f);
				else if (key == "focus_distance") s.focus_distance = get_number(value, key, 0.1f, 100.0f);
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
				else if (key == "text") step.text = get_text(value, key);
				else if (key == "try") step.try_this = get_paragraphs(value, key);
				else if (key == "task") step.task = get_string(value, key);
				else if (key == "figure") step.figure = get_figure(value);
				else if (key == "code") step.code.emplace().file = get_string(value, key);
				else if (key == "image") step.image = get_image(value);
				else if (key == "page") step.page = get_bool(value, key);
				else if (key == "setup") {
					try {
						step.setup = get_setup(value);
					} catch (const ParseError& e) {
						fail("setup: " + e.message);
					}
					step.has_setup = true;
				}
				else fail("unknown key " + in_quotes(key));
			}
			if (step.title.empty()) fail("it has no \"title\"");
			if (step.text.empty()) fail("it has no \"text\"");
			// An exercise has its words and what checks it, or neither (a code exercise's
			// checks are in its file: see load_lesson).
			const bool goal = step.figure && !step.figure->goal.empty();
			if (goal && step.task.empty()) fail("its figure sets a \"goal\" but it has no \"task\" to say it");
			if (step.code) {
				if (step.code->file.empty()) fail("its \"code\" names no file");
				if (step.figure || step.image) fail("it has a \"code\" exercise, which takes the place of a \"figure\" and an \"image\"");
			} else if (!goal && !step.task.empty()) {
				fail("it has a \"task\" but no figure with a \"goal\", nor \"code\", to check it");
			}
			if (step.page && step.has_setup) fail("it's a \"page\", and has a \"setup\" for a lab that isn't there");
			check_links(step);
			return step;
		}

		// The code among a step's words is the same in every language, but for its comments.
		void check_same_code(const Step& step, const std::vector<Paragraph>& words) {
			const auto code = [](const std::vector<Paragraph>& text) {
				std::vector<Paragraph> bare;
				for (const Paragraph& p : text)
					if (p.code) bare.push_back({ bare_code(p.text, ui::CodeLanguage::Glsl), true, p.from });
				return bare;
			};
			const std::vector<Paragraph> own = code(step.text), other = code(words);
			if (own.size() != other.size())
				fail("its \"text\" has code " + std::to_string(other.size()) + " times, and the step's " + std::to_string(own.size()));
			for (size_t i = 0; i < own.size(); ++i)
				if (own[i] != other[i]) fail("its \"text\" has code that isn't the step's: " + other[i].text);
		}

		// A step's words in another language, over its own: only what has words, and
		// only what the step has.
		void translate_step(Step& step, const json& j) {
			if (!j.is_object()) fail("it is not an object");
			for (const auto& [key, value] : j.items()) {
				if (key == "title") step.title = get_string(value, key);
				else if (key == "text") {
					std::vector<Paragraph> words = get_text(value, key);
					check_same_code(step, words);
					step.text = std::move(words);
				}
				else if (key == "try") step.try_this = get_paragraphs(value, key);
				else if (key == "task") {
					if (step.task.empty()) fail("it has a \"task\", but the step has none to translate");
					step.task = get_string(value, key);
				}
				else if (key == "image") {
					if (!step.image) fail("it has an \"image\", but the step has none");
					if (!value.is_object()) fail("\"image\" is not an object");
					for (const auto& [k, v] : value.items()) {
						if (k != "caption") fail("\"image\" has " + in_quotes(k) + ": only its \"caption\" has words");
						step.image->caption = get_string(v, k);
					}
				}
				else fail("unknown key " + in_quotes(key) + " (only words: \"title\", \"text\", \"try\", \"task\" and \"image\"'s \"caption\")");
			}
			if (step.title.empty()) fail("its \"title\" is empty");
			if (step.text.empty()) fail("its \"text\" is empty");
			check_links(step);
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
				else if (key == "references") {
					if (!value.is_array()) fail("\"references\" is not a list");
					for (size_t i = 0; i < value.size(); ++i) {
						try {
							lesson.references.push_back(get_reference(value[i]));
						} catch (const ParseError& e) {
							fail("reference " + std::to_string(i + 1) + ", " + e.message);
						}
					}
				}
				else fail("unknown key " + in_quotes(key));
			}
			if (lesson.title.empty()) fail("it has no \"title\"");
			if (!has_steps || lesson.steps.empty()) fail("it has no \"steps\"");
			// A page lesson has no scene to set up, and all its steps are pages.
			if (!lesson.has_scene()) {
				for (size_t i = 0; i < lesson.steps.size(); ++i) {
					const std::string step = "step " + std::to_string(i + 1);
					if (lesson.steps[i].has_setup) fail(step + " has a \"setup\", but the lesson has no \"scene\" to set up");
					if (lesson.steps[i].page) fail(step + " is a \"page\", as every step is in a lesson without a \"scene\"");
				}
			} else if (std::all_of(lesson.steps.begin(), lesson.steps.end(), [](const Step& s) { return s.page; })) {
				fail("every step is a \"page\", so its \"scene\" is never seen");
			}
			return lesson;
		} catch (const ParseError& e) {
			error = e.message;
		} catch (const nlohmann::json::exception& e) {
			error = e.what();
		}
		return std::nullopt;
	}

	bool Figure::shows(const char* part) const {
		return std::find(show.begin(), show.end(), part) != show.end();
	}

	bool translate(Lesson& lesson, const nlohmann::json& j, std::string& error) {
		Lesson out = lesson; // all of it, or none
		try {
			if (!j.is_object()) fail("the translation is not an object");
			for (const auto& [key, value] : j.items()) {
				if (key == "title") out.title = get_string(value, key);
				else if (key == "summary") out.summary = get_string(value, key);
				else if (key == "steps") {
					if (!value.is_array()) fail("\"steps\" is not a list");
					if (value.size() != out.steps.size())
						fail("it has " + std::to_string(value.size()) + " steps, and the lesson " + std::to_string(out.steps.size()));
					for (size_t i = 0; i < value.size(); ++i) {
						try {
							translate_step(out.steps[i], value[i]);
						} catch (const ParseError& e) {
							fail("step " + std::to_string(i + 1) + ", " + e.message);
						}
					}
				}
				else fail("unknown key " + in_quotes(key) + " (only words: \"title\", \"summary\" and the \"steps\"')");
			}
			if (out.title.empty()) fail("its \"title\" is empty");
		} catch (const ParseError& e) {
			error = e.message;
			return false;
		} catch (const nlohmann::json::exception& e) {
			error = e.what();
			return false;
		}
		lesson = std::move(out);
		return true;
	}

	bool translate(Course& course, const nlohmann::json& j, std::string& error) {
		std::vector<Part> parts = course.parts;
		try {
			if (!j.is_object()) fail("the translation is not an object");
			for (const auto& [key, value] : j.items()) {
				if (key != "parts") fail("unknown key " + in_quotes(key) + " (only the \"parts\"' words)");
				if (!value.is_array()) fail("\"parts\" is not a list");
				if (value.size() != parts.size())
					fail("it has " + std::to_string(value.size()) + " parts, and the course " + std::to_string(parts.size()));
				for (size_t i = 0; i < value.size(); ++i) {
					try {
						if (!value[i].is_object()) fail("it is not an object");
						for (const auto& [k, v] : value[i].items()) {
							if (k == "title") parts[i].title = get_string(v, k);
							else if (k == "summary") parts[i].summary = get_string(v, k);
							else fail("unknown key " + in_quotes(k) + " (only words: \"title\" and \"summary\")");
						}
						if (parts[i].title.empty()) fail("its \"title\" is empty");
					} catch (const ParseError& e) {
						fail("part " + std::to_string(i + 1) + ", " + e.message);
					}
				}
			}
		} catch (const ParseError& e) {
			error = e.message;
			return false;
		}
		course.parts = std::move(parts);
		return true;
	}

	void take_words(Course& course, const Course& from) {
		if (from.parts.size() == course.parts.size()) {
			for (size_t p = 0; p < course.parts.size(); ++p) {
				course.parts[p].title = from.parts[p].title;
				course.parts[p].summary = from.parts[p].summary;
			}
		}
		for (Lesson& lesson : course.lessons) {
			const auto it = std::find_if(from.lessons.begin(), from.lessons.end(), [&](const Lesson& l) { return l.id == lesson.id; });
			if (it == from.lessons.end() || it->steps.size() != lesson.steps.size()) continue;
			lesson.title = it->title;
			lesson.summary = it->summary;
			for (size_t k = 0; k < lesson.steps.size(); ++k) {
				Step& step = lesson.steps[k];
				const Step& words = it->steps[k];
				step.title = words.title;
				step.text = words.text;
				step.try_this = words.try_this;
				step.task = words.task;
				if (step.image && words.image) step.image->caption = words.image->caption;
				if (step.code && words.code && step.code->file == words.code->file) step.code = words.code;
			}
		}
	}

	namespace {

		// The lesson in `dir`/`name`, its scene resolved; or nothing, with an error naming it.
		std::optional<Lesson> load_lesson(const std::filesystem::path& dir, const std::string& name, std::vector<std::string>& errors) {
			json j;
			try {
				std::ifstream in(dir / name);
				if (!in) {
					errors.push_back(name + ": it isn't there");
					return std::nullopt;
				}
				in >> j;
			} catch (const json::exception& e) {
				errors.push_back(name + ": not valid JSON (" + e.what() + ")");
				return std::nullopt;
			}
			std::string error;
			std::optional<Lesson> lesson = parse(j, error);
			if (!lesson) {
				errors.push_back(name + ": " + error);
				return std::nullopt;
			}
			lesson->file = name;
			lesson->id = std::filesystem::path(name).stem().string();
			std::error_code ec;
			if (lesson->has_scene()) {
				lesson->scene_path = dir / lesson->scene;
				if (!std::filesystem::is_regular_file(lesson->scene_path, ec)) {
					errors.push_back(name + ": its scene " + in_quotes(lesson->scene) + " isn't there");
					return std::nullopt;
				}
			}
			for (size_t i = 0; i < lesson->steps.size(); ++i) {
				Step& step = lesson->steps[i];
				const std::string where = name + ": step " + std::to_string(i + 1) + ", ";
				if (step.code) {
					std::optional<CodeExercise> code = load_exercise(dir / step.code->file, error);
					if (!code) {
						errors.push_back(where + "its code " + in_quotes(step.code->file) + ": " + error);
						return std::nullopt;
					}
					if (code->has_goal() && step.task.empty()) {
						errors.push_back(where + "its code has checks to pass, but the step has no \"task\" to say what it's for");
						return std::nullopt;
					}
					if (!code->has_goal() && !step.task.empty()) {
						errors.push_back(where + "it has a \"task\", but its code has no checks for it: it's code to play with");
						return std::nullopt;
					}
					code->file = step.code->file;
					step.code = std::move(code);
				}
				if (step.image) {
					step.image->path = dir / step.image->file;
					if (!std::filesystem::is_regular_file(step.image->path, ec)) {
						errors.push_back(where + "its image " + in_quotes(step.image->file) + " isn't there");
						return std::nullopt;
					}
				}
			}
			return lesson;
		}

		// The code exercises in `dir` (its code/ folder) that no lesson of the course has.
		std::vector<std::string> spare_exercises(const std::filesystem::path& dir, const Course& course) {
			std::vector<std::string> spare;
			std::error_code ec;
			for (const auto& entry : std::filesystem::directory_iterator(dir / "code", ec)) {
				const std::string file = "code/" + entry.path().filename().string();
				const bool used = std::any_of(course.lessons.begin(), course.lessons.end(), [&](const Lesson& l) {
					return std::any_of(l.steps.begin(), l.steps.end(), [&](const Step& s) { return s.code && s.code->file == file; });
				});
				if (!used) spare.push_back(file);
			}
			std::sort(spare.begin(), spare.end());
			return spare;
		}

		// A part of course.json: its lessons loaded into `course` as they are listed.
		Part get_part(const json& j, const std::filesystem::path& dir, Course& course,
			std::vector<std::string>& listed, std::vector<std::string>& errors) {
			if (!j.is_object()) fail("it is not an object");
			Part part;
			bool has_lessons = false;
			for (const auto& [key, value] : j.items()) {
				if (key == "title") part.title = get_string(value, key);
				else if (key == "summary") part.summary = get_string(value, key);
				else if (key == "lessons") {
					if (!value.is_array()) fail("\"lessons\" is not a list");
					has_lessons = true;
					for (const json& file : value) {
						if (!file.is_string()) fail("\"lessons\" has an item that is not a string");
						const std::string name = file.get<std::string>();
						if (std::find(listed.begin(), listed.end(), name) != listed.end())
							fail(in_quotes(name) + " is in the course twice");
						listed.push_back(name);
						if (std::optional<Lesson> lesson = load_lesson(dir, name, errors)) {
							part.lessons.push_back(static_cast<int>(course.lessons.size()));
							course.lessons.push_back(std::move(*lesson));
						}
					}
				}
				else fail("unknown key " + in_quotes(key));
			}
			if (part.title.empty()) fail("it has no \"title\"");
			if (!has_lessons) fail("it has no \"lessons\"");
			return part;
		}

	} // namespace

	Course load_course(const std::filesystem::path& dir, std::vector<std::string>& errors, const std::string& language) {
		namespace fs = std::filesystem;
		const size_t errors_before = errors.size();
		Course course;
		std::vector<std::string> listed;
		json j;
		try {
			std::ifstream in(dir / "course.json");
			if (!in) {
				errors.push_back("course.json: it isn't in " + dir.generic_string());
				return course;
			}
			in >> j;
		} catch (const json::exception& e) {
			errors.push_back(std::string("course.json: not valid JSON (") + e.what() + ")");
			return course;
		}
		try {
			if (!j.is_object()) fail("it is not an object");
			for (const auto& [key, value] : j.items()) {
				if (key != "parts") fail("unknown key " + in_quotes(key));
				if (!value.is_array()) fail("\"parts\" is not a list");
				for (size_t i = 0; i < value.size(); ++i) {
					try {
						course.parts.push_back(get_part(value[i], dir, course, listed, errors));
					} catch (const ParseError& e) {
						fail("part " + std::to_string(i + 1) + ", " + e.message);
					}
				}
			}
			if (course.parts.empty()) fail("it has no \"parts\"");
		} catch (const ParseError& e) {
			errors.push_back("course.json: " + e.message);
			return Course{};
		}

		// A lesson the course doesn't list would never be seen.
		std::error_code ec;
		std::vector<std::string> unlisted;
		for (const auto& entry : fs::directory_iterator(dir, ec)) {
			const std::string name = entry.path().filename().string();
			if (!entry.is_regular_file(ec) || entry.path().extension() != ".json" || name == "course.json") continue;
			if (std::find(listed.begin(), listed.end(), name) == listed.end()) unlisted.push_back(name);
		}
		std::sort(unlisted.begin(), unlisted.end());
		for (const std::string& name : unlisted) errors.push_back(name + ": it isn't in course.json, so it isn't in the course");
		const bool whole = errors.size() == errors_before; // (a lesson left out may be the one that has it)
		if (whole)
			for (const std::string& file : spare_exercises(dir, course)) errors.push_back(file + ": no lesson has this exercise");

		// Its words in another language, from the folder named for it: what has no
		// translation there stays as it is.
		if (!language.empty() && language != "en" && fs::is_directory(dir / language, ec)) {
			const auto read = [&](const std::string& name, json& j) {
				std::ifstream in(dir / language / name);
				if (!in) return false;
				try {
					in >> j;
					return true;
				} catch (const json::exception& e) {
					errors.push_back(language + "/" + name + ": not valid JSON (" + e.what() + ")");
					return false;
				}
			};
			json words;
			std::string error;
			if (read("course.json", words) && !translate(course, words, error)) errors.push_back(language + "/course.json: " + error);
			for (Lesson& lesson : course.lessons) {
				if (read(lesson.file, words) && !translate(lesson, words, error)) errors.push_back(language + "/" + lesson.file + ": " + error);
				for (Step& step : lesson.steps) {
					if (!step.code || !fs::exists(dir / language / step.code->file, ec)) continue;
					std::optional<CodeExercise> code = load_exercise(dir / language / step.code->file, error);
					if (code) error = code_differs(*step.code, *code);
					if (!code || !error.empty()) {
						errors.push_back(language + "/" + step.code->file + ": " + error);
						continue;
					}
					code->file = step.code->file;
					step.code = std::move(code);
				}
			}
			if (whole)
				for (const std::string& file : spare_exercises(dir / language, course))
					errors.push_back(language + "/" + file + ": no lesson has this exercise");
			for (const auto& entry : fs::directory_iterator(dir / language, ec)) {
				const std::string name = entry.path().filename().string();
				if (entry.path().extension() != ".json" || name == "course.json") continue;
				if (std::find(listed.begin(), listed.end(), name) == listed.end())
					errors.push_back(language + "/" + name + ": no lesson in the course has that name");
			}
		}
		return course;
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
		s.nee = s.cosine = s.roulette = s.mis = s.spread = s.bvh = true;
		s.noise_filter = false;
		s.compare = Compare::None;
		s.compare_split = 0.5f;
		s.triangles = Shown::Lit;
		s.aperture = 0.0f;
		s.focus_distance = 10.0f;
		// (Not the sky nor the ambient fill: the lesson's scene has them, and
		// each step begins from its own.)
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
		take(base.spread, over.spread);
		take(base.bvh, over.bvh);
		take(base.noise_filter, over.noise_filter);
		take(base.compare, over.compare);
		take(base.compare_split, over.compare_split);
		take(base.triangles, over.triangles);
		take(base.aperture, over.aperture);
		take(base.focus_distance, over.focus_distance);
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
