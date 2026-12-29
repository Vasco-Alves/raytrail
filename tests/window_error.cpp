// Headless tests for a window that can't open (core/window_error.hpp): the graphics don't
// reach OpenGL 4.3 or, on Linux, there is no screen. init() and run() give false, before any
// of the application's functions is called, and with the reason; and its words tell what
// happened and what is needed, in English and through the editor's tr(). No window opens
// here, whatever the PC has: GLFW is asked for another system's, which fails as having no
// screen does.
// On Linux, the editor and the game run too, with no screen: each says why it can't open,
// the editor in the user's language and the game with its own name, and ends with code 1.
// (On Windows they say it in a message box, which waits for somebody to close it.)

#include "editor/ui/i18n.hpp"

#include <raytrail/core/application.hpp>
#include <raytrail/core/engine.hpp>
#include <raytrail/core/vfs.hpp>

#include <raylib.h>

#include <cstdio>
#include <string>

#ifdef __linux__
#include <filesystem>
#include <fstream>
#include <random>
#include <sys/wait.h>
#endif

// GLFW's, which raylib is built with and doesn't offer.
extern "C" void glfwInitHint(int hint, int value);

namespace {

	using raytrail::WindowError;
	using Cause = raytrail::WindowError::Cause;

	int g_failures = 0;

	void check(bool ok, const std::string& what) {
		std::printf("%s %s\n", ok ? "[ok]  " : "[FAIL]", what.c_str());
		if (!ok) ++g_failures;
	}

	bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

	// ---- init() and run().

	struct CountingApp : raytrail::Application {
		int calls = 0;
		void on_start() override { ++calls; }
		void on_resize(int, int) override { ++calls; }
		void on_update(float) override { ++calls; }
		void on_render() override { ++calls; }
		void on_shutdown() override { ++calls; }
	};

	void test_init_and_run() {
		constexpr int kPlatform = 0x00050003, kWin32 = 0x00060001, kX11 = 0x00060004; // glfw3.h's GLFW_PLATFORM...
#ifdef _WIN32
		glfwInitHint(kPlatform, kX11);
		(void)kWin32;
#else
		glfwInitHint(kPlatform, kWin32);
		(void)kX11;
#endif
#ifdef __APPLE__
		const std::string version = "3.3";
#else
		const std::string version = "4.3";
#endif

		raytrail::AppConfig config;
		config.title = "window_error";
		config.hidden = true;
		check(!raytrail::init(config) && !IsWindowReady(), "init() gives false: the window can't open");
		const WindowError error = raytrail::window_error();
		check(error.cause == Cause::NoScreen, "window_error(): no screen");
		check(error.details == "The requested platform is not supported", "window_error(): in GLFW's words, \"" + error.details + "\"");
		check(error.opengl == version, "window_error(): the OpenGL asked for, " + error.opengl);

		CountingApp app;
		check(!raytrail::run(app, config), "run() gives false");
		check(app.calls == 0, "run() calls none of the application's functions");
	}

	// ---- The words.

	void test_words(const std::string& language, const std::string& cant_open, const std::string& details) {
		editor::i18n::set_language(language);
		check(editor::i18n::language() == language, "In \"" + language + "\"");

		const std::string said = "WGL: Driver does not support OpenGL version 4.3";
		std::string texts[3];
		for (const Cause cause : { Cause::NoOpenGL, Cause::NoScreen, Cause::Other }) {
			const std::string text = texts[static_cast<int>(cause)] = WindowError{ cause, "4.3", said }.text("Raytrail", editor::tr);
			std::printf("---\n%s\n---\n", text.c_str());
			check(text.rfind("Raytrail " + cant_open, 0) == 0, "the text begins with the program and what happened");
			check(contains(text.substr(text.find("\n\n")), "OpenGL 4.3"), "then it has what is needed");
			check(text.size() > said.size() && text.substr(text.rfind("\n\n") + 2) == details + said, "and GLFW's words at the end");
			check(!contains(text, "%s"), "every %s is filled in");
		}
		check(texts[0] != texts[1] && texts[1] != texts[2] && texts[2] != texts[0], "each cause has a text of its own");

		const std::string mac = WindowError{ Cause::NoOpenGL, "3.3", "" }.text("Raytrail", editor::tr);
		check(contains(mac, "OpenGL 3.3") && !contains(mac, "4.3"), "where 3.3 is asked for, nothing says 4.3");
		check(!contains(mac, details), "with no words of GLFW's, no \"" + details + "\"");
	}

