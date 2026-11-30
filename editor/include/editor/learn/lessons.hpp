#pragma once

// Lessons: a scene and a few steps of text that walk through how a path tracer
// makes an image, each step setting the lab up for what it says: the camera, the
// view, the techniques, the pixel the Path Inspector shows. One JSON file per
// lesson in assets/lessons, its scene in assets/lessons/scenes, and the course
// that orders them, course.json, beside them: parts of a few lessons each.
//
//   {
//     "parts": [
//       {
//         "title": "Rays",
//         "summary": "One sentence, for the course's map.",
//         "lessons": [ "one_ray_per_pixel.json", "where_a_ray_meets_a_sphere.json" ]
//       }
//     ]
//   }
//
// Every lesson file in the folder is in the course, once. A lesson is written by
// hand too:
//
//   {
//     "title": "One ray per pixel",
//     "summary": "One sentence, for the list of lessons.",
//     "scene": "scenes/one_ray_per_pixel.json",
//     "steps": [
//       {
//         "title": "A pixel's ray",
//         "text": [ "A paragraph.", "Another paragraph." ],
//         "try": [ "Something to try, in a line or two." ],
//         "figure": { "kind": "ray_sphere", "show": [ "point" ] },
//         "setup": { "inspect": { "at": [ -1.3, 1, 0 ] }, "trail_view": true }
//       }
//     ]
//   }
//
// The paragraphs and the things to try are rich text (ui/rich_text.hpp): **bold**,
// *italic*, `code`, and formulas in a little LaTeX, $inline$ or $$on a line of
// their own$$. A step's figure is drawn above its text (learn/figures.hpp), and
// "show" names the parts of it the step shows, besides what it always shows:
//
//   "ray_sphere":  a ray, O + t D, that can be dragged by its origin and by the tip of
//                  its direction. "point": P(t) running along it, with its t;
//                  "sphere": a sphere, its centre C and its radius r, and the distance
//                  from P to C; "hits": where the ray meets the sphere, t1 and t2, and
//                  the discriminant (the ray sweeps to and fro by itself).
//
// The parts ease in and out as the steps go by, and what was done to the figure
// (a point dragged) stays while the lesson lasts.
//
// A step's setup holds only what it changes. Entering a step sets the lab up as
// the lesson starts it (lesson_defaults) and then applies the setup of every step
// up to it, in order, so a step looks the same however it is reached: by Next, by
// Back or by its dot. "play" alone belongs to its own step. Every key is optional:
//
//   "mode":           "render" (the path tracer) or "edit"
//   "camera":         { "position": [x, y, z], "target": [x, y, z], "fov": degrees (vertical) }
//   "view":           "image", "normals", "albedo", "bvh_cost", "bounces", "light_by_bounce" or "noise"
//   "light_bounce":   the bounce Light by bounce shows (0: the light the camera ray finds)
//   "light_bounce_only": true for that bounce alone, false for every bounce up to it
//   "cost_scale":     the BVH Cost shown brightest, in tests (1-100000)
//   "noise_scale":    the relative error the Noise view shows brightest, in percent (0.1-1000)
//   "samples":        how many samples the preview accumulates (1-500)
//   "max_bounces":    bounces per path (1-16)
//   "features":       { "gi", "soft_shadows", "reflections", "refraction": true or false }
//   "techniques":     { "nee", "cosine", "roulette", "mis", "bvh": true or false }
//   "compare":        "off", "nee", "cosine", "roulette", "mis" or "bvh": splits the view
//   "compare_split":  where the split is, across the image (0-1)
//   "sky":            the sky's intensity (0-2; 0: black, and no light from it)
//   "ambient":        the ambient fill, the floor of light where none reaches (0-1)
//   "inspect":        { "at": [x, y, z] }: the Path Inspector shows the pixel that sees this
//                     point of the world, wherever the camera and the image's size put it;
//                     { "point": [x, y, z] }: it shows that point itself, its samples' paths
//                     fanning out from it (the camera's ray to it must reach it);
//                     false: neither
//   "path_steps":     how many steps of the path show (1: the camera ray alone); 0: all of it
//   "path_samples":   how many samples' paths show faint around it (4-128); 0: none
//   "play":           true plays the path back from its start (this step only)
//   "trail_view":     true shows the Trail View, false hides it
//   "walk_bvh":       true walks the BVH for the path's camera ray (the Path Inspector's
//                     Walk the BVH), from its start; false stops
//
// A key the format doesn't know, or a value of the wrong kind or out of range, is an
// error that names it and where it is: the editor logs it, and the lessons test fails.

