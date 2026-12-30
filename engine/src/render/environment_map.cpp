#include "raytrail/render/environment_map.hpp"

#include "raytrail/core/file_system.hpp"
#include "raytrail/core/logger.hpp"
#include "raytrail/render/raytracing_math.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace raytrail::render {

	namespace {

		// Wider or taller than this is refused: an 8K map would take gigabytes, on
		// the CPU and again on the GPU, for a sky no view resolves. And the GPU
		// reads an alias (a texel's index) from a 32-bit float, exact up to 2^24.
		constexpr int kMaxSize = 4096;

		// Vose's alias table for drawing texel i with chance weights[i] / total.
		// Each texel's share, scaled so that they average 1, is split between
		// itself (its chance to keep) and one texel with more than its share
		// (its alias), until every texel's column holds exactly 1.
		void build_alias(EnvironmentMap& map, const std::vector<double>& weights, double total) {
			const size_t n = weights.size();
			map.alias_keep.assign(n, 1.0f);
			map.alias.resize(n);
			map.texel_chance.resize(n);
			std::vector<double> scaled(n);
			std::vector<uint32_t> small, large;
			small.reserve(n);
			large.reserve(n);
			for (size_t i = 0; i < n; ++i) {
				map.texel_chance[i] = static_cast<float>(weights[i] / total);
				map.alias[i] = static_cast<uint32_t>(i);
				scaled[i] = weights[i] * static_cast<double>(n) / total;
				(scaled[i] < 1.0 ? small : large).push_back(static_cast<uint32_t>(i));
			}
			while (!small.empty() && !large.empty()) {
				const uint32_t lo = small.back();
				small.pop_back();
				const uint32_t hi = large.back();
				large.pop_back();
				map.alias_keep[lo] = static_cast<float>(scaled[lo]);
				map.alias[lo] = hi;
				scaled[hi] = (scaled[hi] + scaled[lo]) - 1.0;
				(scaled[hi] < 1.0 ? small : large).push_back(hi);
			}
			// What rounding leaves over keeps itself.
			for (const uint32_t i : large) map.alias_keep[i] = 1.0f;
			for (const uint32_t i : small) map.alias_keep[i] = 1.0f;
		}

		// Fills in what a map's texels give: its average over the sphere, and
		// its importance sampling.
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

			// Each texel's weight: its luminance times the solid angle it covers, by
			// sin(polar) at its centre.
			const int w = map.width, h = map.height;
			std::vector<double> chance(map.texels.size());
			double total = 0.0;
			for (int y = 0; y < h; ++y) {
				const double s = std::sin((y + 0.5) * PI / h);
				for (int x = 0; x < w; ++x) {
					const double weight = raytrail::raytracing::luminance(map.texel(x, y)) * s;
					chance[static_cast<size_t>(y) * w + x] = weight;
					total += weight;
				}
			}
			map.alias_keep.clear();
			map.alias.clear();
			map.texel_chance.clear();
			if (total > 0.0 && std::isfinite(total)) build_alias(map, chance, total);
		}

		// An offset along one axis from a texel's centre, in texels, from -1 to 1,
		// drawn from the tent its bilinear lookup spreads the texel's light over
		// (the inverse of the tent's cumulative distribution, from one uniform r).
		float tent(float r) {
			return r < 0.5f ? std::sqrt(2.0f * r) - 1.0f : 1.0f - std::sqrt(2.0f * (1.0f - r));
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

	int EnvironmentMap::texel_index(const Vector3& dir, float rotation_degrees) const {
		const Vector2 st = uv(dir, rotation_degrees);
		const int x = std::clamp(static_cast<int>((st.x - std::floor(st.x)) * static_cast<float>(width)), 0, width - 1);
		const int y = std::clamp(static_cast<int>(st.y * static_cast<float>(height)), 0, height - 1);
		return y * width + x;
	}

	float EnvironmentMap::chance_at(float u, float v) const {
		if (texel_chance.empty()) return 0.0f;
		// As radiance() blends the texels (the same four, the same weights).
		const float x = u * static_cast<float>(width) - 0.5f;
		const float y = v * static_cast<float>(height) - 0.5f;
		const float fx0 = std::floor(x), fy0 = std::floor(y);
		const float fx = x - fx0, fy = y - fy0;
		const long long ix = static_cast<long long>(fx0);
		const int x0 = static_cast<int>(((ix % width) + width) % width);
		const int x1 = (x0 + 1) % width;
		const int y0 = std::clamp(static_cast<int>(fy0), 0, height - 1);
		const int y1 = std::clamp(static_cast<int>(fy0) + 1, 0, height - 1);
		const auto at = [&](int tx, int ty) { return texel_chance[static_cast<size_t>(ty) * width + tx]; };
		const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * fx;
		const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * fx;
		return top + (bottom - top) * fy;
	}

	bool EnvironmentMap::sample(const raytrail::raytracing::RandomBits& bits, float rotation_degrees, Vector3& dir, float& pdf) const {
		if (!can_sample()) return false;
		// The texel, as raytracer.comp's sample_env draws it: the first number picks
		// one, the second keeps it or takes its alias, and what is left of each is as
		// random.
		const uint32_t n = static_cast<uint32_t>(alias.size());
		const uint64_t picked = static_cast<uint64_t>(bits.x) * n;
		uint32_t i = static_cast<uint32_t>(picked >> 32);
		Vector2 r = raytrail::raytracing::RandomBits{ static_cast<uint32_t>(picked), bits.y }.unit();
		const float keep = alias_keep[i];
		if (r.y < keep) {
			r.y /= keep;
		} else {
			r.y = std::min((r.y - keep) / (1.0f - keep), 1.0f);
			i = alias[i];
		}
		// A point under its tent: its centre, moved along each axis by an offset
		// drawn from the tent (wrapping across; folded back at a pole, where the
		// lookup clamps, so the density there is the clamped blend too).
		const float u = (static_cast<float>(i % width) + 0.5f + tent(r.x)) / static_cast<float>(width);
		float v = (static_cast<float>(i / width) + 0.5f + tent(r.y)) / static_cast<float>(height);
		if (v < 0.0f) v = -v;
		else if (v > 1.0f) v = 2.0f - v;
		const float s = std::sin(v * PI);
		pdf = s > 0.0f ? chance_at(u, v) * static_cast<float>(n) / (2.0f * PI * PI * s) : 0.0f;
		dir = direction(u, v, rotation_degrees);
		return pdf > 0.0f;
	}

	float EnvironmentMap::pdf(const Vector3& dir, float rotation_degrees) const {
		if (!can_sample()) return 0.0f;
		const float s = std::sqrt(std::max(0.0f, 1.0f - dir.y * dir.y)); // sin(polar)
		if (!(s > 1e-7f)) return 0.0f; // straight up or down: no area to draw it from
		const Vector2 st = uv(dir, rotation_degrees);
		return chance_at(st.x, st.y) * static_cast<float>(alias.size()) / (2.0f * PI * PI * s);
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

	unsigned int create_environment_sampling_texture(const EnvironmentMap& map) {
		if (!map.can_sample()) return 0;
		std::vector<float> texels(map.alias.size() * 4);
		for (size_t i = 0; i < map.alias.size(); ++i) {
			texels[i * 4 + 0] = map.alias_keep[i];
			texels[i * 4 + 1] = static_cast<float>(map.alias[i]);
			texels[i * 4 + 2] = map.texel_chance[i];
			texels[i * 4 + 3] = 0.0f;
		}
		const unsigned int id = rlLoadTexture(texels.data(), map.width, map.height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
		if (id == 0) return 0;
		rlTextureParameters(id, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
		rlTextureParameters(id, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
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
		if (image.width > kMaxSize || image.height > kMaxSize) {
			raytrail::logger::error("The sky's map is " + std::to_string(image.width) + "x" + std::to_string(image.height) +
				", more than the " + std::to_string(kMaxSize) + " a side it takes: " + path);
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
