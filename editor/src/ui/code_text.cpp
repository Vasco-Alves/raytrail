#include "editor/ui/code_text.hpp"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace editor::ui {

	namespace {

		using Kind = CodeToken::Kind;

		constexpr std::string_view kKeywords[] = {
			"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in",
			"local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while",
		};
		constexpr std::string_view kSigns[] = { "...", "==", "~=", "<=", ">=", "//", "::", "<<", ">>", ".." };

		bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
		bool digit(char c) { return c >= '0' && c <= '9'; }
		bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
		bool beyond_ascii(char c) { return static_cast<unsigned char>(c) >= 0x80; }

		// Where a long string or comment that starts at `at` ("[[", "[=[") ends; `at` if none does.
		size_t long_end(std::string_view code, size_t at) {
			if (at >= code.size() || code[at] != '[') return at;
			size_t p = at + 1;
			while (p < code.size() && code[p] == '=') ++p;
			if (p >= code.size() || code[p] != '[') return at;
			const size_t level = p - at - 1;
			for (size_t q = p + 1; q < code.size(); ++q) {
				if (code[q] != ']') continue;
				size_t r = q + 1;
				while (r < code.size() && code[r] == '=') ++r;
				if (r < code.size() && code[r] == ']' && r - q - 1 == level) return r + 1;
				q = r - 1;
			}
			return code.size(); // not closed yet: all the rest
		}

		size_t line_start(std::string_view code, size_t at) {
			const size_t nl = at == 0 ? std::string_view::npos : code.rfind('\n', at - 1);
			return nl == std::string_view::npos ? 0 : nl + 1;
		}

		// The spaces the line that starts at `line` begins with (a tab is one block's).
		int indent_of(std::string_view code, size_t line) {
			int n = 0;
			for (; line < code.size(); ++line) {
				if (code[line] == ' ') ++n;
				else if (code[line] == '\t') n += kCodeIndent;
				else break;
			}
			return n;
		}

		std::string_view word(std::string_view code, const CodeToken& t) { return code.substr(t.from, t.to - t.from); }
		bool counts(const CodeToken& t) { return t.kind == Kind::Keyword || t.kind == Kind::Sign; }
		bool opens(std::string_view w) {
			return w == "function" || w == "then" || w == "do" || w == "repeat" || w == "else" || w == "{" || w == "(";
		}
		bool closes(std::string_view w) {
			return w == "end" || w == "until" || w == "else" || w == "elseif" || w == "}" || w == ")";
		}

	} // namespace

	std::vector<CodeToken> lua_tokens(std::string_view code) {
		std::vector<CodeToken> tokens;
		const size_t n = code.size();
		size_t p = 0;
		const auto add = [&](Kind kind, size_t end) {
			tokens.push_back({ kind, static_cast<int>(p), static_cast<int>(end) });
			p = end;
		};
		while (p < n) {
			const char c = code[p];
			if (blank(c)) {
				++p;
			} else if (c == '-' && p + 1 < n && code[p + 1] == '-') {
				size_t end = long_end(code, p + 2);
				if (end == p + 2) end = std::min(n, code.find('\n', p));
				add(Kind::Comment, end);
			} else if (c == '"' || c == '\'') {
				size_t end = p + 1;
				while (end < n && code[end] != c && code[end] != '\n') end += code[end] == '\\' && end + 1 < n ? 2 : 1;
				add(Kind::String, std::min(n, end < n && code[end] == c ? end + 1 : end));
			} else if (c == '[' && long_end(code, p) != p) {
				add(Kind::String, long_end(code, p));
			} else if (digit(c) || (c == '.' && p + 1 < n && digit(code[p + 1]))) {
				size_t end = p + 1;
				while (end < n) {
					const char d = code[end], before = code[end - 1];
					const bool exponent = (d == '+' || d == '-') && (before == 'e' || before == 'E' || before == 'p' || before == 'P') &&
						!(end >= p + 2 && (code[p + 1] == 'x' || code[p + 1] == 'X') && (before == 'e' || before == 'E'));
					if (!digit(d) && !letter(d) && d != '.' && !exponent) break;
					if (d == '.' && end + 1 < n && code[end + 1] == '.') break; // 1..2 is two numbers joined
					++end;
				}
				add(Kind::Number, end);
			} else if (letter(c)) {
				size_t end = p + 1;
				while (end < n && (letter(code[end]) || digit(code[end]))) ++end;
				const std::string_view w = code.substr(p, end - p);
				if (std::find(std::begin(kKeywords), std::end(kKeywords), w) != std::end(kKeywords)) {
					add(Kind::Keyword, end);
				} else {
					size_t next = end;
					while (next < n && (code[next] == ' ' || code[next] == '\t')) ++next;
					add(next < n && code[next] == '(' ? Kind::Call : Kind::Name, end);
				}
			} else if (beyond_ascii(c)) {
				size_t end = p + 1;
				while (end < n && beyond_ascii(code[end])) ++end; // never half a letter
				add(Kind::Sign, end);
			} else {
				size_t end = p + 1;
				for (const std::string_view sign : kSigns)
					if (code.substr(p, sign.size()) == sign) {
						end = p + sign.size();
						break;
					}
				add(Kind::Sign, end);
			}
		}
		return tokens;
	}

	int indent_after(std::string_view code, int at) {
		code = code.substr(0, std::clamp<size_t>(at, 0, code.size()));
		const size_t line = line_start(code, code.size());
		const int indent = indent_of(code, line);
		int open = 0;
		bool leading = true; // the closing words a line starts with already took it back
		for (const CodeToken& t : lua_tokens(code)) {
			if (t.to <= static_cast<int>(line)) continue;
			if (t.from < static_cast<int>(line)) return indent; // inside a long string or comment
			const std::string_view w = word(code, t);
			const bool closing = counts(t) && closes(w);
			if (closing && !leading) --open;
			if (counts(t) && opens(w)) ++open;
			if (!closing) leading = false;
		}
		return indent + (open > 0 ? kCodeIndent : 0);
	}

	int closing_indent(std::string_view code, int line) {
		std::vector<int> blocks; // how far in each open one starts
		int head = -1;           // the "if" or the "for" whose "then" or "do" is still to come
		for (const CodeToken& t : lua_tokens(code)) {
			const std::string_view w = word(code, t);
			if (t.from >= line) { // the line's first word
				const size_t end = code.find('\n', line);
				const bool on_it = end == std::string_view::npos || t.from < static_cast<int>(end);
				return on_it && counts(t) && closes(w) && !blocks.empty() ? blocks.back() : -1;
			}
			if (!counts(t)) continue;
			const int here = indent_of(code, line_start(code, t.from));
			if (w == "if" || w == "elseif" || w == "for" || w == "while") head = here;
			if (w == "else") continue; // the same block goes on
			if (closes(w) && !blocks.empty()) blocks.pop_back();
			if (opens(w)) {
				const bool headed = (w == "then" || w == "do") && head >= 0;
				blocks.push_back(headed ? head : here);
				if (headed) head = -1;
			}
		}
		return -1;
	}

} // namespace editor::ui