#include <raylib.h>
#include <nlohmann/json_fwd.hpp>
#include <raytrail/systems/raytracer_system.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace editor::lessons {

	struct Camera {
		Vector3 position{};
		Vector3 target{};
		float fov = 45.0f;
	};

	// What the Path Inspector shows: the pixel that sees `at`, the point `at`
	// itself, or nothing.
	struct Inspect {
		enum class Kind { None, Pixel, Point };
		Kind kind = Kind::None;
		Vector3 at{};
	};

	// What a step sets up (see the format above); a key left out is unset.
	struct Setup {
		using Compare = raytrail::systems::RaytracerSystem::Compare;

		std::optional<bool> render;
		std::optional<Camera> camera;
		std::optional<raytrail::systems::DebugView> view;
		std::optional<float> light_bounce;
		std::optional<bool> light_bounce_only;
		std::optional<int> cost_scale;
		std::optional<float> noise_scale;   // a fraction (the file says it in percent)
		std::optional<int> samples;
		std::optional<int> max_bounces;
		std::optional<bool> gi, soft_shadows, reflections, refraction;
		std::optional<bool> nee, cosine, roulette, mis, bvh;
		std::optional<Compare> compare;
		std::optional<float> compare_split;
		std::optional<float> sky;
		std::optional<float> ambient;
		std::optional<Inspect> inspect;
		std::optional<int> path_steps;
		std::optional<int> path_samples;
		bool play = false;
		std::optional<bool> trail_view;
		std::optional<bool> walk_bvh;
	};

	// A step's figure (see the format above): which one, and the parts it shows.
	struct Figure {
		enum class Kind { RaySphere };
		Kind kind = Kind::RaySphere;
		std::vector<std::string> show;
		bool shows(const char* part) const;
	};

	struct Step {
		std::string title;
		std::vector<std::string> text;     // paragraphs
		std::vector<std::string> try_this; // things to try, one each
		std::optional<Figure> figure;
		Setup setup;
	};

	struct Lesson {
		std::string id;                    // its file name without ".json": what progress is kept under
		std::string file;                  // the lesson's file name, for errors
		std::string title;
		std::string summary;
		std::string scene;                 // as written: relative to the lesson's folder
		std::filesystem::path scene_path;  // and resolved, when loaded from a folder
		std::vector<Step> steps;
	};

	// A part of the course: a few lessons, in order.
	struct Part {
		std::string title;
		std::string summary;
		std::vector<int> lessons;          // into Course::lessons
	};

	struct Course {
		std::vector<Part> parts;
		std::vector<Lesson> lessons;       // in the course's order, part after part
	};

	// Parses a lesson. On an error, returns nothing and says what is wrong and where
	// ("step 2, setup: unknown key \"veiw\"").
	std::optional<Lesson> parse(const nlohmann::json& json, std::string& error);

	// The course in `dir`: course.json and the lessons it lists, their scenes resolved
	// from there. A lesson that doesn't load is left out, with an error naming it, and
	// so is a lesson file the course doesn't list.
	Course load_course(const std::filesystem::path& dir, std::vector<std::string>& errors);

	// How the lab starts every lesson, before its first step: the image in Render
	// mode, every feature and technique on, no split, the sky and the ambient fill
	// as the tracer starts them, nothing inspected. (Not the camera: a lesson's
	// first step sets it.)
	Setup lesson_defaults();

	// Overlays `over` on `base`: whatever `over` sets.
	void merge(Setup& base, const Setup& over);

	// What entering step `index` of `lesson` sets up: lesson_defaults, then the setup
	// of every step up to it, in order ("play" only from step `index` itself).
	Setup setup_at(const Lesson& lesson, int index);

} // namespace editor::lessons
