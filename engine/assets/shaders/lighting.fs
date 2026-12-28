#version 330

// A surface of the rasterized views (render::render_world), lit as the path
// tracer lights it (raytracer.comp): its colours in linear light, the lights
// in the tracer's units through the tracer's BRDF, and the result through its
// tone curve at its exposure. What takes following rays is missing: only the
// sun casts shadows, nothing hides the sky, no light bounces between objects
// or comes from those that glow, metals reflect a blurred sky and nothing
// else, and glass draws as an opaque surface, from its front alone.

// ── Inputs from vertex shader ──────────────────────────────────────────────
in vec3 fragPosition;
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragNormal;
flat in vec4 fragAlbedo;    // MaterialComponent albedo (sRGB, as every colour that comes in)
flat in vec4 fragMaterial;  // roughness, metallic, emission, has a material (0/1)

out vec4 finalColor;

// ── Raylib built-ins ────────────────────────────────────────────────────────
uniform sampler2D texture0;
uniform vec4      colDiffuse;

// ── Custom uniforms ─────────────────────────────────────────────────────────
uniform vec3 viewPos;

// Lighting off (the editor's toggle): flat colour, as raylib's default shader
// draws it.
uniform int unlit;

// How far out of its surface a model's fragment looks the sun's depth map up
// (see dir_light_shadow); 0 in a shape.
uniform float modelLift;

#define MAX_LIGHTS 8
struct Light {
    vec3 position;
    vec3 irradiance; // on a surface facing it at distance 1
};
uniform int   lightCount;
uniform Light lights[MAX_LIGHTS];

// The directional light: the scene's first one switched on, or with none on
// the sun of the sky's HDR map (render::find_sun), and its irradiance on a
// surface facing it.
uniform vec3 dirLightDir;
uniform vec3 dirLightIrradiance;
uniform int  hasDirLight;

// The sky's light (render::SkyIrradiance): its irradiance over pi as nine
// spherical harmonics per channel, the cosine lobe already applied, in the
// sky's own frame; sky_turn, the cosine and sine of the sky's rotation, turns
// a world direction into that frame (render::to_map_frame).
uniform vec3  sky_sh[9];
uniform vec2  sky_turn;
// The ambient fill (scene::Environment::ambient), more of the sky's light on
// the diffuse part, as the path tracer adds it (its ambient_sky): sky_fill,
// plus sky_fill_up times the height (y) of the direction the surface faces.
uniform vec3  sky_fill;
uniform vec3  sky_fill_up;

// The tone curve's exposure, the path tracer's.
uniform float exposure;

// A light of the view's own, at the viewer's eye (render_world's view_light): 0
// but in the editor's Trail View.
uniform float view_light;

// The GGX lobe's albedo table (raytracing::create_specular_albedo_texture).
uniform sampler2D specular_albedo_lut;

// ── Directional-light shadow map ────────────────────────────────────────────
// Rendered by raytrail::render::render_shadows() before the main pass. When the
// front-end never runs the pass, shadowsEnabled stays 0 (GL zero-initializes
// uniforms) and lighting falls back to the unshadowed result.
uniform sampler2D shadowMap;
uniform mat4      lightVP;             // world -> light clip space
uniform int       shadowsEnabled;
uniform int       shadowMapResolution;

// ============================================================
//  THE PATH TRACER'S BRDF  (GGX, metallic-roughness)
// ============================================================
// raytracer.comp's functions (and raytracing_math.cpp's, on the CPU), under
// the same names: a change to the model goes in all three.
const float PI     = 3.14159265359;
const float INV_PI = 0.31830988618;

// Point and directional lights, which no ray can hit, are reflected through a
// specular lobe at least this wide (SHARP_ROUGHNESS, 0.2, squared).
const float SHARP_ALPHA = 0.04;

// GGX width: roughness squared, kept off zero.
float ggx_alpha(float roughness) {
    float r = clamp(roughness, 0.0, 1.0);
    return max(r * r, 1e-3);
}

