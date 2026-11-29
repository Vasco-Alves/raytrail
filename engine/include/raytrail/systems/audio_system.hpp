#pragma once

#include <raytrail/ecs/ecs.hpp>

#include <raylib.h>

namespace raytrail::systems {

	// Sweeps through all AudioSourceComponents and plays triggered sounds 
	// with 3D spatial math applied relative to the AudioListenerComponent
	void audio_update(raytrail::Registry& registry, Vector3 fallback_pos = { 0,0,0 }, Vector3 fallback_forward = { 0,0,-1 }, Vector3 fallback_up = { 0,1,0 });

} // raytrail::systems