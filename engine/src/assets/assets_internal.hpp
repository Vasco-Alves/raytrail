#pragma once

#pragma once
#include "raytrail/assets/assets.hpp"
#include <raylib.h>

// Forward Declaration
namespace raytrail::raytracing {
	class TriangleBVH;
}

namespace raytrail::assets {

	// --- Internal Texture Access ---
	const ::Texture2D* internal_get_texture(TextureId id);
	const char* internal_get_texture_path(TextureId id);

	// --- Internal Model Access ---
	const ::Model* internal_get_model(ModelId id);
	const char* internal_get_model_path(ModelId id);
	const raytrail::raytracing::TriangleBVH* internal_get_model_bvh(ModelId id);

} // namespace raytrail::assets