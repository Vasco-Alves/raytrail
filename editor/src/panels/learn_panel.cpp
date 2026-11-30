#include "editor/panels/learn_panel.hpp"
#include "editor/ui/ui.hpp"

#include <imgui.h>
#include <imgui_internal.h> // FindWindowByName: open next to the Inspector

#include <raytrail/core/logger.hpp>

#include <algorithm>
#include <string>

namespace editor {

	void LearnPanel::load(const std::filesystem::path& dir) {
		std::vector<std::string> errors;
		m_Lessons = lessons::load_dir(dir, errors);
		for (const std::string& e : errors) raytrail::logger::warn("Lesson not loaded: " + e);
		m_Lesson = -1;
		m_Step = 0;
	}

	void LearnPanel::begin(int lesson) {
		m_Lesson = std::clamp(lesson, -1, static_cast<int>(m_Lessons.size()) - 1);
		m_Step = 0;
		m_Reveal = m_ScrollTop = true;
	}

	void LearnPanel::end() {
		m_Lesson = -1;
		m_Step = 0;
	}

	void LearnPanel::go(int step) {
		if (!taking()) return;
		m_Step = std::clamp(step, 0, static_cast<int>(m_Lessons[m_Lesson].steps.size()) - 1);
		m_ScrollTop = true;
		if (on_step) on_step(m_Step);
	}

	void LearnPanel::on_imgui_render(bool& open) {
		// The first time, a tab next to the Inspector.
		if (ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector"); inspector && inspector->DockId)
			ImGui::SetNextWindowDockID(inspector->DockId, ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(420.0f * ui::ui_scale(), 560.0f * ui::ui_scale()), ImGuiCond_FirstUseEver);
		if (m_Reveal) ImGui::SetNextWindowFocus();
		m_Reveal = false;
		if (ImGui::Begin("Learn", &open)) {
			if (taking()) draw_lesson();
			else draw_list();
		}
		ImGui::End();
	}

	void LearnPanel::draw_list() {
		using namespace ui;
		heading("Lessons");
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(col::text_dim, "How a path tracer makes an image, a step at a time. Each lesson opens a scene "
			"of its own and sets the lab up as it goes; when it ends, your scene and settings come back.");
		ImGui::PopTextWrapPos();
		ImGui::Spacing();

		if (m_Lessons.empty()) {
			empty_state(ICON_FA_GRADUATION_CAP, "No lessons", "None were found in assets/lessons.");
			return;
		}
		for (int i = 0; i < static_cast<int>(m_Lessons.size()); ++i) {
			const lessons::Lesson& lesson = m_Lessons[i];
			ImGui::PushID(i);
			ImGui::Separator();
			ImGui::Spacing();
			ImGui::TextColored(col::accent_text, "%d", i + 1);
			ImGui::SameLine();
			ImGui::TextUnformatted(lesson.title.c_str());
			ImGui::SameLine();
			ImGui::TextColored(col::text_faint, "%d steps", static_cast<int>(lesson.steps.size()));
			if (!lesson.summary.empty()) {
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(col::text_dim, "%s", lesson.summary.c_str());
				ImGui::PopTextWrapPos();
			}
			if (button(ICON_FA_PLAY "  Start", Kind::Primary) && on_start) on_start(i);
			ImGui::Spacing();
			ImGui::PopID();
		}
	}

	void LearnPanel::draw_dots(int count) {
		using namespace ui;
		const float s = ui_scale();
		const float r = 4.0f * s, pitch = 16.0f * s, h = ImGui::GetFrameHeight();
		ImDrawList* dl = ImGui::GetWindowDrawList();
		for (int i = 0; i < count; ++i) {
			if (i > 0) ImGui::SameLine(0.0f, 0.0f);
			ImGui::PushID(i);
			const ImVec2 p = ImGui::GetCursorScreenPos();
			if (ImGui::InvisibleButton("##dot", ImVec2(pitch, h))) go(i);
			const bool hovered = ImGui::IsItemHovered();
			if (hovered) ImGui::SetTooltip("%d. %s", i + 1, m_Lessons[m_Lesson].steps[i].title.c_str());
			const ImVec4 colour = i == m_Step ? col::accent : hovered ? col::accent_hover
				: i < m_Step ? col::alpha(col::accent, 0.45f) : col::border;
			dl->AddCircleFilled(ImVec2(p.x + pitch * 0.5f, p.y + h * 0.5f), i == m_Step ? r * 1.25f : r, ImGui::GetColorU32(colour));
			ImGui::PopID();
		}
	}

	void LearnPanel::draw_lesson() {
		using namespace ui;
		const lessons::Lesson& lesson = m_Lessons[m_Lesson];
		const int count = static_cast<int>(lesson.steps.size());
		const lessons::Step& step = lesson.steps[m_Step];

		if (button(ICON_FA_ARROW_LEFT "  Lessons", Kind::Ghost)) {
			if (on_end) on_end();
			return;
		}
		tooltip("Ends the lesson: your scene and settings come back.");
		heading(lesson.title.c_str());
		draw_dots(count);
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(col::text_faint, "Step %d of %d", m_Step + 1, count);
		ImGui::Separator();

		// The step, scrolling above the buttons.
		const ImGuiStyle& style = ImGui::GetStyle();
		const float footer = ImGui::GetFrameHeight() + style.ItemSpacing.y * 2.0f + style.WindowPadding.y;
		if (ImGui::BeginChild("##Step", ImVec2(0.0f, -footer))) {
			if (m_ScrollTop) ImGui::SetScrollY(0.0f);
			m_ScrollTop = false;
			ImGui::Spacing();
			heading(step.title.c_str(), kFontSize + 2.0f);
			ImGui::Spacing();
			ImGui::PushTextWrapPos(0.0f);
			for (const std::string& paragraph : step.text) {
				ImGui::TextUnformatted(paragraph.c_str());
				ImGui::Spacing();
			}
			ImGui::PopTextWrapPos();
			if (!step.try_this.empty()) {
				ImGui::Spacing();
				ImGui::TextColored(col::accent_text, ICON_FA_HAND_POINTER "  Try it");
				if (ImGui::BeginTable("##Try", 2, ImGuiTableFlags_None)) {
					ImGui::TableSetupColumn("##Mark", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize());
					ImGui::TableSetupColumn("##Text", ImGuiTableColumnFlags_WidthStretch);
					for (const std::string& t : step.try_this) {
						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						ImGui::TextColored(col::accent_text, ICON_FA_ANGLE_RIGHT);
						ImGui::TableNextColumn();
						ImGui::PushTextWrapPos(0.0f);
						ImGui::TextColored(col::text_dim, "%s", t.c_str());
						ImGui::PopTextWrapPos();
					}
					ImGui::EndTable();
				}
			}
		}
		ImGui::EndChild();

		// Back, again, and on.
		ImGui::Separator();
		ImGui::BeginDisabled(m_Step == 0);
		if (button(ICON_FA_ARROW_LEFT "  Back")) go(m_Step - 1);
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (button(ICON_FA_ROTATE_LEFT, Kind::Ghost)) go(m_Step);
		tooltip("Sets this step up again, as it began.");
		const bool last = m_Step + 1 == count;
		const char* label = last ? ICON_FA_CHECK "  Finish" : "Next  " ICON_FA_ARROW_RIGHT;
		const float width = ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f;
		ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - width));
		if (button(label, Kind::Primary)) {
			if (!last) go(m_Step + 1);
			else if (on_end) on_end();
		}
		if (last) tooltip("Ends the lesson: your scene and settings come back.");
	}

} // namespace editor
