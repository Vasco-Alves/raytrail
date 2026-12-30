// Headless tests for a path's random numbers (raytrail/render/random.hpp), which a pixel's
// samples have spread evenly (Techniques::spread): a pair for each choice a path makes.
//
// First the numbers. The first 2, 4, 8... samples of a pixel, and each as many that follow,
// have theirs one to each cell of the unit square, whichever way it's cut into that many equal
// ones, each in a place of its own. Any sample's, by themselves, fall anywhere alike, or the
// image would come out another.
// And neither two choices of a path nor two pixels side by side have anything to do with each
// other: they'd show as a pattern in the image.
//
// Then the tracer, on a small scene with something of everything that is drawn at random: with
// as many samples a pixel is nearer to what it converges to, which is the same, and so is a
// point that the Path Inspector looks at. With the technique off, or on that side of the split
// screen, the samples are independent, but for the first, which is the same.
//
// No window, no GPU: raytracer.comp has its own copy of those functions, and raster_check
// compares the images it makes with these.

#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/render/path_record.hpp>
#include <raytrail/render/random.hpp>
#include <raytrail/render/raytracing_math.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

using namespace raytrail::components;
using raytrail::raytracing::RandomBits;
using raytrail::raytracing::RandomPairs;
using raytrail::systems::RaytracerSystem;

namespace {

	int s_failures = 0;

	void check(bool ok, const std::string& what) {
		if (!ok) {
			std::printf("[spread_samples] FAILED: %s\n", what.c_str());
			s_failures++;
		}
	}

	// The pair that a sample's path takes for its choice number `choice`.
	RandomBits draw(uint32_t seed, uint32_t sample, int choice) {
		RandomPairs random{ seed, sample };
		RandomBits bits = random.bits();
		for (int i = 0; i < choice; ++i) bits = random.bits();
		return bits;
	}

	// The seeds of pixels in a row, as the tracer makes them: their place xor a hash.
	uint32_t pixel_seed(uint32_t pixel) { return pixel ^ 0x8F1BBCDCu; }

	void test_fill_the_square() {
		// 2^m samples, and the square cut into 2^a columns and 2^(m - a) rows.
		bool all = true;
		for (uint32_t pixel = 0; pixel < 40 && all; ++pixel) {
			for (const int choice : { 0, 1, 6 }) {
				for (int m = 1; m <= 10; ++m) {
					const uint32_t n = 1u << m;
					for (const uint32_t from : { 0u, n, 5u * n }) {
						std::vector<RandomBits> points;
						for (uint32_t k = 0; k < n; ++k) points.push_back(draw(pixel_seed(pixel), from + k, choice));
						for (int a = 0; a <= m; ++a) {
							std::vector<int> cells(n);
							for (const RandomBits& p : points)
								++cells[(a > 0 ? p.x >> (32 - a) : 0u) << (m - a) | (a < m ? p.y >> (32 - m + a) : 0u)];
							all = all && std::all_of(cells.begin(), cells.end(), [](int c) { return c == 1; });
						}
					}
				}
			}
		}
		check(all, "2, 4, 8... samples in a row: one to each cell of the square, however it's cut");

		// And where each falls in its cell is its own: the mean of 64 is off by an eighth of what
		// it'd be if all of them fell in the same place of theirs.
		double squares = 0.0;
		for (uint32_t pixel = 0; pixel < 2000; ++pixel) {
			double x = -0.5, y = -0.5;
			for (uint32_t k = 0; k < 64; ++k) {
				const Vector2 p = draw(pixel_seed(pixel), k, 0).unit();
				x += p.x / 64.0;
				y += p.y / 64.0;
			}
			squares += (x * x + y * y) / 4000.0;
		}
		const double off = std::sqrt(squares * 12.0 * 64.0) * 64.0;
		std::printf("[spread_samples] the mean of 64 samples' numbers is off %.2f times as far as when each falls anywhere in its cell\n", off);
		check(off < 1.2, "each sample falls in a place of its own in its cell");
	}

