#include "editor/ui/code_box.hpp"
#include "editor/ui/code_text.hpp"
#include "editor/ui/ui.hpp"

#include <imgui_internal.h> // the text field's state: where it's scrolled to, what Esc goes back to

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string_view>
#include <vector>

namespace editor::ui {

	namespace {

		constexpr float kPadX = 6.0f, kPadY = 10.0f; // around the code, unscaled

		ImVec4 token_colour(CodeToken::Kind kind) {
			using Kind = CodeToken::Kind;
			switch (kind) {
			case Kind::Keyword: return col::accent_text;
			case Kind::Call: return ImVec4(0.530f, 0.770f, 0.960f, 1.0f);
			case Kind::Number: return ImVec4(0.945f, 0.745f, 0.455f, 1.0f);
			case Kind::String: return ImVec4(0.910f, 0.620f, 0.520f, 1.0f);
			case Kind::Comment: return ImVec4(0.470f, 0.640f, 0.520f, 1.0f);
			case Kind::Sign: return col::text_dim;
			default: return col::text;
			}
		}

		// The code's words in their colours, its first line at `at`: those of the lines
		// between `top` and `bottom`.
		void draw_words(ImDrawList* dl, const std::string& code, ImVec2 at, float top, float bottom, CodeLanguage language = CodeLanguage::Lua) {
			const float line_h = ImGui::GetFontSize();
			const char* text = code.c_str();
			size_t start = 0; // the line's first byte,
			int line = 0;     // its number, from 0,
			size_t done = 0;  // and what of it is drawn already, up to x
			float x = at.x;
			for (const CodeToken& t : code_tokens(code, language)) {
				const ImU32 colour = ImGui::GetColorU32(token_colour(t.kind));
				size_t from = t.from;
				const size_t to = t.to;
				while (from < to) {
					for (size_t nl = code.find('\n', start); nl != std::string::npos && nl < from; nl = code.find('\n', start)) {
						start = done = nl + 1;
						x = at.x;
						++line;
					}
					const size_t end = std::min(to, code.find('\n', from)); // of this line's part
					const float y = at.y + static_cast<float>(line) * line_h;
					if (y > bottom) return;
					if (y + line_h >= top) {
						x += ImGui::CalcTextSize(text + done, text + from).x;
						dl->AddText(ImVec2(x, y), colour, text + from, text + end);
						x += ImGui::CalcTextSize(text + from, text + end).x;
						done = end;
					}
					from = end + 1; // past the line's end, in a text or a comment that goes on
				}
			}
		}

		// ---- typing --------------------------------------------------------------

		struct Typing {
			std::string* code = nullptr;
			bool tab = false, back = false;  // Tab, or Shift+Tab
			bool enter = false;              // a new line, by its key
			bool typed = false;              // something else, letter by letter
			bool erased = false;             // Backspace
			int home = -1;                   // Home, from here
		};

		std::string_view all(const ImGuiInputTextCallbackData* data) { return { data->Buf, static_cast<size_t>(data->BufTextLen) }; }

		int line_start(const ImGuiInputTextCallbackData* data, int at) {
			while (at > 0 && data->Buf[at - 1] != '\n') --at;
			return at;
		}
		int spaces_at(const ImGuiInputTextCallbackData* data, int at) {
			int n = 0;
			while (at + n < data->BufTextLen && data->Buf[at + n] == ' ') ++n;
			return n;
		}
		void insert_spaces(ImGuiInputTextCallbackData* data, int at, int n) {
			const std::string spaces(static_cast<size_t>(std::max(n, 0)), ' ');
			data->InsertChars(at, spaces.c_str(), spaces.c_str() + spaces.size());
		}

