// Headless tests for the noise filter (raytrail/render/noise_filter.hpp), by its version on the
// CPU, over small pictures made up here: a function says which surface is at each place of
// them and how much light it gets, so what each pixel converges to is known. Their samples
// have a path tracer's luck: each lands somewhere in its pixel and finds the light one time in
// five, five times as bright, or none.
//
// The filter has to take most of that noise off without changing how bright the picture is,
// with a single sample too: from a wall, a floor that runs away from the eye, a ball, and where
// every pixel shows two things. And get nearer to the truth with every sample more. It has to
// leave alone what isn't noise: a corner, a step in depth, two paints side by side, each by the
// guide that tells it; a texture; a shadow, by how much more its light differs than its noise
// explains; and a picture without noise, all of it. And a pixel that two surfaces share gets
// its part of each.
//
// How much each pixel counts for another, which the lesson on the filter draws, is right too:
// it makes the filtered picture out of the noisy one.
//
// Nothing breaks it: no pixels, one, none with a surface, no light, or a pixel whose light
// isn't a number, which spoils no other.
//
// Last, a tracer that hasn't started can't filter, and says so. No window here, no GPU: the GPU
// has its own copy of the filter, and raster_check compares the images it makes with these,
// and with the tracers' own.

#include <raytrail/render/noise_filter.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/systems/raytracer_system.hpp>

#include <raymath.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

using raytrail::render::filter_noise;
using raytrail::render::NoiseFilterOptions;
using raytrail::render::NoisyImage;
using raytrail::systems::RaytracerSystem;

namespace {

	int s_failures = 0;

	void check(bool ok, const std::string& what) {
		if (!ok) {
			std::printf("[noise_filter] FAILED: %s\n", what.c_str());
			s_failures++;
		}
	}

	constexpr int kWidth = 72, kHeight = 48;
	constexpr float kFound = 0.2f; // how often a sample finds the light

	// What there is at a place of the picture.
	struct Spot {
		bool surface = true; // false: the light is what the eye sees straight, as the sky's
		Vector3 normal{ 0.0f, 0.0f, 1.0f };
		float distance = 5.0f;
		Vector3 albedo{ 0.5f, 0.5f, 0.5f };
		Vector3 light{ 1.0f, 1.0f, 1.0f };
	};
	using Place = std::function<Spot(float x, float y)>;

	Vector3 color(const Vector4& v) { return { v.x, v.y, v.z }; }
	Vector3 seen_there(const Spot& s) { return s.surface ? s.light * s.albedo : s.light; }

	// Random numbers from 0 to 1, the same with every compiler.
	struct Random {
		std::mt19937 bits;
		explicit Random(uint32_t seed) : bits(seed) {}
		float operator()() { return static_cast<float>(bits() >> 8) * 0x1p-24f; }
	};

