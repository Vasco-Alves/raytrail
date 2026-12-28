#pragma once

#include <raylib.h>

#include "raytrail/render/color.hpp"

namespace raytrail::components {
	struct TransformComponent;
	struct CameraComponent;
}

namespace raytrail::scene {
	struct Environment;
}

namespace raytrail::render {

	// --- Lifecycle ---
	void init();
	void shutdown();

	void clear_world(raytrail::Color color);

	// --- Sky ---
	// The scene's sky behind everything, as the path tracer shows it: each
	// pixel shows the sky's radiance along its camera ray from `view_t` and
	// `view_c` (as render_world's view), through the path tracer's tone curve
	// at `exposure`. Covers the bound target without touching depth: call it
	// after clear_world and before render_world. Without its shader (it failed
	// to build) it draws nothing, and the clear colour shows.
	void draw_sky(const raytrail::scene::Environment& env, const raytrail::components::TransformComponent& view_t,
		const raytrail::components::CameraComponent& view_c, float exposure);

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
	// What render_world shows of each surface: its colour, lit; or, to see how it's
	// drawn, each of its triangles in a colour of its own, or how far each pixel is, as
	// the depth buffer keeps it: white at the eye, mid-grey at 10 units, black at infinity.
	enum class Shown { Lit, Triangles, Distances };

	// If passed overrides, it renders from that perspective. If null, it automatically searches the ECS.
	// The light is worked out as the path tracer works it out (its linear
	// colours, light units, BRDF and tone curve; lighting.fs), so give it the
	// same `exposure` as draw_sky, the path tracer's: the world then has the
	// brightness and the colours of a traced image, but for what takes
	// following rays (light between objects, mirrors, glass).
	// `view_light` is a light of the view's own, at the viewer's eye, for a view
	// that must show the scene's shapes however little light the scene has (the
	// editor's Trail View): what a white surface facing it sends the tone curve,
	// whatever the exposure. It shows where it outshines the scene's light, and
	// leaves the rest as it is; 0 is none.
	void render_world(const raytrail::components::TransformComponent* override_transform, const raytrail::components::CameraComponent* override_cam,
		float exposure, float view_light = 0.0f, Shown shown = Shown::Lit);

	// How many triangles the last render_world sent to the GPU: those of the objects it
	// may see, their backs included.
	int triangles_drawn();

	// Makes the bound target opaque over `width` x `height`: what is blended into it
	// (glass, see-through lines) leaves its alpha below 1, which would show through
	// where the target is drawn in a UI or saved as a PNG. Writes alpha only.
	void make_opaque(int width, int height);

} // namespace raytrail::render