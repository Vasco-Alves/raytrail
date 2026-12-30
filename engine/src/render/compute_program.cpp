#include "raytrail/render/compute_program.hpp"

#include <raytrail/core/logger.hpp>

#include <rlgl.h>

#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

namespace raytrail::render {

	namespace {

		using Clock = std::chrono::steady_clock;

		// A program the driver has in its cache is ready in some milliseconds:
		// worth waiting for, rather than showing for a frame that it isn't.
		constexpr auto kCacheWait = std::chrono::milliseconds(30);
		// The call of update in which a driver that can't compile in the background
		// does. What is on screen by then stays there until it's done: some frames
		// for the host to draw its notice, and for its panels to settle if it has
		// just laid them out.
		constexpr int kBlockingCall = 8;

#if defined(_WIN32)
#define RAYTRAIL_GL_APIENTRY __stdcall
#else
#define RAYTRAIL_GL_APIENTRY
#endif
		constexpr unsigned int kGlComputeShader = 0x91B9;
		constexpr unsigned int kGlCompileStatus = 0x8B81;
		constexpr unsigned int kGlLinkStatus = 0x8B82;
		constexpr unsigned int kGlInfoLogLength = 0x8B84;
		constexpr unsigned int kGlExtensions = 0x1F03;
		constexpr unsigned int kGlNumExtensions = 0x821D;
		constexpr unsigned int kGlCompletionStatus = 0x91B1; // GL_KHR_parallel_shader_compile
		constexpr unsigned int kGlEveryThread = 0xFFFFFFFFu; // as many as the driver likes

		// rlgl wraps these only to compile and wait for the result, or not at all:
		// loaded once through its loader.
		struct Gl {
			unsigned int (RAYTRAIL_GL_APIENTRY* create_shader)(unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* shader_source)(unsigned int, int, const char* const*, const int*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* compile_shader)(unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_shader_iv)(unsigned int, unsigned int, int*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_shader_log)(unsigned int, int, int*, char*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* delete_shader)(unsigned int) = nullptr;
			unsigned int (RAYTRAIL_GL_APIENTRY* create_program)() = nullptr;
			void (RAYTRAIL_GL_APIENTRY* attach_shader)(unsigned int, unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* link_program)(unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_program_iv)(unsigned int, unsigned int, int*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_program_log)(unsigned int, int, int*, char*) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* delete_program)(unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* get_integer)(unsigned int, int*) = nullptr;
			const unsigned char* (RAYTRAIL_GL_APIENTRY* get_string)(unsigned int, unsigned int) = nullptr;
			void (RAYTRAIL_GL_APIENTRY* max_compiler_threads)(unsigned int) = nullptr;
			bool complete = false;   // all that compiling takes
			bool background = false; // the driver compiles on threads of its own
		};

		template <typename Function>
		bool load(Function& function, const char* name) {
			function = reinterpret_cast<Function>(rlGetProcAddress(name));
			return function != nullptr;
		}

		const Gl& gl() {
			static const Gl loaded = [] {
				Gl g;
				g.complete = load(g.create_shader, "glCreateShader");
				g.complete = load(g.shader_source, "glShaderSource") && g.complete;
				g.complete = load(g.compile_shader, "glCompileShader") && g.complete;
				g.complete = load(g.get_shader_iv, "glGetShaderiv") && g.complete;
				g.complete = load(g.get_shader_log, "glGetShaderInfoLog") && g.complete;
				g.complete = load(g.delete_shader, "glDeleteShader") && g.complete;
				g.complete = load(g.create_program, "glCreateProgram") && g.complete;
				g.complete = load(g.attach_shader, "glAttachShader") && g.complete;
				g.complete = load(g.link_program, "glLinkProgram") && g.complete;
				g.complete = load(g.get_program_iv, "glGetProgramiv") && g.complete;
				g.complete = load(g.get_program_log, "glGetProgramInfoLog") && g.complete;
				g.complete = load(g.delete_program, "glDeleteProgram") && g.complete;
				if (g.complete && load(g.get_integer, "glGetIntegerv") && load(g.get_string, "glGetStringi")) {
					int extensions = 0;
					g.get_integer(kGlNumExtensions, &extensions);
					for (int i = 0; i < extensions && !g.background; ++i) {
						const auto* name = reinterpret_cast<const char*>(g.get_string(kGlExtensions, static_cast<unsigned int>(i)));
						g.background = name && std::strcmp(name, "GL_KHR_parallel_shader_compile") == 0;
					}
					g.background = g.background && load(g.max_compiler_threads, "glMaxShaderCompilerThreadsKHR");
					if (g.background) g.max_compiler_threads(kGlEveryThread);
				}
				return g;
			}();
			return loaded;
		}

