#include "editor/learn/code_view.hpp"
#include "editor/ui/code_box.hpp"
#include "editor/ui/i18n.hpp"
#include "editor/ui/rich_text.hpp"
#include "editor/ui/ui.hpp"

#include <imgui_internal.h> // RegisterUserTexture, and how much of the page is seen

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>

namespace editor {

	namespace {

		namespace col = ui::col;
		using State = lessons::CodeResult::State;
		using Painter = lessons::CodePainter;

		// The picture has as many pixels as its place on the page, up to these; on a much
		// bigger page each takes more of the screen's. Its texture is always the same.
		constexpr int kAcross = 960, kDown = 540;

		constexpr double kPatience = 0.7;  // seconds without typing till a mistake is told

		constexpr ImVec4 kRight(0.36f, 0.78f, 0.52f, 1.0f), kWrong(0.93f, 0.43f, 0.43f, 1.0f), kWhy(0.93f, 0.66f, 0.52f, 1.0f);

		int line_count(const std::string& code) { return 1 + static_cast<int>(std::count(code.begin(), code.end(), '\n')); }

		// "Line 12: ..." (a mistake of no line in particular, without it).
		std::string told(const lessons::CodeError& e) {
			return e.line > 0 ? "**" + fmt(tr("Line %d:"), e.line) + "** " + e.text : e.text;
		}

	} // namespace

	CodeView::CodeView() = default;

	CodeView::~CodeView() {
		if (!m_Picture) return;
		// (Its copy in the graphics card is ImGui's backend's to free.)
		if (ImGui::GetCurrentContext()) ImGui::UnregisterUserTexture(m_Picture);
		IM_DELETE(m_Picture);
	}

	void CodeView::reset() {
		m_Id.clear();
		m_Text.clear();
		m_Before.clear();
		m_Solution = false;
		m_Run.reset();
		m_Waiting.reset();
		m_Ran.clear();
		m_Drawn.clear();
		m_Painter.clear();
		m_Seconds = 0.0f;
		m_TaskH = 0.0f;
	}

	void CodeView::run(const lessons::CodeExercise& exercise) {
		const std::string& now = code(exercise);
		const double time = ImGui::GetTime();
		if (!m_Run || now != m_Ran) {
			auto run = std::make_unique<Run>(exercise, now);
			m_Ran = now;
			m_Typed = time;
			m_Waiting = std::move(run);
			if (m_Run && m_Waiting->error()) return; // half a line, most of the time
		} else if (!m_Waiting || time - m_Typed < kPatience) {
			return;
		}
		m_Run = std::move(m_Waiting);
		// The same code with other comments or blanks draws the same picture.
		std::string bare = lessons::bare_code(now);
		if (!m_Run->draws() || bare == m_Drawn) return;
		m_Drawn = std::move(bare);
		m_Painter.start(exercise, now, m_Columns, m_Rows);
	}

	void CodeView::take_picture() {
		m_DrawnAt = ImGui::GetFrameCount();
		const int columns = m_Painter.columns(), rows = m_Painter.rows();
		if (m_Painter.update()) {
			const std::vector<std::uint32_t>& pixels = m_Painter.picture();
			for (int y = 0; y < rows; ++y)
				std::memcpy(m_Picture->GetPixelsAt(0, y), &pixels[static_cast<size_t>(y) * static_cast<size_t>(columns)], static_cast<size_t>(columns) * sizeof(std::uint32_t));
			if (m_Picture->Status == ImTextureStatus_OK) m_Picture->SetStatus(ImTextureStatus_WantUpdates);
		}
		if (m_Painter.seconds() > 0.0f) m_Seconds = m_Painter.seconds();
		// The painter only knows which pixel has no colour: asked again here, the code says why.
		if (const int without = m_Painter.without(); without >= 0 && m_Run->draws() && !m_Run->pixel_error()) {
			const auto [u, v] = Painter::place(without % columns, without / columns, columns, rows);
			float rgb[3];
			m_Run->pixel(u, v, rgb);
		}
	}

