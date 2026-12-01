#version 330

// The scene's sky behind the rasterized world (render::draw_sky), as the path
// tracer shows it: each pixel's camera ray, as raytracer.comp aims it, finds
// the sky's radiance along it (sample_sky there, scene::sky_radiance on the
// CPU), shown through the path tracer's tone curve.

in vec2 ndc; // the pixel, -1 to 1 across and up the target

out vec4 finalColor;

// The camera, as the path tracer's: a unit basis (right and up square with
// forward) and tan(fov / 2); 0 for an orthographic camera, whose rays all
// look along cam_fwd.
uniform vec3  cam_fwd;
uniform vec3  cam_right;
uniform vec3  cam_up;
uniform float fov_scale;
uniform float aspect;   // the target's width over its height

// The sky (scene::Environment): the horizon fading into the zenith, by height.
uniform vec3  sky_horizon;
uniform vec3  sky_zenith;
uniform float sky_intensity;

uniform float exposure; // the path tracer's (Raytracer Settings > Camera & Lens)

void main() {
    vec3 dir = normalize(cam_fwd + cam_right * (ndc.x * aspect * fov_scale) + cam_up * (ndc.y * fov_scale));
    float t = 0.5 * (dir.y + 1.0);
    vec3 c = mix(sky_horizon, sky_zenith, t) * sky_intensity * exposure;
    // ACES filmic, then the square root for gamma, as the path tracer shows its image.
    c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    finalColor = vec4(sqrt(clamp(c, 0.0, 1.0)), 1.0);
}
