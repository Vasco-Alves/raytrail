#include "raytrail/render/gpu_timer.hpp"

#include <raytrail/core/logger.hpp>

#include <rlgl.h>

#include <algorithm>
#include <cstdint>

namespace raytrail::render {

	namespace {

#if defined(_WIN32)
#define RAYTRAIL_GL_APIENTRY __stdcall
#else
#define RAYTRAIL_GL_APIENTRY
#endif
		constexpr unsigned int kGlTimeElapsed = 0x88BF;
		constexpr unsigned int kGlQueryResult = 0x8866;
		constexpr unsigned int kGlQueryResultAvailable = 0x8867;

		// OpenGL 3.3's queries, which rlgl doesn't wrap: loaded once through its loader.
		struct Gl {
			void (RAYTRAIL_GL_APIENTRY* gen_queries)(int, unsigned int*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* delete_queries)(int, const unsigned int*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* begin_query)(unsigned int, unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* end_query)(unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_query_iv)(unsigned int, unsigned int, int*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_query_u64v)(unsigned int, unsigned int, std::uint64_t*) = nullptr;
			bool complete = false;
		};

		template <typename Function>
		bool load(Function& function, const char* name) {
			function = reinterpret_cast<Function>(rlGetProcAddress(name));
			return function != nullptr;
		}

		const Gl& gl() {
			static const Gl loaded = [] {
				Gl g;
				g.complete = load(g.gen_queries, "glGenQueries");
				g.complete = load(g.delete_queries, "glDeleteQueries") && g.complete;
				g.complete = load(g.begin_query, "glBeginQuery") && g.complete;
				g.complete = load(g.end_query, "glEndQuery") && g.complete;
				g.complete = load(g.get_query_iv, "glGetQueryObjectiv") && g.complete;
				g.complete = load(g.get_query_u64v, "glGetQueryObjectui64v") && g.complete;
				if (!g.complete) raytrail::logger::warn("The driver has no timer queries: what the GPU takes isn't measured");
				return g;
			}();
			return loaded;
		}

	} // namespace

	void GpuTimer::collect() {
		for (int i = 0; i < kQueries; ++i) {
			if (!m_Pending[i]) continue;
			int there = 0;
			gl().get_query_iv(m_Queries[i], kGlQueryResultAvailable, &there);
			if (!there) continue;
			std::uint64_t ns = 0;
			gl().get_query_u64v(m_Queries[i], kGlQueryResult, &ns);
			m_Pending[i] = false;
			if (m_Stale[i]) continue;
			m_Last.push_back(static_cast<float>(static_cast<double>(ns) * 1e-6));
			if (m_Last.size() > kMeasures) m_Last.erase(m_Last.begin());
		}
	}

	void GpuTimer::begin() {
		if (m_Open || !gl().complete) return;
		if (m_Queries[0] == 0) gl().gen_queries(kQueries, m_Queries);
		collect();
		if (m_Pending[m_Next]) return; // the GPU is that far behind: this one goes unmeasured
		rlDrawRenderBatchActive(); // whatever rlgl has batched isn't part of it
		gl().begin_query(kGlTimeElapsed, m_Queries[m_Next]);
		m_Open = true;
	}

	void GpuTimer::end() {
		if (!m_Open) return;
		rlDrawRenderBatchActive(); // ... and what it has batched since, is
		gl().end_query(kGlTimeElapsed);
		m_Pending[m_Next] = true;
		m_Stale[m_Next] = false;
		m_Next = (m_Next + 1) % kQueries;
		m_Open = false;
	}

	float GpuTimer::ms() {
		if (gl().complete) collect();
		if (m_Last.empty()) return -1.0f;
		std::vector<float> sorted = m_Last;
		const auto low = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 4);
		std::nth_element(sorted.begin(), low, sorted.end());
		return *low;
	}

	void GpuTimer::reset() {
		m_Last.clear();
		for (int i = 0; i < kQueries; ++i) m_Stale[i] = m_Pending[i];
	}

	void GpuTimer::unload() {
		if (m_Queries[0] != 0 && gl().complete) gl().delete_queries(kQueries, m_Queries);
		for (int i = 0; i < kQueries; ++i) {
			m_Queries[i] = 0;
			m_Pending[i] = m_Stale[i] = false;
		}
		m_Next = 0;
		m_Open = false;
		m_Last.clear();
	}

} // namespace raytrail::render