float ggx_D(float n_h, float a) {
    float a2 = a * a;
    float d  = n_h * n_h * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

// Masking of one direction (Smith, GGX).
float smith_G1(float n_x, float a) {
    float a2 = a * a;
    return 2.0 * n_x / (n_x + sqrt(a2 + (1.0 - a2) * n_x * n_x));
}

vec3 fresnel_schlick(float cos_t, vec3 f0) {
    float m  = 1.0 - clamp(cos_t, 0.0, 1.0);
    float m5 = m * m * m * m * m;
    return f0 + (vec3(1.0) - f0) * m5;
}

// The specular lobe's albedo is F0 * A + B: (A, B) from the table, dot(n, v)
// across and roughness down.
const float SPECULAR_LUT_SIZE = 32.0;
vec2 specular_albedo_terms(float n_v, float roughness) {
    vec2 uv = vec2(n_v, (clamp(roughness, 0.0, 1.0) * (SPECULAR_LUT_SIZE - 1.0) + 0.5) / SPECULAR_LUT_SIZE);
    return textureLod(specular_albedo_lut, uv, 0.0).rg;
}

// Multiple-scattering compensation (Turquin 2019).
vec3 multiple_scattering(vec3 f0, vec2 ab) {
    float white = max(ab.x + ab.y, 1e-4);
    return vec3(1.0) + f0 * ((1.0 - white) / white);
}

vec3 compensated_albedo(vec3 f0, vec2 ab, vec3 ms) {
    return clamp((f0 * ab.x + ab.y) * ms, 0.0, 1.0);
}

// What every light needs of the surface, worked out once (raytracing_math's
// Shading).
struct Shading {
    vec3  n;           // unit normal
    vec3  v;           // unit direction to the viewer
    float n_v;         // dot(n, v), kept off zero
    vec3  f0;          // specular reflectance at normal incidence
    vec3  ms;          // the specular lobe's compensation
    vec3  spec_albedo; // what the specular lobe reflects in all
    vec3  diffuse;     // Lambert albedo: the base colour times what that leaves, times 1 - metallic
    float light_alpha; // the specular lobe's width for a light
};

Shading make_shading(vec3 n, vec3 v, vec3 base_color, float roughness, float metallic) {
    float m = clamp(metallic, 0.0, 1.0);
    Shading s;
    s.n   = n;
    s.v   = v;
    s.n_v = max(dot(n, v), 1e-4);
    s.f0  = vec3(0.04) + (base_color - vec3(0.04)) * m;
    vec2 ab       = specular_albedo_terms(s.n_v, roughness);
    s.ms          = multiple_scattering(s.f0, ab);
    s.spec_albedo = compensated_albedo(s.f0, ab, s.ms);
    s.diffuse     = base_color * (vec3(1.0) - s.spec_albedo) * (1.0 - m);
    s.light_alpha = max(ggx_alpha(roughness), SHARP_ALPHA);
    return s;
}

// How much of a light's irradiance the surface sends to the viewer, the light
// arriving from l (unit): the BRDF times the cosine.
vec3 reflected(Shading s, vec3 l) {
    float n_l = dot(s.n, l);
    if (n_l <= 0.0) return vec3(0.0);
    vec3  h    = s.v + l;
    h *= inversesqrt(max(dot(h, h), 1e-8)); // (opposite when seen edge-on against the light)
    float a    = s.light_alpha;
    float spec = ggx_D(max(dot(s.n, h), 0.0), a) * smith_G1(s.n_v, a) * smith_G1(n_l, a) / (4.0 * s.n_v * n_l);
    return (s.diffuse * INV_PI + fresnel_schlick(dot(s.v, h), s.f0) * s.ms * spec) * n_l;
}

// ============================================================
//  DIRECTIONAL SHADOW  — 3x3 PCF against the sun's depth map
// ============================================================
// Returns how lit the fragment is: 1.0 = fully lit, 0.0 = fully shadowed.
// Fragments outside the shadow volume count as lit (the map follows the
// camera; the world beyond its extent simply gets no shadows).
//
// The map holds the surface itself too, which mustn't shade itself: where it
// slants from the light, the texels looked at around the fragment's are at other
// depths than its own. How much nearer to the light they can be:
//  - In a shape, as much as the plane of the fragment's own triangle rises in that
//    distance, since none of its other triangles hides one that faces the light.
//    With more, what is thin or low would shade it only from some way off, or not at all.
//  - In a model, whose small triangles aren't in one plane, more than that: it's
//    looked up from a point out of its surface, as far as those texels reach.
float dir_light_shadow(vec3 N, vec3 L) {
    if (shadowsEnabled == 0) return 1.0;

    vec4 ls = lightVP * vec4(fragPosition + N * modelLift, 1.0);
    vec3 p  = ls.xyz / ls.w;
    p = p * 0.5 + 0.5;                 // NDC -> [0,1] texture/depth space
    vec3 plane = cross(dFdx(p), dFdy(p)); // the triangle's normal; z > 0: it faces the light
    if (dot(N, L) <= 0.0) return 0.0;  // facing away: there's no light to take from it
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0)
        return 1.0;

    vec2  texel = vec2(1.0 / float(shadowMapResolution));
    float bias  = 0.00002;
    if (modelLift == 0.0) {
        // (A sphere's triangle can face away where its smooth normal doesn't yet: it's
        // a little behind those that do.)
        if (plane.z > 0.0) bias += 1.5 * texel.x * (abs(plane.x) + abs(plane.y)) / plane.z;
        else               bias += 0.0020;
    }

    float lit   = 0.0;
    for (int x = -1; x <= 1; x++) {
        for (int y = -1; y <= 1; y++) {
            float mapDepth = texture(shadowMap, p.xy + vec2(float(x), float(y)) * texel).r;
            lit += (p.z - bias <= mapDepth) ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

// ============================================================
//  SKY LIGHT  — the scene's sky, from all around
// ============================================================
// The radiance a white matte surface facing n reflects of the whole sky,
// E(n) / pi (render::SkyIrradiance::at): the harmonics, in the same order
// and with the same constants as sky_light.cpp's basis().
vec3 sky_irradiance(vec3 n) {
    vec3 d = vec3(n.x * sky_turn.x - n.z * sky_turn.y, n.y, n.z * sky_turn.x + n.x * sky_turn.y);
    vec3 e = sky_sh[0] * 0.282095
           + sky_sh[1] * (0.488603 * d.y)
           + sky_sh[2] * (0.488603 * d.z)
           + sky_sh[3] * (0.488603 * d.x)
           + sky_sh[4] * (1.092548 * d.x * d.y)
           + sky_sh[5] * (1.092548 * d.y * d.z)
           + sky_sh[6] * (0.315392 * (3.0 * d.z * d.z - 1.0))
           + sky_sh[7] * (1.092548 * d.x * d.z)
           + sky_sh[8] * (0.546274 * (d.x * d.x - d.y * d.y));
    return max(e, vec3(0.0));
}

// ============================================================
//  TONE CURVE  (the path tracer's, and sky.fs's)
// ============================================================
// ACES filmic, then the square root for gamma: the framebuffer holds display
// values (raylib never turns GL_FRAMEBUFFER_SRGB on).
vec3 tone_curve(vec3 c) {
    c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    return sqrt(clamp(c, 0.0, 1.0));
}

// ============================================================
//  MAIN
// ============================================================
void main() {
    vec4 texelColor = texture(texture0, fragTexCoord);

    if (unlit == 1) {
        finalColor = texelColor * colDiffuse * fragColor;
        return;
    }

    // ── Resolve material properties ─────────────────────────
    vec3  baseColor;
    float roughness;
    float metallic;
    float emissionPower;

    if (fragMaterial.w > 0.5) {
        // MaterialComponent overrides shape color (matches raytracer)
        baseColor     = fragAlbedo.rgb * texelColor.rgb;
        roughness     = fragMaterial.x;
        metallic      = fragMaterial.y;
        emissionPower = fragMaterial.z;
    } else {
        // Fallback: use vertex/shape color
        baseColor     = fragColor.rgb * colDiffuse.rgb * texelColor.rgb;
        roughness     = 1.0;
        metallic      = 0.0;
        emissionPower = 0.0;
    }
    // From sRGB to linear light, where light adds up (raytracing::to_linear).
    // Once for the product: the power of a product is that of its factors.
    baseColor = pow(baseColor, vec3(2.2));

    // ── A surface that glows ────────────────────────────────
    // It shows its own light and nothing else: the tracer's paths end on it.
    if (emissionPower > 0.0) {
        finalColor = vec4(tone_curve(baseColor * emissionPower * exposure), 1.0);
        return;
    }

    // On the side that's seen, which may be the back: a plane's, or the inside of what
    // is open or has the viewer in it
    vec3    N = normalize(gl_FrontFacing ? fragNormal : -fragNormal);
    vec3    V = normalize(viewPos - fragPosition);
    Shading s = make_shading(N, V, baseColor, roughness, metallic);

    vec3 color = vec3(0.0); // radiance toward the viewer, linear

    // ── Point lights: inverse-square falloff ────────────────
    for (int i = 0; i < lightCount; i++) {
        vec3  toLight = lights[i].position - fragPosition;
        float d2      = dot(toLight, toLight);
        if (d2 < 1e-8) continue;
        color += reflected(s, toLight * inversesqrt(d2)) * lights[i].irradiance / max(d2, 1e-4);
    }

    // ── Directional light (the only shadow caster) ──────────
    if (hasDirLight == 1) {
        vec3 L = normalize(-dirLightDir);
        color += reflected(s, L) * dirLightIrradiance * dir_light_shadow(N, L);
    }

    // ── The sky's light (ambient) ───────────────────────────
    // The diffuse part takes what the sky gives a surface facing N, and the
    // ambient fill; the specular part, what it gives one facing the mirror
    // direction: as blurred as the roughest gloss, but from the right part of
    // the sky. Nothing hides the sky here (no occlusion): the shadows are the
    // sun's.
    color += s.diffuse * (sky_irradiance(N) + sky_fill + sky_fill_up * N.y)
           + s.spec_albedo * sky_irradiance(reflect(-V, N));

    // ── The view's own light ────────────────────────────────
    // Where it outshines the scene's: a room with no light the rasterizer has
    // (what glows lights nothing here) shows its shapes, and a lit scene stays
    // as it is.
    vec3 own = (s.diffuse + s.spec_albedo) * view_light * max(dot(N, V), 0.0);

    finalColor = vec4(tone_curve(max(color * exposure, own)), 1.0);
}
