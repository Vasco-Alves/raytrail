#include "raytrail/core/time.hpp"

#include <raylib.h>

namespace raytrail::time {

	float delta() {
		return GetFrameTime();
	}

	double elapsed() {
		return GetTime();
	}

	int get_fps() {
		return ::GetFPS();
	}

} // namespace raytrail::time