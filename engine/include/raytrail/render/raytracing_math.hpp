#pragma once
#include <raymath.h>
#include <cfloat>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <vector>

#include "raytrail/render/color.hpp"

namespace raytrail::raytracing {

	// A colour as the scene keeps it (a material's, a shape's, a tint's, a
	// light's: sRGB, 0 to 255) in linear light, where light adds up: the usual
	// pow 2.2. Both path tracer backends and the real-time views take the
	// scene's colours through it (lighting.fs does the same with those it gets
	// as they are).
	inline Vector3 to_linear(const raytrail::Color& c) {
		return { std::pow(c.r / 255.0f, 2.2f), std::pow(c.g / 255.0f, 2.2f), std::pow(c.b / 255.0f, 2.2f) };
	}

	// A pure mathematical Ray
	struct Ray {
		Vector3 origin;
		Vector3 direction;
	};

	// How far off a surface the rays that leave it start, at least: any closer, and
	// rounding could have them meet it again. Nothing else keeps them from it: a ray
	// counts every hit ahead of it, however near, for in the corner of a room the other
	// wall is that near, and leaving it out let the light outside in.
	inline constexpr float RAY_LIFT = 0.001f;
	// How far rounding could put a hit off, as a part of the numbers it's worked out from:
	// some eight times what a float rounds them by. Past a thousand units, the lift grows.
	inline constexpr float RAY_ROUNDING = 1e-6f;

	// The largest of a point's coordinates, whatever its sign.
	inline float largest(const Vector3& p) { return std::max({ std::abs(p.x), std::abs(p.y), std::abs(p.z) }); }

	// The lift from a hit: where its ray started, how far that went, and the shape's
	// size, along the normal there.
	inline float ray_lift(const Vector3& origin, float distance, float size) {
		return std::max(RAY_LIFT, RAY_ROUNDING * (largest(origin) + distance + size));
	}

	// A direction through a matrix: its axes alone. (As the difference between two points
	// taken through it, a direction far from the origin loses its last digits.)
	inline Vector3 transform_direction(const Vector3& d, const Matrix& m) {
		return { d.x * m.m0 + d.y * m.m4 + d.z * m.m8, d.x * m.m1 + d.y * m.m5 + d.z * m.m9, d.x * m.m2 + d.y * m.m6 + d.z * m.m10 };
	}

	// The result of an intersection
	struct HitPayload {
		float   hit_distance;
		Vector3 hit_point;
		// Both on the ray's side. The first is the one light sees: a model's is mixed
		// from those of its vertices (triangle_facing), any other shape's its own.
		Vector3 normal;
		Vector3 own_normal; // the surface's: what is inside and what is out of it
		float   lift;       // how far off the surface the rays that leave it start (ray_lift)
		float   rise;       // how far over it the smooth surface passes that a model stands for
		Vector3 base_color;
		float   roughness;
		float   metallic;
		Vector3 emission;
		float   transmission;
		float   ior;
		float   tint_strength; // Beer–Lambert density multiplier (0 = always clear)
		bool    front_face; // Are we entering the glass, or exiting it?
		uint32_t entity = 0; // the entity that was hit (editor picking); 0 = none

		// Where the rays that leave the surface on the side `ray` came by start: a step
		// back on its way, which is free. Straight out from the surface, that step could
		// cross the other wall of a sharp corner. At a grazing angle it takes a long one
		// to be `lift` off.
		Vector3 leave(const Ray& ray) const {
			const float back = std::min(lift / std::max(-Vector3DotProduct(ray.direction, own_normal), 1e-6f), 0.5f * hit_distance);
			return Vector3Add(Vector3Add(ray.origin, Vector3Scale(ray.direction, hit_distance - back)), Vector3Scale(own_normal, rise));
		}
	};

	// A unit vector in 32 bits, less than a hundredth of a degree off: folded onto an
	// octahedron, whose faces unfold into a square, and 16 bits for each of its two
	// sides (Cigolle et al. 2014). raytracer.comp unpacks it with unpackSnorm2x16.
	uint32_t pack_normal(const Vector3& n);
	Vector3  unpack_normal(uint32_t bits);

	// A model's triangle: its vertices, each with its normal (pack_normal), the one that
	// the smooth surface the triangles stand for has there. A flat triangle's three are
	// its own.
	struct Triangle {
		Vector3  v0;
		Vector3  v1;
		Vector3  v2;
		uint32_t n0 = 0;
		uint32_t n1 = 0;
		uint32_t n2 = 0;