	CodeView::Changed CodeView::draw(const lessons::CodeExercise& exercise, const std::string& task, Written& mine, float width, float height) {
		const float s = ui::ui_scale();
		if (m_Id != exercise.id()) {
			reset();
			m_Id = exercise.id();
			m_Start = exercise.start;
			m_Text = mine.code.empty() ? exercise.start : mine.code;
		} else if (m_Start != exercise.start) {
			// In another language: the start's comments are, the reader's own code isn't touched.
			if (m_Text == m_Start) m_Text = exercise.start;
			m_Start = exercise.start;
		}
		if (m_Language != i18n::language()) {
			m_Language = i18n::language();
			m_Run.reset(); // what it says is in the other one
		}
		if (!m_Picture) {
			m_Picture = IM_NEW(ImTextureData)();
			m_Picture->Create(ImTextureFormat_RGBA32, kAcross, kDown);
			ImGui::RegisterUserTexture(m_Picture);
		}

		// Where everything goes: the picture with its checks beside it if there's room (else
		// they go under the code), the code, what's said of it, what's open under it (Lua's
		// summary, or the code given), and the task. In a given height the code takes what's
		// left. The picture gives way, down to the checks' height, for the code to be read
		// under it without scrolling. Without checks it has all the width; and in a column
		// with the step's words under it, it all gives way for the first of them to be seen
		// (an exercise says what to do in its task).
		const ImVec2 at(std::floor(ImGui::GetCursorScreenPos().x), std::floor(ImGui::GetCursorScreenPos().y));
		const float small = ImGui::GetTextLineHeight();
		const float gap = 14.0f * s, header_h = ImGui::GetFrameHeight() + 2.0f * s, notes_h = 2.0f * small + 10.0f * s;
		const bool goal = exercise.has_goal(), beside = goal && width >= 560.0f * s;
		if (!goal && height <= 0.0f) height = std::max(ImGui::GetCurrentWindow()->InnerRect.GetHeight() - 8.5f * small, 20.0f * small);
		const float under_code = notes_h + (m_TaskH > 0.0f ? m_TaskH : goal ? 112.0f * s : ImGui::GetFrameHeight());
		// The checks have room for the longest of what they say, so that nothing moves with it.
		const float checks_h = goal ? small + 12.0f * s + static_cast<float>(exercise.checks.size()) * ImGui::GetTextLineHeightWithSpacing() + 4.0f * 1.42f * small : 0.0f;
		const int lines = std::max(line_count(exercise.start), line_count(exercise.solution)) + 2;
		float code_h = ui::code_box_height(std::clamp(lines, 12, 26));
		if (exercise.given.empty() && m_Panel == Panel::Given) m_Panel = Panel::None;
		ImVec2 picture(0.0f, 0.0f);
		if (exercise.draws) {
			const float code_least = ui::code_box_height(goal ? 8 : std::clamp(lines, 8, 14));
			const float room = (height > 0.0f ? height - under_code - code_least : ImGui::GetCurrentWindow()->InnerRect.GetHeight() - code_h) - gap - header_h;
			float w = std::min(beside ? width * 0.62f : width, std::max(room, beside ? checks_h : 0.0f) * 16.0f / 9.0f);
			w = std::max(w, 160.0f * s);
			int zoom = static_cast<int>(std::ceil(w / static_cast<float>(kAcross)));
			// A little over what it can have, it's better with all its pixels than bigger.
			if (zoom > 1 && w < 0.75f * static_cast<float>(kAcross * zoom)) w = static_cast<float>(kAcross * --zoom);
			const int columns = static_cast<int>(w) / zoom, rows = std::min(columns * 9 / 16, kDown);
			if (columns != m_Columns || rows != m_Rows) {
				m_Columns = columns;
				m_Rows = rows;
				m_Drawn.clear(); // all of it again
				m_Ran.clear();
			}
			m_Zoom = zoom;
			picture = ImVec2(static_cast<float>(columns * zoom), static_cast<float>(rows * zoom));
		}

		run(exercise);
		if (exercise.draws) take_picture();

		float y = at.y;
		if (exercise.draws) {
			ImGui::SetCursorScreenPos(ImVec2(at.x + (beside ? 0.0f : std::floor((width - picture.x) * 0.5f)), at.y));
			draw_picture(picture);
			y += picture.y;
		}
		if (goal && (beside || !exercise.draws)) {
			const float x = exercise.draws ? at.x + picture.x + 22.0f * s : at.x;
			y = std::max(y, at.y + checks_h);
			ImGui::SetCursorScreenPos(ImVec2(x, at.y));
			ImGui::BeginChild("##Checks", ImVec2(at.x + width - x, y - at.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
			draw_checks(exercise, ImGui::GetContentRegionAvail().x);
			ImGui::EndChild();
		}
		y += gap;

		const bool panel = m_Panel != Panel::None;
		float panel_h = 0.0f;
		if (m_Panel == Panel::Summary) panel_h = m_SummaryH > 0.0f ? m_SummaryH : 270.0f * s;
		if (m_Panel == Panel::Given) panel_h = ui::code_box_height(std::min(line_count(exercise.given), 24));
		if (height > 0.0f) {
			// The code given can be scrolled: it leaves the reader's the lines it takes.
			const float room = std::floor(at.y + height - under_code - y - header_h);
			const float least = ui::code_box_height(m_Panel == Panel::Given ? std::clamp(lines, 6, 10) : 6);
			if (panel) panel_h = std::clamp(room - least - gap, 60.0f * s, panel_h);
			code_h = std::max(least, room - (panel ? panel_h + gap : 0.0f));
		}
		ImGui::SetCursorScreenPos(ImVec2(at.x, y));
		draw_code(exercise, width, code_h);
		y += header_h + code_h;
		ImGui::SetCursorScreenPos(ImVec2(at.x, y));
		draw_notes(width, notes_h);
		y += notes_h;
		if (panel) {
			ImGui::SetCursorScreenPos(ImVec2(at.x, y));
			if (m_Panel == Panel::Summary) draw_summary(width, panel_h);
			else draw_given(exercise, width, panel_h);
			y += panel_h + gap;
		}
		if (goal && exercise.draws && !beside) {
			ImGui::SetCursorScreenPos(ImVec2(at.x, y));
			ImGui::BeginGroup();
			draw_checks(exercise, width);
			ImGui::EndGroup();
			y += ImGui::GetItemRectSize().y + gap;
		}
		ImGui::SetCursorScreenPos(ImVec2(at.x, y));
		if (goal) draw_task(task, mine, width);
		else draw_play(width);

		// What changed, for the editor to keep.
		Changed changed;
		const std::string keep = m_Text == m_Start ? std::string() : m_Text;
		if (keep != mine.code) {
			mine.code = keep;
			changed.code = true;
		}
		if (!mine.solved && !m_Solution && !m_Waiting && m_Ran == m_Text && m_Run->solved()) mine.solved = changed.solved = true;
		return changed;
	}

	void CodeView::draw_picture(ImVec2 size) {
		const float s = ui::ui_scale();
		const ImVec2 at = ImGui::GetCursorScreenPos(), to(at.x + size.x, at.y + size.y);
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const bool live = m_Run->draws();
		dl->AddRectFilled(at, to, ImGui::GetColorU32(col::chrome), 6.0f * s);
		if (!m_Painter.picture().empty() && m_Picture->TexID != ImTextureID_Invalid) {
			dl->AddImageRounded(m_Picture->GetTexRef(), at, to, ImVec2(0.0f, 0.0f),
				ImVec2(static_cast<float>(m_Painter.columns()) / kAcross, static_cast<float>(m_Painter.rows()) / kDown),
				live ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 80), 6.0f * s); // faded: it's of the code that ran last
		} else if (!live) {
			const char* words = tr("There's no picture until the code runs.");
			const ImVec2 ts = ImGui::CalcTextSize(words);
			dl->AddText(ImVec2(at.x + (size.x - ts.x) * 0.5f, at.y + (size.y - ts.y) * 0.5f), ImGui::GetColorU32(col::text_faint), words);
		}
		ImGui::Dummy(size);
		if (!live || !ImGui::IsItemHovered()) return;

		// The pixel under the mouse, and what the code gives there.
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		const float zoom = static_cast<float>(m_Zoom);
		const int x = std::clamp(static_cast<int>((mouse.x - at.x) / zoom), 0, m_Columns - 1);
		const int y = std::clamp(static_cast<int>((mouse.y - at.y) / zoom), 0, m_Rows - 1);
		const ImVec2 p(at.x + static_cast<float>(x) * zoom, at.y + static_cast<float>(y) * zoom), q(p.x + zoom, p.y + zoom);
		dl->AddRect(ImVec2(p.x - 3.0f * s, p.y - 3.0f * s), ImVec2(q.x + 3.0f * s, q.y + 3.0f * s), IM_COL32(20, 20, 26, 255), 0.0f, 0, 3.0f * s);
		dl->AddRect(ImVec2(p.x - 2.0f * s, p.y - 2.0f * s), ImVec2(q.x + 2.0f * s, q.y + 2.0f * s), IM_COL32_WHITE, 0.0f, 0, 1.5f * s);
		const auto [u, v] = Painter::place(x, y, m_Columns, m_Rows);
		const Run::Probe probe = m_Run->probe(u, v);
		if (!ImGui::BeginTooltip()) return;
		ui::caps(fmt(tr("Pixel %d, %d"), x, y).c_str());
		if (probe.error) {
			ui::RichStyle why;
			why.color = ImGui::GetColorU32(kWhy);
			ui::rich_text(told(*probe.error).c_str(), 340.0f * s, why);
		} else {
			std::string lines;
			for (const Run::Answer& a : probe.answers) lines += (lines.empty() ? "" : "\n") + a.name + " = " + a.value;
			ui::code_text(lines);
		}
		ImGui::EndTooltip();
	}

	void CodeView::draw_checks(const lessons::CodeExercise& exercise, float width) {
		const float s = ui::ui_scale();
		const int count = static_cast<int>(exercise.checks.size()), passed = m_Run->passed();
		ui::caps(fmt(tr(ICON_FA_LIST_CHECK, "CHECKS: %d of %d"), passed, count).c_str(), passed == count ? col::success : col::accent_text);
		ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
		const float x = ImGui::GetCursorPosX(), indent = 24.0f * s;
		bool explained = false; // the first that doesn't pass says why: one thing at a time
		for (int i = 0; i < count; ++i) {
			const lessons::CodeCheck& check = exercise.checks[i];
			const lessons::CodeResult& r = m_Run->results()[i];
			const bool ok = r.state == State::Passed, not_run = r.state == State::Skipped;
			ImGui::PushID(i);
			ImGui::BeginGroup();
			ImGui::TextColored(ok ? kRight : not_run ? col::text_faint : kWrong, "%s", ok ? ICON_FA_CHECK : not_run ? ICON_FA_MINUS : ICON_FA_XMARK);
			ImGui::SameLine();
			ImGui::SetCursorPosX(x + indent);
			ImGui::PushTextWrapPos(x + width);
			ImGui::PushStyleColor(ImGuiCol_Text, not_run ? col::text_faint : ok ? col::text_dim : col::text);
			ImGui::TextWrapped("%s", check.name.c_str());
			ImGui::PopStyleColor();
			ImGui::PopTextWrapPos();
			ImGui::EndGroup();
			if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
				ui::code_text(check.call);
				const std::string words = ok || not_run || r.state == State::Broken ? fmt(tr("It has to give `%s`."), check.answer.c_str())
					: fmt(tr("It has to give `%s`, and it gives `%s`."), check.answer.c_str(), r.given.c_str());
				ui::rich_text(words.c_str(), 420.0f * s);
				ImGui::EndTooltip();
			}
			if (!explained && !ok && !not_run) {
				explained = true;
				std::string why;
				if (r.state == State::Failed) why = fmt(tr("Your code gives `%s`."), r.given.c_str()) + (r.hint.empty() ? "" : " " + r.hint);
				else if (r.error.line > 0) why = fmt(tr("It stops in line %d: see below the code."), r.error.line);
				else why = r.error.text;
				ui::RichStyle style;
				style.color = ImGui::GetColorU32(kWhy);
				ImGui::SetCursorPosX(x + indent);
				ui::rich_text(why.c_str(), width - indent, style);
				ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
			}
			ImGui::PopID();
		}
	}

