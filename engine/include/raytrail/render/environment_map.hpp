#pragma once

// An HDR map of the sky (scene::Environment::map): a Radiance .hdr image of the
// whole sphere of directions in the equirectangular layout, longitude across and
// latitude down, as panoramas (Poly Haven's skies among them) are laid out:
//
//   u = 0.5 + azimuth / 2pi   the azimuth measured from -z (the image's middle,
//                             straight ahead of a camera looking down -z) toward
//                             +x (its right), plus the environment's rotation
//                             (turning the sky against the clock seen from above)
//   v = polar angle / pi      from straight up (the top row) to straight down
//
// The path tracer looks up the sky along each ray that leaves the scene, and
// the rasterized views behind the world, all in the same texels the same way:
// bilinear, wrapping across (u) and clamped at the poles (v), as the GPU's
// sampler filters (raytracer.comp's sample_sky, sky.fs).

#include "raytrail/render/random.hpp"

#include <raylib.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace raytrail::render {

	struct EnvironmentMap {
		std::string path;            // where it was read from ("" for one made in memory)
		int width = 0, height = 0;
		std::vector<Vector3> texels; // linear radiance, row by row from the top
		// The radiance averaged over the sphere, each texel by the solid angle it
		// covers (rows near the poles cover less): the ambient fill's light.
		Vector3 average{};

		// Importance sampling: directions drawn as the sky's light comes, so that
		// a shadow ray aimed at the sky goes where its light is (a sun) far more
		// often than where it isn't. A texel is drawn with a chance in proportion
		// to its luminance times the solid angle it covers (sin(polar)), then a
		// point under the tent its bilinear lookup spreads its light over (from
		// its centre, an offset of up to a texel each way, the nearer the
		// likelier). The density is then the bilinear blend of the texels'
		// chances, as the radiance is of their light: the two follow each other
		// across a sun and its blurred rim alike, and no direction with light has
		// no chance. The draw is O(1), by Vose's alias table: pick a texel
		// uniformly, then keep it with chance `alias_keep` or take its `alias`.
		// Empty for a map with no light at all.
		std::vector<float> alias_keep;
		std::vector<uint32_t> alias;
		std::vector<float> texel_chance; // each texel's chance of being drawn, its weight over the sum

		// The map coordinates of a unit direction: u across (it wraps: any
		// value, a whole turn being 1), v from 0 (straight up) to 1.
		static Vector2 uv(const Vector3& dir, float rotation_degrees);
		// The unit direction at map coordinates (uv's inverse).
		static Vector3 direction(float u, float v, float rotation_degrees);

		// The radiance along a unit direction, with the sky turned by
		// `rotation_degrees`: bilinear between the four nearest texels.
		Vector3 radiance(const Vector3& dir, float rotation_degrees) const;
		const Vector3& texel(int x, int y) const { return texels[static_cast<size_t>(y) * width + x]; }

		// Whether it has light to sample.
		bool can_sample() const { return !alias.empty(); }
		// Draws a direction by the sky's light, with two random numbers: a unit
		// `dir`, turned by `rotation_degrees`, and the density it was drawn with,
		// per unit solid angle. False when it can't sample.
		bool sample(const raytrail::raytracing::RandomBits& bits, float rotation_degrees, Vector3& dir, float& pdf) const;
		// That density for any unit direction: the texels' chances blended there
		// (chance_at) times the texels in all, over the solid angle a texel's
		// (u, v) square covers there, 2 pi^2 sin(polar) / (W H). 0 when it can't
		// sample.
		float pdf(const Vector3& dir, float rotation_degrees) const;
		// The texels' chances blended at map coordinates (u, v), as radiance()
		// blends their light.
		float chance_at(float u, float v) const;
		// The texel a direction falls in, as sample and pdf (and raytracer.comp's
		// env_pdf) see it: u wrapped to [0, 1), clamped at the edges.
		int texel_index(const Vector3& dir, float rotation_degrees) const;
	};

	// The map at `path` (a vfs path, "game://environments/sky.hdr", or one on
	// disk): read the first time, kept while something holds it, and shared by
	// whatever asks for the same path in the meantime (the path tracer and the
	// rasterized views). nullptr, with an error in the log, when it can't be read.
	std::shared_ptr<const EnvironmentMap> load_environment_map(const std::string& path);

	// A map made of the given texels (`width` x `height`, the top row first), for
	// tests and tools; its average worked out as a loaded map's.
	std::shared_ptr<EnvironmentMap> make_environment_map(int width, int height, std::vector<Vector3> texels);

	// The map's texels as a GPU texture, sampled as raytracer.comp and sky.fs
	// sample it: RGB in 32-bit floats, bilinear, wrapping across and clamped at
	// the poles, no mipmaps. The caller owns it (rlUnloadTexture). Needs the GL
	// context (the main thread).
	unsigned int create_environment_texture(const EnvironmentMap& map);
	// Its importance sampling as a GPU texture, a texel per texel, read with
	// texelFetch by raytracer.comp: RGBA in 32-bit floats, the alias table's
	// chance to keep, the alias (an index, exact in a float below 2^24 texels)
	// and the texel's chance to be drawn. 0 when it can't sample.
	unsigned int create_environment_sampling_texture(const EnvironmentMap& map);

} // namespace raytrail::render
