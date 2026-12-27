#pragma once

// The sky's light as the rasterized views take it (render::render_world), which
// can't follow rays out to the sky as the path tracer does:
// - its irradiance, the light a matte surface gets from all of the sky at
//   once, in spherical harmonics: the ambient term, shading every surface by
//   the sky it faces (a side toward a blue sky bluish, one toward the horizon
//   whiter);
// - and an HDR map's sun, which they light and shadow with as a directional
//   light while the scene has no directional light on.
// A map's sun is the small patch around its brightest texel that is far
// brighter than the rest of the sky: Kloofendal 48d's holds half of all the
// map's light inside half a degree, light no harmonics of a few bands can hold
// in so small a place. It is never in the harmonics (MapLight::sky): spread
// over them, it would light what its own shadow hides and make every metal
// glow on the side toward it. So the views count it once, as their sun, or
// not at all, while a directional light of the scene's is theirs. The path
// tracer takes none of this: it samples the map itself.

#include <raylib.h>

#include <array>

namespace raytrail::render {

	struct EnvironmentMap;

	// The irradiance from all around over pi, E(n) / pi: the radiance a white
	// matte surface facing n reflects. Nine spherical harmonics per channel
	// (Ramamoorthi & Hanrahan 2001): the sky's radiance projected on the real
	// harmonics of the first three bands, each band then weighted by how much
	// the cosine lobe keeps of it (pi, 2 pi / 3 and pi / 4, here over pi). Exact
	// for a sky whose radiance is a constant plus a linear term (the gradient);
	// close for a smooth one, such as a map without its sun. lighting.fs reads
	// the same nine (sky_irradiance), in the same order.
	struct SkyIrradiance {
		std::array<Vector3, 9> coefficients{};

		// At a unit normal, in the sky's own frame; never below 0 (the harmonics
		// of a bright patch ring a little below 0 across the sphere from it).
		Vector3 at(const Vector3& n) const;
		// Every coefficient times k (the sky's intensity).
		SkyIrradiance scaled(float k) const;
	};

	// A map's sun, if it has one.
	struct SkySun {
		bool found = false;
		Vector3 direction{};      // unit, toward it, in the map's own frame (unturned)
		Vector3 irradiance{};     // its light on a surface facing it: its texels' radiance times the solid angle each covers
		float solid_angle = 0.0f; // its texels'
		int texels = 0;
	};

	// What a map gives the rasterized views.
	struct MapLight {
		SkySun sun;
		SkyIrradiance sky; // the map without its sun's texels (the whole map, when it has none)
	};

	// Worked out from the map's texels, each by the solid angle it covers. Its
	// sun: the texels around the brightest one, as far as they go on brighter
	// than 100 times the median of the sky above the horizon (and than a
	// thousandth of the brightest), no further than 10 degrees from it; a sun
	// when they hold at least a tenth of all the map's light. Its direction
	// is theirs, weighted by their light.
	MapLight map_light(const EnvironmentMap& map);

	// The gradient's irradiance (a scene::Environment without a map: its
	// radiance is scene::sky_radiance, the horizon's colour fading into the
	// zenith's from straight down to straight up), its intensity in. The same
	// all around the vertical, so it needs no turning.
	SkyIrradiance gradient_irradiance(const Vector3& horizon, const Vector3& zenith, float intensity);

	// A unit direction from the world into a map's own frame, for a sky turned
	// by `rotation_degrees` (EnvironmentMap::uv with the rotation, then
	// EnvironmentMap::direction without it): the frame its harmonics and its
	// sun are worked out in. lighting.fs turns the normal the same way, by the
	// rotation's cosine and sine. from_map_frame turns back.
	Vector3 to_map_frame(const Vector3& dir, float rotation_degrees);
	Vector3 from_map_frame(const Vector3& dir, float rotation_degrees);

} // namespace raytrail::render