		// The normals its vertices came with, or none (nullptr): it's flat then, as
		// it is where they make no sense.
		void set_normals(const Vector3* normals);
	};

	// Whether these triangles, a model's, close in a space (or several) with their fronts
	// out: no edge is open, and no piece is inside out. From outside, their backs are
	// always behind some front, so the real-time views needn't draw them.
	bool closed_outwards(const std::vector<Triangle>& triangles);

	// Which way a triangle faces where a ray meets it, in the triangle's own space.
	struct TriangleFacing {
		bool    front;  // the ray comes from the side its own normal points to
		Vector3 own;    // that normal, turned to the ray's side
		Vector3 mixed;  // the one its vertices' give there, on the same side
		float   height; // how far over the triangle the smooth surface passes there
	};
	TriangleFacing triangle_facing(const Triangle& tri, const Vector3& point, const Vector3& ray_dir);

	// `normal` as a ray along `ray_dir` can see it. Along a model's edge, the mixed one
	// can face away from the ray that hit it: it's turned back until it's just in sight.
	Vector3 in_sight(const Vector3& normal, const Vector3& ray_dir);

	// Axis-Aligned Bounding Box (Used for the BVH)
	struct AABB {
		Vector3 min = { FLT_MAX,  FLT_MAX,  FLT_MAX };
		Vector3 max = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

		void grow(const Vector3& p) {
			min.x = std::min(min.x, p.x);  min.y = std::min(min.y, p.y);  min.z = std::min(min.z, p.z);
			max.x = std::max(max.x, p.x);  max.y = std::max(max.y, p.y);  max.z = std::max(max.z, p.z);
		}

		void grow(const AABB& b) {
			if (b.min.x != FLT_MAX) { grow(b.min); grow(b.max); }
		}

		// Half surface area — used by the SAH cost function.
		// We use half-SA so the numbers stay smaller; ratios are identical.
		float surface_area() const {
			float ex = max.x - min.x;
			float ey = max.y - min.y;
			float ez = max.z - min.z;
			return ex * ey + ey * ez + ez * ex; // half surface area
		}

		// Slab-based ray/AABB intersection.
		// inv_dir must be pre-computed by the caller (1/ray_dir per component).
		// Returns the entry t-value, or FLT_MAX on a miss.
		// max_dist lets shadow rays reject the node early without a full traversal.
		float intersect(const Vector3& origin, const Vector3& inv_dir, float max_dist) const {
			float tx1 = (min.x - origin.x) * inv_dir.x;
			float tx2 = (max.x - origin.x) * inv_dir.x;
			float ty1 = (min.y - origin.y) * inv_dir.y;
			float ty2 = (max.y - origin.y) * inv_dir.y;
			float tz1 = (min.z - origin.z) * inv_dir.z;
			float tz2 = (max.z - origin.z) * inv_dir.z;

			float t_min = std::max(std::max(std::min(tx1, tx2), std::min(ty1, ty2)), std::min(tz1, tz2));
			float t_max = std::min(std::min(std::max(tx1, tx2), std::max(ty1, ty2)), std::max(tz1, tz2));

			if (t_max < 0.0f || t_min > t_max || t_min > max_dist) return FLT_MAX;
			return t_min;
		}

		Vector3 centroid() const {
			return { (min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f };
		}

		bool valid() const { return min.x != FLT_MAX; }
	};

	// --- Intersections ---
	bool  intersect_sphere(const Vector3& ray_origin, const Vector3& ray_dir, const Vector3& center, float radius, float& out_t);
	bool  intersect_plane(const Vector3& ray_origin, const Vector3& ray_dir, const Vector3& center, const Vector3& normal, float& out_t);
	// The cube from -1 to 1, by the inverse of its model matrix: the normal points out of
	// it, and out_size is its half size that way.
	bool  intersect_obb(const Vector3& ray_origin, const Vector3& ray_dir, const Matrix& inv_model, float& out_t, Vector3& out_normal,
		float& out_size);
	float intersect_aabb(const Vector3& ray_origin, const Vector3& ray_dir, const AABB& box); // legacy, kept for compat
	bool intersect_triangle(const Vector3& ray_origin, const Vector3& ray_dir, const Vector3& v0, const Vector3& v1, const Vector3& v2, float& out_t, float& out_u, float& out_v);
	Vector3 refract(const Vector3& uv, const Vector3& n, float etai_over_etat);
	float   reflectance(float cosine, float ref_idx);

