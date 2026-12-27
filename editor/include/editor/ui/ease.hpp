#pragma once

// Easing for things that move on screen: pages sliding in, a figure's parts
// coming and going, dots growing. Frame by frame, with ImGui's delta time.

#include <algorithm>
#include <cmath>

namespace editor::ui {

	// 0 below `a`, 1 above `b`, smooth between.
	inline float smoothstep(float a, float b, float t) {
		t = std::clamp((t - a) / (b - a), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// Slow, fast, slow: 0 to 1 as `t` goes from 0 to 1.
	inline float ease_in_out(float t) {
		t = std::clamp(t, 0.0f, 1.0f);
		return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
	}

	// `v` moved toward `target` over `dt` seconds, as a critically damped spring
	// would: fast at first, settling softly; `rate` is how quick. It does get there:
	// the last bit, too small to see, is a single step (the editor rests when nothing
	// moves, and ever smaller steps never end).
	inline float approach(float v, float target, float dt, float rate = 7.0f) {
		if (std::abs(target - v) < 1e-4f * std::max(1.0f, std::abs(target))) return target;
		return v + (target - v) * (1.0f - std::exp(-rate * dt));
	}

} // namespace editor::ui
