#pragma once

// The scene's environment: the sky around it. It is what a ray that leaves the
// scene sees, in the path tracer (the background, what mirrors and glass show,
// light from every side) and behind the rasterized views; and the ambient fill.
// It belongs to the scene, so it is saved with it (the scene file's
// "environment" block) and goes wherever the scene goes: Play's copy, Lua's
// Scene.load, an exported game. A scene without one has the default sky.
//
// The registry keeps it as the one component of an entity of its own, an ECS
// singleton: it then goes wherever the scene's entities go without a second
// place to keep in step with them (a load replaces it, a clear empties it).
// That entity has no Transform, so the hierarchy, the scene file's entity list
// and the systems never see it; the functions below are the way to it.

#include <raylib.h>

#include <nlohmann/json_fwd.hpp>

#include <raytrail/ecs/ecs_fwd.hpp>

#include <string>

namespace raytrail::scene {

	struct Environment {
		// The sky, one of two:
		// - a gradient from the horizon (and everything below it) up to the
		//   zenith, in linear colour;
		// - or an HDR map: a Radiance .hdr image of the whole sphere around, in
		//   the equirectangular layout (render/environment_map.hpp), turned by
		//   `rotation` degrees about the vertical (seen from above, against the
		//   clock). `map` is where it is ("game://environments/sky.hdr"), empty
		//   for the gradient; a map that can't be read shows the gradient.
		// Either times the intensity (0: a black sky, which lights nothing).
		Vector3 horizon = { 1.0f, 1.0f, 1.0f };
		Vector3 zenith = { 0.5f, 0.7f, 1.0f };
		std::string map;
		float rotation = 0.0f;
		float intensity = 1.0f;
		// The ambient fill: this much of the sky's light added to every
		// surface's diffuse part whatever hides the sky from it (the gradient's
		// as seen by the surface's normal, a map's average over the sphere). A
		// floor no light reaches below, never black; 0: true black where no
		// light reaches.
		float ambient = 0.03f;

		// Exactly the same settings (no tolerance: a change, however small, is one).
		bool operator==(const Environment& o) const {
			return horizon.x == o.horizon.x && horizon.y == o.horizon.y && horizon.z == o.horizon.z
				&& zenith.x == o.zenith.x && zenith.y == o.zenith.y && zenith.z == o.zenith.z
				&& map == o.map && rotation == o.rotation && intensity == o.intensity && ambient == o.ambient;
		}
		bool operator!=(const Environment& o) const { return !(*this == o); }
	};

	// The gradient's radiance along the unit direction `dir`: the horizon's
	// colour fading into the zenith's by height, times the intensity. The path
	// tracer's sky without a map (raytracer.comp's sample_sky, and the CPU's)
	// and the rasterized views' (sky.fs).
	Vector3 sky_radiance(const Environment& env, const Vector3& dir);

	// The scene's environment, or the default one when it has none.
	const Environment& environment(Registry& reg);
	// The scene's environment, to change: made (the default) when it has none.
	Environment& edit_environment(Registry& reg);
	// The entity that keeps it, made when there is none (the editor's undo
	// changes it as it changes any component).
	raytrail::Entity environment_entity(Registry& reg);
	// Sets the scene's environment. The default on a scene without one leaves it
	// without one (nothing to keep).
	void set_environment(Registry& reg, const Environment& env);

	// The scene file's "environment" block, and back. What the block lacks keeps
	// the default (a block written before a setting existed).
	nlohmann::ordered_json environment_to_json(const Environment& env);
	Environment environment_from_json(const nlohmann::ordered_json& j);

} // namespace raytrail::scene
