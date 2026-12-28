#pragma once

// How long the GPU takes over what is drawn or dispatched between begin() and end().
//
// It counts the GPU's own time, not the calls', and asks for it some frames later, once
// it's there: it never waits. The driver measures one thing at a time, so two of these
// can take turns but can't be open together, nor one inside another.

#include <vector>

namespace raytrail::render {

	class GpuTimer {
	public:
		GpuTimer() = default;
		GpuTimer(const GpuTimer&) = delete;
		GpuTimer& operator=(const GpuTimer&) = delete;

		void begin();
		void end();
		// In milliseconds: of the last few measures, the one a quarter of the way up.
		// Whatever else the GPU does in between only ever adds to one, and that can
		// happen to half of them. Below 0, there is none yet.
		float ms();
		// Forgets them: what's measured from now on is something else.
		void reset();
		// Lets go of the driver's queries. The destructor doesn't: the window may be
		// closed by then, and they'd be gone with it.
		void unload();

	private:
		void collect();

		static constexpr int kQueries = 8;   // measures on their way at once
		static constexpr int kMeasures = 15; // the last ones, for ms()
		unsigned int m_Queries[kQueries]{};
		bool m_Pending[kQueries]{};  // asked, and not read yet
		bool m_Stale[kQueries]{};    // ... from before a reset
		int m_Next = 0;
		bool m_Open = false;
		std::vector<float> m_Last;   // ms, the oldest first
	};

} // namespace raytrail::render
