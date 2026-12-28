#pragma once
#include <raylib.h>
#include <cstdint>

namespace raytrail::render::gpu {

	// 1. The GPU Triangle: its vertices, each with its normal (raytracing::pack_normal)
	// in the 4 bytes that std430 leaves after a vector of three.
	struct GPUTriangle {
		Vector3  v0;
		uint32_t n0;
		Vector3  v1;
		uint32_t n1;
		Vector3  v2;
		uint32_t n2;
	};

	// 2. The GPU BVH Node (32 bytes total per node)
	struct GPUNode {
		Vector3 bounds_min;
		uint32_t left_child; // Or primitive/triangle index if leaf

		Vector3 bounds_max;
		uint32_t count;      // 0 = internal node, > 0 = leaf node
	};

	// 3. The GPU Material (Aligned to 48 bytes — pads keep the std430 stride exact)
	struct GPUMaterial {
		Vector3 base_color;
		float   roughness;

		float   metallic;
		float   emission;
		float   transmission;
		float   ior;

		float   tint_strength; // Beer–Lambert density multiplier (0 = always clear)
		float   emitter;       // 1 + its index in the emitter list (0: not one), for multiple importance sampling
		float   pad1;
		float   pad2;
	};

	// 4. The GPU Primitive (For Spheres, Planes, and linking Models)
	struct GPUPrimitive {
		int type;             // 0=Sphere, 1=Plane, 2=Cube, 3=Model
		int material_index;   // Index into the GPUMaterial array: its own place among the primitives
		int blas_root_index;  // If Model: where does its BVH tree start in the Node Array?
		float pad0;

		// Pre-computed matrices for exact OBB and Model ray transformations
		Matrix inverse_model;
		Matrix normal_matrix;
	};

	// 5. Point light (position + color + intensity)
	struct GPUPointLight {
		Vector3 position;
		float   radius;    // world-space light size → soft shadows
		Vector3 color;     // linear-space
		float   intensity;
	};

	// 6. Directional light (direction is TOWARD the light, pre-computed on CPU)
	struct GPUDirLight {
		Vector3 direction; // normalized, toward light
		float   cos_angular; // cos(half-angle) of the light's angular size → soft shadows
		Vector3 color;     // linear-space
		float   intensity;
	};

	// 7. Emissive object, for next event estimation: shadow rays aim inside the
	// cone its bounding sphere fills, and count the light only where they reach
	// the object itself (a cube or a model fills less than its sphere). At a
	// plane, they aim at the plane itself (sample_plane), in axes of its own.
	// Every object with a non-zero emission_power becomes one of these.
	struct GPUEmitter {
		Vector3 position;    // world-space center
		float   radius;      // bounding-sphere radius
		Vector3 emission;    // linear-space radiance (base_color * emission_power)
		float   material;    // its primitive's material index: the surface a shadow ray must reach
		// A plane's axes: unit vectors along its longer side, across it, and up from it.
		Vector3 along;
		float   half_length; // half the length of that side (0: not a plane)
		Vector3 across;
		float   half_width;  // half its width, across
		Vector3 up;
		float   slant;       // how far along its rows, parallel to that side, shift for each
		                     // unit across (0 but for a plane its parent skews)
		// Any other shape has here how big it looks from each side, for hard shadows (see
		// outline, in raytracer.comp): in along, across and up, the areas of its sides as
		// vectors, over pi; in half_width, the least each counts, times the distance; and
		// in slant, how much of a box it is.
	};

} // namespace raytrail::render::gpu