#pragma once

#include "editor/learn/lessons.hpp"

#include <imgui.h>

#include <cfloat>
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace editor {

	struct FigureCanvas; // a figure's frame on the screen (learn/figures.cpp)

	// The figures drawn above a lesson step's words (lessons::Figure says which, the
	// parts it shows and the exercise it sets): drawn at the cursor, moving by
	// themselves and dragged with the mouse, points snapping to the grid. It keeps
	// the figure's state from step to step while a lesson lasts: what the reader
	// did to it, its parts easing in and out, and the exercise being done.
	class FigureView {
	public:
		// A lesson begins: the figure as it starts, its parts still to come in.
		void reset();
		// The figure, `width` by `height`, at the cursor (which moves below it).
		void draw(const lessons::Figure& figure, float width, float height);

		// The exercise of the figure last drawn, if it sets one.
		struct Exercise {
			bool active = false;  // the figure sets one
			bool solved = false;  // the figure is as the goal asks, now
			bool done = false;    // this target was solved (it stays so until Another one)
			bool random = false;  // its targets are random: there can be another
			bool clicks = false;  // it's done by clicking, not by dragging
			int solved_count = 0; // targets solved in this lesson
		};
		const Exercise& exercise() const { return m_Exercise; }
		// Another target, for a random goal.
		void another();
		// A task's words with the target's values in them: {x}, {y}, {k}, {length}.
		std::string task_words(const std::string& task) const;

	private:
		// Each figure, drawn on its canvas; each sets m_Exercise.solved for its goal.
		void draw_point(FigureCanvas& c, const lessons::Figure& f);
		void draw_vector(FigureCanvas& c, const lessons::Figure& f);
		void draw_vector_sum(FigureCanvas& c, const lessons::Figure& f);
		void draw_length(FigureCanvas& c, const lessons::Figure& f);
		void draw_dot(FigureCanvas& c, const lessons::Figure& f);
		void draw_line(FigureCanvas& c, const lessons::Figure& f);
		void draw_circle(FigureCanvas& c, const lessons::Figure& f);
		void draw_ray(FigureCanvas& c, const lessons::Figure& f, bool sphere);
		// Space and transforms (learn/figures_space.cpp).
		void draw_space(FigureCanvas& c, const lessons::Figure& f);
		void draw_cross(FigureCanvas& c, const lessons::Figure& f);
		void draw_matrix(FigureCanvas& c, const lessons::Figure& f);
		void draw_transform(FigureCanvas& c, const lessons::Figure& f);
		void draw_frames(FigureCanvas& c, const lessons::Figure& f);
		void draw_projection(FigureCanvas& c, const lessons::Figure& f);
		// Ray tracing (learn/figures_rays.cpp).
		void draw_normal(FigureCanvas& c, const lessons::Figure& f);
		void draw_closest(FigureCanvas& c, const lessons::Figure& f);
		void draw_pixel_samples(FigureCanvas& c, const lessons::Figure& f);
		void draw_scatter(FigureCanvas& c, const lessons::Figure& f);
		void draw_gamma(FigureCanvas& c, const lessons::Figure& f);
		void draw_reflect(FigureCanvas& c, const lessons::Figure& f);
		void draw_refract(FigureCanvas& c, const lessons::Figure& f);
		void draw_camera(FigureCanvas& c, const lessons::Figure& f);
		void draw_lens(FigureCanvas& c, const lessons::Figure& f);
		// Light (learn/figures_light.cpp).
		void draw_shadow(FigureCanvas& c, const lessons::Figure& f);
		void draw_lambert(FigureCanvas& c, const lessons::Figure& f);
		void draw_falloff(FigureCanvas& c, const lessons::Figure& f);
		void draw_sky_map(FigureCanvas& c, const lessons::Figure& f);
		void draw_bounce(FigureCanvas& c, const lessons::Figure& f);
		void draw_tint(FigureCanvas& c, const lessons::Figure& f);
		void draw_series(FigureCanvas& c, const lessons::Figure& f);
		void draw_hemisphere(FigureCanvas& c, const lessons::Figure& f);
		// Less noise (learn/figures_noise.cpp).
		void draw_monte_carlo(FigureCanvas& c, const lessons::Figure& f);
		void draw_estimator(FigureCanvas& c, const lessons::Figure& f);
		void draw_inverse_cdf(FigureCanvas& c, const lessons::Figure& f);
		void draw_mis_weights(FigureCanvas& c, const lessons::Figure& f);
		void draw_roulette(FigureCanvas& c, const lessons::Figure& f);
		// And its noise filter (learn/figures_filter.cpp).
		void draw_noise_filter(FigureCanvas& c, const lessons::Figure& f);
		void draw_filter_passes(FigureCanvas& c, const lessons::Figure& f);
		// Speed (learn/figures_speed.cpp).
		void draw_slabs(FigureCanvas& c, const lessons::Figure& f);
		void draw_box_3d(FigureCanvas& c, const lessons::Figure& f);
		void draw_bvh(FigureCanvas& c, const lessons::Figure& f);
		void draw_growth(FigureCanvas& c, const lessons::Figure& f);
		void draw_box_chance(FigureCanvas& c, const lessons::Figure& f);
		void draw_cut(FigureCanvas& c, const lessons::Figure& f);
		void draw_copies(FigureCanvas& c, const lessons::Figure& f);
		// Graphics programming: drawing with triangles (learn/figures_raster.cpp).
		void draw_coverage(FigureCanvas& c, const lessons::Figure& f);
		void draw_barycentric(FigureCanvas& c, const lessons::Figure& f);
		void draw_perspective_mix(FigureCanvas& c, const lessons::Figure& f);
		void draw_depth_buffer(FigureCanvas& c, const lessons::Figure& f);
		void draw_depth_steps(FigureCanvas& c, const lessons::Figure& f);
		void draw_journey(FigureCanvas& c, const lessons::Figure& f);
		void draw_programs(FigureCanvas& c);
		void draw_clip(FigureCanvas& c, const lessons::Figure& f);
		void draw_view_boxes(FigureCanvas& c);
		void draw_faces(FigureCanvas& c, const lessons::Figure& f);
		// Graphics programming: light on triangles (learn/figures_shading.cpp).
		void draw_facets(FigureCanvas& c, const lessons::Figure& f);
		void draw_highlight(FigureCanvas& c, const lessons::Figure& f);
		void draw_shadow_map(FigureCanvas& c, const lessons::Figure& f);
		// A 3D figure's view turned by dragging the figure where nothing else is.
		void orbit(FigureCanvas& c);
		// The ray of the ray tracing figures, as m_Origin and m_Angle: dragged by its
		// origin (when `origin`) or by its direction's tip (or, when `whole`, by any point
		// of it: the farther out, the finer it turns); left alone, swept to and fro
		// by `sweep` radians about `rest`, until dragged (m_Aimed). Its handles are
		// drawn by draw_aim, over the rest, and the button that lets it go by let_go.
		void aim_ray(FigureCanvas& c, bool origin, float rest, float sweep, bool whole = false);
		void draw_aim(FigureCanvas& c, bool origin);
		void let_go(FigureCanvas& c, ImVec2 home, float home_angle);
		// A random target for a ray tracing figure's goal; false for another figure's.
		bool pick_ray_target();
		// And for a light figure's.
		bool pick_light_target();
		// And for a figure of Less noise, and of its noise filter.
		bool pick_noise_target();
		bool pick_filter_target();
		// And for one of Speed.
		bool pick_speed_target();
		// And for one of drawing with triangles.
		bool pick_raster_target();
		// And for one of light on them.
		bool pick_shading_target();
		// What the reader did to the figure since its exercise began, or since Another one.
		void touched() { m_Touched = true; }

		// A figure of another kind (or the first): its points where they start.
		void start(lessons::Figure::Kind kind);
		// The sliders a step doesn't show back where they start, so that a value set on
		// one step doesn't carry, unseen, into the next ones.
		void settle_hidden(const lessons::Figure& f);
		// The figure's goal, as the step sets it: a new one starts afresh.
		void set_goal(const lessons::Figure& f);
		// The goal's exercise from its start: untouched, with a new target if it's random.
		void begin_exercise();
		// A random target for the goal.
		void pick_target();
		// A part coming in (`on`) or going out, eased: 0 gone, 1 there.
		float part(const char* name, bool on);
		// Drags the first `count` handles (the points that can be dragged): the one
		// under the mouse when the button goes down follows it, snapped to `snap`
		// units (0: free). m_Hot is the one under the mouse. Of those, only the ones
		// whose bit is in `which`.
		void drag_handles(FigureCanvas& c, float snap, int count, uint32_t which = ~0u);
		// A slider in the figure's bottom right corner (the `index`th from the bottom),
		// for a number: `value` from `lo` to `hi` in steps of `step`, `unit` after it.
		void slider(FigureCanvas& c, int index, const char* name, float& value, float lo, float hi, float step, ImU32 colour,
			const char* unit = "");

		std::vector<std::function<void()>> m_Overlay; // drawn over the figure once it is: its sliders
		float m_Clock = 0.0f;   // the figure's time
		float m_Dt = 0.0f;      // this frame's
		bool m_Started = false;
		lessons::Figure::Kind m_Kind = lessons::Figure::Kind::Point;
		std::map<std::string, float> m_Parts; // each part, eased in
		std::set<std::string> m_Shows;        // the parts the figure shows, as the step says
		std::vector<ImVec2> m_Handles;        // the points that can be dragged, in the figure's units
		int m_Drag = -1;                      // the handle being dragged
		int m_Hot = -1;                       // the handle under the mouse
		int m_SliderDrag = -1;                // the slider being dragged
		float m_K = 1.5f;                     // vector_sum's k
		float m_T = 1.5f;                     // line's t

		// 3D figures: the view, turned round the scene by dragging.
		float m_Yaw = 0.62f, m_Pitch = 0.42f;
		bool m_Orbit = false;
		float m_Fit = 12.0f;                  // cross: units across the view, eased to hold a × b
		float m_P3[3] = { 2.0f, 1.5f, 1.0f }; // space: P
		float m_Turn = 30.0f;                 // transform's angle, frames' turn, in degrees
		float m_Sx = 1.0f, m_Sy = 1.0f;       // transform's scale
		float m_ChildTurn = 40.0f;            // frames: the child's turn, in degrees
		float m_Focal = 1.5f;                 // projection: the image's distance from the eye
		std::string m_TargetName;             // matrix: the name of a random target
		float m_Flash = 0.0f;                 // a goal just met: a ring that grows and fades
		ImVec2 m_FlashAt{};

		// ray_circle and ray_sphere: the ray by its origin and its angle.
		ImVec2 m_Origin{ -3.0f, -0.55f };
		float m_Angle = 0.12f;
		bool m_Aimed = false; // dragged: the ray stays where it was left
		int m_RayHot = -1;    // the ray's handle under the mouse: 0 its origin, 1 its tip

		// Ray tracing's figures.
		float m_Samples = 1.0f;   // pixel_samples: samples per pixel
		float m_GammaV = 0.5f;    // gamma: the value stored
		float m_Fuzz = 0.3f;      // reflect: the fuzz
		float m_Ior = 1.5f;       // refract: the glass's index
		float m_EyeH = 2.0f;      // camera: the eye's height
		float m_Fov = 50.0f;      // camera: the field of view, in degrees
		float m_Roll = 0.0f;      // camera: the up vector's tilt, in degrees
		float m_Aperture = 0.6f;  // lens: its radius
		float m_Focus = 6.0f;     // lens: the distance in focus
		bool m_Touched = false;   // dragged since the exercise began
		// scatter and reflect: the bounces drawn, newest last (their angles), the ones
		// counted for the histogram, and the time to the next one.
		std::vector<float> m_Bounces;
		std::vector<int> m_Counts;
		int m_CountsMode = -1;
		float m_BounceWait = 0.0f;

		// Light's figures.
		float m_SunTilt = 0.6f;                 // lambert, shadow_map: the sun's angle from straight up, in radians
		float m_Distance = 2.0f;                // falloff: the screen's distance from the bulb
		float m_SkyU = 0.62f, m_SkyV = 0.36f;   // sky_map: the direction, as its place on the map
		float m_SkyTurn = 0.0f;                 // sky_map: the sky's turn, in degrees
		uint32_t m_SkySamples = 0;              // sky_map: how many directions it has drawn
		std::vector<ImVec2> m_SkyDots;          // sky_map: the directions drawn, as places on the map
		float m_SkyDotsTurn = 0.0f;             // the turn they were drawn at
		float m_Wall[3] = { 0.8f, 0.2f, 0.2f }; // tint: the wall's colour, its albedo
		float m_Albedo = 0.5f;                  // series: the albedo
		float m_Window[2] = { -0.35f, 0.55f };  // hemisphere: the window's edges, in radians from the normal
		// bounce and hemisphere: the lamp's spot each bounce's shadow ray goes to, what the
		// bounces or the random directions brought back, summed, how many, and what for
		// (P, or the window) so that it starts again when that changes.
		std::vector<float> m_Spots;
		ImVec4 m_Gathered{};
		int m_Gathers = 0;
		ImVec2 m_GatherFrom{ FLT_MAX, FLT_MAX };

		// Less noise's figures.
		float m_SamplesLog = 6.0f;      // monte_carlo: the samples of the exercise, as their log (base 2)
		std::vector<ImVec2> m_Points;   // monte_carlo: the points thrown so far, in the square (-1 to 1)
		std::vector<ImVec2> m_Estimates; // monte_carlo: the guess after each, (the log of how many, the guess)
		uint32_t m_Seed = 1u;           // monte_carlo: which throw this is
		std::vector<ImVec2> m_Even;     // monte_carlo: evenly spread guesses, (the log of how many, the guess)
		uint32_t m_EvenSeed = 0u;       // the throw they were made for
		float m_Shape = 0.0f;           // estimator: the density, from even (0) to f's own shape (1)
		float m_U = 0.75f;              // inverse_cdf: the uniform number
		float m_Aim = -0.45f;           // mis_weights: the direction marked, in radians from the normal
		float m_Lobe = 0.12f;           // mis_weights: the lobe's width, in radians
		float m_Weight = 1.0f;          // roulette: a path that goes on carries its light times this
		float m_FilterSamples = 4.0f;   // noise_filter: the picture's samples per pixel
		int m_PixelX = 38, m_PixelY = 20; // noise_filter: the pixel marked, across the picture and down it
		float m_Passes = 4.0f;          // filter_passes: how many

		// Speed's figures.
		float m_Play = 0.0f;       // bvh, growth, cut: how long what they show has been playing
		int m_Mark = 0;            // growth: the size of scene marked; cut: where the cut is
		uint32_t m_Marked = 0u;    // bvh: the leaves marked, cut: the cuts tried; a bit each
		float m_Thrown = 0.0f;     // box_chance: the rays thrown so far
		ImVec2 m_Way{};            // copies: the direction the ray's start carries along

		// The figures of drawing with triangles.
		float m_Along = 0.5f;      // perspective_mix: how far across the wall's image, from A to B
		int m_Order[3] = { 0, 1, 2 }; // depth_buffer: the triangles, as they are painted
		float m_Near = 0.5f;       // depth_steps: the near plane's distance

		// The figures of light on them.
		float m_Slices = 12.0f;    // facets: the balls' slices, from end to end
		float m_Shininess = 40.0f; // highlight: how narrow the shine is
		float m_Margin = 0.0f;     // shadow_map: how much farther than what the map keeps is still lit
		float m_Readings = 3.0f;   // shadow_map: how many texels are read for a point

		// The exercise.
		std::string m_Goal;
		std::vector<float> m_Target;
		bool m_Random = false;
		Exercise m_Exercise;
		std::mt19937 m_Rng{ std::random_device{}() };
	};

} // namespace editor
