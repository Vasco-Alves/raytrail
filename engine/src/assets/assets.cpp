#include "raytrail/assets/assets.hpp"

#include "raytrail/core/vfs.hpp"
#include "raytrail/core/engine.hpp" 
#include "raytrail/ecs/components.hpp"
#include "raytrail/render/bvh.hpp"

#include <algorithm>
#include <unordered_map>
#include <string>
#include <cstdint>
#include <filesystem>
#include <utility>
#include <vector>
#include <raylib.h>
#include <raymath.h>

namespace fs = std::filesystem;

namespace raytrail::assets {

	namespace {
		// ====================================================================
		// FNV-1a HASH ALGORITHM
		// Crushes a file path string into a unique 32-bit integer.
		// ====================================================================
		constexpr std::uint32_t hash_path(const char* str) {
			std::uint32_t hash = 2166136261u;
			while (*str) {
				hash ^= static_cast<std::uint32_t>(*str++);
				hash *= 16777619u;
			}
			return hash;
		}

		// ====================================================================
		// CACHE DATA STRUCTURES
		// ====================================================================

		// --- Texture Cache ---
		struct TexRecord {
			::Texture2D tex{};
			int refs = 0;
		};

		// Notice: The key is now a blazing fast uint32_t integer!
		std::unordered_map<std::uint32_t, TexRecord> s_textures;
		std::unordered_map<std::uint32_t, std::string> s_texture_paths; // Kept only so we can save paths to JSON

		// --- Model Cache ---
		struct ModelRec {
			::Model model{};
			int refs = 0;
			raytrail::raytracing::TriangleBVH bvh; // Every loaded model gets its own BLAS for raytracing
		};

		std::unordered_map<std::uint32_t, ModelRec> s_models;
		std::unordered_map<std::uint32_t, std::string> s_model_paths;

		// Gives a model's meshes the normals that the path tracer gives its triangles
		// (Triangle::set_normals), so that the real-time views show it alike: for a file
		// without any, raylib makes them all point up, or leaves them out, and some files
		// have a few that make no sense. `triangles` are the meshes', in their order and in
		// their space: raylib gives a model it has just loaded no transform of its own.
		void take_traced_normals(::Model& model, const std::vector<raytrail::raytracing::Triangle>& triangles) {
			const raytrail::raytracing::Triangle* next = triangles.data();
			for (int m = 0; m < model.meshCount; ++m) {
				::Mesh& mesh = model.meshes[m];
				const raytrail::raytracing::Triangle* mine = std::exchange(next, next + mesh.triangleCount);
				const int corners = 3 * mesh.triangleCount;
				const auto vertex = [&mesh](int corner) { return mesh.indices ? static_cast<int>(mesh.indices[corner]) : corner; };
				const auto traced = [mine](int corner) {
					const std::uint32_t packed[3] = { mine[corner / 3].n0, mine[corner / 3].n1, mine[corner / 3].n2 };
					return raytrail::raytracing::unpack_normal(packed[corner % 3]);
				};

				bool alike = mesh.normals != nullptr;
				for (int c = 0; c < corners && alike; ++c) {
					const float* n = mesh.normals + 3 * vertex(c);
					alike = Vector3Distance({ n[0], n[1], n[2] }, traced(c)) < 0.02f; // a degree
				}
				if (alike) continue;

				// Another mesh in its place, where triangles don't share vertices: the
				// normals of two of them can be different at the same one.
				::Mesh apart{};
				apart.triangleCount = mesh.triangleCount;
				apart.vertexCount = corners;
				const auto copy = [&]<class T>(const T* from, int size) -> T* {
					if (!from) return nullptr;
					T* to = static_cast<T*>(MemAlloc(static_cast<unsigned int>(corners * size * sizeof(T))));
					for (int c = 0; c < corners; ++c) std::copy_n(from + vertex(c) * size, size, to + c * size);
					return to;
				};
				apart.vertices = copy(mesh.vertices, 3);
				apart.texcoords = copy(mesh.texcoords, 2);
				apart.texcoords2 = copy(mesh.texcoords2, 2);
				apart.tangents = copy(mesh.tangents, 4);
				apart.colors = copy(mesh.colors, 4);
				apart.normals = static_cast<float*>(MemAlloc(static_cast<unsigned int>(corners * sizeof(Vector3))));
				for (int c = 0; c < corners; ++c) {
					const Vector3 n = traced(c);
					std::copy_n(&n.x, 3, apart.normals + 3 * c);
				}
				UploadMesh(&apart, false);
				UnloadMesh(mesh);
				mesh = apart;
			}
		}
	}

	// ====================================================================
	// GLOBAL CONFIGURATION
	// ====================================================================

