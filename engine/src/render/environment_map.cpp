#include "raytrail/render/environment_map.hpp"

#include "raytrail/core/file_system.hpp"
#include "raytrail/core/logger.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace raytrail::render {

	namespace {

		// Wider than this is refused: a 16K map would take gigabytes, on the CPU
		// and again on the GPU, for a sky no view resolves.
		constexpr int kMaxWidth = 8192;

		// Fills in what a map's texels give: its average over the sphere.
		void finish(EnvironmentMap& map) {
			double sum[3] = { 0.0, 0.0, 0.0 };
			double weights = 0.0;
			for (int y = 0; y < map.height; ++y) {
				// A texel of row y covers (2pi / W) (pi / H) sin(polar) of the sphere.
				const double w = std::sin((y + 0.5) * PI / map.height);
				for (int x = 0; x < map.width; ++x) {
					const Vector3& t = map.texel(x, y);
					sum[0] += t.x * w;
					sum[1] += t.y * w;
					sum[2] += t.z * w;
				}
				weights += w * map.width;
			}
			if (weights > 0.0)
				map.average = { static_cast<float>(sum[0] / weights), static_cast<float>(sum[1] / weights), static_cast<float>(sum[2] / weights) };
		}

		// A texel as the tracer can use it: finite, not negative, and short of
		// what would overflow once scaled.
		float sane(float c) {
			if (!(c > 0.0f)) return 0.0f; // NaN and negatives too
			return std::min(c, 1e9f);
		}

	} // namespace

	Vector2 EnvironmentMap::uv(const Vector3& dir, float rotation_degrees) {
		// (atan2(0, 0) is 0 in C++ but undefined in GLSL: the poles get azimuth 0 in both.)
		const float azimuth = (dir.x != 0.0f || dir.z != 0.0f) ? std::atan2(dir.x, -dir.z) : 0.0f;
		const float polar = std::acos(std::clamp(dir.y, -1.0f, 1.0f));
		return { 0.5f + azimuth * (0.5f / PI) + rotation_degrees / 360.0f, polar / PI };
	}

	Vector3 EnvironmentMap::direction(float u, float v, float rotation_degrees) {
		const float azimuth = (u - 0.5f - rotation_degrees / 360.0f) * 2.0f * PI;
		const float polar = v * PI;
		const float s = std::sin(polar);
		return { s * std::sin(azimuth), std::cos(polar), -s * std::cos(azimuth) };
	}

	Vector3 EnvironmentMap::radiance(const Vector3& dir, float rotation_degrees) const {
		if (width < 1 || height < 1) return {};
		// Texel centres at half-integers, as a GPU sampler places them: the four
		// around the point, wrapping across and clamped at the top and bottom rows.
		const Vector2 st = uv(dir, rotation_degrees);
		const float x = st.x * static_cast<float>(width) - 0.5f;
		const float y = st.y * static_cast<float>(height) - 0.5f;
		const float fx0 = std::floor(x), fy0 = std::floor(y);
		const float fx = x - fx0, fy = y - fy0;
		const long long ix = static_cast<long long>(fx0);
		const int x0 = static_cast<int>(((ix % width) + width) % width);
		const int x1 = (x0 + 1) % width;
		const int y0 = std::clamp(static_cast<int>(fy0), 0, height - 1);
		const int y1 = std::clamp(static_cast<int>(fy0) + 1, 0, height - 1);
		const Vector3& a = texel(x0, y0);
		const Vector3& b = texel(x1, y0);
		const Vector3& c = texel(x0, y1);
		const Vector3& d = texel(x1, y1);
		const auto mix = [](float p, float q, float t) { return p + (q - p) * t; };
		return {
			mix(mix(a.x, b.x, fx), mix(c.x, d.x, fx), fy),
			mix(mix(a.y, b.y, fx), mix(c.y, d.y, fx), fy),
			mix(mix(a.z, b.z, fx), mix(c.z, d.z, fx), fy)
		};
	}

	std::shared_ptr<EnvironmentMap> make_environment_map(int width, int height, std::vector<Vector3> texels) {
		auto map = std::make_shared<EnvironmentMap>();
		if (width < 1 || height < 1 || texels.size() != static_cast<size_t>(width) * height) return map;
		map->width = width;
		map->height = height;
		map->texels = std::move(texels);
		for (Vector3& t : map->texels) t = { sane(t.x), sane(t.y), sane(t.z) };
		finish(*map);
		return map;
	}

	unsigned int create_environment_texture(const EnvironmentMap& map) {
		if (map.width < 1 || map.height < 1) return 0;
		const unsigned int id = rlLoadTexture(map.texels.data(), map.width, map.height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32, 1);
		if (id == 0) return 0;
		// (Without mipmaps the minifying filter must be one that needs none.)
		rlTextureParameters(id, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters(id, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters(id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_REPEAT);
		rlTextureParameters(id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
		return id;
	}

	std::shared_ptr<const EnvironmentMap> load_environment_map(const std::string& path) {
		// One per path while something holds it: the tracer and the raster views share it.
		static std::unordered_map<std::string, std::weak_ptr<const EnvironmentMap>> s_Loaded;
		if (const auto it = s_Loaded.find(path); it != s_Loaded.end())
			if (auto map = it->second.lock()) return map;

		// Read through the file system (vfs paths, and any characters in the
		// folder's name), then decoded by raylib's stb_image.
		const std::filesystem::path physical = raytrail::fs::resolve_if_virtual(path);
		std::ifstream in(physical, std::ios::binary);
		if (!in) {
			raytrail::logger::error("The sky's map can't be opened: " + path);
			return nullptr;
		}
		const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		Image image = bytes.empty() ? Image{} : LoadImageFromMemory(".hdr", bytes.data(), static_cast<int>(bytes.size()));
		const int channels = image.format == PIXELFORMAT_UNCOMPRESSED_R32G32B32 ? 3
			: image.format == PIXELFORMAT_UNCOMPRESSED_R32G32B32A32 ? 4
			: image.format == PIXELFORMAT_UNCOMPRESSED_R32 ? 1 : 0;
		if (!image.data || channels == 0 || image.width < 1 || image.height < 1) {
			UnloadImage(image);
			raytrail::logger::error("The sky's map isn't a Radiance .hdr image it can read: " + path);
			return nullptr;
		}
		if (image.width > kMaxWidth) {
			raytrail::logger::error("The sky's map is " + std::to_string(image.width) + " pixels wide, more than the " +
				std::to_string(kMaxWidth) + " it takes: " + path);
			UnloadImage(image);
			return nullptr;
		}

		std::vector<Vector3> texels(static_cast<size_t>(image.width) * image.height);
		const float* f = static_cast<const float*>(image.data);
		for (size_t i = 0; i < texels.size(); ++i) {
			const float* p = f + i * channels;
			texels[i] = channels == 1 ? Vector3{ p[0], p[0], p[0] } : Vector3{ p[0], p[1], p[2] };
		}
		const int width = image.width, height = image.height;
		UnloadImage(image);

		std::shared_ptr<EnvironmentMap> map = make_environment_map(width, height, std::move(texels));
		map->path = path;
		s_Loaded[path] = map;
		raytrail::logger::info("The sky's map: " + path + " (" + std::to_string(width) + "x" + std::to_string(height) + ")");
		return map;
	}

} // namespace raytrail::render
