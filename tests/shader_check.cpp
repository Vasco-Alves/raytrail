// Compiles the engine's shaders exactly like the runtime does — every build of the
// raytracer compute shader (as RaytracerSystem::update_build), the steps of the noise
// filter (as render::NoiseFilter::update) and the vertex/fragment pairs of the real-time
// views (as render::init) — and reports whether they link. Compute
// shaders need a GL 4.3 context, so this opens a hidden window. Run from a directory that
// contains assets/shaders/.
//
// On a GLSL error, the compiler's output (with line numbers) goes to stdout, which makes
// this a fast way to validate shader edits without driving the editor. A driver only
// checks what its own compiler checks: this runs on the GPU Windows gives a program it
// doesn't know (a laptop's integrated one), the editor on the discrete one.

#include <raylib.h>
#include <rlgl.h>

#include <raytrail/core/events.hpp>
#include <raytrail/render/compute_program.hpp>

#include <cstdio>
#include <fstream>
#include <span>
#include <sstream>
#include <string>
#include <utility>

static std::string read_text(const char* path) {
	std::ifstream in(path);
	std::stringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

int main() {
	SetTraceLogLevel(LOG_ALL);
	SetConfigFlags(FLAG_WINDOW_HIDDEN);
	InitWindow(96, 96, "shader_check");
	raytrail::get_event_bus().subscribe<raytrail::events::LogEvent>([](raytrail::events::LogEvent* e) {
		printf("%s\n", e->message.c_str());
	});

	bool ok = true;

	// --- Compute shaders ---
	// Each of their builds, made as the engine makes them: the defines after the #version
	// line. The raytracer's: the image's, the debug views' (Noise's too), each without the
	// BVH, and those that trace paths for a sky with an HDR map; and the guides' of the
	// noise filter. The filter's: one for each of its steps.
	using raytrail::render::ComputeProgram;
	struct Build { const char* name; const char* defines; ComputeProgram program{}; };
	const auto check = [&ok](const char* file, std::span<Build> builds) {
		const std::string comp = read_text((std::string("assets/shaders/") + file).c_str());
		if (comp.empty()) {
			printf("SHADER_CHECK_FAIL: could not read assets/shaders/%s\n", file);
			ok = false;
			return;
		}
		// All handed over before any is waited for: a driver that compiles in the
		// background does several at a time.
		for (Build& b : builds) {
			std::string source = comp;
			const size_t eol = source.find('\n');
			if (eol != std::string::npos) source.insert(eol + 1, std::string(b.defines) + "#line 2\n");
			b.program.start(std::move(source), b.name);
		}
		for (Build& b : builds) {
			const bool ready = b.program.update(true) == ComputeProgram::State::Ready;
			printf("SHADER_CHECK %s (%s): program_id=%u\n", file, b.name, b.program.id());
			ok = ok && ready;
			b.program.unload();
		}
	};
	{
		Build builds[] = {
			{ "the image", "" },
			{ "DEBUG_VIEWS + DEBUG_CAMERA_RAY", "#define DEBUG_VIEWS\n#define DEBUG_CAMERA_RAY\n" },
			{ "DEBUG_VIEWS", "#define DEBUG_VIEWS\n" },
			{ "NOISE_VIEW", "#define NOISE_VIEW\n" },
			{ "NO_BVH", "#define NO_BVH\n" },
			{ "NO_BVH + DEBUG_VIEWS + DEBUG_CAMERA_RAY", "#define NO_BVH\n#define DEBUG_VIEWS\n#define DEBUG_CAMERA_RAY\n" },
			{ "NO_BVH + DEBUG_VIEWS", "#define NO_BVH\n#define DEBUG_VIEWS\n" },
			{ "NO_BVH + NOISE_VIEW", "#define NO_BVH\n#define NOISE_VIEW\n" },
			{ "ENV_MAP", "#define ENV_MAP\n" },
			{ "ENV_MAP + DEBUG_VIEWS", "#define ENV_MAP\n#define DEBUG_VIEWS\n" },
			{ "ENV_MAP + NOISE_VIEW", "#define ENV_MAP\n#define NOISE_VIEW\n" },
			{ "ENV_MAP + NO_BVH", "#define ENV_MAP\n#define NO_BVH\n" },
			{ "ENV_MAP + NO_BVH + DEBUG_VIEWS", "#define ENV_MAP\n#define NO_BVH\n#define DEBUG_VIEWS\n" },
			{ "ENV_MAP + NO_BVH + NOISE_VIEW", "#define ENV_MAP\n#define NO_BVH\n#define NOISE_VIEW\n" },
			{ "GUIDES", "#define GUIDES\n" },
			{ "ENV_MAP + GUIDES", "#define ENV_MAP\n#define GUIDES\n" },
		};
		check("raytracer.comp", builds);
	}
	{
		Build builds[] = {
			{ "TAKE_APART", "#define TAKE_APART\n" },
			{ "FIREFLIES", "#define FIREFLIES\n" },
			{ "HOW_NOISY", "#define HOW_NOISY\n" },
			{ "BLUR", "#define BLUR\n" },
			{ "PASS", "#define PASS\n" },
			{ "CONTOURS", "#define CONTOURS\n" },
			{ "SHOW", "#define SHOW\n" },
		};
		check("noise_filter.comp", builds);
	}

	// --- Vertex/fragment pairs: the forward renderer (instanced, with shadow
	// sampling), its shadow-map depth pass, how it draws, and the sky behind it ---
	const std::pair<const char*, const char*> pairs[] = { { "lighting", "lighting" }, { "depth", "depth" }, { "depth", "shown" }, { "sky", "sky" } };
	for (const auto& [vertex, name] : pairs) {
		const std::string folder = "assets/shaders/";
		std::string vs = read_text((folder + vertex + ".vs").c_str());
		std::string fs = read_text((folder + name + ".fs").c_str());
		if (vs.empty() || fs.empty()) {
			printf("SHADER_CHECK_FAIL: could not read %s.vs or %s.fs\n", vertex, name);
			ok = false;
			continue;
		}
		Shader shader = LoadShaderFromMemory(vs.c_str(), fs.c_str());
		// raylib falls back to the default shader when compilation/link fails.
		printf("SHADER_CHECK %s: program_id=%u (default=%u)\n", name, shader.id, rlGetShaderIdDefault());
		if (shader.id == 0 || shader.id == rlGetShaderIdDefault()) ok = false;
		else UnloadShader(shader);
	}

	printf(ok ? "SHADER_CHECK_OK\n" : "SHADER_CHECK_FAIL\n");

	CloseWindow();
	return ok ? 0 : 1;
}