	void release_all() {
		// Clean up Textures
		for (auto& kv : s_textures) {
			UnloadTexture(kv.second.tex);
		}
		s_textures.clear();
		s_texture_paths.clear();

		// Clean up Models
		for (auto& kv : s_models) {
			UnloadModel(kv.second.model);
		}
		s_models.clear();
		s_model_paths.clear();
	}

	// ====================================================================
	// TEXTURES
	// ====================================================================

	const ::Texture2D* internal_get_texture(TextureId id) {
		if (id.handle == 0) return nullptr;
		auto it = s_textures.find(id.handle);
		if (it == s_textures.end()) return nullptr;
		return &it->second.tex;
	}

	const char* internal_get_texture_path(TextureId id) {
		if (id.handle == 0) return nullptr;
		auto it = s_texture_paths.find(id.handle);
		if (it == s_texture_paths.end()) return nullptr;
		return it->second.c_str();
	}

	TextureId load_texture(const char* uri) {
		if (!uri || !*uri) return TextureId{ 0 };

		// 1. Hash the string instantly
		std::uint32_t handle = hash_path(uri);
		auto it = s_textures.find(handle);

		// 2. Load from disk if it doesn't exist
		if (it == s_textures.end()) {
			const std::string path = raytrail::vfs::resolve(uri);
			::Image img = LoadImage(path.c_str());
			if (img.data == nullptr) {
				return TextureId{ 0 };
			}
			::Texture2D tex = LoadTextureFromImage(img);
			UnloadImage(img);

			s_textures[handle] = TexRecord{ tex, 1 };
			s_texture_paths[handle] = uri; // Save the string for JSON serialization
		}
		// 3. Just increment the ref count!
		else {
			it->second.refs += 1;
		}

		return TextureId{ handle };
	}

	void release(TextureId id) {
		if (id.handle == 0) return;
		auto it = s_textures.find(id.handle);
		if (it == s_textures.end()) return;

		it->second.refs -= 1;
		if (it->second.refs <= 0) {
			UnloadTexture(it->second.tex);
			s_textures.erase(it);
			s_texture_paths.erase(id.handle);
		}
	}

	bool is_texture_valid(TextureId id) {
		return s_textures.find(id.handle) != s_textures.end();
	}

	Vector2 texture_size(TextureId id) {
		Vector2 sz{};
		auto* tex = internal_get_texture(id);
		if (!tex) return sz;
		sz.x = static_cast<float>(tex->width);
		sz.y = static_cast<float>(tex->height);
		return sz;
	}

	// ====================================================================
	// 3D MODELS
	// ====================================================================

	const ::Model* internal_get_model(ModelId id) {
		if (id.handle == 0) return nullptr;
		auto it = s_models.find(id.handle);
		if (it == s_models.end()) return nullptr;
		return &it->second.model;
	}

	const char* internal_get_model_path(ModelId id) {
		if (id.handle == 0) return nullptr;
		auto it = s_model_paths.find(id.handle);
		if (it == s_model_paths.end()) return nullptr;
		return it->second.c_str();
	}

	std::string model_uri(ModelId id) {
		const char* path = internal_get_model_path(id);
		return path ? path : "";
	}

	const raytrail::raytracing::TriangleBVH* internal_get_model_bvh(ModelId id) {
		if (id.handle == 0) return nullptr;
		auto it = s_models.find(id.handle);
		if (it == s_models.end()) return nullptr;
		return &it->second.bvh;
	}

	ModelId load_model(const char* uri) {
		if (!uri || !*uri) return ModelId{ 0 };

		// Hash the string instantly
		std::uint32_t handle = hash_path(uri);
		auto it = s_models.find(handle);

		// Load from disk if it doesn't exist
		if (it == s_models.end()) {
			const std::string path = raytrail::vfs::resolve(uri);
			::Model mod = LoadModel(path.c_str());

			// Raylib leaves mesh count at 0 if the load fails
			if (mod.meshCount == 0) return ModelId{ 0 };

			// Create the record
			ModelRec rec;
			rec.model = mod;
			rec.refs = 1;

			// NEW: Extract the raw triangles from the Model and build the BVH!
			rec.bvh.build_from_model(mod);
			take_traced_normals(rec.model, rec.bvh.m_triangles);

			s_models[handle] = std::move(rec);
			s_model_paths[handle] = uri;
		}
		// Just increase the reference count
		else {
			it->second.refs += 1;
		}

		return ModelId{ handle };
	}

	void release(ModelId id) {
		if (id.handle == 0) return;
		auto it = s_models.find(id.handle);
		if (it == s_models.end()) return;

		it->second.refs -= 1;
		if (it->second.refs <= 0) {
			UnloadModel(it->second.model);
			s_models.erase(it);
			s_model_paths.erase(id.handle);
		}
	}

	bool is_model_valid(ModelId id) {
		return s_models.find(id.handle) != s_models.end();
	}

} // namespace raytrail::assets