	// How unevenly things fall in cells that are all alike, over how unevenly chance leaves them:
	// chi squared over its degrees of freedom, 1 give or take 0.09 for the 256 cells of these tests.
	double unevenness(const std::vector<int>& cells) {
		double total = 0.0, sum = 0.0;
		for (const int c : cells) total += c;
		const double expected = total / static_cast<double>(cells.size());
		for (const int c : cells) sum += (c - expected) * (c - expected) / expected;
		return sum / static_cast<double>(cells.size() - 1);
	}

	constexpr uint32_t kPixels = 1u << 17;

	void test_each_falls_anywhere() {
		double worst = 0.0;
		for (const uint32_t sample : { 0u, 1u, 6u, 63u, 1000u }) {
			for (const int choice : { 0, 1, 4 }) {
				std::vector<int> cells(256); // 16 x 16, of the unit square
				for (uint32_t pixel = 0; pixel < kPixels; ++pixel) {
					const RandomBits p = draw(pixel_seed(pixel), sample, choice);
					++cells[p.x >> 28 << 4 | p.y >> 28];
				}
				worst = std::max(worst, unevenness(cells));
			}
		}
		std::printf("[spread_samples] one sample's numbers over %u pixels: %.2f times as uneven as by chance, at most\n", kPixels, worst);
		check(worst < 1.4, "a sample's numbers, by themselves, fall anywhere alike");
	}

	void test_unrelated() {
		// Two pairs at once, 4 x 4 cells for each: two choices of the same path, and the same
		// choice of two pixels, side by side or one over the other.
		double worst[2]{};
		for (const uint32_t sample : { 0u, 1u, 6u, 63u, 1000u }) {
			for (const auto& [first, second, away] : { std::tuple{ 0, 1, 0u }, std::tuple{ 1, 2, 0u }, std::tuple{ 0, 4, 0u },
					std::tuple{ 0, 0, 1u }, std::tuple{ 2, 2, 1u }, std::tuple{ 0, 0, 1920u } }) {
				std::vector<int> cells(256);
				for (uint32_t pixel = 0; pixel < kPixels; ++pixel) {
					const RandomBits p = draw(pixel_seed(pixel), sample, first), q = draw(pixel_seed(pixel + away), sample, second);
					++cells[p.x >> 30 << 6 | p.y >> 30 << 4 | q.x >> 30 << 2 | q.y >> 30];
				}
				double& w = worst[away > 0 ? 1 : 0];
				w = std::max(w, unevenness(cells));
			}
		}
		std::printf("[spread_samples] two of a path's choices together, %.2f times as uneven as by chance, at most; two pixels' %.2f\n", worst[0], worst[1]);
		check(worst[0] < 1.4, "one choice of a path tells nothing of another");
		check(worst[1] < 1.4, "nor a pixel's numbers of its neighbour's");

		// And over a pixel's samples: how far two choices go together (the square of their
		// correlation), over how far independent ones do. Somewhat farther, as each two samples
		// in a row fall in opposite halves of every choice; the same points in the same order
		// for both would go 64 times as far, and draw lines in the image.
		constexpr uint32_t kSamples = 64;
		double sum = 0.0;
		for (uint32_t pixel = 0; pixel < 2000; ++pixel) {
			double a = 0.0, b = 0.0, aa = 0.0, bb = 0.0, ab = 0.0;
			for (uint32_t k = 0; k < kSamples; ++k) {
				const double u = draw(pixel_seed(pixel), k, 0).unit().x, v = draw(pixel_seed(pixel), k, 1).unit().x;
				a += u;
				b += v;
				aa += u * u;
				bb += v * v;
				ab += u * v;
			}
			const double c = ab - a * b / kSamples;
			sum += c * c / ((aa - a * a / kSamples) * (bb - b * b / kSamples)) * kSamples / 2000.0;
		}
		std::printf("[spread_samples] over a pixel's %u samples, two choices go together %.2f times as far as independent ones\n", kSamples, sum);
		check(sum < 2.2, "a pixel's samples come in another order for each choice");
	}

