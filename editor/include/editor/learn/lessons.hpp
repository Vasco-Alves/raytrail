#pragma once

// Lessons: a few steps of words and moving figures that teach one idea at a time,
// from the geometry of the plane to how a path tracer makes an image. One JSON
// file per lesson in assets/lessons, and the course that orders them,
// course.json, beside them: parts of a few lessons each.
//
//   {
//     "parts": [
//       {
//         "title": "Rays",
//         "summary": "One sentence, for the course's map.",
//         "lessons": [ "one_ray_per_pixel.json", "where_a_ray_meets_a_circle.json" ]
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
//         "image": { "file": "images/a_picture.png", "caption": "What it shows." },
//         "setup": { "inspect": { "at": [ -1.3, 1, 0 ] }, "trail_view": true }
//       }
//     ],
//     "references": [
//       { "title": "Ray Tracing in One Weekend", "by": "Peter Shirley and others",
//         "url": "https://raytracing.github.io/", "watch": false }
//     ]
//   }
//
// A lesson with a "scene" (in assets/lessons/scenes) is taken in the lab: its page
// beside the scene, and each step's "setup" sets the lab up for what it says. One
// without is a page of its own, all words and figures, and its steps have no setup.
// Its "references" are for reading or watching more (a video: "watch": true), shown
// at its end; web addresses only.
//
// The paragraphs, the things to try, a task and a caption are rich text
// (ui/rich_text.hpp): **bold**, *italic*, `code`, [links](https://...) and formulas
// in a little LaTeX, $inline$ or $$on a line of their own$$. An image (a PNG, in
// assets/lessons) shows under the step's figure, with its caption.
//
// A step's figure is drawn above its words (learn/figures.hpp). "show" names the
// parts it shows besides what it always shows; they ease in and out as the steps go
// by, and what was done to the figure (a point dragged) stays while the lesson lasts.
// A value on a slider counts on the steps that show the slider; on the others, the
// figure is as it starts:
//
//   "point":       the plane, its axes, and a point P to drag. "coordinates": P's (x, y);
//                  "projections": P's feet on the axes; "quadrants": the signs of x and y.
//   "vector":      two points A and B, and the vector from A to B. "components": its two
//                  legs, across and up; "label": B - A, worked out; "copies": the same
//                  vector at other places; "origin": the same vector from the origin.
//   "vector_sum":  two vectors u and v from the origin. "sum": v from u's tip, and u + v;
//                  "parallelogram": u from v's tip too; "scale": k u, k on a slider;
//                  "difference": u - v, from v's tip to u's.
//   "length":      a vector v from the origin. "triangle": its legs, at right angles;
//                  "length": its length, worked out; "unit": the unit circle and v / |v|.
//   "dot":         two vectors a and b from the origin. "value": a . b, worked out;
//                  "angle": the angle between them; "projection": a's shadow on b.
//   "line":        a point O and a direction D, and the line through them. "point": P(t),
//                  t on a slider; "ray": the half where t >= 0; "segment": from t = 0 to
//                  1; "normal": a normal n, and a point Q coloured by its side.
//   "circle":      a centre C, a point on the circle that sets its radius, and a point Q.
//                  "distance": |Q - C| against r; "equation": the circle's equation.
//   "ray_circle":  a ray, O + t D, dragged by its origin and the tip of its direction.
//                  "point": P(t) running along it, with its t; "circle": a circle, its
//                  centre C and radius r, and the distance from P to C; "hits": where
//                  the ray meets the circle, t1 and t2, and the discriminant (the ray
//                  sweeps to and fro by itself). "ray_sphere": the same, of a sphere.
//   "space":       3D axes and the ground, seen from a view dragged round; a point P set
//                  by three sliders. "coordinates": its (x, y, z); "box": its feet on
//                  the ground and the axes; "length": its distance from the origin.
//   "cross":       3D, two vectors a and b dragged on the ground. "parallelogram": the
//                  one they span; "cross": a x b; "area": its length, the area; "swap":
//                  b x a too.
//   "matrix":      a 2x2 matrix, its columns (where the axes land) dragged. "grid": the
//                  plane's grid as the matrix moves it; "shape": an F, moved; "point": a
//                  point and where it lands; "matrix": the matrix, written out.
//   "transform":   an F turned, stretched and moved. "rotate": an angle, on a slider;
//                  "scale": sx and sy, on sliders; "translate": its origin, dragged;
//                  "order": the other order too, ghosted; "homogeneous": the 3x3 matrix;
//                  "vector": a direction, which moving doesn't move.
//   "frames":      an object with axes of its own, dragged and turned on the world's.
//                  "local": its own grid, and a point's coordinates on it; "world": the
//                  point's world coordinates; "child": a second object on the first;
//                  "inverse": a world point, and where it is on the object's axes.
//   "projection":  a camera from the side, its eye and its image, and a point dragged in
//                  front. "ray": the ray from the point to the eye; "similar": the two
//                  triangles; "pixels": the image's pixels, the one hit lit; "depth": a
//                  second point, twice as far; "focal": the image's distance, on a slider.
//   "normal":      a circle and a ray dragged as ray_circle's, landing on it at P (it
//                  sweeps by itself until dragged). "normal": the circle's normal at P,
//                  (P - C) / r; "colour": the normal as a colour, (n + 1) / 2, round the
//                  rim too; "inside": the ray may start inside, its normal turned to face it.
//   "closest":     three numbered circles and a ray dragged among them. "hits": where it
//                  meets each, the first one bright and what's behind it hidden;
//                  "search": the circles tested one by one, t_max closing in.
//   "pixel_samples": a circle, dragged, over an image of coarse pixels, each the share of
//                  its samples that see the circle, and a marked pixel up close.
//                  "samples": how many per pixel, on a slider; "pattern": where they go
//                  in the pixel, at random and Halton's.
//   "scatter":     a matte surface, a ray landing on it, and its bounces. "uniform": in
//                  every direction alike; "lambert": as the cosine says, with its circle;
//                  "histogram": the bounces' angles, counted; "acne": the point up close,
//                  a hair under the surface, and t_min.
//   "gamma":       the greys of light from 0 to 1, written as they are. "corrected": the
//                  same, square-rooted; "value": a value to store, on a slider.
//   "reflect":     a mirror, a ray dragged as ray_circle's, and its reflection. "normal":
//                  the normal, and the angles in and out; "formula": D's part along the
//                  normal, flipped; "fuzz": a fuzz on a slider, and the reflections it scatters.
//   "refract":     air above, glass below, and a ray through the surface, turned round
//                  where it meets it (it sweeps by itself until dragged). "angles": the two
//                  angles, and Snell's law worked out; "ior": the glass's index, on a slider;
//                  "inside": the ray may come from inside, past the critical angle;
//                  "schlick": how much of it is reflected, and the curve of it.
//   "camera":      3D, a camera's eye dragged on the ground and raised on a slider, looking
//                  at a ball. "axes": its own axes u, v, w; "cross": how cross products
//                  make them from an up vector; "image": its image, and the rays through
//                  its corners; "fov": the field of view, on a slider; "roll": the up
//                  vector tilted, on a slider.
//   "lens":        a camera's lens from the side, the plane in focus, and a pixel's rays
//                  from all over the lens. "objects": three balls at three depths, and how
//                  blurred each comes out; "aperture" and "focus": each on a slider.
//
// A figure can set an exercise, its "goal", that it checks as the reader drags; the
// step's "task" says what to do, in words. A goal's target is given, or "random":
// a new one each time, and Another one after each solved, to practise. The task's
// words can show the target: {x} and {y}, {k}, {length}.
//
//   "point":       { "place": [x, y] }: put P there
//   "vector":      { "make": [x, y] }: make B - A that vector
//   "vector_sum":  { "sum": [x, y] }: make u + v that vector
//   "length":      { "length": l }: make |v| that length ("random": the square root of
//                  a whole number, {length})
//   "dot":         { "perpendicular": true }, or { "dot": k }: make a . b that number
//   "line":        { "on_line": true }: put Q on the line
//   "circle":      { "on_circle": true }: put Q on the circle
//   "ray_circle", "ray_sphere": { "graze": true }: make the ray only just touch it
//   "space":       { "place": [x, y, z] }: put P there ({x}, {y}, {z})
//   "cross":       { "area": k }: make |a x b|, the parallelogram's area, k
//   "matrix":      { "matrix": [a, b, c, d] }: make the matrix [[a, b], [c, d]] ({matrix};
//                  random: one of a few with names, {name})
//   "transform":   { "match": [angle, sx, sy, tx, ty] }: fit the F onto its ghost (random:
//                  only what the figure shows can change)
//   "frames":      { "land": [x, y] }: move the object so its point lands there
//   "projection":  { "pixel": k }: put the point where its image lands on pixel k
//                  (counted from the top, from 1)
//   "normal":      { "face": [x, y] }: aim the ray so that, where it lands, the circle
//                  faces that way, from outside ({x}, {y})
//   "closest":     { "first": k }: aim the ray so that circle k is the first it meets
//   "pixel_samples": { "cover": k }: move the circle so that k of the marked pixel's 16
//                  samples see it
//   "gamma":       { "gamma": k }: store the value that shows k of the light ({k})
//   "reflect":     { "bank": [x, y] }: aim the ray, from where it starts, so that its
//                  reflection passes through that point (marked)
//   "refract":     { "bend": degrees }: tilt the ray, from the air, so that it goes on at
//                  that angle in the glass; { "critical": true }: tilt it, from inside,
//                  to the critical angle
//   "camera":      { "look": [x, y, z] }: place the eye so that the camera looks that way
//   "lens":        { "balance": true }: focus so that the near ball and the far one come
//                  out as blurred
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
//   "aperture":       the lens's radius, for depth of field (0-0.5; 0: a pinhole, all sharp)
//   "focus_distance": how far from the camera things are sharp (0.1-100)
//   "sky":            the sky's intensity (0-2; 0: black, and no light from it); a step
//                     without it, as the lesson's scene has it
//   "ambient":        the ambient fill, the floor of light where none reaches (0-1); a step
//                     without it, as the lesson's scene has it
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
//
// The course in another language: a folder named for it beside the lessons
// (assets/lessons/es), with a file of the same name for each lesson translated, and
// course.json for the parts. A translation has only the words, where the lesson has
// them, and every step, in order; the rest (the scene, the figures, the setups) is
// the lesson's own:
//
//   {
//     "title": "Un rayo por píxel",
//     "summary": "...",
//     "steps": [
//       { "title": "...", "text": [ "..." ], "try": [ "..." ], "task": "...", "image": { "caption": "..." } }
//     ]
//   }
//
//   course.json:  { "parts": [ { "title": "...", "summary": "..." } ] }
//
// What a translation leaves out stays in English; the lessons test checks that each
// language the editor has (assets/lang) translates all of it, keeping the formulas,
// the links and a task's {targets}.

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
		std::optional<float> aperture, focus_distance;
		std::optional<float> sky;
		std::optional<float> ambient;
		std::optional<Inspect> inspect;
		std::optional<int> path_steps;
		std::optional<int> path_samples;
		bool play = false;
		std::optional<bool> trail_view;
		std::optional<bool> walk_bvh;
	};

	// A step's figure (see the format above): which one, the parts it shows, and the
	// exercise it sets, if it sets one.
	struct Figure {
		enum class Kind { Point, Vector, VectorSum, Length, Dot, Line, Circle, RayCircle, RaySphere,
			Space, Cross, Matrix, Transform, Frames, Projection,
			Normal, Closest, PixelSamples, Scatter, Gamma, Reflect, Refract, Camera, Lens };
		Kind kind = Kind::Point;
		std::vector<std::string> show;
		std::string goal;          // the exercise ("place", "perpendicular", ...); "" for none
		std::vector<float> target; // its target: [x, y], or [k]; none when random or a flag
		bool random = false;       // a new target each time
		bool shows(const char* part) const;
	};

	// An image in a step, under its figure.
	struct Image {
		std::string file;           // as written: relative to the lesson's folder
		std::filesystem::path path; // and resolved, when loaded from a folder
		std::string caption;        // rich text
	};

	// Something to read or watch elsewhere, after a lesson.
	struct Reference {
		std::string title;
		std::string by;
		std::string url;    // a web address
		bool watch = false; // a video
	};

	struct Step {
		std::string title;
		std::vector<std::string> text;     // paragraphs
		std::vector<std::string> try_this; // things to try, one each
		std::string task;                  // the figure's exercise, in words ("" without one)
		std::optional<Figure> figure;
		std::optional<Image> image;
		Setup setup;
		bool has_setup = false;            // the step has a "setup" (only a lesson with a scene can)
	};

	struct Lesson {
		std::string id;                    // its file name without ".json": what progress is kept under
		std::string file;                  // the lesson's file name, for errors
		std::string title;
		std::string summary;
		std::string scene;                 // as written: relative to the lesson's folder ("": a page lesson)
		std::filesystem::path scene_path;  // and resolved, when loaded from a folder
		std::vector<Step> steps;
		std::vector<Reference> references;
		bool has_scene() const { return !scene.empty(); }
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
	// so is a lesson file the course doesn't list. In a `language` other than English,
	// its words are the ones in `dir`/<language> (see above), where it has them.
	Course load_course(const std::filesystem::path& dir, std::vector<std::string>& errors, const std::string& language = "en");

	// A lesson's words, or the course's (its parts' titles and summaries), in another
	// language: a translation's file (see above) put over them. On an error, changes
	// nothing and says what is wrong and where.
	bool translate(Lesson& lesson, const nlohmann::json& words, std::string& error);
	bool translate(Course& course, const nlohmann::json& words, std::string& error);

	// The words of `from`, the same course loaded in another language, put in
	// `course`, the rest kept as it is: the parts' and the lessons' titles and
	// summaries, each step's words and its image's caption. (The language changed
	// while a lesson is being taken: it stays where it is, its figure as it was.) A
	// lesson `from` doesn't have, or has with other steps, keeps its words, and so do
	// the parts if `from` has other parts.
	void take_words(Course& course, const Course& from);

	// How the lab starts every lesson, before its first step: the image in Render
	// mode, every feature and technique on, no split, a pinhole (all sharp), nothing
	// inspected. (Not the camera: a lesson's first step sets it. Nor the sky and the
	// ambient fill, the lesson's scene's: each step begins from those the scene has.)
	Setup lesson_defaults();

	// Overlays `over` on `base`: whatever `over` sets.
	void merge(Setup& base, const Setup& over);

	// What entering step `index` of `lesson` sets up: lesson_defaults, then the setup
	// of every step up to it, in order ("play" only from step `index` itself).
	Setup setup_at(const Lesson& lesson, int index);

} // namespace editor::lessons
