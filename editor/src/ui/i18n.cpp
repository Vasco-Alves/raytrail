#include "editor/ui/i18n.hpp"

#include <nlohmann/json.hpp>
#include <raytrail/core/logger.hpp>
#include <raytrail/core/vfs.hpp>

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string_view>
#include <unordered_map>

#ifdef _WIN32
// kernel32's, declared here rather than through windows.h (which raylib's names clash with).
extern "C" __declspec(dllimport) unsigned short __stdcall GetUserDefaultUILanguage(void);
#endif

namespace editor {

	namespace {

		struct Hash {
			using is_transparent = void;
			size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
		};
		using Map = std::unordered_map<std::string, std::string, Hash, std::equal_to<>>;

		struct Table {
			std::string code = "en";
			Map words; // the language's words for the English ones
			Map made;  // answers put together: "words##id", "icon  words", "title###id"
		};

		Table& table() {
			static Table t;
			return t;
		}

		std::filesystem::path lang_dir() { return raytrail::vfs::resolve("root://assets/lang"); }

		// A language's file: its name in itself, and its words.
		bool read_language(const std::filesystem::path& file, std::string& name, Map* words) {
			std::ifstream in(file);
			if (!in) return false;
			try {
				nlohmann::json j;
				in >> j;
				name = j.value("language", file.stem().string());
				if (words && j.contains("strings") && j["strings"].is_object()) {
					for (const auto& [english, translated] : j["strings"].items())
						if (translated.is_string() && !translated.get<std::string>().empty()) (*words)[english] = translated.get<std::string>();
				}
				return true;
			} catch (const std::exception& e) {
				raytrail::logger::warn("Language file " + file.generic_string() + " could not be read: " + e.what());
				return false;
			}
		}

		// The answer put together under `key` (made once, kept until the language changes).
		const char* made(const std::string& key, const std::function<std::string()>& make) {
			Table& t = table();
			auto it = t.made.find(key);
			if (it == t.made.end()) it = t.made.emplace(key, make()).first;
			return it->second.c_str();
		}

	} // namespace

	namespace i18n {

		const std::vector<Language>& languages() {
			static std::vector<Language> list = [] {
				std::vector<Language> l{ { "en", "English" } };
				std::error_code ec;
				for (const auto& entry : std::filesystem::directory_iterator(lang_dir(), ec)) {
					if (entry.path().extension() != ".json") continue;
					std::string name;
					if (read_language(entry.path(), name, nullptr)) l.push_back({ entry.path().stem().string(), name });
				}
				return l;
			}();
			return list;
		}

		const std::string& language() { return table().code; }

		void set_language(const std::string& code) {
			Table& t = table();
			t.words.clear();
			t.made.clear();
			t.code = "en";
			if (code.empty() || code == "en") return;
			std::string name;
			if (read_language(lang_dir() / (code + ".json"), name, &t.words)) t.code = code;
			else raytrail::logger::warn("No language \"" + code + "\": the editor stays in English.");
		}

		std::string system_language() {
			std::string code;
#ifdef _WIN32
			switch (GetUserDefaultUILanguage() & 0x3FF) { // its primary language
			case 0x0A: code = "es"; break;
			case 0x07: code = "de"; break;
			case 0x0C: code = "fr"; break;
			case 0x10: code = "it"; break;
			case 0x16: code = "pt"; break;
			default: code = "en"; break;
			}
#else
			for (const char* var : { "LC_ALL", "LC_MESSAGES", "LANG" }) {
				const char* value = std::getenv(var);
				if (value && std::isalpha(static_cast<unsigned char>(value[0])) && std::isalpha(static_cast<unsigned char>(value[1]))) {
					code = { static_cast<char>(std::tolower(value[0])), static_cast<char>(std::tolower(value[1])) };
					break;
				}
			}
#endif
			for (const Language& l : languages())
				if (l.code == code) return code;
			return "en";
		}

	} // namespace i18n

	const char* tr(const char* english) {
		const Table& t = table();
		if (!english || t.words.empty()) return english;
		const std::string_view key(english);
		const size_t id = key.find("##");
		if (id == std::string_view::npos) {
			const auto it = t.words.find(key);
			return it != t.words.end() ? it->second.c_str() : english;
		}
		// Only the words before the ID change; the ID stays as it is.
		const auto it = t.words.find(key.substr(0, id));
		if (it == t.words.end()) return english;
		return made(std::string(key), [&] { return it->second + std::string(key.substr(id)); });
	}

	const char* tr(const char* icon, const char* english) {
		static std::string key; // reused: no allocation once it has grown
		key.assign("\x1f").append(icon).append("\x1f").append(english);
		return made(key, [&] { return std::string(icon) + "  " + tr(english); });
	}

	std::string fmt(const char* format, ...) {
		va_list args;
		va_start(args, format);
		va_list copy;
		va_copy(copy, args);
		const int n = std::vsnprintf(nullptr, 0, format, copy);
		va_end(copy);
		std::string out(n > 0 ? static_cast<size_t>(n) : 0, '\0');
		if (n > 0) std::vsnprintf(out.data(), out.size() + 1, format, args);
		va_end(args);
		return out;
	}

	std::string thousands(int count) {
		std::string text = std::to_string(count);
		for (int at = static_cast<int>(text.size()) - 3; at > 0; at -= 3) text.insert(static_cast<size_t>(at), " ");
		return text;
	}

	const char* window_title(const char* english) {
		static std::string key;
		key.assign("\x1e").append(english);
		return made(key, [&] { return std::string(tr(english)) + "###" + english; });
	}

} // namespace editor