	void add(raytrail::Registry& reg, Shape3DComponent::Type type, Vector3 at, Vector3 scale, raytrail::Color color, float roughness,
		float emission = 0.0f, float transmission = 0.0f) {
		auto e = reg.create_entity();
		TransformComponent t;
		t.position = at;
		t.scale = scale;
		e.add_component(t);
		e.add_component(Shape3DComponent{ type, color, false });
		MaterialComponent m;
		m.albedo = color;
		m.roughness = roughness;
		m.emission_power = emission;
		m.transmission = transmission;
		e.add_component(m);
	}

	constexpr int kWidth = 160, kHeight = 90, kSamples = 64;

	// A floor with a glossy ball, one of rough glass and one that glows, a lamp with a size, a
	// gradient sky, and a lens. The few paths that find something very bright are clamped: they
	// would tell the most of how far off a mean is, and nothing of the rest.
	struct Lab {
		raytrail::Registry reg;
		RaytracerSystem tracer;
		CameraComponent camera;
		TransformComponent eye;

		Lab() {
			add(reg, Shape3DComponent::Plane, {}, { 20.0f, 1.0f, 20.0f }, { 200, 200, 200 }, 0.5f);
			add(reg, Shape3DComponent::Sphere, { -1.4f, 0.8f, 0.0f }, { 0.8f, 0.8f, 0.8f }, { 200, 90, 60 }, 0.4f);
			add(reg, Shape3DComponent::Sphere, { 0.4f, 0.6f, 1.2f }, { 0.6f, 0.6f, 0.6f }, { 235, 245, 255 }, 0.1f, 0.0f, 1.0f);
			add(reg, Shape3DComponent::Sphere, { 1.6f, 1.9f, -0.8f }, { 0.7f, 0.7f, 0.7f }, { 255, 225, 190 }, 1.0f, 4.0f);
			auto lamp = reg.create_entity();
			TransformComponent t;
			t.position = { -2.5f, 3.5f, 2.0f };
			lamp.add_component(t);
			LightComponent l;
			l.intensity = 12.0f;
			l.radius = 0.5f;
			lamp.add_component(l);
			raytrail::systems::transform_update(reg);
			raytrail::scene::Environment sky;
			sky.intensity = 0.4f;
			raytrail::scene::set_environment(reg, sky);
			tracer.max_bounces = 3;
			tracer.firefly_clamp = 2.0f;
			tracer.aperture = 0.05f;
			tracer.focus_distance = 7.0f;
			tracer.prepare_cpu_scene(reg);
			eye.position = { 0.0f, 2.2f, 7.0f };
			camera.target = { 0.0f, 0.6f, 0.0f };
			camera.fov = 40.0f;
		}
		Vector3 sample(int x, int y, int k) { return tracer.sample_pixel(camera, eye, x, y, kWidth, kHeight, k); }
	};

	// The mean of kSamples samples, taken over and over with other random numbers, at each of
	// `places`: how far it is from what it is on average (`error`), and that.
	struct Estimate {
		double mean = 0.0, error = 0.0;
	};
	template <typename Sample>
	Estimate estimate(RaytracerSystem& tracer, bool spread, int places, int times, Sample&& sample) {
		tracer.techniques.spread = spread;
		Estimate e;
		double variance = 0.0;
		for (int p = 0; p < places; ++p) {
			double sum = 0.0, squares = 0.0;
			for (int t = 0; t < times; ++t) {
				tracer.seed_salt = static_cast<uint32_t>(1 + p * times + t);
				double s = 0.0;
				for (int k = 0; k < kSamples; ++k) s += raytrail::raytracing::luminance(sample(p, k));
				s /= kSamples;
				sum += s;
				squares += s * s;
			}
			e.mean += sum / times / places;
			variance += (squares - sum * sum / times) / (times - 1) / places;
		}
		e.error = std::sqrt(variance);
		tracer.seed_salt = 0;
		tracer.techniques.spread = true;
		return e;
	}