	// --- Quasi-Monte Carlo
	inline uint32_t pcg_hash(uint32_t& seed) {
		uint32_t state = seed * 747796405u + 2891336453u;
		uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
		seed = (word >> 22u) ^ word;
		return seed;
	}

	inline float random_float(uint32_t& seed) {
		return (float)pcg_hash(seed) / (float)UINT32_MAX;
	}

	inline Vector3 random_unit_vector(uint32_t& seed) {
		while (true) {
			Vector3 p = { random_float(seed) * 2.0f - 1.0f, random_float(seed) * 2.0f - 1.0f, random_float(seed) * 2.0f - 1.0f };
			float len_sq = Vector3DotProduct(p, p);
			if (len_sq > 0.001f && len_sq <= 1.0f) {
				float inv_len = 1.0f / std::sqrt(len_sq);
				return Vector3{ p.x * inv_len, p.y * inv_len, p.z * inv_len };
			}
		}
	}

	inline float halton(uint32_t index, uint32_t base) {
		float f = 1.0f;
		float r = 0.0f;
		while (index > 0) {
			f = f / (float)base;
			r = r + f * (float)(index % base);
			index = index / base;
		}
		return r;
	}

	Vector3 sample_sky(const Vector3& dir);

	// --- GGX microfacet BRDF (Cook-Torrance, metallic-roughness) ---
	// The opaque surface model of both path tracer backends (raytracer.comp has
	// the same functions): the GGX distribution with separable Smith masking and
	// Schlick's Fresnel term, F0 = 4% for non-metals and the base colour for
	// metals, plus a Lambert lobe for the light the specular lobe doesn't
	// reflect (its directional albedo), weighted by 1 - metallic. Roughness is
	// perceptual: the GGX width is its square.

	// Roughness below which the specular lobe counts as sharp. Point and
	// directional lights, which no ray can hit, are reflected through a lobe
	// at least this wide. Without multiple importance sampling, a sharp lobe's
	// reflections of emitters come from the bounce ray rather than from next
	// event estimation, which would seldom land inside so narrow a lobe and
	// spike when it did; with it, each way counts its share of every lobe.
	constexpr float SHARP_ROUGHNESS = 0.2f;
	constexpr float SHARP_ALPHA = SHARP_ROUGHNESS * SHARP_ROUGHNESS;

	float   luminance(const Vector3& c);
	float   ggx_alpha(float roughness);       // GGX width: roughness squared, kept off zero
	float   ggx_D(float n_h, float alpha);    // normal distribution
	float   smith_G1(float n_x, float alpha); // masking of one direction (Smith, GGX)
	Vector3 fresnel_schlick(float cos_t, const Vector3& f0);
	// What the specular lobe reflects in all of the light arriving along v,
	// n_v = dot(n, v): its directional albedo, interpolated from a table of the
	// lobe's own albedo over dot(n, v) and roughness (the specular_albedo_lut
	// tool writes it into raytracing_math.cpp). Splitting the light with it
	// rather than with F(n.v), which tends to 1 edge-on at any roughness, keeps
	// rough surfaces from turning black when seen edge-on: the specular lobe of
	// a rough surface can't reflect what that F would take from the diffuse one.
	constexpr int SPECULAR_LUT_SIZE = 32;
	// The specular lobe's albedo with the multiple-scattering compensation below.
	Vector3 specular_albedo(const Vector3& f0, float n_v, float roughness);
	// Multiple-scattering compensation (Turquin 2019): single-scattering GGX
	// loses the light that bounces between microfacets more than once (up to
	// 70% for a white metal at roughness 1), so the lobe is scaled by
	// 1 + F0 (1 - E1) / E1, E1 being the albedo of a white lobe: a white lobe
	// then reflects all the light, and rough metals keep their brightness.
	Vector3 multiple_scattering_factor(const Vector3& f0, float n_v, float roughness);
	// The table itself, (A, B) pairs row by row: one row per roughness from 0
	// to 1, one pair per dot(n, v) at the centre of each of SPECULAR_LUT_SIZE
	// cells.
	const float* specular_albedo_table();
	// The table as a GPU texture, as raytracer.comp and lighting.fs sample it:
	// A and B in red and green, 32-bit floats, bilinear, clamped at its edges.
	// The caller owns it (rlUnloadTexture). Needs the GL context (the main thread).
	unsigned int create_specular_albedo_texture();
	// Two unit vectors completing n to an orthonormal basis (Duff et al. 2017).
	void    orthonormal_basis(const Vector3& n, Vector3& t, Vector3& b);
	// A microfacet normal drawn from the normals of the GGX surface that are
	// visible from v_local (unit, z up), in local space (Heitz 2018).
	Vector3 sample_ggx_vndf(const Vector3& v_local, float alpha, float u1, float u2);

