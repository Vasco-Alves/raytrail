#pragma once

// The noise filter (RaytracerSystem::noise_filter): smooths what is left of the noise in
// the path tracer's image.
//
// A pixel's noise is its luck: the few paths it has went one way, and its neighbours'
// another. Where they all show one surface under one light, the mean of many pixels is far
// nearer the truth than any of them. So the filter averages each pixel with those around it,
// but only with those of the same surface and whose light differs from its own by no more
// than their noise explains: edges, shadows and reflections stay. It knows them by the
// guides, which hang on so little luck that a few samples settle them: which way the surface
// a pixel shows faces, how far it is and its albedo. And by how much each pixel's own samples
// differ, which is its noise.
//
// The averages are an a-trous wavelet filter's, "with holes" (Dammertz et al. 2010): four
// passes of 5x5 pixels, one, two, four and eight apart, reach 61 pixels across in a hundred
// looks. Telling noise from detail by each pixel's variance comes from SVGF (Schied et al.
// 2017), without its memory of earlier frames. The steps:
//
//   Take the image apart. What is noisy is the light that falls on a surface, so its albedo
//   is divided out, and no filter can blur it then; and what the camera sees straight, or
//   through glass or in a mirror, the sky or a lamp, is set aside. Both as the image's own
//   samples found them: then what is left has none of the noise of a pixel whose samples land
//   on two surfaces (an edge, a lens out of focus), or that glass sends two ways.
//
//   Fireflies: no pixel brighter than four times the brightest one around it.
//
//   How noisy each pixel is: the variance of its mean, by how its samples differ. A single
//   sample has nothing to differ from: then, by how the pixels of that surface do.
//
//   The four passes. Each leaves less noise for the next, which looks further away for
//   pixels whose light is closer to this one's.
//
//   Contours. A pixel that two surfaces share has few like it around, so the passes leave it
//   as it was. Its light is made again out of the light of the two, as much of each as the
//   guides saw in it.
//
//   The albedo and the light set aside, back; by the guides, which know them better, until
//   the image has samples to spare.
//
// It isn't the image the samples would converge to: what it can't tell from noise, it smooths
// too. Indoors, where a few samples find little of the light, it leaves soft blotches, others
// in each frame of an animation. The more samples, the less noise there is for it to smooth,
// and the nearer the two images are.
//
// The tracer runs it on the GPU (NoiseFilter), whichever of the two traced the samples, from
// guides its own shader traces (raytracer.comp's GUIDES build). filter_noise is the same on
// the CPU, for the tests to check it with and the lesson on it to draw.

#include "raytrail/render/compute_program.hpp"

#include <raylib.h>

#include <string>
#include <vector>

namespace raytrail::render {

	// What the filter works from: the sums over each pixel's samples, row by row from the
	// top, as the tracer keeps them on the GPU.
	struct NoisyImage {
		int width = 0, height = 0;

		// The image and what its own samples saw on the way.
		int samples = 1;
		std::vector<Vector4> light;      // the light they brought; the squares of its luminance
		std::vector<Vector4> own_albedo; // the albedo of the surface each ended on; how many ended on one
		std::vector<Vector4> own_seen;   // the light they saw straight, not off a surface; its luminance's squares

		// The guides, over as many samples or more. At the first glass a camera ray meets,
		// these go both ways at once, each for its part of the light. From then on the first
		// two go as a sample would, by luck; the others, the likeliest way: they have none.
		int guide_samples = 1;
		std::vector<Vector4> albedo;     // as own_albedo
		std::vector<Vector4> seen;       // as own_seen; but its fourth, the squares of one over the distance
		std::vector<Vector4> faces;      // the surface's normal; how much of the pixel is a surface
		std::vector<Vector4> ground;     // its albedo; one over its distance
		std::vector<float> ground_squares; // the squares of that albedo's luminance
	};

	// What the filter goes by. All of it; the lesson on it turns them off, to show what each
	// one is for.
	struct NoiseFilterOptions {
		int  passes = 4;
		bool normals = true;
		bool distance = true;
		bool albedo = true;
		bool light = true; // how much two pixels' light differs, for their noise
	};

	// The image filtered: linear, before the tone curve. And in `looks`, pass by pass, how much
	// each of the 25 pixels a pixel looks at counts for it, row by row: they add up to 1.
	std::vector<Vector3> filter_noise(const NoisyImage& image, const NoiseFilterOptions& options = {}, std::vector<float>* looks = nullptr);

	// The filter on the GPU: noise_filter.comp's programs and the textures they work in, the
	// guides' among them.
	class NoiseFilter {
	public:
		// How many samples of guides are worth it: with four times as many the filtered
		// image is hardly any better (measured).
		static constexpr int kGuideSamples = 64;
		// What it takes of the GPU's memory.
		static constexpr int kBytesPerPixel = 152;

		NoiseFilter() = default;
		NoiseFilter(const NoiseFilter&) = delete;
		NoiseFilter& operator=(const NoiseFilter&) = delete;

		// The shader's source, as read. A new one makes every program again.
		void set_source(std::string source);
		bool has_source() const { return !m_Source.empty(); }
		// Its programs: starts compiling them the first time, and says how they're going
		// (ComputeProgram::update): Failed if any did, Ready once they all are.
		ComputeProgram::State update(bool wait);
		ComputeProgram::State state() const;

		// Its textures, for an image of this size (none, if it has them).
		void prepare(int width, int height);
		// Gives their memory back.
		void release();
		// And lets go of its programs. The destructor does neither: the window may be closed
		// by then, and all of it gone with it.
		void unload();

		// The guides' sums on image units 0 to 6, for the tracer's shader to add to.
		void bind_guides() const;

		// How many samples the sums have: the image; the guides of its own; and all of them.
		struct Taken { int samples = 0, own_guides = 0, guides = 0; };
		// Filters columns `from` to `to` of the image whose samples `accumulation` sums up
		// (the squares of their luminance too), each of which has its guide by now.
		void run(unsigned int accumulation, const Taken& taken, int from, int to);
		// Draws the image into `output` (rgba8) through the tone curve: filtered, as run left
		// it, or as the samples have it, just as the tracer's shader does. Up to column
		// `split` as `left` says, and from there on as `right` does.
		void show(unsigned int accumulation, const Taken& taken, float exposure, unsigned int output, int split, bool left, bool right);

		// What it works from, read back from the GPU: for the tests.
		NoisyImage read(unsigned int accumulation, const Taken& taken) const;

	private:
		enum Step { TakeApart, Fireflies, HowNoisy, Blur, Pass, Contours, Show, Steps };
		void dispatch(int from, int to);

		std::string m_Source;
		ComputeProgram m_Programs[Steps];

		int m_Width = 0, m_Height = 0;
		// The guides (see NoisyImage), in the order of their image units.
		enum Guide { OwnAlbedo, OwnSeen, Albedo, Seen, Faces, Ground, GroundSquares, Guides };
		unsigned int m_Guides[Guides]{};
		// Each pixel's surface: normal and one over the distance; albedo and how noisy the
		// three are; how that distance changes to the next pixel, and how much of it is one.
		unsigned int m_Surface = 0, m_SurfaceAlbedo = 0, m_Slope = 0;
		// Its light with the standard deviation of its noise, and how much of the pixel that
		// light is: what a step reads and what it writes, by turns.
		unsigned int m_Light[2]{}, m_Share[2]{};
		unsigned int m_Blurred = 0; // the light as compared
		int m_LightNow = 0, m_ShareNow = 0;
	};

} // namespace raytrail::render
