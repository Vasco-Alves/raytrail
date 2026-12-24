#pragma once

#include <raylib.h>
#include <raymath.h>
#include <cmath>
#include <vector>
#include <algorithm>

#include "raytrail/render/color.hpp"
#include "raytrail/assets/assets.hpp"

#include <raytrail/ecs/ecs.hpp>

namespace raytrail::components {

	struct TagComponent {
		std::string name = "Entity";
	};

	struct TransformComponent {
		Vector3 position = { 0.0f, 0.0f, 0.0f };
		Vector3 rotation = { 0.0f, 0.0f, 0.0f }; // Euler angles in Degrees (for display/inspector)
		Vector3 scale = { 1.0f, 1.0f, 1.0f };

		// Quaternion is the source of truth for rotation.
		// - The gizmo writes here directly (no Euler round-trip, no drift).
		// - The inspector writes to `rotation` (Euler), which the transform system
		//   syncs back into this quaternion when it detects a change.
		Quaternion rotation_quat = { 0.0f, 0.0f, 0.0f, 1.0f }; // Identity

		// --- HIERARCHY (SCENE GRAPH) ---
		raytrail::entity::entity_id parent = raytrail::entity::null;
		std::vector<raytrail::entity::entity_id> children;

		void add_child(raytrail::entity::entity_id child) {
			children.push_back(child);
		}

		void remove_child(raytrail::entity::entity_id child) {
			children.erase(std::remove(children.begin(), children.end(), child), children.end());
		}

		// --- MATRIX CACHING ---
		Matrix model_matrix = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

		// World-space position. For a child this is the parent-relative `position`
		// pushed through the cached world matrix (so a camera parented to a player
		// follows it); for a root the two are identical. Roots that live outside
		// the ECS (the editor fly-cam, the game's fallback view) don't get a
		// maintained model_matrix, hence the parent check rather than always
		// reading the matrix.
		Vector3 world_position() const {
			if (parent != raytrail::entity::null)
				return { model_matrix.m12, model_matrix.m13, model_matrix.m14 };
			return position;
		}

		// The way it faces in the world, a unit vector: its +z axis turned by all
		// three of its angles (x, then y, then z, as QuaternionFromEuler turns),
		// and for a child by its parents' turns too. A directional light shines
		// this way. For a root it comes from the angles, so it holds before the
		// transform system has run (a scene just loaded, a headless test); for a
		// child, from the world matrix.
		Vector3 world_forward() const {
			if (parent != raytrail::entity::null) {
				const Vector3 f = { model_matrix.m8, model_matrix.m9, model_matrix.m10 };
				const float len = Vector3Length(f);
				if (len > 1e-8f) return Vector3Scale(f, 1.0f / len);
			}
			const float x = rotation.x * DEG2RAD, y = rotation.y * DEG2RAD, z = rotation.z * DEG2RAD;
			const float a = std::cos(x) * std::sin(y), b = -std::sin(x), c = std::cos(x) * std::cos(y);
			return { a * std::cos(z) - b * std::sin(z), a * std::sin(z) + b * std::cos(z), c };
		}

		Vector3 last_position = { 0.0f, 0.0f, 0.0f };
		Vector3 last_rotation = { 0.0f, 0.0f, 0.0f };
		Vector3 last_scale = { 0.0f, 0.0f, 0.0f };
		Quaternion last_rotation_quat = { 0.0f, 0.0f, 0.0f, 1.0f };

		bool is_dirty = true;
	};

	// The Euler angles, in degrees, of the rotation q, as near as they can be to
	// `was` (the angles it had before). A rotation has two triples in raylib's
	// order, (x, y, z) and (x + 180, 180 - y, z + 180), and each angle is the same
	// a whole turn of 360 on: of them all, the nearest to the old angles. A turn
	// about y past 90 degrees then stays a turn about y, where QuaternionToEuler
	// alone jumps x and z to 180, and the angles change smoothly as the gizmo
	// or the physics turns something.
	inline Vector3 euler_near(Quaternion q, Vector3 was) {
		const Vector3 e = QuaternionToEuler(q);
		const Vector3 a = { e.x * RAD2DEG, e.y * RAD2DEG, e.z * RAD2DEG };
		const Vector3 b = { a.x + 180.0f, 180.0f - a.y, a.z + 180.0f };
		const auto turn = [](float v, float to) { return v + 360.0f * std::round((to - v) / 360.0f); };
		const auto settle = [&](Vector3 v) { return Vector3{ turn(v.x, was.x), turn(v.y, was.y), turn(v.z, was.z) }; };
		const auto off = [&](Vector3 v) { return std::abs(v.x - was.x) + std::abs(v.y - was.y) + std::abs(v.z - was.z); };
		const Vector3 sa = settle(a), sb = settle(b);
		return off(sb) < off(sa) ? sb : sa;
	}

	struct LightComponent {
		raytrail::Color color = raytrail::Color::white;
		float intensity = 1.0f;
		float radius = 0.1f; // world-space size of the light; drives soft-shadow penumbra (0 = hard)
		// Off, it lights nothing anywhere (the path tracers, the real-time views)
		// and casts no shadow; the scene keeps it, to switch back on. Last, so
		// the positional initializers above keep their meaning.
		bool enabled = true;
	};

	struct DirectionalLightComponent {
		raytrail::Color color = raytrail::Color::white;
		float intensity = 1.0f;
		float angular_radius = 1.0f; // sun half-angle in DEGREES; drives soft-shadow penumbra (0 = hard)
		bool cast_shadows = true;    // real-time shadow map in Play/Edit (the path tracer always shadows)

		// Real-time shadow-map tuning. Extent is the world-unit width of the area
		// (centered on the camera) that receives shadows: smaller = sharper but
		// shadows end closer; resolution is the depth map size per side.
		float shadow_extent = 60.0f;
		int shadow_resolution = 2048;

		// Off, as a point light's (LightComponent::enabled). The real-time views'
		// sun is the first directional light that is on.
		bool enabled = true;
	};

	struct CameraComponent {
		Vector3 target = { 0.0f, 0.0f, 0.0f };
		Vector3 up = { 0.0f, 1.0f, 0.0f };
		float fov = 45.0f;
		int projection = 0; // 0 = Perspective (Camera3D::CAMERA_PERSPECTIVE) 1 = Orthographic
		bool active = true;

		float move_speed = 10.0f;
		float mouse_sens = 0.5f;
	};

	struct Shape3DComponent {
		enum Type { Cube, Sphere, Plane } type = Cube;
		raytrail::Color color = raytrail::Color::white;
		bool wireframe = false;
	};

	struct Model3DComponent {
		raytrail::assets::ModelId model{};
		raytrail::Color tint = raytrail::Color::white;
	};

	struct MaterialComponent {
		raytrail::Color albedo = raytrail::Color::white; // Base color/tint
		float roughness = 1.0f;              // 0.0 = Perfect Mirror, 1.0 = Matte/Chalk
		float metallic = 0.0f;               // 0.0 = Plastic/Wood, 1.0 = Metal
		float emission_power = 0.0f;         // Does it glow?
		// Glass & Refraction
		float transmission = 0.0f;           // 0.0 = Solid Opaque, 1.0 = Fully Transparent Glass
		float ior = 1.5f;                    // Index of Refraction (1.0=Air, 1.33=Water, 1.5=Glass, 2.4=Diamond)
		float tint_strength = 1.0f;          // Beer–Lambert density multiplier: 0 = always clear, 1 = physical, >1 = denser tint
	};

} // namespace raytrail::components