	void test_every_language() {
		raytrail::vfs::mount("root", RAYTRAIL_EDITOR_DIR);
		test_words("en", "can't open its window", "Details: ");
		const std::string english = WindowError{ Cause::NoOpenGL, "4.3", "" }.text("Raytrail", editor::tr);
		check(english == WindowError{ Cause::NoOpenGL, "4.3", "" }.text("Raytrail"), "without a tr(), the text is in English");
		test_words("es", "no puede abrir su ventana", "Detalles: ");

		const std::string odd = WindowError{ Cause::NoOpenGL, "4.3", "" }.text("50 %s\xC3\xB1");
		check(odd.rfind("50 %s\xC3\xB1 can't open its window: the graphics driver doesn't offer OpenGL 4.3.", 0) == 0,
			"a game's name goes in as it is, a %s in it too");
	}

#ifdef __linux__
	// ---- The editor and the game, with no screen.

	namespace fs = std::filesystem;

	struct Ended {
		int code = -1;
		std::string said; // on stderr
	};

	Ended run_without_screen(const fs::path& program, const fs::path& folder, const std::string& language) {
		Ended ended;
		const std::string command = "cd '" + folder.string() + "' && env -u DISPLAY -u WAYLAND_DISPLAY LC_ALL=" + language
			+ " '" + program.string() + "' 2>&1 >/dev/null";
		FILE* pipe = popen(command.c_str(), "r");
		if (!pipe) return ended;
		char buffer[512];
		while (const size_t n = std::fread(buffer, 1, sizeof buffer, pipe)) ended.said.append(buffer, n);
		const int status = pclose(pipe);
		ended.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
		return ended;
	}

	void test_programs(const fs::path& editor, const fs::path& game) {
		// The editor takes its languages and its config from the folder it runs in, and the
		// game its config from its own.
		const fs::path folder = fs::temp_directory_path() / ("raytrail_window_error_" + std::to_string(std::random_device{}()));
		fs::create_directories(folder / "assets/lang");
		fs::copy(fs::path(RAYTRAIL_EDITOR_DIR) / "assets/lang", folder / "assets/lang");
		const std::string spanish = "Raytrail no puede abrir su ventana: no encuentra una pantalla donde mostrarla.";
		const std::string english = "Raytrail can't open its window: it finds no screen to show it on.";
		const std::string why = "X11: The DISPLAY environment variable is missing";

		Ended ended = run_without_screen(editor, folder, "es_ES.UTF-8");
		std::printf("---%s---\n", ended.said.c_str());
		check(ended.code == 1, "The editor with no screen ends with code 1 (" + std::to_string(ended.code) + ")");
		check(contains(ended.said, spanish) && contains(ended.said, why), "It says why, in the system's language");
		check(!fs::exists(folder / "engine_config.json"), "It leaves no config behind");

		std::ofstream(folder / "engine_config.json") << "{ \"language\": \"en\" }";
		ended = run_without_screen(editor, folder, "es_ES.UTF-8");
		check(ended.code == 1 && contains(ended.said, english) && contains(ended.said, why), "Or in the language picked, kept in its config");

		fs::copy_file(game, folder / "Bola");
		std::ofstream(folder / "game_config.json") << "{ \"name\": \"Bola\" }";
		ended = run_without_screen(folder / "Bola", folder, "es_ES.UTF-8");
		std::printf("---%s---\n", ended.said.c_str());
		check(ended.code == 1, "A game with no screen ends with code 1 (" + std::to_string(ended.code) + ")");
		check(contains(ended.said, "Bola can't open its window: it finds no screen to show it on.") && contains(ended.said, why),
			"It says why, in English and with its name");

		std::error_code ec;
		fs::remove_all(folder, ec);
	}
#endif

} // namespace

int main(int argc, char** argv) {
	SetTraceLogLevel(LOG_NONE); // raylib's own words for it
	test_init_and_run();
	test_every_language();
#ifdef __linux__
	check(argc == 3, "The editor and the game are given");
	if (argc == 3) test_programs(argv[1], argv[2]);
#else
	(void)argc, (void)argv;
#endif

	std::printf("\n%d failure(s)\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}