		// What the compiler said of a shader, or the linker of a program.
		std::string info_log(void (RAYTRAIL_GL_APIENTRY* get_iv)(unsigned int, unsigned int, int*),
			void (RAYTRAIL_GL_APIENTRY* get_log)(unsigned int, int, int*, char*), unsigned int id) {
			int length = 0;
			get_iv(id, kGlInfoLogLength, &length);
			if (length <= 1) return {};
			std::string text(static_cast<size_t>(length), '\0');
			int written = 0;
			get_log(id, length, &written, text.data());
			text.resize(static_cast<size_t>(written));
			return text;
		}

	} // namespace

	void ComputeProgram::start(std::string source, std::string name) {
		unload();
		m_Source = std::move(source);
		m_Name = std::move(name);
		m_State = State::Compiling;
		if (!gl().complete) {
			raytrail::logger::error("The GPU shader for " + m_Name + " can't be compiled: this OpenGL has no shader compiler");
			m_State = State::Failed;
			return;
		}
		if (gl().background) hand_over();
	}

	void ComputeProgram::hand_over() {
		const char* text = m_Source.c_str();
		m_Started = Clock::now();
		m_Shader = gl().create_shader(kGlComputeShader);
		gl().shader_source(m_Shader, 1, &text, nullptr);
		gl().compile_shader(m_Shader);
		m_Program = gl().create_program();
		gl().attach_shader(m_Program, m_Shader);
		gl().link_program(m_Program);
		m_Source.clear();
	}

	// Asks the driver, without waiting for more than what it has in its cache.
	bool ComputeProgram::finished() const {
		for (;;) {
			int done = 0;
			gl().get_program_iv(m_Program, kGlCompletionStatus, &done);
			if (done != 0 || Clock::now() - m_Started >= kCacheWait) return done != 0;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}

	ComputeProgram::State ComputeProgram::update(bool wait) {
		if (m_State != State::Compiling) return m_State;
		if (m_Program == 0) {
			if (!wait && ++m_Calls < kBlockingCall) return m_State;
			hand_over();
		} else if (!wait && !finished()) {
			return m_State;
		}

		// How it went: a question that waits for the compiler, when it hasn't finished.
		int linked = 0;
		gl().get_program_iv(m_Program, kGlLinkStatus, &linked);
		if (linked == 0) {
			int compiled = 0;
			gl().get_shader_iv(m_Shader, kGlCompileStatus, &compiled);
			raytrail::logger::error("The GPU shader for " + m_Name + " didn't compile: " + (compiled == 0
				? info_log(gl().get_shader_iv, gl().get_shader_log, m_Shader)
				: info_log(gl().get_program_iv, gl().get_program_log, m_Program)));
			unload();
			m_State = State::Failed;
			return m_State;
		}
		gl().delete_shader(m_Shader); // the program has what it needs of it
		m_Shader = 0;
		m_State = State::Ready;
		char took[32];
		std::snprintf(took, sizeof(took), "%.1f s", std::chrono::duration<double>(Clock::now() - m_Started).count());
		raytrail::logger::info("GPU shader for " + m_Name + " ready in " + took);
		return m_State;
	}

	void ComputeProgram::unload() {
		if (m_Shader != 0) gl().delete_shader(m_Shader);
		if (m_Program != 0) gl().delete_program(m_Program);
		m_Shader = m_Program = 0;
		m_Calls = 0;
		m_Source.clear();
		m_State = State::None;
	}

	void image_writes_barrier() {
		constexpr unsigned int kGlTextureFetchBarrierBit = 0x00000008;
		constexpr unsigned int kGlShaderImageAccessBarrierBit = 0x00000020;
		constexpr unsigned int kGlTextureUpdateBarrierBit = 0x00000100;
		using MemoryBarrierFn = void (RAYTRAIL_GL_APIENTRY*)(unsigned int);
		static const MemoryBarrierFn barrier = [] {
			MemoryBarrierFn fn = nullptr;
			if (!load(fn, "glMemoryBarrier")) raytrail::logger::warn("glMemoryBarrier unavailable: GPU samples may read stale data");
			return fn;
		}();
		if (barrier) barrier(kGlShaderImageAccessBarrierBit | kGlTextureFetchBarrierBit | kGlTextureUpdateBarrierBit);
	}

} // namespace raytrail::render