	void compare(const char* what, const Estimate& even, const Estimate& independent, int means, double at_most) {
		std::printf("[spread_samples] %s after %d samples: off by %.4f spread evenly, %.4f independent (%.2f times); %.4f and %.4f on average\n",
			what, kSamples, even.error, independent.error, even.error / independent.error, even.mean, independent.mean);
		check(even.error < at_most * independent.error, std::string(what) + " is nearer to what it converges to");
		check(std::abs(even.mean - independent.mean) < 4.0 * std::hypot(even.error, independent.error) / std::sqrt(static_cast<double>(means)),
			std::string(what) + " converges to the same");
	}

	void test_less_noise() {
		Lab lab;
		constexpr int kPlaces = 60, kTimes = 12;
		const auto pixel = [&](int p, int k) { return lab.sample(8 + p % 12 * 13, 12 + p / 12 * 17, k); };
		compare("a pixel", estimate(lab.tracer, true, kPlaces, kTimes, pixel), estimate(lab.tracer, false, kPlaces, kTimes, pixel), kPlaces * kTimes, 0.8);
		// The points of the floor, as the Path Inspector traces them: along a fixed ray.
		const auto point = [&](int p, int k) {
			const Vector3 at = { -3.0f + 0.4f * static_cast<float>(p), 0.0f, 2.2f };
			return lab.tracer.inspect_ray({ lab.eye.position, Vector3Subtract(at, lab.eye.position) }, k).clamped;
		};
		compare("a point", estimate(lab.tracer, true, 16, 30, point), estimate(lab.tracer, false, 16, 30, point), 16 * 30, 0.8);
	}

	void test_switched() {
		Lab lab;
		const auto equal = [](const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
		using Compare = RaytracerSystem::Compare;
		bool first = true, others = true, sides = true, recorded = true, salted = true;
		int same = 0;
		for (int p = 0; p < 24; ++p) {
			const int x = 5 + p * 6, y = 40 + p % 5 * 9;
			for (const int k : { 0, 1, 2, 3, 17 }) {
				lab.tracer.techniques.spread = true;
				const Vector3 even = lab.sample(x, y, k);
				recorded = recorded && equal(lab.tracer.inspect_pixel(lab.camera, lab.eye, x, y, kWidth, kHeight, k).clamped, even);
				lab.tracer.compare = Compare::Spread;
				const Vector3 split = lab.sample(x, y, k);
				lab.tracer.compare = Compare::None;
				lab.tracer.techniques.spread = false;
				const Vector3 independent = lab.sample(x, y, k);
				recorded = recorded && equal(lab.tracer.inspect_pixel(lab.camera, lab.eye, x, y, kWidth, kHeight, k).clamped, independent);
				if (k == 0) first = first && equal(even, independent);
				else if (equal(even, independent)) ++same; // (a path that draws nothing it needs)
				sides = sides && equal(split, x < kWidth / 2 ? even : independent);
			}
			lab.tracer.techniques.spread = true;
			lab.tracer.seed_salt = 1;
			const Vector3 other = lab.sample(x, y, 0);
			lab.tracer.seed_salt = 0;
			salted = salted && !equal(other, lab.sample(x, y, 0));
		}
		others = same < 5;
		check(first, "a pixel's first sample is the same with the technique on and off");
		check(others, "and the others aren't");
		check(sides, "a split screen has it one way on each side");
		check(recorded, "the Path Inspector's paths are the image's, both ways");
		check(salted, "another salt, other random numbers");
	}

} // namespace

int main() {
	test_fill_the_square();
	test_each_falls_anywhere();
	test_unrelated();
	test_less_noise();
	test_switched();
	if (s_failures == 0) std::printf("[spread_samples] all passed\n");
	return s_failures == 0 ? 0 : 1;
}
