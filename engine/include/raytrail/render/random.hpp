#pragma once

// The random numbers of a path, on the CPU: the same ones, in the same order, as
// raytracer.comp draws (its RNG section, which tells why they are spread evenly).

#include <raylib.h>

#include <cmath>
#include <cstdint>

namespace raytrail::raytracing {

	inline uint32_t pcg_hash(uint32_t& seed) {
		uint32_t state = seed * 747796405u + 2891336453u;
		uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
		seed = (word >> 22u) ^ word;
		return seed;
	}

	// A number with its bits in reverse, the last one first.
	inline uint32_t reverse_bits(uint32_t x) {
		x = x >> 16 | x << 16;
		x = (x >> 8 & 0x00FF00FFu) | (x & 0x00FF00FFu) << 8;
		x = (x >> 4 & 0x0F0F0F0Fu) | (x & 0x0F0F0F0Fu) << 4;
		x = (x >> 2 & 0x33333333u) | (x & 0x33333333u) << 2;
		return (x >> 1 & 0x55555555u) | (x & 0x55555555u) << 1;
	}

	// Owen's scrambling of a number whose bits come in reverse (raytracer.comp's owen_scramble).
	inline uint32_t owen_scramble(uint32_t x, uint32_t seed) {
		x ^= x * 0x3d20adeau;
		x += seed;
		x *= seed >> 16 | 1u;
		x ^= x * 0x05526c56u;
		x ^= x * 0x53a22864u;
		return x;
	}

	// Two random numbers, in 32 bits each.
	struct RandomBits {
		uint32_t x, y;
		// From 0 to 1 (never 1).
		Vector2 unit() const { return { static_cast<float>(x >> 8) * 0x1p-24f, static_cast<float>(y >> 8) * 0x1p-24f }; }
	};

	// A path's random numbers, a pair for each choice it makes (raytracer.comp's random_bits).
	// The paths of a pixel, `sample` from 0 on, with the same `seed` have theirs spread evenly
	// over the unit square, choice by choice. With a seed for each, they are independent.
	struct RandomPairs {
		uint32_t seed = 0;
		uint32_t sample = 0;

		RandomBits bits() {
			const uint32_t h = pcg_hash(seed);
			const uint32_t i = reverse_bits(owen_scramble(reverse_bits(sample), h * 0x9E3779B9u));
			uint32_t y = i ^ i >> 16;
			y ^= y >> 8 & 0x00FF00FFu;
			y ^= y >> 4 & 0x0F0F0F0Fu;
			y ^= y >> 2 & 0x33333333u;
			y ^= y >> 1 & 0x55555555u;
			return { reverse_bits(owen_scramble(i, h)), reverse_bits(owen_scramble(y, reverse_bits(h))) };
		}
		Vector2 pair() { return bits().unit(); }
	};

	// The point of the unit circle a part `turn` of the way around it, from 0 to 1: its
	// cosine and its sine. As exact as the library's, but without their branches, which an
	// angle drawn at random makes the processor guess wrong: a point takes half the time.
	inline Vector2 on_circle(float turn) {
		constexpr float cos_quarter[5] = { 1.0f, 0.0f, -1.0f, 0.0f, 1.0f };
		constexpr float sin_quarter[5] = { 0.0f, 1.0f, 0.0f, -1.0f, 0.0f };
		// From the nearest quarter of a turn, an eighth at most: their series.
		const int q = static_cast<int>(turn * 4.0f + 0.5f);
		const float a = (turn - 0.25f * static_cast<float>(q)) * (2.0f * PI), a2 = a * a;
		const float s = a * (1.0f - a2 * (1.0f / 6.0f - a2 * (1.0f / 120.0f - a2 / 5040.0f)));
		const float c = 1.0f - a2 * (0.5f - a2 * (1.0f / 24.0f - a2 * (1.0f / 720.0f - a2 / 40320.0f)));
		return { cos_quarter[q] * c - sin_quarter[q] * s, sin_quarter[q] * c + cos_quarter[q] * s };
	}

	// A point of the unit disk, drawn evenly with two random numbers.
	inline Vector2 in_disk(const Vector2& u) {
		const Vector2 p = on_circle(u.y);
		const float r = std::sqrt(u.x);
		return { r * p.x, r * p.y };
	}

	// Where a pixel's samples cross it: Halton's sequence, spread evenly too.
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

} // namespace raytrail::raytracing
