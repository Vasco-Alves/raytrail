#pragma once

// The editor in more than one language. Every word it shows goes through tr():
// the English words are the key, and a language's file, assets/lang/<code>.json,
// has its words for them. What a language's file lacks stays in English.
//
//   tr("Undo")                    the words, in the language being shown
//   tr("Save##scene")             only the words before "##" (an ImGui ID) change
//   tr(ICON_FA_CHECK, "Finish")   an icon, two spaces and the words
//   window_title("Scene View")    a window's title; its ID is the same in every
//                                 language ("Vista de escena###Scene View"), so
//                                 layouts dock it wherever it was left. It's also
//                                 the English name's ID (ImGui leaves "###" itself
//                                 out of IDs since 1.92.6): layouts saved before the
//                                 titles changed with the language keep their places
//   N_("...")                     words kept to be shown through tr() later (a
//                                 table's names): marked for the strings check
//
// A format keeps its conversions in their order ("Step %d of %d" -> "Paso %d de %d"),
// and a text without arguments is shown with "%s" or TextUnformatted. The i18n test
// checks each translation against its key, and that every word the editor shows
// through these has a translation.
//
// What tr() gives lives until the language changes: show it, don't keep it.

#include <string>
#include <vector>

namespace editor {

	namespace i18n {

		struct Language {
			std::string code; // "en", "es"
			std::string name; // in itself: "English", "Español"
		};

		// English, then each language with a file in assets/lang.
		const std::vector<Language>& languages();
		// The language being shown ("en" until another is set).
		const std::string& language();
		// Shows `code` from now on, its words read from its file; a code with no file
		// (or "en") is English.
		void set_language(const std::string& code);
		// The language the system is set to, if the editor has it ("es"), else "en".
		std::string system_language();

	} // namespace i18n

	const char* tr(const char* english);
	const char* tr(const char* icon, const char* english);
	const char* window_title(const char* english);
	// A format filled in, as a string: fmt(tr("Bounce %d, %s"), n, name). Sentences are
	// made this way, not with +, so a language can put their pieces in its own order.
	std::string fmt(const char* format, ...);
	// A count with its thousands apart, the same in every language: "1 000 002".
	std::string thousands(int count);

} // namespace editor

// Words for tr() to translate later, as they are (see above).
#define N_(english) english
