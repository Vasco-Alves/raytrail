#pragma once

#include <raytrail/ecs/ecs.hpp>

namespace raytrail::systems {
	// Checks all transforms and recalculates matrices if they moved
	void transform_update();
	// The same on a given registry instead of the engine's (headless tests and
	// tools that build a scene without raytrail::init).
	void transform_update(raytrail::Registry& registry);
}