	// An opaque shading point, ready for the BRDF.
	struct Shading {
		Vector3 n;        // unit surface normal, on the viewer's side
		Vector3 v;        // unit direction to the viewer
		float   n_v;      // dot(n, v), kept off zero
		Vector3 f0;       // specular reflectance at normal incidence
		Vector3 spec_albedo; // what the specular lobe reflects in all (specular_albedo)
		Vector3 ms;       // its multiple-scattering compensation (multiple_scattering_factor)
		Vector3 diffuse;  // Lambert albedo: base colour * (1 - spec_albedo) * (1 - metallic)
		float   alpha;    // GGX width
		bool    sharp;    // roughness below SHARP_ROUGHNESS
		float   p_spec;   // chance a bounce samples the specular lobe
	};
	Shading make_shading(const Vector3& n, const Vector3& v, const Vector3& base_color, float roughness, float metallic);

	// The BRDF for light arriving from l (unit; the cosine is not included).
	// spec_alpha is the specular lobe's width, or 0 to leave that lobe out.
	Vector3 brdf_eval(const Shading& s, const Vector3& l, float spec_alpha);
	// The density, per solid angle, with which brdf_sample draws l when it
	// takes the specular lobe with chance p_spec (checked by the tests);
	// `cosine` as brdf_sample's.
	float   brdf_pdf(const Shading& s, const Vector3& l, float p_spec, bool cosine = true);
	// The same for each lobe alone, once brdf_sample has taken it: the
	// specular lobe through GGX's visible normals, the diffuse one by the
	// cosine (or uniformly, with `cosine` false). Multiple importance
	// sampling weighs each lobe's light with them.
	float   specular_pdf(const Shading& s, const Vector3& l);
	float   diffuse_pdf(const Shading& s, const Vector3& l, bool cosine = true);
	// Multiple importance sampling (Veach 1997), the power heuristic: the share
	// of the light that a sample drawn with density `pdf` keeps, when another
	// way could have drawn the same direction with density `other`. The two
	// shares add up to 1, so together they count the light once.
	inline float mis_weight(float pdf, float other) {
		const float a = pdf * pdf, b = other * other;
		return a + b > 0.0f ? a / (a + b) : 0.0f;
	}
	// Draws a bounce direction: with chance p_spec the specular lobe, through
	// GGX's visible normals, else the diffuse lobe by the cosine (or, with
	// `cosine` false, uniformly over the hemisphere: the same mean, more
	// noise). weight is f * cos / pdf of the lobe taken, divided by the
	// chance of taking it. False when the direction falls below the surface:
	// the path ends there.
	bool    brdf_sample(const Shading& s, float p_spec, uint32_t& seed, Vector3& l, Vector3& weight, bool& specular,
		bool cosine = true);

	// --- Debug views ---
	// The colour of a value on the heat scale of the BVH Cost and Bounces views:
	// t from 0 (dark) to 1 (bright), clamped. A display colour, not a linear one.
	// matplotlib's "inferno" map (Nathaniel Smith and Stefan van der Walt)
	// sampled at nine points: brighter always means more, also in grey and to
	// colour-blind eyes. raytracer.comp has the same table.
	Vector3 heat_color(float t);
	// The noise view's value: how uncertain a pixel still is after n samples
	// whose luminances add up to `sum` and their squares to `squares`. Its
	// standard error (one sample's spread, the standard deviation, over the
	// square root of n) over its mean: 0.05 is a pixel within about 5% of
	// what it converges to. Halves when the samples quadruple (1/sqrt(n)). 0
	// for a black pixel, or under two samples (no spread to measure yet).
	// raytracer.comp works it out the same way.
	float relative_error(double sum, double squares, int n);

} // namespace raytrail::raytracing