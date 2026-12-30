#pragma once

// A compute program that the driver compiles while its host goes on drawing.
//
// The first time a driver sees a shader it can take its time over it (then it keeps
// the result, and the next time takes milliseconds): a second or less for the path
// tracer's kernel, on the GPUs it was measured on, but an NVIDIA one took 15 until
// the kernel was written with its compiler in mind (raytracer.comp). And raylib's
// way of loading a shader stops the window until it's done. A driver with
// GL_KHR_parallel_shader_compile compiles on threads of its own instead, and says
// when it has finished. NVIDIA's does only once it's told how many threads it may
// use: otherwise the first question waits for the compiler (measured, 610.88).
//
// A driver without it (Intel's on Windows) stops the window all the same, inside
// one of update's calls: not the first ones, so that a host drawing a notice has it
// on screen by then.

#include <chrono>
#include <string>

namespace raytrail::render {

	class ComputeProgram {
	public:
		enum class State { None, Compiling, Ready, Failed };

		ComputeProgram() = default;
		ComputeProgram(const ComputeProgram&) = delete;
		ComputeProgram& operator=(const ComputeProgram&) = delete;

		// Hands a compute shader's source to the driver. The log calls it `name`.
		void start(std::string source, std::string name);
		// How it's going. With `wait`, comes back once it's Ready or Failed (the
		// compiler's errors, in the log). Without, at once, but for the call in
		// which a driver that can't compile on its own does.
		State update(bool wait);
		State state() const { return m_State; }
		// The program, to enable and dispatch; 0 until it's Ready.
		unsigned int id() const { return m_State == State::Ready ? m_Program : 0; }
		// Lets go of it, compiling or not. The destructor doesn't: the window may be
		// closed by then, and its programs gone with it.
		void unload();

	private:
		void hand_over();
		bool finished() const;

		State m_State = State::None;
		unsigned int m_Shader = 0;
		unsigned int m_Program = 0;
		std::string m_Source; // until it's handed over
		std::string m_Name;
		int m_Calls = 0;      // of update, before a driver that stops the window gets it
		std::chrono::steady_clock::time_point m_Started{};
	};

	// Makes what a compute shader wrote in images visible to what reads them next: the
	// following dispatch, the UI sampling a texture, an export reading it back. Without it
	// the order is undefined by the GL spec (it merely happens to work on some drivers).
	void image_writes_barrier();

} // namespace raytrail::render
