#pragma once

#include "raytrail/ecs/components.hpp"

namespace raytrail::camera {
	// Updates any entity with both Transform and Camera components
	// based on "LookX"/"LookY" and "MoveX"/"MoveZ"/"MoveY" inputs.
	void update_free_fly(float dt);

	// Instantly rotates the camera entity to look at the target (x,y,z)
	void look_at(raytrail::entity::entity_id cam_ent, float x, float y, float z);

	// Updates raw components directly (Used by the Editor)
	void update_editor_camera(raytrail::components::TransformComponent& t, raytrail::components::CameraComponent& cam, float dt);

	void orbit_editor_camera(raytrail::components::TransformComponent& t, raytrail::components::CameraComponent& cam, const Vector3& orbit_target, float dt);
}