	void CodeView::draw_code(const lessons::CodeExercise& exercise, float width, float height) {
		const ImVec2 at = ImGui::GetCursorScreenPos();
		ImGui::AlignTextToFramePadding();
		ui::caps(m_Solution ? tr(ICON_FA_LIGHTBULB, "A SOLUTION") : tr(ICON_FA_CODE, "YOUR CODE"), col::accent_text);
		// What there is to look at under it, from the right end.
		float right = at.x + width;
		const auto toggle = [&](const char* label, Panel panel) {
			right -= ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
			ImGui::SetCursorScreenPos(ImVec2(right, at.y));
			if (ui::button(label, m_Panel == panel ? ui::Kind::Secondary : ui::Kind::Ghost)) m_Panel = m_Panel == panel ? Panel::None : panel;
			right -= ImGui::GetStyle().ItemSpacing.x;
		};
		toggle(tr(ICON_FA_BOOK, "Lua in ten lines"), Panel::Summary);
		if (!exercise.given.empty()) {
			toggle(tr(ICON_FA_PUZZLE_PIECE, "Already written"), Panel::Given);
			ui::tooltip(tr("The functions your code can call without writing them"));
		}

		ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ImGui::GetFrameHeight() + 2.0f * ui::ui_scale()));
		const ImVec2 size(width, height);
		ui::CodeBox box;
		box.read_only = m_Solution;
		// (While it's being typed the line may be another by now.)
		const auto& error = m_Run->error() ? m_Run->error() : m_Run->pixel_error();
		if (error && !m_Waiting) box.marked = error->line;
		if (m_Solution) {
			std::string solution = exercise.solution;
			ui::code_box("##Solution", solution, size, box);
		} else {
			ui::code_box("##Code", m_Text, size, box);
		}
	}

	void CodeView::draw_notes(float width, float height) {
		const float s = ui::ui_scale();
		const ImVec2 at = ImGui::GetCursorScreenPos();
		ImGui::SetCursorScreenPos(ImVec2(at.x + 2.0f * s, at.y + 5.0f * s));
		const auto& error = m_Run->error() ? m_Run->error() : m_Run->pixel_error();
		if (error) {
			ImGui::PushClipRect(at, ImVec2(at.x + width, at.y + height), true);
			ui::RichStyle why;
			why.color = ImGui::GetColorU32(kWhy);
			why.alpha = m_Waiting ? 0.5f : 1.0f; // it's being seen to
			ui::rich_text(told(*error).c_str(), width - 4.0f * s, why);
			ImGui::PopClipRect();
		} else if (m_Seconds > 0.0f && m_Run->draws()) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			ImGui::TextColored(col::text_faint, "%s",
				fmt(tr("%d by %d pixels, your code called once for each: %.2f s"), m_Columns, m_Rows, m_Seconds).c_str());
			ImGui::PopFont();
		}
	}

	void CodeView::again() {
		if (m_Text != m_Start) m_Before = std::exchange(m_Text, m_Start);
		else m_Text = std::exchange(m_Before, std::string());
	}
	const char* CodeView::again_label() const {
		return m_Text == m_Start && !m_Before.empty() ? tr(ICON_FA_ROTATE_RIGHT, "Bring my code back") : tr(ICON_FA_ROTATE_LEFT, "Start again");
	}

	void CodeView::draw_play(float width) {
		const float s = ui::ui_scale(), x = ImGui::GetCursorPosX();
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(col::text_dim, "%s", tr("There's nothing to solve here: change what you like and see what it draws."));
		ImGui::PopFont();
		const char* label = again_label();
		const float button_w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
		if (ImGui::GetItemRectSize().x + 20.0f * s + button_w <= width) ImGui::SameLine(x + width - button_w);
		ImGui::BeginDisabled(m_Text == m_Start && m_Before.empty());
		if (ui::button(label)) again();
		ImGui::EndDisabled();
		m_TaskH = ImGui::GetFrameHeight();
	}

	void CodeView::draw_task(const std::string& task, const Written& mine, float width) {
		const float s = ui::ui_scale();
		const bool solved = !m_Solution && m_Run->solved();
		const ImVec4 tint = solved ? col::success : col::accent;
		ImGui::PushStyleColor(ImGuiCol_ChildBg, col::alpha(tint, 0.10f));
		ImGui::PushStyleColor(ImGuiCol_Border, col::alpha(tint, 0.55f));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f * s);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * s, 12.0f * s));
		ImGui::BeginChild("##Task", ImVec2(width, 0.0f),
			ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
		ui::caps(solved ? tr(ICON_FA_CIRCLE_CHECK, "SOLVED") : tr(ICON_FA_PEN_TO_SQUARE, "YOUR TURN"), solved ? col::success : col::accent_text);
		ui::RichStyle words;
		words.size = ImGui::GetFontSize() * 1.1f;
		ui::rich_text(task.c_str(), ImGui::GetContentRegionAvail().x, words);
		ImGui::Spacing();

		const char* status = m_Solution ? tr("One way to do it: yours can be another.")
			: solved ? tr("That's it.")
			: mine.solved ? tr("Solved before: it's checked again as you type.")
			: tr("Type: it checks itself.");
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		const float status_w = ImGui::CalcTextSize(status).x;
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(solved ? col::success : col::text_dim, "%s", status);
		ImGui::PopFont();

		// Its buttons, at the right end (or on a line of their own).
		const char* label = again_label();
		const char* show = m_Solution ? tr(ICON_FA_ARROW_LEFT, "Back to my code") : tr(ICON_FA_LIGHTBULB, "See a solution");
		const float pad = ImGui::GetStyle().FramePadding.x * 2.0f, between = 8.0f * s;
		const float buttons_w = (m_Solution ? 0.0f : ImGui::CalcTextSize(label).x + pad + between) + ImGui::CalcTextSize(show).x + pad;
		const float inner = ImGui::GetContentRegionAvail().x, x = ImGui::GetCursorPosX();
		if (status_w + 20.0f * s + buttons_w <= inner) ImGui::SameLine(x + inner - buttons_w);
		if (!m_Solution) {
			ImGui::BeginDisabled(m_Text == m_Start && m_Before.empty());
			if (ui::button(label)) again();
			ImGui::EndDisabled();
			ImGui::SameLine(0.0f, between);
		}
		if (ui::button(show)) m_Solution = !m_Solution;
		ImGui::EndChild();
		m_TaskH = ImGui::GetItemRectSize().y;
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(2);
	}

	void CodeView::draw_summary(float width, float most) {
		static constexpr struct {
			const char* code;
			const char* note;
		} kLines[] = {
			{ "local x = 2", N_("a name for a value; x = 3 gives it another") },
			{ "if x ~= 3 and x > 0 then", N_("also == < <= or not") },
			{ "  x = 0", nullptr },
			{ "else", N_("or elseif ... then") },
			{ "  x = nil", N_("no value at all") },
			{ "end", nullptr },
			{ "for i = 1, 10 do x = i end", N_("i is 1, then 2... up to 10") },
			{ "function half(a) return a / 2 end", N_("half(6) gives 3") },
			{ "local v = vec3(1, 0, 2)", "v.x, 2 * v, v + v" },
			{ "local list = { 7, 9 }", N_("list[1] is 7, and #list, how many") },
		};
		const float s = ui::ui_scale();
		ImGui::PushStyleColor(ImGuiCol_ChildBg, col::alpha(col::field, 0.5f));
		ImGui::PushStyleColor(ImGuiCol_Border, col::alpha(col::text_faint, 0.35f));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f * s);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * s, 10.0f * s));
		// (Its own height is what's in it, taken once it's drawn; less, and it scrolls.)
		ImGui::BeginChild("##Summary", ImVec2(width, most), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
		const float top = ImGui::GetCursorPosY();
		size_t column = 0;
		for (const auto& line : kLines) column = std::max(column, std::strlen(line.code) + 2);
		std::string code;
		for (const auto& line : kLines) {
			code += (code.empty() ? "" : "\n") + std::string(line.code);
			if (line.note) code += std::string(column - std::strlen(line.code), ' ') + "-- " + tr(line.note);
		}
		ui::code_text(code);
		ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		ImGui::TextColored(col::text_dim, "%s", tr("And these, ready to use:"));
		ImGui::PopFont();

		// As many as fit in each line.
		ImGui::PushFont(ui::code_font(), ui::kFontSizeCode);
		const size_t fit = static_cast<size_t>(ImGui::GetContentRegionAvail().x / ImGui::CalcTextSize("0").x);
		ImGui::PopFont();
		std::string calls;
		size_t in_line = 0;
		for (const std::string& call : lessons::kCodeCalls) {
			const bool fits = in_line > 0 && in_line + 3 + call.size() <= fit;
			calls += (calls.empty() ? "" : fits ? "   " : "\n") + call;
			in_line = (fits ? in_line + 3 : 0) + call.size();
		}
		ui::code_text(calls);
		m_SummaryH = ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + top;
		ImGui::EndChild();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(2);
	}

	void CodeView::draw_given(const lessons::CodeExercise& exercise, float width, float most) {
		std::string given = exercise.given; // to read, and to copy from
		ui::CodeBox box;
		box.read_only = true;
		ui::code_box("##Given", given, ImVec2(width, most), box);
	}

} // namespace editor