		// The lines selected (or the caret's) a block further in, or a block back out; the
		// selection stays on what it was on.
		void shift_lines(ImGuiInputTextCallbackData* data, bool in) {
			const bool selected = data->HasSelection();
			int from = selected ? std::min(data->SelectionStart, data->SelectionEnd) : data->CursorPos;
			int to = selected ? std::max(data->SelectionStart, data->SelectionEnd) : data->CursorPos;
			std::vector<int> lines{ line_start(data, from) };
			for (int p = lines.front(); p < to; ++p)
				if (data->Buf[p] == '\n' && p + 1 < to) lines.push_back(p + 1);
			for (auto it = lines.rbegin(); it != lines.rend(); ++it) { // the last first: the others stay put
				const int at = *it, spaces = spaces_at(data, at);
				int moved = 0;
				if (in) {
					if (at + spaces >= data->BufTextLen || data->Buf[at + spaces] == '\n') continue; // a blank line
					insert_spaces(data, at, kCodeIndent);
					moved = kCodeIndent;
				} else {
					moved = -std::min(spaces, kCodeIndent);
					if (moved == 0) continue;
					data->DeleteChars(at, -moved);
				}
				if (from > at || (from == at && !selected)) from = std::max(at, from + moved);
				if (to > at || !selected) to = std::max(at, to + moved);
			}
			data->SelectionStart = from;
			data->SelectionEnd = data->CursorPos = to;
		}

		int on_typing(ImGuiInputTextCallbackData* data) {
			Typing& t = *static_cast<Typing*>(data->UserData);
			if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
				t.code->resize(static_cast<size_t>(data->BufTextLen));
				data->Buf = t.code->data();
				return 0;
			}
			if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
				// What's pasted comes through here too, with its Ctrl (alone: AltGr is Ctrl and Alt).
				const ImGuiIO& io = ImGui::GetIO();
				if ((io.KeyCtrl && !io.KeyAlt) || ImGui::IsKeyPressed(ImGuiKey_Insert)) return 0;
				if (data->EventChar == '\t') {
					t.tab = true;
					return 1; // spaces go in its place, below
				}
				(data->EventChar == '\n' ? t.enter : t.typed) = true;
				return 0;
			}

