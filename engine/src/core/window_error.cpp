#include "raytrail/core/window_error.hpp"

#include <initializer_list>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h> // (raylib.h can't be in the same file: their names clash)
#else
#include <cstdio>
#endif

namespace raytrail {

	namespace {

		// `format` with its %s filled in, in order.
		std::string filled(std::string format, std::initializer_list<std::string> values) {
			size_t at = 0;
			for (const std::string& value : values) {
				at = format.find("%s", at);
				if (at == std::string::npos) break;
				format.replace(at, 2, value);
				at += value.size();
			}
			return format;
		}

#ifdef _WIN32
		std::wstring wide(const std::string& utf8) {
			const int size = static_cast<int>(utf8.size());
			std::wstring out(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), size, nullptr, 0), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, utf8.data(), size, out.data(), static_cast<int>(out.size()));
			return out;
		}
#endif

	} // namespace

	// The i18n test reads the tr("...") of this file, as it does the editor's: each needs its
	// translation in editor/assets/lang.
	std::string WindowError::text(const std::string& program, const char* (*tr)(const char*)) const {
		if (!tr) tr = [](const char* english) { return english; };

		std::string text;
		switch (cause) {
		case Cause::NoOpenGL:
			text = filled(tr("%s can't open its window: the graphics driver doesn't offer OpenGL %s."), { program, opengl });
			break;
		case Cause::NoScreen:
			text = filled(tr("%s can't open its window: it finds no screen to show it on."), { program });
			break;
		case Cause::Other:
			text = filled(tr("%s can't open its window."), { program });
			break;
		}

		text += "\n\n";
#if defined(_WIN32) || defined(__APPLE__)
		text += filled(tr("It needs a graphics card that supports OpenGL %s, and its driver."), { opengl });
#else
		text += filled(tr("It needs a desktop with X11 (or Xwayland), a graphics card that supports OpenGL %s, and its driver."), { opengl });
#endif
		if (cause != Cause::NoScreen) {
			text += " ";
			text += tr("If yours does, installing its latest driver usually fixes this. Virtual machines and remote desktops often don't have it.");
		}

		if (!details.empty()) text += "\n\n" + filled(tr("Details: %s"), { details });
		return text;
	}

	void show_error(const std::string& title, const std::string& text) {
#ifdef _WIN32
		MessageBoxW(nullptr, wide(text).c_str(), wide(title).c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
#else
		(void)title; // a terminal has none
		std::fprintf(stderr, "\n%s\n", text.c_str());
#endif
	}

} // namespace raytrail