	// The picture's samples, and the guides'. `found`: how often one finds the light; 1, always:
	// without noise but where a pixel's samples land on different things.
	NoisyImage take(const Place& at, int samples, float found = kFound, int guides = 64, int width = kWidth, int height = kHeight) {
		NoisyImage image;
		image.width = width;
		image.height = height;
		image.samples = samples;
		image.guide_samples = guides;
		Random random(7);
		const auto add = [](Vector4& sum, const Vector3& v, float w) { sum = { sum.x + v.x, sum.y + v.y, sum.z + v.z, sum.w + w }; };
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				Vector4 light{}, own_albedo{}, own_seen{}, albedo{}, seen{}, faces{}, ground{};
				float squares = 0.0f;
				for (int k = 0; k < std::max(samples, guides); ++k) {
					const float u = random(), v = random();
					const Spot s = at(static_cast<float>(x) + u, static_cast<float>(y) + v);
					if (k < samples) {
						const float luck = !s.surface || found >= 1.0f ? 1.0f : random() < found ? 1.0f / found : 0.0f;
						const Vector3 c = seen_there(s) * luck;
						const float lum = raytrail::raytracing::luminance(c);
						add(light, c, lum * lum);
						if (s.surface) add(own_albedo, s.albedo, 1.0f);
						else add(own_seen, c, lum * lum);
					}
					if (k >= guides) continue;
					if (s.surface) {
						const float near_by = 1.0f / s.distance, lum = raytrail::raytracing::luminance(s.albedo);
						add(albedo, s.albedo, 1.0f);
						add(faces, s.normal, 1.0f);
						add(ground, s.albedo, near_by);
						seen.w += near_by * near_by;
						squares += lum * lum;
					} else {
						add(seen, s.light, 0.0f);
					}
				}
				image.light.push_back(light);
				image.own_albedo.push_back(own_albedo);
				image.own_seen.push_back(own_seen);
				image.albedo.push_back(albedo);
				image.seen.push_back(seen);
				image.faces.push_back(faces);
				image.ground.push_back(ground);
				image.ground_squares.push_back(squares);
			}
		}
		return image;
	}

	// What the picture converges to.
	std::vector<Vector3> truth(const Place& at, int width = kWidth, int height = kHeight) {
		std::vector<Vector3> all;
		constexpr int kGrid = 16;
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				Vector3 sum{};
				for (int i = 0; i < kGrid * kGrid; ++i)
					sum += seen_there(at(static_cast<float>(x) + (static_cast<float>(i % kGrid) + 0.5f) / kGrid, static_cast<float>(y) + (static_cast<float>(i / kGrid) + 0.5f) / kGrid));
				all.push_back(sum / static_cast<float>(kGrid * kGrid));
			}
		}
		return all;
	}
	std::vector<Vector3> mean(const NoisyImage& image) {
		std::vector<Vector3> all;
		for (const Vector4& sum : image.light) all.push_back(color(sum) / static_cast<float>(image.samples));
		return all;
	}

	using Where = std::function<bool(int x, int y)>;
	bool anywhere(int, int) { return true; }

	// How far a picture is from another there, as a part of how bright that one is.
	float off(const std::vector<Vector3>& picture, const std::vector<Vector3>& right, const Where& where = anywhere, int width = kWidth) {
		double sum = 0.0, all = 0.0;
		for (size_t i = 0; i < picture.size(); ++i) {
			if (!where(static_cast<int>(i) % width, static_cast<int>(i) / width)) continue;
			const Vector3 d = picture[i] - right[i];
			sum += Vector3DotProduct(d, d);
			all += Vector3DotProduct(right[i], right[i]);
		}
		return static_cast<float>(std::sqrt(sum / all));
	}
	float brightness(const std::vector<Vector3>& picture) {
		double sum = 0.0;
		for (const Vector3& c : picture) sum += raytrail::raytracing::luminance(c);
		return static_cast<float>(sum / static_cast<double>(picture.size()));
	}
	bool finite(const Vector3& c) { return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z); }

	// A wall in front of the eye, as brightly lit all over; the same with one side other than
	// the other; and a floor, one unit under the eye, that runs to the horizon on its top row.
	Spot wall(float, float) { return {}; }
	Place halves(const Spot& left, const Spot& right) {
		return [left, right](float x, float) { return x < kWidth / 2.0f ? left : right; };
	}
	Spot floor_away(float, float y) {
		Spot s;
		s.normal = { 0.0f, 1.0f, 0.0f };
		s.distance = 40.0f / (y + 0.5f);
		return s;
	}
	// A ball that fills it; and, in every pixel by turns, two surfaces, as a lens out of focus
	// mixes them, or a wall and the light behind it, as through a net that is closer on one side.
	Spot ball(float x, float y) {
		Spot s;
		const float dx = (x - 36.0f) / 48.0f, dy = (y - 24.0f) / 48.0f;
		s.normal = { dx, -dy, std::sqrt(1.0f - dx * dx - dy * dy) };
		s.distance = 3.0f - 2.0f * s.normal.z;
		return s;
	}
	float by_turns(float x, float y) { return x * 7.3f + y * 4.9f - std::floor(x * 7.3f + y * 4.9f); }
	Spot out_of_focus(float x, float y) {
		Spot s;
		if (by_turns(x, y) < 0.5f) return s;
		s.normal = { 1.0f, 0.0f, 0.0f };
		s.distance = 8.0f;
		s.albedo = { 0.9f, 0.7f, 0.3f };
		return s;
	}
	Spot through_a_net(float x, float y) {
		Spot s;
		s.surface = by_turns(x, y) < 0.05f + 0.9f * x / kWidth;
		if (!s.surface) s.light = { 1.0f, 1.5f, 2.0f };
		return s;
	}

	// All of it together: a sky, a floor with a ball's shadow, two walls that meet at a
	// corner, one of them painted, and that ball, its light fading round it.
	Spot room(float x, float y) {
		Spot s;
		const float dx = (x - 25.0f) / 11.0f, dy = (y - 26.0f) / 11.0f, r = dx * dx + dy * dy;
		if (r < 1.0f) {
			s.normal = { dx, -dy, std::sqrt(1.0f - r) };
			s.distance = 4.0f - 0.8f * s.normal.z;
			s.albedo = { 0.8f, 0.3f, 0.2f };
			const float facing = std::max(0.0f, 0.5f * s.normal.x + 0.7f * s.normal.y + 0.5f * s.normal.z);
			s.light = { 0.1f + 2.0f * facing, 0.12f + 1.9f * facing, 0.15f + 1.7f * facing };
		} else if (y > 32.0f) {
			s.normal = { 0.0f, 1.0f, 0.0f };
			s.distance = 80.0f / (y - 14.0f);
			s.albedo = { 0.6f, 0.6f, 0.55f };
			const float sx = (x - 40.0f) / 14.0f, sy = (y - 38.0f) / 3.0f;
			s.light = sx * sx + sy * sy < 1.0f ? Vector3{ 0.2f, 0.25f, 0.4f } : Vector3{ 1.6f, 1.5f, 1.3f };
		} else if (y > 6.0f) {
			const bool left = x < 48.0f;
			s.normal = left ? Vector3{ 0.6f, 0.0f, 0.8f } : Vector3{ -0.8f, 0.0f, 0.6f };
			s.distance = left ? 6.0f + (x - 48.0f) * -0.02f : 6.0f - (x - 48.0f) * 0.03f;
			const bool stripe = !left && static_cast<int>(x) % 4 < 2;
			s.albedo = stripe ? Vector3{ 0.2f, 0.4f, 0.7f } : Vector3{ 0.7f, 0.7f, 0.7f };
			s.light = left ? Vector3{ 0.9f, 0.9f, 1.0f } : Vector3{ 0.4f, 0.4f, 0.45f };
		} else {
			s.surface = false;
			s.light = { 0.5f, 0.7f, 1.0f };
		}
		return s;
	}

	// --------------------------------------------------------------------------------------

	void test_smooths() {
		// (`at_most`: of the noise, how much is left. `guides`: what is left with any number of
		// samples, by the luck of the guides, where they see two things in a pixel.)
		const struct { const char* name; Place at; float at_most, guides; } places[] = {
			{ "a wall", wall, 0.1f, 0.0f }, { "a floor that runs away", floor_away, 0.1f, 0.0f }, { "a ball", ball, 0.115f, 0.0f },
			{ "two surfaces out of focus", out_of_focus, 0.15f, 0.05f }, { "a wall through a net", through_a_net, 0.15f, 0.08f } };
		for (const auto& place : places) {
			const std::vector<Vector3> right = truth(place.at);
			for (const int samples : { 1, 2, 4, 16, 64 }) {
				const NoisyImage image = take(place.at, samples);
				const std::vector<Vector3> noisy = mean(image), filtered = filter_noise(image);
				const float before = off(noisy, right), after = off(filtered, right), by = brightness(filtered) / brightness(noisy) - 1.0f;
				std::printf("[noise_filter] %s, %d samples: off by %.3f, filtered by %.3f; %+.2f%% brighter\n", place.name, samples, before, after, 100.0f * by);
				const std::string which = std::string(place.name) + " after " + std::to_string(samples) + " samples";
				check(after < std::max(place.at_most * before, place.guides), which + " has most of its noise taken off");
				check(std::abs(by) < 0.02f, which + " is as bright filtered");
			}
		}
	}

	void test_nearer_with_more() {
		const std::vector<Vector3> right = truth(room);
		float last = 1e9f;
		for (const int samples : { 1, 4, 16, 64, 256 }) {
			const NoisyImage image = take(room, samples);
			const float before = off(mean(image), right), after = off(filter_noise(image), right);
			std::printf("[noise_filter] the room, %d samples: off by %.3f, filtered by %.3f\n", samples, before, after);
			check(after < 0.4f * before, "the room is nearer to the truth filtered, after " + std::to_string(samples) + " samples");
			check(after < last, "and nearer than with fewer");
			last = after;
		}
		check(last < 0.04f, "and it gets there");
	}

	// Two surfaces side by side, one as bright again as the other, which is no more than the
	// noise of a few samples explains: only the guide that tells them apart keeps the light of
	// one off the other.
	void test_each_guide() {
		const auto lit = [](float light) {
			Spot s;
			s.light = { light, light, light };
			return s;
		};
		Spot turned = lit(1.0f), bent = lit(1.0f), further = lit(1.0f), just_further = lit(1.0f), painted = lit(1.0f);
		turned.normal = { 1.0f, 0.0f, 0.0f };
		bent.normal = { std::sin(25.0f * DEG2RAD), 0.0f, std::cos(25.0f * DEG2RAD) };
		further.distance = 6.0f;
		just_further.distance = 5.3f;
		painted.albedo = { 0.9f, 0.4f, 0.2f };
		const struct { const char* name; Spot other; bool NoiseFilterOptions::* guide; } edges[] = {
			{ "a corner", turned, &NoiseFilterOptions::normals },
			{ "a slight bend", bent, &NoiseFilterOptions::normals },
			{ "a step in depth", further, &NoiseFilterOptions::distance },
			{ "a small step", just_further, &NoiseFilterOptions::distance },
			{ "another paint", painted, &NoiseFilterOptions::albedo },
		};
		const Where by_the_edge = [](int x, int) { return std::abs(x + 0.5f - kWidth / 2.0f) < 5.0f; };
		for (const auto& edge : edges) {
			const Place at = halves(lit(0.5f), edge.other);
			const std::vector<Vector3> right = truth(at);
			const NoisyImage image = take(at, 4);
			NoiseFilterOptions without;
			without.*edge.guide = false;
			const float before = off(mean(image), right, by_the_edge), with = off(filter_noise(image), right, by_the_edge), blind = off(filter_noise(image, without), right, by_the_edge);
			std::printf("[noise_filter] %s, by its edge: off by %.3f, filtered by %.3f, and by %.3f without that guide\n", edge.name, before, with, blind);
			check(with < 0.065f * before, std::string(edge.name) + " stays, and the noise by it goes");
			check(blind > 1.5f * with, std::string(edge.name) + " blurs without the guide that tells it");
		}
	}

	void test_texture() {
		// Dark and light tiles, and light that fades from one side to the other.
		const Place tiles = [](float x, float y) {
			Spot s;
			const float t = (static_cast<int>(x / 3.0f) + static_cast<int>(y / 3.0f)) % 2 == 0 ? 0.25f : 0.75f, light = 0.6f + x / kWidth;
			s.albedo = { t, t, 0.8f * t };
			s.light = { light, light, light };
			return s;
		};
		const std::vector<Vector3> right = truth(tiles);
		const NoisyImage image = take(tiles, 4);
		const float before = off(mean(image), right), after = off(filter_noise(image), right);
		std::printf("[noise_filter] tiles: off by %.3f, filtered by %.3f\n", before, after);
		check(after < 0.15f * before, "a texture stays sharp");
	}

	void test_shadow() {
		Spot lit, shaded;
		shaded.light = { 0.2f, 0.2f, 0.2f };
		const Place at = halves(lit, shaded);
		const std::vector<Vector3> right = truth(at);
		const Where by_the_edge = [](int x, int) { return std::abs(x + 0.5f - kWidth / 2.0f) < 4.0f; };
		NoiseFilterOptions blind;
		blind.light = false;
		const NoisyImage image = take(at, 64);
		const float before = off(mean(image), right, by_the_edge), with = off(filter_noise(image), right, by_the_edge), without = off(filter_noise(image, blind), right, by_the_edge);
		std::printf("[noise_filter] a shadow's edge, 64 samples: off by %.3f, filtered by %.3f, and by %.3f if the light says nothing\n", before, with, without);
		check(with < 0.3f * before, "a shadow keeps its edge");
		check(without > 5.0f * with, "and it's the light that tells it");
	}

	void test_no_noise() {
		// Every sample finds the light, which is another at each pixel.
		std::vector<Vector3> lights;
		Random random(3);
		for (int i = 0; i < kWidth * kHeight; ++i) {
			const float r = random(), g = random(), b = random();
			lights.push_back({ 0.5f + r, 0.5f + g, 0.5f + b });
		}
		const Place detail = [&lights](float x, float y) {
			Spot s;
			s.light = lights[static_cast<size_t>(std::min(static_cast<int>(y), kHeight - 1)) * kWidth + static_cast<size_t>(std::min(static_cast<int>(x), kWidth - 1))];
			return s;
		};
		for (const int samples : { 4, 256 }) {
			const NoisyImage image = take(detail, samples, 1.0f);
			const float by = off(filter_noise(image), mean(image));
			check(by < 1e-3f, "a picture without noise comes out as it was, after " + std::to_string(samples) + " samples: off by " + std::to_string(by));
		}
		// Where the eye sees no surface nothing is filtered: that is the image's own.
		const NoisyImage image = take(room, 4);
		const std::vector<Vector3> noisy = mean(image), filtered = filter_noise(image);
		bool sky = true;
		for (int i = 0; i < 6 * kWidth; ++i) sky = sky && Vector3Equals(noisy[i], filtered[i]) != 0;
		check(sky, "the sky stays as it was");
	}

	void test_contours() {
		// A bright wall over a dark one further away, along a line that crosses the pixels.
		const Place at = [](float x, float y) {
			Spot s;
			if (y > 12.3f + 0.31f * x) {
				s.distance = 9.0f;
				s.albedo = { 0.2f, 0.25f, 0.3f };
				s.light = { 0.3f, 0.3f, 0.3f };
			} else {
				s.albedo = { 0.8f, 0.8f, 0.8f };
				s.light = { 1.5f, 1.5f, 1.5f };
			}
			return s;
		};
		const Where on_it = [](int x, int y) { return static_cast<float>(y + 1) > 12.3f + 0.31f * static_cast<float>(x) && static_cast<float>(y) < 12.3f + 0.31f * static_cast<float>(x + 1); };
		const std::vector<Vector3> right = truth(at);
		const struct { int samples; float at_most; } takes[] = { { 1, 0.15f }, { 4, 0.16f }, { 16, 0.26f }, { 256, 0.55f } };
		for (const auto& [samples, at_most] : takes) {
			const NoisyImage image = take(at, samples);
			const float before = off(mean(image), right, on_it), after = off(filter_noise(image), right, on_it);
			std::printf("[noise_filter] a contour, %d samples: off by %.3f, filtered by %.3f\n", samples, before, after);
			check(after < at_most * before, "the pixels two surfaces share get their part of each, after " + std::to_string(samples) + " samples");
		}
	}

	void test_fireflies() {
		// One pixel whose light a single sample found where hardly any would.
		NoisyImage image = take(wall, 4);
		const size_t there = kWidth * (kHeight / 2) + kWidth / 2;
		image.light[there] = { 2000.0f, 2000.0f, 2000.0f, 4.0e6f };
		const std::vector<Vector3> filtered = filter_noise(image);
		float most = 0.0f;
		for (const Vector3& c : filtered) most = std::max(most, c.x);
		check(most < 0.65f, "a firefly leaves no blotch, where all is 0.5: " + std::to_string(most));
	}

	void test_looks() {
		// From a filtered pixel back through the passes, by how much each looked at counted.
		constexpr int kPasses = 4;
		constexpr size_t kAll = static_cast<size_t>(kWidth) * kHeight;
		const NoisyImage image = take(floor_away, 4);
		std::vector<float> looks;
		const std::vector<Vector3> filtered = filter_noise(image, {}, &looks), noisy = mean(image);
		check(looks.size() == kPasses * kAll * 25, "every pixel's 25 looks, pass by pass");
		if (looks.size() != kPasses * kAll * 25) return;
		for (const auto& [x, y] : { std::pair(36, 24), std::pair(4, 41), std::pair(66, 12) }) {
			const size_t there = static_cast<size_t>(y) * kWidth + x;
			std::vector<float> counts(kAll, 0.0f);
			counts[there] = 1.0f;
			for (int pass = kPasses - 1; pass >= 0; --pass) {
				std::vector<float> before(kAll, 0.0f);
				for (size_t i = 0; i < kAll; ++i)
					for (int look = 0; look < 25 && counts[i] > 0.0f; ++look) {
						const int px = static_cast<int>(i % kWidth) + (look % 5 - 2) * (1 << pass), py = static_cast<int>(i / kWidth) + (look / 5 - 2) * (1 << pass);
						const float part = looks[(pass * kAll + i) * 25 + look];
						if (px >= 0 && py >= 0 && px < kWidth && py < kHeight) before[static_cast<size_t>(py) * kWidth + px] += counts[i] * part;
						else check(part == 0.0f, "no look past the picture's edge counts");
					}
				counts = std::move(before);
			}
			Vector3 made{};
			float all = 0.0f;
			int many = 0;
			for (size_t i = 0; i < kAll; ++i) {
				made += noisy[i] * counts[i];
				all += counts[i];
				many += counts[i] > 1e-6f;
			}
			std::printf("[noise_filter] %d, %d: %d pixels count, for %.4f; they make %.4f, and the filter %.4f\n", x, y, many, all, made.x, filtered[there].x);
			check(std::abs(all - 1.0f) < 1e-3f && std::abs(made.x - filtered[there].x) < 1e-3f, "the pixels that count for one make its filtered light");
			check(many > 500, "and they are hundreds");
		}
	}

	void test_nothing_breaks() {
		check(filter_noise({}).empty(), "no picture, none back");
		const NoisyImage one = take(wall, 2, 1.0f, 64, 1, 1);
		const std::vector<Vector3> alone = filter_noise(one);
		check(alone.size() == 1 && std::abs(alone[0].x - 0.5f) < 1e-3f, "a pixel alone stays as it was");
		const Place sky = [](float x, float) {
			Spot s;
			s.surface = false;
			s.light = { x, 1.0f, 2.0f };
			return s;
		};
		const NoisyImage open = take(sky, 4);
		check(off(filter_noise(open), mean(open)) == 0.0f, "a picture with no surface stays as it was");
		const Place dark = [](float, float) {
			Spot s;
			s.light = {};
			return s;
		};
		bool black = true;
		for (const Vector3& c : filter_noise(take(dark, 4))) black = black && Vector3Equals(c, {}) != 0;
		check(black, "without light there is none after either");

		NoisyImage broken = take(room, 4);
		const size_t nan = kWidth * 20 + 10, inf = kWidth * 40 + 60;
		broken.light[nan].x = std::numeric_limits<float>::quiet_NaN();
		broken.light[inf] = { std::numeric_limits<float>::infinity(), 1.0f, 1.0f, std::numeric_limits<float>::infinity() };
		const std::vector<Vector3> filtered = filter_noise(broken);
		bool rest = true;
		for (size_t i = 0; i < filtered.size(); ++i) rest = rest && (i == nan || i == inf || finite(filtered[i]));
		check(rest, "a pixel whose light isn't a number spoils no other");
	}

	void test_before_it_starts() {
		RaytracerSystem tracer;
		check(!tracer.filtering(), "a tracer doesn't filter unless it's asked to");
		tracer.noise_filter = true;
		check(!tracer.can_filter() && !tracer.filtering(), "and before it starts it can't, and says so");
		check(tracer.noisy_image().light.empty(), "so it has nothing to filter");
	}

} // namespace

int main() {
	test_smooths();
	test_nearer_with_more();
	test_each_guide();
	test_texture();
	test_shadow();
	test_no_noise();
	test_contours();
	test_fireflies();
	test_looks();
	test_nothing_breaks();
	test_before_it_starts();
	if (s_failures == 0) std::printf("[noise_filter] all passed\n");
	return s_failures == 0 ? 0 : 1;
}
