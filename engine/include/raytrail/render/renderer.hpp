#pragma once

#include <raylib.h>

#include "raytrail/render/color.hpp"

namespace raytrail::components {
	struct TransformComponent;
	struct CameraComponent;
}

namespace raytrail::render {

	// --- Lifecycle ---
	void init();
	void shutdown();

	void clear_world(raytrail::Color color);

	// --- Lighting Toggle ---
	bool is_lighting_enabled();
	void set_lighting_enabled(bool enabled);

	// --- Shadows ---
	// Renders the directional light's shadow map: a depth-only pass over all
	// shapes and models from the sun's point of view, with the ortho volume
	// centered on `focus` (give it the viewer's camera position so shadows
	// follow the player). The pass binds its own framebuffer, so call it once
	// per frame BEFORE binding the final render target (the editor's viewport
	// texture / the game's backbuffer drawing). No-op when there is no
	// directional light, the light has cast_shadows off, or lighting is off —
	// render_world then simply draws unshadowed.
	void render_shadows(Vector3 focus);

	// --- Render ---
	// If passed overrides, it renders from that perspective. If null, it automatically searches the ECS
	void render_world(const raytrail::components::TransformComponent* override_transform = nullptr, const raytrail::components::CameraComponent* override_cam = nullptr);

	// Makes the bound target opaque over `width` x `height`: what is blended into it
	// (glass, see-through lines) leaves its alpha below 1, which would show through
	// where the target is drawn in a UI or saved as a PNG. Writes alpha only.
	void make_opaque(int width, int height);

} // namespace raytrail::render