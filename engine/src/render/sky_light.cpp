#include "raytrail/render/sky_light.hpp"

#include "raytrail/render/environment_map.hpp"
#include "raytrail/render/raytracing_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace raytrail::render {

	namespace {

		constexpr double kPi = 3.14159265358979323846;

		// The real spherical harmonics of bands 0 to 2 at a unit direction, in
		// the order lighting.fs's sky_irradiance reads them.
		void basis(double x, double y, double z, double out[9]) {
			out[0] = 0.282095;
			out[1] = 0.488603 * y;
			out[2] = 0.488603 * z;
			out[3] = 0.488603 * x;
			out[4] = 1.092548 * x * y;
			out[5] = 1.092548 * y * z;
			out[6] = 0.315392 * (3.0 * z * z - 1.0);
			out[7] = 1.092548 * x * z;
			out[8] = 0.546274 * (x * x - y * y);
		}

		// How much of each band the cosine lobe keeps, over pi: pi, 2 pi / 3 and
		// pi / 4 (Ramamoorthi & Hanrahan's A0, A1, A2).
		constexpr double kBand[9] = { 1.0, 2.0 / 3.0, 2.0 / 3.0, 2.0 / 3.0, 0.25, 0.25, 0.25, 0.25, 0.25 };

		// A radiance's projection on the nine harmonics, per channel.
		struct Projection {
			double c[9][3] = {};
		};

		SkyIrradiance irradiance_of(const Projection& p) {
			SkyIrradiance s;
			for (int i = 0; i < 9; ++i) {
				s.coefficients[i] = { static_cast<float>(p.c[i][0] * kBand[i]),
					static_cast<float>(p.c[i][1] * kBand[i]), static_cast<float>(p.c[i][2] * kBand[i]) };
			}
			return s;
		}

		// Turns a direction about the vertical by `radians` of azimuth, measured
		// as the maps measure it: from -z toward +x.
		Vector3 turn_azimuth(const Vector3& d, double radians) {
			const double c = std::cos(radians), s = std::sin(radians);
			return { static_cast<float>(d.x * c - d.z * s), d.y, static_cast<float>(d.z * c + d.x * s) };
		}

	} // namespace

	Vector3 SkyIrradiance::at(const Vector3& n) const {
		double b[9];
		basis(n.x, n.y, n.z, b);
		double e[3] = { 0.0, 0.0, 0.0 };
		for (int i = 0; i < 9; ++i) {
			e[0] += coefficients[i].x * b[i];
			e[1] += coefficients[i].y * b[i];
			e[2] += coefficients[i].z * b[i];
		}
		return { static_cast<float>(std::max(0.0, e[0])), static_cast<float>(std::max(0.0, e[1])),
			static_cast<float>(std::max(0.0, e[2])) };
	}

	SkyIrradiance SkyIrradiance::scaled(float k) const {
		SkyIrradiance s;
		for (int i = 0; i < 9; ++i)
			s.coefficients[i] = { coefficients[i].x * k, coefficients[i].y * k, coefficients[i].z * k };
		return s;
	}

	MapLight map_light(const EnvironmentMap& map) {
		MapLight out;
		const int w = map.width, h = map.height;
		if (w < 1 || h < 1 || map.texels.size() != static_cast<size_t>(w) * h) return out;

		// Each texel's direction (its centre's, as EnvironmentMap::direction
		// gives it unturned) and the solid angle it covers, by rows and columns:
		// (2 pi / W) (pi / H) sin(polar).
		std::vector<double> row_sin(h), row_cos(h), row_area(h), col_sin(w), col_cos(w);
		for (int y = 0; y < h; ++y) {
			const double polar = (y + 0.5) * kPi / h;
			row_sin[y] = std::sin(polar);
			row_cos[y] = std::cos(polar);
			row_area[y] = (2.0 * kPi / w) * (kPi / h) * row_sin[y];
		}
		for (int x = 0; x < w; ++x) {
			const double azimuth = ((x + 0.5) / w - 0.5) * 2.0 * kPi;
			col_sin[x] = std::sin(azimuth);
			col_cos[x] = std::cos(azimuth);
		}
		auto dir_x = [&](int x, int y) { return row_sin[y] * col_sin[x]; };
		auto dir_z = [&](int x, int y) { return -row_sin[y] * col_cos[x]; };

		// ---- The sun ----
		// Every texel's luminance, the map's light (luminance times solid angle),
		// the brightest texel, and the sky's level: the median above the horizon.
		std::vector<float> lum(map.texels.size());
		std::vector<float> above;
		above.reserve(map.texels.size() / 2);
		size_t peak = 0;
		double light = 0.0;
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				const size_t i = static_cast<size_t>(y) * w + x;
				const float l = std::max(0.0f, raytrail::raytracing::luminance(map.texels[i]));
				lum[i] = l;
				light += l * row_area[y];
				if (l > lum[peak]) peak = i;
				if (row_cos[y] > 0.0) above.push_back(l);
			}
		}
		double level = 0.0;
		if (!above.empty()) {
			std::nth_element(above.begin(), above.begin() + above.size() / 2, above.end());
			level = above[above.size() / 2];
		}
		const double threshold = std::max(100.0 * level, 1e-3 * lum[peak]);

		// From the brightest texel, its neighbours (wrapping across, not past the
		// poles) while they are brighter than that, within 10 degrees of it.
		std::vector<uint8_t> in_sun(map.texels.size(), 0);
		if (light > 0.0 && lum[peak] > threshold) {
			const int px = static_cast<int>(peak % w), py = static_cast<int>(peak / w);
			const double peak_dir[3] = { dir_x(px, py), row_cos[py], dir_z(px, py) };
			const double reach = std::cos(10.0 * kPi / 180.0);
			std::vector<size_t> todo{ peak };
			in_sun[peak] = 1;
			double sun_light = 0.0, weighted[3] = { 0.0, 0.0, 0.0 }, irradiance[3] = { 0.0, 0.0, 0.0 }, area = 0.0;
			int count = 0;
			while (!todo.empty()) {
				const size_t i = todo.back();
				todo.pop_back();
				const int x = static_cast<int>(i % w), y = static_cast<int>(i / w);
				const double a = row_area[y];
				const double d[3] = { dir_x(x, y), row_cos[y], dir_z(x, y) };
				sun_light += lum[i] * a;
				for (int k = 0; k < 3; ++k) weighted[k] += lum[i] * a * d[k];
				irradiance[0] += map.texels[i].x * a;
				irradiance[1] += map.texels[i].y * a;
				irradiance[2] += map.texels[i].z * a;
				area += a;
				++count;
				for (int dy = -1; dy <= 1; ++dy) {
					const int ny = y + dy;
					if (ny < 0 || ny >= h) continue;
					for (int dx = -1; dx <= 1; ++dx) {
						if (dx == 0 && dy == 0) continue;
						const int nx = (x + dx + w) % w;
						const size_t j = static_cast<size_t>(ny) * w + nx;
						if (in_sun[j] || lum[j] <= threshold) continue;
						const double c = dir_x(nx, ny) * peak_dir[0] + row_cos[ny] * peak_dir[1] + dir_z(nx, ny) * peak_dir[2];
						if (c < reach) continue;
						in_sun[j] = 1;
						todo.push_back(j);
					}
				}
			}
			const double len = std::sqrt(weighted[0] * weighted[0] + weighted[1] * weighted[1] + weighted[2] * weighted[2]);
			if (sun_light >= 0.1 * light && len > 0.0) {
				out.sun.found = true;
				out.sun.direction = { static_cast<float>(weighted[0] / len), static_cast<float>(weighted[1] / len),
					static_cast<float>(weighted[2] / len) };
				out.sun.irradiance = { static_cast<float>(irradiance[0]), static_cast<float>(irradiance[1]),
					static_cast<float>(irradiance[2]) };
				out.sun.solid_angle = static_cast<float>(area);
				out.sun.texels = count;
			} else {
				std::fill(in_sun.begin(), in_sun.end(), 0); // not a sun: all of it stays in the sky
			}
		}

		// ---- The harmonics, of every texel but the sun's ----
		Projection sky;
		double b[9];
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				const size_t i = static_cast<size_t>(y) * w + x;
				if (in_sun[i]) continue;
				const Vector3& t = map.texels[i];
				basis(dir_x(x, y), row_cos[y], dir_z(x, y), b);
				const double a = row_area[y];
				for (int k = 0; k < 9; ++k) {
					const double ba = b[k] * a;
					sky.c[k][0] += t.x * ba;
					sky.c[k][1] += t.y * ba;
					sky.c[k][2] += t.z * ba;
				}
			}
		}
		out.sky = irradiance_of(sky);
		return out;
	}

	SkyIrradiance gradient_irradiance(const Vector3& horizon, const Vector3& zenith, float intensity) {
		// Its radiance, (1 - t) horizon + t zenith with t = (y + 1) / 2, is the
		// mean of the two plus half their difference times y: the constant
		// projects on the first harmonic (its integral over the sphere being
		// 2 sqrt(pi)), the linear term on the y harmonic (0.488603 times the
		// integral of y squared, 4 pi / 3).
		const double mean_k = 0.5 * intensity, half_k = 0.5 * intensity;
		const double c0 = 2.0 * std::sqrt(kPi);
		const double c1 = 0.488603 * 4.0 * kPi / 3.0;
		Projection p;
		p.c[0][0] = mean_k * (horizon.x + zenith.x) * c0;
		p.c[0][1] = mean_k * (horizon.y + zenith.y) * c0;
		p.c[0][2] = mean_k * (horizon.z + zenith.z) * c0;
		p.c[1][0] = half_k * (zenith.x - horizon.x) * c1;
		p.c[1][1] = half_k * (zenith.y - horizon.y) * c1;
		p.c[1][2] = half_k * (zenith.z - horizon.z) * c1;
		return irradiance_of(p);
	}

	Vector3 to_map_frame(const Vector3& dir, float rotation_degrees) {
		// uv adds the rotation to the azimuth: the map's own frame sees the
		// direction that much further round.
		return turn_azimuth(dir, rotation_degrees * kPi / 180.0);
	}

	Vector3 from_map_frame(const Vector3& dir, float rotation_degrees) {
		return turn_azimuth(dir, -rotation_degrees * kPi / 180.0);
	}

} // namespace raytrail::render
