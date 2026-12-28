#pragma once

#include "raytrail/render/bvh.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>

// How big a model looks from each side. One that glows needs it with hard shadows, where a
// single ray stands for all of it: its light is then by how big it looks (outline, in
// raytracer_system.cpp and raytracer.comp).
namespace raytrail::raytracing {

	// The area of a model's outline as one sees it along `dir`, a unit vector, from afar: the
	// part of a grid of rays that meets it. In its own space, all of this.
	inline float outline_area(const TriangleBVH& model, const Vector3& dir) {
		constexpr int kRays = 48; // to each side of the grid
		const Vector3 centre = model.local_bounds.centroid(), half = Vector3Subtract(model.local_bounds.max, centre);
		const auto reach = [&](const Vector3& way) { return std::abs(way.x) * half.x + std::abs(way.y) * half.y + std::abs(way.z) * half.z; };
		const Vector3 u = Vector3Normalize(Vector3CrossProduct(dir, std::abs(dir.x) > 0.9f ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f }));
		const Vector3 v = Vector3CrossProduct(dir, u);
		const float   wide = reach(u), high = reach(v);
		if (!(wide * high > 0.0f)) return 0.0f;
		const Vector3 eye = Vector3Subtract(centre, Vector3Scale(dir, reach(dir) + wide + high)); // the grid's middle, clear of the model
		// (Triangles that look too small to a ray are left out, for the rounding: to a longer
		// one they look larger, those of a model in tiny units too.)
		const Vector3 ray = Vector3Scale(dir, std::max(1.0f, 1.0f / (wide * high)));
		int met = 0;
		for (int j = 0; j < kRays; ++j) {
			for (int i = 0; i < kRays; ++i) {
				const float x = wide * (static_cast<float>(2 * i + 1) / kRays - 1.0f), y = high * (static_cast<float>(2 * j + 1) / kRays - 1.0f);
				float t = 0.0f;
				uint32_t triangle = 0;
				if (model.intersect(Vector3Add(eye, Vector3Add(Vector3Scale(u, x), Vector3Scale(v, y))), ray, t, triangle)) ++met;
			}
		}
		return 4.0f * wide * high * static_cast<float>(met) / static_cast<float>(kRays * kRays);
	}

	// Those along its x, y and z, over pi; and in w how it goes from one to another: as a
	// box's, whose sides add up (1), or as an ellipsoid's, the root of the sum of whose
	// squares it is (0), or what is nearest to ten more outlines, between two of the axes or
	// all three. (A few milliseconds, or some tens for a model of many triangles.)
	inline Vector4 measure_outline(const TriangleBVH& model) {
		const Vector3 areas = Vector3Scale({ outline_area(model, { 1.0f, 0.0f, 0.0f }), outline_area(model, { 0.0f, 1.0f, 0.0f }),
			outline_area(model, { 0.0f, 0.0f, 1.0f }) }, 1.0f / PI);
		const float least = 0.01f * std::max({ areas.x, areas.y, areas.z });
		if (!(least > 0.0f)) return {};
		// From where two or three of them look as large: otherwise a thin model, as a panel,
		// would only show its widest.
		const Vector3 even = { 1.0f / std::max(areas.x, least), 1.0f / std::max(areas.y, least), 1.0f / std::max(areas.z, least) };
		float with = 0.0f, all = 0.0f;
		for (const Vector3& way : { Vector3{ 0.0f, 1.0f, 1.0f }, Vector3{ 0.0f, 1.0f, -1.0f }, Vector3{ 1.0f, 0.0f, 1.0f }, Vector3{ 1.0f, 0.0f, -1.0f },
				Vector3{ 1.0f, 1.0f, 0.0f }, Vector3{ 1.0f, -1.0f, 0.0f }, Vector3{ 1.0f, 1.0f, 1.0f }, Vector3{ 1.0f, 1.0f, -1.0f },
				Vector3{ 1.0f, -1.0f, 1.0f }, Vector3{ -1.0f, 1.0f, 1.0f } }) {
			const Vector3 dir = Vector3Normalize(Vector3Multiply(way, even));
			const float x = areas.x * std::abs(dir.x), y = areas.y * std::abs(dir.y), z = areas.z * std::abs(dir.z);
			const float ellipsoid = x * x + y * y + z * z, box = (x + y + z) * (x + y + z), seen = outline_area(model, dir) / PI;
			with += (seen * seen - ellipsoid) * (box - ellipsoid);
			all += (box - ellipsoid) * (box - ellipsoid);
		}
		// (Under -0.5 nothing would be left from some places.)
		return { areas.x, areas.y, areas.z, all > 0.0f ? std::max(with / all, -0.4f) : 0.0f };
	}

} // namespace raytrail::raytracing
