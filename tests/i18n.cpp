// Headless tests for the editor's languages (editor/ui/i18n.hpp). Every language file in
// editor/assets/lang reads, names itself, and each of its translations keeps its English
// key's printf conversions, in their order. The words the editor shows through tr(),
// N_(), window_title() and tex_words(), found by reading its sources (and the engine's
// window_error.cpp, whose words go through the editor's tr() too), each have a
// translation in every language, and no language keeps words the editor no longer
// shows. tr() changes only the words before an ImGui ID and keeps in English what a
// language lacks; and window_title() keeps each window's ID in every language: the ID
// its English name alone had, so layouts saved before keep the windows' places.

#include "editor/ui/i18n.hpp"

#include <imgui.h>
#include <imgui_internal.h> // ImHashStr
#include <nlohmann/json.hpp>
#include <raytrail/core/vfs.hpp>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

	namespace fs = std::filesystem;

	int g_failures = 0;

	void check(bool ok, const std::string& what) {
		std::printf("%s %s\n", ok ? "[ok]  " : "[FAIL]", what.c_str());
		if (!ok) ++g_failures;
	}

	// A check over many items: the ones that fail it, listed under it (the first few).
	void check_all(const std::vector<std::string>& failing, const std::string& what) {
		check(failing.empty(), what + (failing.empty() ? "" : " (" + std::to_string(failing.size()) + " fail)"));
		for (size_t i = 0; i < failing.size() && i < 20; ++i) std::printf("         %s\n", failing[i].c_str());
		if (failing.size() > 20) std::printf("         ...\n");
	}

	bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

	std::string read_file(const fs::path& path) {
		std::ifstream in(path, std::ios::binary);
		std::ostringstream s;
		s << in.rdbuf();
		return s.str();
	}

	bool one_of(char c, const char* set) { return c != '\0' && std::strchr(set, c) != nullptr; }

	// A format's printf conversions, as printf reads them.
	struct Format {
		std::vector<std::string> conversions; // "%d", "%.2f", "%s"... in their order ("%%" left out)
		int stray = 0;                        // a % that starts none: fine only where the English has it too (not a format then)
		std::string text;                     // the words, each conversion (and "%%") a space
	};

	Format format_of(const std::string& s) {
		Format f;
		for (size_t i = 0; i < s.size(); ++i) {
			if (s[i] != '%') {
				f.text += s[i];
				continue;
			}
			size_t j = i + 1;
			while (j < s.size() && one_of(s[j], "-+ #0")) ++j;
			while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '*')) ++j;
			if (j < s.size() && s[j] == '.') {
				++j;
				while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '*')) ++j;
			}
			while (j < s.size() && one_of(s[j], "hlLqjzt")) ++j;
			if (j < s.size() && one_of(s[j], "diouxXeEfFgGaAcspn%")) {
				if (s[j] != '%') f.conversions.push_back(s.substr(i, j - i + 1));
				f.text += ' ';
				i = j;
			} else {
				++f.stray;
				f.text += '%';
			}
		}
		return f;
	}

	// ---- The words the editor shows, read from its sources.

	// The source with its comments blanked (strings and characters kept as they are).
	std::string strip_comments(const std::string& src) {
		std::string out = src;
		const size_t n = src.size();
		size_t i = 0;
		while (i < n) {
			const char c = src[i];
			// A quote opens a string or a character; a ' after a digit is a digit separator (4'000'000).
			const bool quote = c == '"' || (c == '\'' && !(i > 0 && (std::isalnum(static_cast<unsigned char>(src[i - 1])) || src[i - 1] == '_')));
			if (quote) {
				size_t j = i + 1;
				while (j < n && src[j] != c) j += src[j] == '\\' ? 2 : 1;
				i = j + 1;
			} else if (src.compare(i, 2, "//") == 0) {
				while (i < n && src[i] != '\n') out[i++] = ' ';
			} else if (src.compare(i, 2, "/*") == 0) {
				const size_t end = src.find("*/", i + 2);
				const size_t stop = end == std::string::npos ? n : end + 2;
				for (; i < stop; ++i)
					if (out[i] != '\n') out[i] = ' ';
			} else {
				++i;
			}
		}
		return out;
	}

	// A C string literal's contents, as the bytes it stands for (UTF-8 text).
	std::string decode(const std::string& body) {
		std::string out;
		for (size_t i = 0; i < body.size(); ++i) {
			if (body[i] != '\\' || i + 1 == body.size()) {
				out += body[i];
				continue;
			}
			const char e = body[++i];
			if (e == 'x') {
				size_t j = i + 1;
				while (j < body.size() && std::isxdigit(static_cast<unsigned char>(body[j]))) ++j;
				out += static_cast<char>(std::stoul(body.substr(i + 1, j - i - 1), nullptr, 16) & 0xFF);
				i = j - 1;
			} else if (e >= '0' && e <= '7') {
				size_t j = i;
				while (j < body.size() && j < i + 3 && body[j] >= '0' && body[j] <= '7') ++j;
				out += static_cast<char>(std::stoul(body.substr(i, j - i), nullptr, 8) & 0xFF);
				i = j - 1;
			} else {
				out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e; // and \\, \", \'
			}
		}
		return out;
	}

	bool is_word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

	// Words, not only numbers and conversions: two letters in a row.
	bool has_words(const std::string& key) {
		const std::string text = format_of(key).text;
		for (size_t i = 0; i + 1 < text.size(); ++i)
			if (std::isalpha(static_cast<unsigned char>(text[i])) && std::isalpha(static_cast<unsigned char>(text[i + 1]))) return true;
		return false;
	}

	struct Shown {
		std::map<std::string, std::string> words; // the English words, and the first file that shows them
		std::set<std::string> titles;             // the windows titled through window_title()
	};

	// The calls that show words: tr("..."), tr(ICON_FA_X, "..."), N_("..."),
	// window_title("...") and tex_words("..."). Their literals are joined, as the compiler
	// joins them, and an ImGui ID ("##...") is no part of the words.
	void read_calls(const std::string& code, const std::string& file, Shown& shown) {
		for (const char* name : { "tr", "N_", "window_title", "tex_words" }) {
			const size_t len = std::strlen(name);
			for (size_t at = code.find(name); at != std::string::npos; at = code.find(name, at + 1)) {
				if (at > 0 && (is_word_char(code[at - 1]) || code[at - 1] == ':' || code[at - 1] == '.')) continue;
				size_t i = at + len;
				while (i < code.size() && std::isspace(static_cast<unsigned char>(code[i]))) ++i;
				if (i == code.size() || code[i] != '(') continue;
				++i;
				while (i < code.size() && std::isspace(static_cast<unsigned char>(code[i]))) ++i;
				if (code.compare(i, 8, "ICON_FA_") == 0) { // tr(icon, words)
					size_t j = i;
					while (j < code.size() && is_word_char(code[j])) ++j;
					while (j < code.size() && std::isspace(static_cast<unsigned char>(code[j]))) ++j;
					if (j < code.size() && code[j] == ',') {
						i = j + 1;
						while (i < code.size() && std::isspace(static_cast<unsigned char>(code[i]))) ++i;
					}
				}
				std::string joined;
				bool any = false;
				while (i < code.size() && code[i] == '"') {
					size_t j = i + 1;
					while (j < code.size() && code[j] != '"') j += code[j] == '\\' ? 2 : 1;
					joined += code.substr(i + 1, j - i - 1);
					any = true;
					i = j + 1;
					while (i < code.size() && std::isspace(static_cast<unsigned char>(code[i]))) ++i;
				}
				if (!any || joined.rfind("##", 0) == 0) continue;
				std::string key = decode(joined);
				key = key.substr(0, key.find("##"));
				if (!has_words(key)) continue;
				shown.words.emplace(key, file);
				if (std::strcmp(name, "window_title") == 0) shown.titles.insert(key);
			}
		}
	}

	Shown read_sources(const fs::path& editor_dir) {
		Shown shown;
		for (const char* base : { "src", "include" }) {
			for (const auto& entry : fs::recursive_directory_iterator(editor_dir / base)) {
				const fs::path ext = entry.path().extension();
				if (ext != ".cpp" && ext != ".hpp" && ext != ".h") continue;
				read_calls(strip_comments(read_file(entry.path())), fs::relative(entry.path(), editor_dir).generic_string(), shown);
			}
		}
		// The engine's words for a window that can't open: the editor gives them its tr().
		const std::string words = "engine/src/core/window_error.cpp";
		read_calls(strip_comments(read_file(editor_dir.parent_path() / words)), words, shown);
		return shown;
	}

	// ---- The tests.

	void test_sources(const Shown& shown) {
		check(shown.words.size() > 500, "The editor's sources show " + std::to_string(shown.words.size()) + " words through tr() and the like");
		check(shown.words.count("Scene View") && shown.titles.count("Scene View"), "Found: a window's title, window_title(\"Scene View\")");
		check(shown.words.count("Play  (path traced)") > 0, "Found: an icon's words, tr(ICON_FA_PLAY, \"Play  (path traced)\")");
		check(shown.words.count("Rotate") > 0, "Found: words kept for later, N_(\"Rotate\")");
		check(shown.words.count("a point:") > 0, "Found: words in a formula, tex_words(\"a point:\")");
		check(shown.words.count("Step %d of %d") > 0, "Found: a format, tr(\"Step %d of %d\")");
		check(shown.words.count("%.1f\xC2\xB0 from the normal  (cos %.3f)") > 0, "Found: words with an escaped character (\\xC2\\xB0, a degree sign)");
		check(shown.words.count("%s can't open its window.") > 0, "Found: the engine's words, for a window that can't open");
	}

	// A window's title changes with the language, its ID doesn't: it's the ID its English
	// name alone had, the one layouts saved before the titles changed keep its place by
	// (ImGui leaves "###" itself out of IDs since 1.92.6).
	void test_window_ids(const Shown& shown, const std::string& language) {
		std::vector<std::string> moved;
		for (const std::string& name : shown.titles) {
			const char* title = editor::window_title(name.c_str());
			if (ImHashStr(title) != ImHashStr(name.c_str())) moved.push_back("\"" + std::string(title) + "\"");
		}
		check_all(moved, "In " + language + ", every window's ID is its English name's (" + std::to_string(shown.titles.size()) + " windows)");
	}

	// A language's file: it reads, names itself, and has a translation for every word the
	// editor shows, keeping each format's conversions. Gives its translations.
	std::map<std::string, std::string> test_language(const fs::path& file, const Shown& shown, std::string& name) {
		std::map<std::string, std::string> strings;
		const std::string code = file.stem().string();
		nlohmann::json j;
		try {
			j = nlohmann::json::parse(read_file(file));
		} catch (const std::exception& e) {
			check(false, code + ".json reads: " + e.what());
			return strings;
		}
		check(true, code + ".json reads");
		name = j.value("language", std::string());
		check(!name.empty(), code + ": names itself (\"language\": \"" + name + "\")");
		check(j.contains("strings") && j["strings"].is_object(), code + ": has its words (\"strings\")");
		if (!j.contains("strings") || !j["strings"].is_object()) return strings;

		std::vector<std::string> not_text, missing, unused, formats, ids;
		for (const auto& [english, translated] : j["strings"].items()) {
			if (!translated.is_string() || translated.get<std::string>().empty()) not_text.push_back(english);
			else strings[english] = translated.get<std::string>();
		}
		for (const auto& [english, where] : shown.words)
			if (!strings.count(english)) missing.push_back(where + ": \"" + english + "\"");
		for (const auto& [english, translated] : strings) {
			if (!shown.words.count(english)) unused.push_back("\"" + english + "\"");
			const Format a = format_of(english), b = format_of(translated);
			if (a.conversions != b.conversions || a.stray != b.stray) formats.push_back("\"" + english + "\" -> \"" + translated + "\"");
			if (contains(translated, "##")) ids.push_back("\"" + translated + "\"");
		}
		check_all(not_text, code + ": every translation is some text");
		check_all(missing, code + ": every word the editor shows has a translation (" + std::to_string(strings.size()) + " in all)");
		check_all(unused, code + ": no translation of words the editor no longer shows");
		check_all(formats, code + ": every translation keeps its key's printf conversions, in their order");
		check_all(ids, code + ": no translation has an ImGui ID (\"##\") of its own");
		return strings;
	}

	void test_tr(const Shown& shown, const std::map<std::string, std::string>& es, const std::string& es_name) {
		using namespace editor;
		const auto& languages = i18n::languages();
		check(!languages.empty() && languages[0].code == "en" && languages[0].name == "English", "languages(): English first");
		bool spanish = false;
		for (const i18n::Language& l : languages) spanish |= l.code == "es" && l.name == es_name;
		check(spanish, "languages(): Spanish, by its own name (" + es_name + ")");

		const char* words = "Scene View";
		check(i18n::language() == "en" && tr(words) == words, "In English, tr() gives the very words it's given");
		check(std::strcmp(window_title("Scene View"), "Scene View###Scene View") == 0, "In English, a window's title has its ID");
		test_window_ids(shown, "English");

		i18n::set_language("es");
		check(i18n::language() == "es", "set_language(\"es\")");
		if (i18n::language() != "es" || !es.count("Scene View")) return;
		test_window_ids(shown, "Spanish");
		const std::string scene_view = es.at("Scene View");
		check(tr("Scene View") == scene_view, "tr(): the words in Spanish (\"" + scene_view + "\")");
		const char* with_id = tr("Scene View##panel");
		check(with_id == scene_view + "##panel", "tr(): only the words before an ImGui ID change");
		check(tr("Scene View##panel") == with_id, "tr(): the same answer, kept, the next time");
		const char* lacking = "Words no language has##x";
		check(tr(lacking) == lacking, "tr(): words the language lacks stay as they are");
		check(tr("*", "Scene View") == "*  " + scene_view, "tr(icon, words): the icon, two spaces, and the words");
		check(window_title("Scene View") == scene_view + "###Scene View", "window_title(): the words in Spanish, the ID in English");
		if (es.count("Step %d of %d"))
			check(fmt(tr("Step %d of %d"), 2, 5) == fmt(es.at("Step %d of %d").c_str(), 2, 5), "fmt(tr(...)): a translated format, filled in");
		check(fmt("%s, %d and %.2f", "a", 3, 0.5) == "a, 3 and 0.50", "fmt(): a format filled in");
		check(fmt("%s", std::string(5000, 'x').c_str()).size() == 5000, "fmt(): however long");

		i18n::set_language("xx");
		check(i18n::language() == "en" && tr(words) == words, "A language with no file: the editor stays in English");
		i18n::set_language("es");
		i18n::set_language("en");
		check(i18n::language() == "en" && tr(words) == words, "set_language(\"en\"): back in English");
	}

} // namespace

int main() {
	const fs::path editor_dir = RAYTRAIL_EDITOR_DIR;
	const Shown shown = read_sources(editor_dir);
	test_sources(shown);

	std::map<std::string, std::string> es;
	std::string es_name;
	int files = 0;
	for (const auto& entry : fs::directory_iterator(editor_dir / "assets" / "lang")) {
		if (entry.path().extension() != ".json") continue;
		++files;
		std::string name;
		auto strings = test_language(entry.path(), shown, name);
		if (entry.path().stem() == "es") es = std::move(strings), es_name = name;
	}
	check(files > 0 && !es.empty(), "editor/assets/lang has the languages, Spanish among them");

	raytrail::vfs::mount("root", editor_dir.string());
	test_tr(shown, es, es_name);

	std::printf("\n%d failure(s)\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}