			// The code as the keys left it.
			if (t.home >= 0) {
				const int line = line_start(data, data->CursorPos), word = line + spaces_at(data, line);
				data->CursorPos = data->SelectionEnd = t.home == word ? line : word;
				if (!ImGui::GetIO().KeyShift) data->SelectionStart = data->CursorPos;
			}
			if (t.tab && !data->HasSelection()) {
				const int column = data->CursorPos - line_start(data, data->CursorPos);
				insert_spaces(data, data->CursorPos, kCodeIndent - column % kCodeIndent);
			} else if (t.tab || t.back) {
				shift_lines(data, t.tab);
			}
			if (data->EventFlag != ImGuiInputTextFlags_CallbackEdit) return 0;
			for (int i = data->BufTextLen - 1; i >= 0; --i) { // tabs come only with what's pasted
				if (data->Buf[i] != '\t') continue;
				data->DeleteChars(i, 1);
				insert_spaces(data, i, kCodeIndent);
			}
			const int at = data->CursorPos, line = line_start(data, at);
			const int spaces = std::min(spaces_at(data, line), at - line);
			if (t.enter && at == line && at > 0) {
				const int closing = closing_indent(all(data), line);
				insert_spaces(data, at, closing >= 0 ? closing : indent_after(all(data), at - 1));
			} else if (t.typed) {
				static constexpr std::string_view kClosing[] = { "end", "else", "elseif", "until", "}", ")" };
				const std::string_view word = all(data).substr(static_cast<size_t>(line + spaces), static_cast<size_t>(at - line - spaces));
				if (std::find(std::begin(kClosing), std::end(kClosing), word) != std::end(kClosing)) {
					const int to = closing_indent(all(data), line);
					if (to >= 0 && to != spaces) {
						data->DeleteChars(line, spaces);
						insert_spaces(data, line, to);
					}
				}
			} else if (t.erased && spaces == at - line && spaces % kCodeIndent != 0) {
				data->DeleteChars(line, spaces % kCodeIndent);
			}
			return 0;
		}

	} // namespace

	float code_box_height(int lines) {
		const float s = ui_scale();
		return std::round(kFontSizeCode * s) * static_cast<float>(lines) + 2.0f * kPadY * s;
	}

	bool code_box(const char* name, std::string& code, const ImVec2& size, const CodeBox& options) {
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		if (window->SkipItems) return false;
		const float s = ui_scale();
		const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
		const ImVec2 pad(std::floor(kPadX * s), std::floor(kPadY * s));
		const ImGuiID id = window->GetID(name);
		ImDrawList* back = ImGui::GetWindowDrawList(); // under the field's own
		back->AddRectFilled(p, q, ImGui::GetColorU32(col::chrome), 6.0f * s);

		ImGui::PushFont(code_font(), kFontSizeCode);
		const float line_h = ImGui::GetFontSize();
		const float digits = ImGui::CalcTextSize("00").x;
		const float gutter = std::floor(digits + 24.0f * s);

		Typing typing;
		typing.code = &code;
		ImGuiInputTextState* state = ImGui::GetInputTextState(id);
		if (state && ImGui::GetActiveID() == id && !options.read_only) {
			// Another code in its place while it was being written.
			if (code != std::string_view(state->TextA.Data, static_cast<size_t>(state->TextLen))) state->ReloadUserBufAndKeepSelection();
			// Esc would go back to the code as it was on coming in: that's this one.
			if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				state->TextToRevertTo.resize(state->TextLen + 1);
				std::memcpy(state->TextToRevertTo.Data, state->TextA.Data, static_cast<size_t>(state->TextLen) + 1);
			}
			// Shift+Tab is the box's too, not a step to the widget before.
			ImGui::SetKeyOwner(ImGuiKey_Tab, id);
			typing.back = ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_Tab, ImGuiInputFlags_Repeat, id);
			typing.erased = !ImGui::GetIO().KeyCtrl && !state->HasSelection() && ImGui::IsKeyPressed(ImGuiKey_Backspace);
			if (!ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Home)) typing.home = state->GetCursorPos();
		}

		ImGui::SetCursorScreenPos(ImVec2(p.x + gutter, p.y));
		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f)); // its words are drawn below, in their colours
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
		ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize;
		if (options.read_only) flags |= ImGuiInputTextFlags_ReadOnly;
		else flags |= ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_CallbackEdit | ImGuiInputTextFlags_CallbackAlways;
		const bool changed = ImGui::InputTextMultiline(name, code.data(), code.capacity() + 1, ImVec2(size.x - gutter, size.y), flags, on_typing, &typing);
		const bool active = ImGui::IsItemActive();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(2);

		// The field is a window of its own: where it has the code's first letter now.
		ImGuiWindow* field = nullptr;
		for (int i = window->DC.ChildWindows.Size - 1; i >= 0 && !field; --i)
			if (window->DC.ChildWindows[i]->ChildId == id) field = window->DC.ChildWindows[i];
		if (field) {
			state = ImGui::GetInputTextState(id);
			const ImVec2 at(field->Pos.x + pad.x - (active && state ? state->Scroll.x : 0.0f), field->Pos.y + pad.y - field->Scroll.y);
			const ImRect clip = field->InnerClipRect;
			const float top = clip.Min.y, bottom = clip.Max.y;
			field->DrawList->PushClipRect(clip.Min, clip.Max);
			draw_words(field->DrawList, code, at, top, bottom);
			field->DrawList->PopClipRect();

			back->PushClipRect(ImVec2(p.x, top), ImVec2(q.x, bottom), true);
			const ImVec4 wrong(0.93f, 0.43f, 0.43f, 1.0f);
			const int lines = 1 + static_cast<int>(std::count(code.begin(), code.end(), '\n'));
			if (options.marked > 0) {
				const float y = at.y + static_cast<float>(std::min(options.marked, lines) - 1) * line_h;
				back->AddRectFilled(ImVec2(p.x + s, y), ImVec2(q.x - s, y + line_h), ImGui::GetColorU32(col::alpha(wrong, 0.16f)));
				back->AddRectFilled(ImVec2(p.x + s, y), ImVec2(p.x + 4.0f * s, y + line_h), ImGui::GetColorU32(wrong));
			}
			const int first = std::max(0, static_cast<int>((top - at.y) / line_h));
			for (int i = first; i < lines && at.y + static_cast<float>(i) * line_h < bottom; ++i) {
				char number[16];
				std::snprintf(number, sizeof number, "%2d", i + 1);
				const float w = ImGui::CalcTextSize(number).x;
				back->AddText(ImVec2(p.x + gutter - 10.0f * s - w, at.y + static_cast<float>(i) * line_h),
					ImGui::GetColorU32(i + 1 == options.marked ? wrong : col::text_faint), number);
			}
			back->PopClipRect();
		}
		ImGui::PopFont();
		back->AddRect(p, q, ImGui::GetColorU32(active && !options.read_only ? col::alpha(col::accent, 0.8f) : col::alpha(col::text_faint, 0.35f)), 6.0f * s);
		return changed;
	}

	void code_text(const std::string& code) {
		ImGui::PushFont(code_font(), kFontSizeCode);
		const ImVec2 at = ImGui::GetCursorScreenPos();
		const ImVec2 size = ImGui::CalcTextSize(code.c_str(), code.c_str() + code.size());
		draw_words(ImGui::GetWindowDrawList(), code, at, at.y, at.y + size.y);
		ImGui::PopFont();
		ImGui::Dummy(size);
	}

	void code_block(const std::string& code, CodeLanguage language, const std::string& from, float width) {
		const float s = ui_scale();
		const ImVec2 pad(std::floor(14.0f * s), std::floor(11.0f * s));
		const ImVec2 p(std::floor(ImGui::GetCursorScreenPos().x), std::floor(ImGui::GetCursorScreenPos().y));

		ImGui::PushFont(code_font(), kFontSizeCode);
		const float longest = ImGui::CalcTextSize(code.c_str(), code.c_str() + code.size()).x, room = width - 2.0f * pad.x;
		ImGui::PopFont();
		const float letters = longest > room ? std::max(10.0f, std::floor(kFontSizeCode * room / longest)) : kFontSizeCode;
		ImGui::PushFont(code_font(), letters);
		const float line_h = ImGui::GetFontSize();
		ImGui::PopFont();
		const float caption_h = std::floor(kFontSizeSmall * s), gap = std::floor(6.0f * s);
		const float lines = static_cast<float>(1 + std::count(code.begin(), code.end(), '\n'));
		const ImVec2 size(width, std::ceil(2.0f * pad.y + caption_h + gap + lines * line_h));

		ImDrawList* dl = ImGui::GetWindowDrawList();
		const ImVec2 q(p.x + size.x, p.y + size.y);
		dl->AddRectFilled(p, q, ImGui::GetColorU32(col::chrome), 6.0f * s);
		dl->AddRect(p, q, ImGui::GetColorU32(col::alpha(col::text_faint, 0.35f)), 6.0f * s);
		ImGui::PushFont(nullptr, kFontSizeSmall);
		const ImU32 faint = ImGui::GetColorU32(col::text_faint);
		dl->AddText(ImVec2(p.x + pad.x, p.y + pad.y), faint, language == CodeLanguage::Lua ? "Lua" : "GLSL");
		if (!from.empty()) dl->AddText(ImVec2(q.x - pad.x - ImGui::CalcTextSize(from.c_str()).x, p.y + pad.y), faint, from.c_str());
		ImGui::PopFont();
		ImGui::PushFont(code_font(), letters);
		draw_words(dl, code, ImVec2(p.x + pad.x, p.y + pad.y + caption_h + gap), p.y, q.y, language);
		ImGui::PopFont();
		ImGui::Dummy(size);
	}

} // namespace editor::ui
