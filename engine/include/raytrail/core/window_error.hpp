#pragma once

#include <string>

namespace raytrail {

	// Why the window didn't open, once init() or run() has given false (window_error()), for
	// the program to tell its user, who would otherwise see it end and nothing else.
	struct WindowError {
		enum class Cause {
			NoOpenGL, // the graphics driver doesn't offer the version asked for
			NoScreen, // there is none to open it on: Linux without X11, as over ssh
			Other     // `details` has all there is to know
		};
		Cause cause = Cause::Other;
		std::string opengl;  // that version: "4.3", or "3.3" on macOS, which has no 4.3
		std::string details; // what GLFW said of it, in English

		// What happened, and what `program` needs, in words. A program with more languages
		// than English gives its tr(), which puts each sentence in the user's (the editor).
		std::string text(const std::string& program, const char* (*tr)(const char*) = nullptr) const;
	};

	// Tells the user something when there is no window to show it in: with a message box on
	// Windows, where the console of a program opened with a double click closes with it,
	// before anyone reads it, and on stderr elsewhere.
	void show_error(const std::string& title, const std::string& text);

} // namespace raytrail
