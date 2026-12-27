#include "editor/learn/learn_panel.hpp"
#include "editor/ui/code_box.hpp"
#include "editor/ui/ease.hpp"
#include "editor/ui/i18n.hpp"
#include "editor/ui/rich_text.hpp"
#include "editor/ui/ui.hpp"

#include <imgui.h>

#include <raytrail/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace editor {

	namespace {

		namespace col = ui::col;
		using ui::caps;

		// What the reader writes in a code exercise is kept once it's this long, in
		// seconds, without changing.
		constexpr double kKeepAfter = 1.0;

		// A lesson's mark on the map: a ring that fills as its steps are reached, and
		// a tick once it is finished. `lit`: on a row under the mouse, whose highlight
		// would hide the ring's own colour.
		void progress_mark(ImDrawList* dl, ImVec2 centre, float r, float fraction, bool done, bool lit) {
			const float s = ui::ui_scale();
			if (done) {
				dl->AddCircleFilled(centre, r, ImGui::GetColorU32(col::success), 32);
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				const ImVec2 ts = ImGui::CalcTextSize(ICON_FA_CHECK);
				dl->AddText(ImVec2(centre.x - ts.x * 0.5f, centre.y - ts.y * 0.5f), ImGui::GetColorU32(col::chrome), ICON_FA_CHECK);
				ImGui::PopFont();
				return;
			}
			dl->AddCircle(centre, r, ImGui::GetColorU32(lit ? col::text_faint : col::border), 32, 2.0f * s);
			if (fraction > 0.0f) {
				constexpr float kPi = 3.14159265358979f;
				const float a0 = -kPi * 0.5f; // from the top, clockwise
				dl->PathArcTo(centre, r, a0, a0 + 2.0f * kPi * std::min(fraction, 1.0f), 32);
				dl->PathStroke(ImGui::GetColorU32(col::accent), 0, 2.5f * s);
			}
		}

	} // namespace

	void LearnPanel::load(const std::filesystem::path& dir) {
		std::vector<std::string> errors;
		m_Dir = dir;
		m_Course = lessons::load_course(dir, errors, i18n::language());
		for (const std::string& e : errors) raytrail::logger::warn("Learn: " + e);
		m_Lesson = -1;
		m_Step = 0;
	}

	void LearnPanel::retranslate() {
		if (m_Dir.empty()) return;
		std::vector<std::string> errors;
		const lessons::Course words = lessons::load_course(m_Dir, errors, i18n::language());
		for (const std::string& e : errors) raytrail::logger::warn("Learn: " + e);
		lessons::take_words(m_Course, words);
	}

	void LearnPanel::unload_images() {
		for (auto& [file, texture] : m_Images)
			if (texture.id != 0) UnloadTexture(texture);
		m_Images.clear();
	}

	void LearnPanel::begin(int lesson, int step) {
		m_Lesson = std::clamp(lesson, -1, static_cast<int>(m_Course.lessons.size()) - 1);
		if (m_Lesson < 0) return;
		const int count = static_cast<int>(m_Course.lessons[m_Lesson].steps.size());
		m_Step = std::clamp(step, 0, count - 1);
		m_From = -1;          // no page leaves: the first one comes in
		m_Transition = 0.3f;
		m_Dots.assign(count, 0.0f);
		m_Reveal = m_ScrollTop = true;
		m_Figure.reset();
		m_Code.reset();
		m_Counted = 0;
		reached(m_Step, false);
	}

	void LearnPanel::end() {
		m_Lesson = -1;
		m_Step = 0;
	}

	void LearnPanel::go(int step) {
		if (!taking()) return;
		const int count = static_cast<int>(m_Course.lessons[m_Lesson].steps.size());
		step = std::clamp(step, 0, count - 1);
		if (step != m_Step) {
			m_From = m_Step;
			m_Transition = 0.0f;
		}
		m_Step = step;
		m_ScrollTop = true;
		reached(m_Step, false);
		if (on_step) on_step(m_Step);
	}

	void LearnPanel::reached(int step, bool done) {
		if (!taking()) return;
		const lessons::Lesson& lesson = m_Course.lessons[m_Lesson];
		Progress& p = progress[lesson.id];
		p.step = step;
		if (done) p.done = true;
		last = lesson.id;
		m_CodeChanged = -1.0; // kept with it
		if (on_progress) on_progress();
	}

	std::pair<int, int> LearnPanel::place(int lesson) const {
		for (int p = 0; p < static_cast<int>(m_Course.parts.size()); ++p) {
			const auto& ls = m_Course.parts[p].lessons;
			for (int k = 0; k < static_cast<int>(ls.size()); ++k)
				if (ls[k] == lesson) return { p, k };
		}
		return { -1, -1 };
	}

	std::pair<int, int> LearnPanel::next() const {
		const auto& ls = m_Course.lessons;
		const int n = static_cast<int>(ls.size());
		int last_i = -1;
		for (int i = 0; i < n; ++i)
			if (ls[i].id == last) last_i = i;
		const auto step_of = [&](int i) {
			const auto it = progress.find(ls[i].id);
			return it == progress.end() || it->second.done ? 0 : it->second.step;
		};
		const auto done = [&](int i) {
			const auto it = progress.find(ls[i].id);
			return it != progress.end() && it->second.done;
		};
		if (last_i >= 0 && !done(last_i)) return { last_i, step_of(last_i) };
		// The first one not finished after it, coming round to the start.
		for (int k = 1; k <= n; ++k) {
			const int i = (last_i + k + n) % n;
			if (!done(i)) return { i, step_of(i) };
		}
		return { -1, 0 };
	}

	int LearnPanel::finished() const {
		int count = 0;
		for (const lessons::Lesson& l : m_Course.lessons) {
			const auto it = progress.find(l.id);
			if (it != progress.end() && it->second.done) ++count;
		}
		return count;
	}

	void LearnPanel::on_imgui_render() {
		if (m_CodeChanged >= 0.0 && ImGui::GetTime() - m_CodeChanged > kKeepAfter) {
			m_CodeChanged = -1.0;
			if (on_progress) on_progress();
		}
		const float s = ui::ui_scale();
		if (page()) {
			// A page of its own over Learn's place, its words in a column as wide as
			// they read well.
			const ImGuiViewport* viewport = ImGui::GetMainViewport();
			ImGui::SetNextWindowPos(viewport->WorkPos);
			ImGui::SetNextWindowSize(viewport->WorkSize);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
			ImGui::PushStyleColor(ImGuiCol_WindowBg, col::panel);
			const bool open = ImGui::Begin("##LearnPage", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
				ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);
			ImGui::PopStyleColor();
			ImGui::PopStyleVar(2);
			if (open) {
				const float avail = ImGui::GetContentRegionAvail().x;
				// A lesson on a page wide enough is laid out in columns; the course's
				// map, and a lesson on a narrower page, in one.
				const Columns wide = taking() ? columns(avail) : Columns{};
				if (wide.wide()) {
					ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8.0f * s);
					draw_lesson_wide(wide);
				} else {
					const float width = std::min(avail - 32.0f * s, 960.0f * s);
					ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + (avail - width) * 0.5f, ImGui::GetCursorPosY() + 8.0f * s));
					ImGui::BeginChild("##Column", ImVec2(width, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
					draw_contents();
					ImGui::EndChild();
				}
			}
			ImGui::End();
			m_Reveal = false;
			return;
		}
		ImGui::SetNextWindowSize(ImVec2(520.0f * s, 680.0f * s), ImGuiCond_FirstUseEver);
		if (m_Reveal) ImGui::SetNextWindowFocus();
		m_Reveal = false;
		if (ImGui::Begin(window_title("Learn"), nullptr, ImGuiWindowFlags_NoCollapse)) draw_contents();
		ImGui::End();
	}

	void LearnPanel::draw_contents() {
		if (taking()) {
			draw_lesson();
			return;
		}
		ImGui::BeginChild("##Course");
		ui::heading(tr("Learn"), ui::kFontSizeTitle);
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(col::text_dim, "%s", tr("From the geometry of the plane to how a path tracer makes an image, a step at a time. "
			"Each lesson's figures move, and can be dragged; its exercises check themselves; a lesson with a scene moves the lab as it goes."));
		ImGui::PopTextWrapPos();
		ImGui::Spacing();
		ImGui::Spacing();
		draw_course();
		ImGui::EndChild();
	}

	void LearnPanel::draw_course() {
		using namespace ui;
		const float s = ui_scale();
		if (m_Course.lessons.empty()) {
			empty_state(ICON_FA_GRADUATION_CAP, tr("No lessons"), tr("None were found in assets/lessons."));
			return;
		}
		const int total = static_cast<int>(m_Course.lessons.size());
		const int done = finished();

		// Where to go on, and how far the course is.
		{
			const auto [next_lesson, next_step] = next();
			ImGui::PushStyleColor(ImGuiCol_ChildBg, col::raised);
			ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f * s);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * s, 14.0f * s));
			ImGui::BeginChild("##GoOn", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
			if (next_lesson < 0) {
				caps(tr("EVERY LESSON FINISHED"));
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(col::text_dim, "%s", tr("Take any of them again below: the lab is yours to change as you go."));
				ImGui::PopTextWrapPos();
			} else {
				const lessons::Lesson& lesson = m_Course.lessons[next_lesson];
				caps(progress.empty() ? tr("START HERE") : tr("GO ON WITH"));
				heading(lesson.title.c_str(), kFontSizeLarge);
				const auto [part, index] = place(next_lesson);
				if (part >= 0) {
					const std::string where = fmt(tr("Part %d, %s"), part + 1, m_Course.parts[part].title.c_str()) +
						"   " ICON_FA_ANGLE_RIGHT "   " + fmt(tr("step %d of %d"), next_step + 1, static_cast<int>(lesson.steps.size()));
					ImGui::TextColored(col::text_faint, "%s", where.c_str());
				}
				ImGui::Spacing();
				const char* label = progress.empty() ? tr(ICON_FA_PLAY, "Start") : tr(ICON_FA_PLAY, "Continue");
				if (button(label, Kind::Primary, ImVec2(160.0f * s, ImGui::GetFrameHeight() + 8.0f * s)) && on_start)
					on_start(next_lesson, next_step);
			}
			// The course so far.
			ImGui::Spacing();
			const std::string line = fmt(tr("%d of %d lessons finished"), done, total);
			ImGui::PushFont(nullptr, kFontSizeSmall);
			ImGui::TextColored(col::text_faint, "%s", line.c_str());
			ImGui::PopFont();
			const ImVec2 bar = ImGui::GetCursorScreenPos();
			const float bar_w = ImGui::GetContentRegionAvail().x, bar_h = 4.0f * s;
			ImDrawList* dl = ImGui::GetWindowDrawList();
			dl->AddRectFilled(bar, ImVec2(bar.x + bar_w, bar.y + bar_h), ImGui::GetColorU32(col::field), bar_h);
			if (done > 0)
				dl->AddRectFilled(bar, ImVec2(bar.x + bar_w * done / total, bar.y + bar_h), ImGui::GetColorU32(col::success), bar_h);
			ImGui::Dummy(ImVec2(bar_w, bar_h));
			ImGui::EndChild();
			ImGui::PopStyleVar(2);
			ImGui::PopStyleColor();
		}

		// The parts, each with its lessons.
		ImDrawList* dl = ImGui::GetWindowDrawList();
		for (int p = 0; p < static_cast<int>(m_Course.parts.size()); ++p) {
			const lessons::Part& part = m_Course.parts[p];
			ImGui::Dummy(ImVec2(0.0f, 12.0f * s));
			caps(fmt(tr("PART %d"), p + 1).c_str());
			heading(part.title.c_str(), kFontSizeLarge);
			if (!part.summary.empty()) {
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(col::text_dim, "%s", part.summary.c_str());
				ImGui::PopTextWrapPos();
			}
			ImGui::Spacing();

			for (int k = 0; k < static_cast<int>(part.lessons.size()); ++k) {
				const int i = part.lessons[k];
				const lessons::Lesson& lesson = m_Course.lessons[i];
				const auto it = progress.find(lesson.id);
				const bool finished = it != progress.end() && it->second.done;
				const bool started = it != progress.end() && !finished;
				const int steps = static_cast<int>(lesson.steps.size());
				const int at = started ? std::clamp(it->second.step, 0, steps - 1) : 0;
				const int solved = it != progress.end() ? it->second.solved : 0;

				ImGui::PushID(i);
				const float w = ImGui::GetContentRegionAvail().x;
				const float pad = 9.0f * s;
				const float mark_r = 9.0f * s;
				const float text_x = 8.0f * s + mark_r * 2.0f + 14.0f * s;
				const std::string right = started ? fmt(tr("step %d of %d"), at + 1, steps) : fmt(tr("%d steps"), steps);
				ImGui::PushFont(nullptr, kFontSizeSmall);
				const float small = ImGui::GetFontSize();
				const float right_w = ImGui::CalcTextSize(right.c_str()).x;
				const char* kind = lesson.has_scene() ? tr(ICON_FA_CUBE, "with a scene") : tr(ICON_FA_FILE_LINES, "a page");
				ImGui::PopFont();
				const float line = ImGui::GetTextLineHeight();
				const float wrap_w = std::max(40.0f, w - text_x - 12.0f * s);
				const ImVec2 summary_size = lesson.summary.empty() ? ImVec2(0.0f, 0.0f)
					: ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, wrap_w, lesson.summary.c_str());
				const float row_h = pad + line + (lesson.summary.empty() ? 0.0f : 3.0f * s + summary_size.y) + 3.0f * s + small + pad;

				const ImVec2 p0 = ImGui::GetCursorScreenPos();
				if (ImGui::Selectable("##Lesson", false, ImGuiSelectableFlags_None, ImVec2(w, row_h)) && on_start)
					on_start(i, at);
				const bool hovered = ImGui::IsItemHovered();
				if (hovered) tooltip(finished ? tr("Take it again") : started ? tr("Go on where you left it") : tr("Start this lesson"));

				progress_mark(dl, ImVec2(p0.x + 8.0f * s + mark_r, p0.y + pad + line * 0.5f), mark_r,
					steps > 1 && started ? static_cast<float>(at) / static_cast<float>(steps - 1) : 0.0f, finished, hovered);
				char title[256];
				std::snprintf(title, sizeof(title), "%d.%d   %s", p + 1, k + 1, lesson.title.c_str());
				dl->AddText(ImVec2(p0.x + text_x, p0.y + pad), ImGui::GetColorU32(col::text), title);
				dl->AddText(ImGui::GetFont(), small, ImVec2(p0.x + w - right_w - 10.0f * s, p0.y + pad + (line - small) * 0.5f),
					ImGui::GetColorU32(started ? col::accent_text : col::text_faint), right.c_str());
				float y = p0.y + pad + line + 3.0f * s;
				if (!lesson.summary.empty()) {
					dl->AddText(ImGui::GetFont(), small, ImVec2(p0.x + text_x, y), ImGui::GetColorU32(col::text_dim),
						lesson.summary.c_str(), nullptr, wrap_w);
					y += summary_size.y + 3.0f * s;
				}
				// What kind of lesson, and the exercises solved in it.
				std::string extra = kind;
				if (solved > 0) extra += "     " ICON_FA_STAR "  " + fmt(solved == 1 ? tr("%d exercise solved") : tr("%d exercises solved"), solved);
				dl->AddText(ImGui::GetFont(), small, ImVec2(p0.x + text_x, y), ImGui::GetColorU32(col::text_faint), extra.c_str());
				ImGui::PopID();
			}
		}
	}

	void LearnPanel::draw_dots(int count) {
		const float s = ui::ui_scale();
		const float pitch = 18.0f * s, h = ImGui::GetFrameHeight();
		const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
		ImDrawList* dl = ImGui::GetWindowDrawList();
		if (static_cast<int>(m_Dots.size()) != count) m_Dots.assign(count, 0.0f);
		for (int i = 0; i < count; ++i) {
			if (i > 0) ImGui::SameLine(0.0f, 0.0f);
			ImGui::PushID(i);
			const ImVec2 p = ImGui::GetCursorScreenPos();
			if (ImGui::InvisibleButton("##dot", ImVec2(pitch, h))) go(i);
			const bool hovered = ImGui::IsItemHovered();
			if (hovered) ImGui::SetTooltip("%d. %s", i + 1, m_Course.lessons[m_Lesson].steps[i].title.c_str());
			m_Dots[i] = ui::approach(m_Dots[i], i == m_Step ? 1.0f : 0.0f, dt, 10.0f);
			const float r = (3.5f + 2.5f * m_Dots[i]) * s;
			const ImVec4 colour = i == m_Step || hovered ? col::accent
				: i < m_Step ? col::alpha(col::accent, 0.45f) : col::border;
			dl->AddCircleFilled(ImVec2(p.x + pitch * 0.5f, p.y + h * 0.5f), r, ImGui::GetColorU32(colour));
			ImGui::PopID();
		}
	}

	void LearnPanel::draw_exercise(const lessons::Step& step, float width) {
		const FigureView::Exercise& ex = m_Figure.exercise();
		if (!ex.active) return;
		const float s = ui::ui_scale();
		const ImVec4 tint = ex.solved ? col::success : col::accent;

		ImGui::PushStyleColor(ImGuiCol_ChildBg, col::alpha(tint, 0.10f));
		ImGui::PushStyleColor(ImGuiCol_Border, col::alpha(tint, 0.55f));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f * s);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * s, 12.0f * s));
		ImGui::BeginChild("##Exercise", ImVec2(width, 0.0f),
			ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
		const float inner = ImGui::GetContentRegionAvail().x;
		caps(ex.solved ? tr(ICON_FA_CIRCLE_CHECK, "SOLVED") : tr(ICON_FA_PEN_TO_SQUARE, "YOUR TURN"), ex.solved ? col::success : col::accent_text);
		ui::RichStyle words;
		words.size = ImGui::GetFontSize() * 1.1f;
		ui::rich_text(m_Figure.task_words(step.task).c_str(), inner, words);
		ImGui::Spacing();
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		const char* status = ex.solved ? tr("That's it.")
			: ex.done ? tr("Solved before: it's checked again as you let go.")
			: ex.clicks ? tr("Click in the figure: it checks with each click.")
			: tr("Drag in the figure: it checks as you let go.");
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ex.solved ? col::success : col::text_dim, "%s", status);
		if (ex.solved_count > 0) {
			ImGui::SameLine(0.0f, 14.0f * s);
			ImGui::TextColored(col::text_faint, tr(ICON_FA_STAR, "%d solved"), ex.solved_count);
		}
		ImGui::PopFont();
		if (ex.random) {
			const char* label = tr(ICON_FA_SHUFFLE, "Another one");
			const float bw = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
			ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - bw));
			if (ui::button(label, ex.done ? ui::Kind::Primary : ui::Kind::Secondary)) m_Figure.another();
			ui::tooltip(tr("A new target, to practise"));
		}
		ImGui::EndChild();
		// The tallest it has been: the room kept for it under a big figure.
		m_ExerciseH = std::max(m_ExerciseH, ImGui::GetItemRectSize().y);
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(2);
	}

	void LearnPanel::draw_image(const lessons::Image& image, float width) {
		auto it = m_Images.find(image.file);
		if (it == m_Images.end()) {
			Texture2D texture = LoadTexture(image.path.string().c_str());
			if (texture.id != 0) {
				GenTextureMipmaps(&texture); // drawn smaller than it is, smoothly
				SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
			} else {
				raytrail::logger::warn("Learn: could not load the image " + image.path.generic_string());
			}
			it = m_Images.emplace(image.file, texture).first;
		}
		const Texture2D& texture = it->second;
		if (texture.id == 0 || texture.width <= 0) return;
		const float s = ui::ui_scale();
		const float w = std::min(width, static_cast<float>(texture.width) * s);
		const float h = w * static_cast<float>(texture.height) / static_cast<float>(texture.width);
		const ImVec2 p = ImGui::GetCursorScreenPos();
		ImGui::GetWindowDrawList()->AddImageRounded(ImTextureID(texture.id), p, ImVec2(p.x + w, p.y + h), ImVec2(0.0f, 0.0f),
			ImVec2(1.0f, 1.0f), IM_COL32_WHITE, 6.0f * s);
		ImGui::Dummy(ImVec2(w, h));
		if (!image.caption.empty()) {
			ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
			ui::RichStyle caption;
			caption.size = ImGui::GetFontSize() * 0.95f;
			caption.color = ImGui::GetColorU32(col::text_dim);
			ui::rich_text(image.caption.c_str(), w, caption);
		}
	}

	void LearnPanel::draw_references(const lessons::Lesson& lesson, float width) {
		if (lesson.references.empty()) return;
		ImGui::Dummy(ImVec2(0.0f, 6.0f * ui::ui_scale()));
		caps(tr(ICON_FA_BOOK_OPEN, "TO READ AND WATCH NEXT"));
		ImGui::Spacing();
		ui::RichStyle style;
		style.size = ImGui::GetFontSize() * 1.05f;
		const float icon_w = ImGui::GetFontSize() * 1.6f;
		for (const lessons::Reference& r : lesson.references) {
			const ImVec2 at = ImGui::GetCursorPos();
			ImGui::TextColored(col::accent_text, "%s", r.watch ? ICON_FA_CIRCLE_PLAY : ICON_FA_BOOK);
			ImGui::SetCursorPos(ImVec2(at.x + icon_w, at.y));
			std::string text = "[" + r.title + "](" + r.url + ")";
			if (!r.by.empty()) text += ", " + r.by;
			if (r.watch) text += std::string(" (") + tr("video") + ")";
			ui::rich_text(text.c_str(), width - icon_w, style);
			ImGui::Dummy(ImVec2(0.0f, 2.0f));
		}
	}

	void LearnPanel::draw_page(int index, float alpha, float shift, float width) {
		if (alpha <= 0.001f || index < 0) return;
		const lessons::Lesson& lesson = m_Course.lessons[m_Lesson];
		const lessons::Step& step = lesson.steps[index];
		const float size = ImGui::GetFontSize() * 1.1f;
		ImGui::PushID(index);

		ui::RichStyle title;
		title.size = size * 1.3f;
		title.alpha = alpha;
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift);
		ui::rich_text(("**" + step.title + "**").c_str(), width, title);
		ImGui::Dummy(ImVec2(0.0f, size * 0.35f));

		ui::RichStyle body;
		body.size = size;
		body.alpha = alpha;
		for (const lessons::Paragraph& paragraph : step.text) {
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift);
			if (paragraph.code) {
				ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * alpha);
				ui::code_block(paragraph.text, ui::CodeLanguage::Glsl, paragraph.from, width);
				ImGui::PopStyleVar();
			} else {
				ui::rich_text(paragraph.text.c_str(), width, body);
			}
			ImGui::Dummy(ImVec2(0.0f, size * 0.55f));
		}

		if (!step.try_this.empty()) {
			ImGui::Dummy(ImVec2(0.0f, size * 0.2f));
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift);
			ImGui::TextColored(col::alpha(col::accent_text, alpha), "%s", tr(ICON_FA_HAND_POINTER, "Try it"));
			ImGui::Dummy(ImVec2(0.0f, size * 0.15f));
			ui::RichStyle item = body;
			item.color = ImGui::GetColorU32(col::text_dim);
			const float indent = size * 1.3f;
			ImDrawList* dl = ImGui::GetWindowDrawList();
			for (const std::string& t : step.try_this) {
				const ImVec2 at = ImGui::GetCursorScreenPos();
				dl->AddText(ImGui::GetFont(), size, ImVec2(at.x + shift, at.y),
					ImGui::GetColorU32(col::alpha(col::accent_text, alpha)), ICON_FA_ANGLE_RIGHT);
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift + indent);
				ui::rich_text(t.c_str(), width - indent, item);
				ImGui::Dummy(ImVec2(0.0f, size * 0.3f));
			}
		}
		// After the last step: what to read or watch next.
		if (index + 1 == static_cast<int>(lesson.steps.size()) && alpha > 0.5f) {
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift);
			ImGui::BeginGroup();
			draw_references(lesson, width);
			ImGui::EndGroup();
		}
		ImGui::PopID();
	}

	LearnPanel::Columns LearnPanel::columns(float avail) {
		const float s = ui::ui_scale();
		Columns c;
		c.gap = 32.0f * s;
		// The words as wide as they read well; the figure's stage as wide as the rest
		// allows, up to a point; the index only when there's room for it too.
		const float text = std::clamp(avail * 0.3f, 560.0f * s, 760.0f * s);
		const float stage_min = 600.0f * s, stage_max = 1400.0f * s, index = 290.0f * s;
		const float room = avail - 2.0f * c.gap; // a gap's margin each side
		if (room - text - c.gap < stage_min) return Columns{};
		c.text = text;
		if (room - text - c.gap - stage_min - c.gap >= index) c.index = index;
		const float used = c.text + c.gap + (c.index > 0.0f ? c.index + c.gap : 0.0f);
		c.stage = std::min(stage_max, room - used);
		c.margin = (avail - used - c.stage) * 0.5f;
		return c;
	}

	void LearnPanel::advance() {
		const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
		m_Transition = std::min(1.0f, m_Transition + dt / 0.42f);
	}

	bool LearnPanel::draw_header(bool breadcrumb) {
		using namespace ui;
		const lessons::Lesson& lesson = m_Course.lessons[m_Lesson];
		const int count = static_cast<int>(lesson.steps.size());
		const ImGuiStyle& style = ImGui::GetStyle();

		// Back to the course, where this lesson is in it, and over to Create.
		if (breadcrumb) {
			if (button(tr(ICON_FA_ARROW_LEFT, "Course"), Kind::Ghost)) {
				if (on_end) on_end();
				return false;
			}
			tooltip(tr("Back to the course's map"));
			const auto [part, index] = place(m_Lesson);
			if (part >= 0) {
				ImGui::SameLine();
				ImGui::AlignTextToFramePadding();
				const std::string where = fmt(tr("Part %d"), part + 1) + "   " ICON_FA_ANGLE_RIGHT "   " + m_Course.parts[part].title;
				ImGui::TextColored(col::text_faint, "%s", where.c_str());
			}
			if (lesson.has_scene()) {
				const char* create = tr(ICON_FA_CUBE, "Open in Create");
				const float create_w = ImGui::CalcTextSize(create).x + style.FramePadding.x * 2.0f;
				ImGui::SameLine(std::max(ImGui::GetCursorPosX() + style.ItemSpacing.x, ImGui::GetContentRegionMax().x - create_w));
				if (button(create, Kind::Ghost)) {
					if (on_open_in_create) on_open_in_create();
					return false;
				}
				tooltip(tr("Takes this scene over to Create as it is now: change it, render it, keep it."));
			}
			ImGui::Spacing();
		}

		// The lesson's title and its steps.
		heading(lesson.title.c_str(), kFontSizeLarge + 4.0f);
		draw_dots(count);
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(col::text_faint, tr("Step %d of %d"), m_Step + 1, count);
		ImGui::Separator();
		return true;
	}

	void LearnPanel::draw_visual(const lessons::Step& step, float width, float figure_h, float code_h) {
		const float s = ui::ui_scale();
		if (step.code) {
			const CodeView::Changed changed = m_Code.draw(*step.code, step.task, code[step.code->id()], width, code_h);
			if (changed.code) m_CodeChanged = ImGui::GetTime();
			if (changed.solved) {
				++progress[m_Course.lessons[m_Lesson].id].solved;
				if (on_progress) on_progress();
			}
			if (code_h <= 0.0f) ImGui::Dummy(ImVec2(0.0f, 8.0f * s));
		}
		if (step.figure) {
			m_Figure.draw(*step.figure, width, figure_h);
			ImGui::Dummy(ImVec2(0.0f, 8.0f * s));
			draw_exercise(step, width);
			// Each exercise solved counts in the lesson's progress.
			if (m_Figure.exercise().solved_count > m_Counted) {
				progress[m_Course.lessons[m_Lesson].id].solved += m_Figure.exercise().solved_count - m_Counted;
				m_Counted = m_Figure.exercise().solved_count;
				if (on_progress) on_progress();
			}
			ImGui::Dummy(ImVec2(0.0f, 8.0f * s));
		}
		if (step.image) {
			draw_image(*step.image, width);
			ImGui::Dummy(ImVec2(0.0f, 10.0f * s));
		}
	}

	void LearnPanel::draw_words(float width) {
		using namespace ui;
		const float s = ui_scale();
		// The old page leaves first and the new one comes in as it goes: never
		// two pages of words over each other.
		const float t = m_Transition;
		const float out = m_From >= 0 && m_From != m_Step ? 1.0f - smoothstep(0.0f, 0.45f, t) : 0.0f;
		const float in = smoothstep(0.35f, 1.0f, t);
		const float dir = m_Step >= m_From ? 1.0f : -1.0f;
		const float slide = 28.0f * s;
		const ImVec2 start = ImGui::GetCursorPos();
		float height = 0.0f;
		if (out > 0.0f) {
			draw_page(m_From, out, -dir * (1.0f - out) * slide, width);
			height = ImGui::GetCursorPosY() - start.y;
			ImGui::SetCursorPos(start);
		}
		draw_page(m_Step, in, dir * (1.0f - ease_in_out(in)) * slide, width);
		height = std::max(height, ImGui::GetCursorPosY() - start.y);
		ImGui::SetCursorPos(ImVec2(start.x, start.y + height));
		ImGui::Dummy(ImVec2(0.0f, 0.0f));
	}

	bool LearnPanel::draw_footer() {
		using namespace ui;
		const lessons::Lesson& lesson = m_Course.lessons[m_Lesson];
		const int count = static_cast<int>(lesson.steps.size());
		const ImGuiStyle& style = ImGui::GetStyle();

		// Back, again, and on (or the arrow keys).
		ImGui::Separator();
		ImGui::BeginDisabled(m_Step == 0);
		if (button(tr(ICON_FA_ARROW_LEFT, "Back"))) go(m_Step - 1);
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (button(ICON_FA_ROTATE_LEFT, Kind::Ghost)) go(m_Step);
		tooltip(lesson.has_scene() ? tr("Sets this step up again, as it began.") : tr("Shows this step again, from its top."));
		const bool last_step = m_Step + 1 == count;
		const std::string next_label = std::string(tr("Next")) + "  " ICON_FA_ARROW_RIGHT; // its arrow after it
		const char* label = last_step ? tr(ICON_FA_CHECK, "Finish") : next_label.c_str();
		const float width = ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f;
		ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - width));
		if (button(label, Kind::Primary)) {
			if (!last_step) {
				go(m_Step + 1);
			} else {
				reached(m_Step, true);
				if (on_end) on_end();
				return false;
			}
		}
		if (last_step) tooltip(tr("Marks the lesson finished, and goes back to the course's map."));
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
			if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false) && !last_step) go(m_Step + 1);
			if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) && m_Step > 0) go(m_Step - 1);
		}
		return true;
	}

	bool LearnPanel::draw_index() {
		using namespace ui;
		const float s = ui_scale();
		if (button(tr(ICON_FA_ARROW_LEFT, "Course"), Kind::Ghost)) {
			if (on_end) on_end();
			return false;
		}
		tooltip(tr("Back to the course's map"));
		ImGui::Dummy(ImVec2(0.0f, 8.0f * s));

		// The lessons of its part (or it alone, when it's in none).
		const int part = place(m_Lesson).first;
		std::vector<int> list{ m_Lesson };
		if (part >= 0) {
			caps(fmt(tr("PART %d"), part + 1).c_str());
			ImGui::PushTextWrapPos(0.0f);
			heading(m_Course.parts[part].title.c_str(), kFontSizeLarge);
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
			list = m_Course.parts[part].lessons;
		}

		ImDrawList* dl = ImGui::GetWindowDrawList();
		ImFont* font = ImGui::GetFont();
		const float fs = ImGui::GetFontSize(), line = ImGui::GetTextLineHeight();
		const float w = ImGui::GetContentRegionAvail().x;
		const float mark_r = 8.0f * s;
		const float mark_x = 6.0f * s + mark_r;           // the marks' centres, from a row's left
		const float text_x = mark_x + mark_r + 12.0f * s; // where its words start
		const float wrap_w = std::max(40.0f, w - text_x - 6.0f * s);
		const ImU32 track = ImGui::GetColorU32(col::border);
		for (int k = 0; k < static_cast<int>(list.size()); ++k) {
			const int i = list[k];
			const lessons::Lesson& lesson = m_Course.lessons[i];
			const bool current = i == m_Lesson;
			const auto it = progress.find(lesson.id);
			const bool finished = it != progress.end() && it->second.done;
			const bool started = it != progress.end() && !finished;
			const int steps = static_cast<int>(lesson.steps.size());
			const int at = started ? std::clamp(it->second.step, 0, steps - 1) : 0;

			// The lesson: its mark (a ring filling as its steps are reached, a tick once
			// it's finished) and its title; another one is a click away.
			char title[256];
			if (part >= 0) std::snprintf(title, sizeof(title), "%d.%d   %s", part + 1, k + 1, lesson.title.c_str());
			else std::snprintf(title, sizeof(title), "%s", lesson.title.c_str());
			const float pad = 7.0f * s;
			const float row_h = pad + font->CalcTextSizeA(fs, FLT_MAX, wrap_w, title).y + pad;
			ImGui::PushID(i);
			const ImVec2 p0 = ImGui::GetCursorScreenPos();
			bool hovered = false;
			if (current) {
				ImGui::Dummy(ImVec2(w, row_h));
			} else {
				if (ImGui::Selectable("##Lesson", false, ImGuiSelectableFlags_None, ImVec2(w, row_h)) && on_start) {
					ImGui::PopID();
					on_start(i, at);
					return false;
				}
				hovered = ImGui::IsItemHovered();
				if (hovered) tooltip(finished ? tr("Take it again") : started ? tr("Go on where you left it") : tr("Start this lesson"));
			}
			const int reached_step = current ? m_Step : at;
			const float fraction = steps > 1 && (current || started) ? static_cast<float>(reached_step) / static_cast<float>(steps - 1) : 0.0f;
			const ImVec2 mark(p0.x + mark_x, p0.y + pad + line * 0.5f);
			progress_mark(dl, mark, mark_r, fraction, finished, hovered);
			dl->AddText(font, fs, ImVec2(p0.x + text_x, p0.y + pad), ImGui::GetColorU32(current ? col::text : col::text_dim), title,
				nullptr, wrap_w);
			ImGui::PopID();
			if (!current) continue;

			// This one's steps, down a line from its mark: the step it's at, those
			// passed, and those still to come, each a click away.
			float above = mark.y + mark_r; // where the line down to the next step starts
			for (int j = 0; j < steps; ++j) {
				const char* name = lesson.steps[j].title.c_str();
				const float step_pad = 5.0f * s;
				const float h = step_pad + font->CalcTextSizeA(fs, FLT_MAX, wrap_w, name).y + step_pad;
				ImGui::PushID(j);
				const ImVec2 q = ImGui::GetCursorScreenPos();
				if (ImGui::Selectable("##Step", j == m_Step, ImGuiSelectableFlags_None, ImVec2(w, h))) go(j);
				const bool here = j == m_Step, passed = j < m_Step || finished;
				const float r = (here ? 5.5f : 3.5f) * s;
				const ImVec2 dot(q.x + mark_x, q.y + step_pad + line * 0.5f);
				if (dot.y - r - 2.0f * s > above + 2.0f * s)
					dl->AddLine(ImVec2(dot.x, above + 2.0f * s), ImVec2(dot.x, dot.y - r - 2.0f * s), track, 1.5f * s);
				if (here || passed) dl->AddCircleFilled(dot, r, ImGui::GetColorU32(here ? col::accent : col::alpha(col::accent, 0.45f)), 16);
				else dl->AddCircle(dot, r, track, 16, 1.5f * s);
				dl->AddText(font, fs, ImVec2(q.x + text_x, q.y + step_pad), ImGui::GetColorU32(here ? col::text : col::text_dim), name,
					nullptr, wrap_w);
				above = dot.y + r;
				ImGui::PopID();
			}
			ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
		}
		return true;
	}

	void LearnPanel::draw_lesson() {
		const float s = ui::ui_scale();
		advance();
		if (!draw_header(true)) return;
		const lessons::Step& step = m_Course.lessons[m_Lesson].steps[m_Step];

		// The step, scrolling above the buttons: its figure and exercise, its image,
		// then its words.
		const ImGuiStyle& style = ImGui::GetStyle();
		const float footer = ImGui::GetFrameHeight() + style.ItemSpacing.y * 2.0f + style.WindowPadding.y;
		if (ImGui::BeginChild("##Step", ImVec2(0.0f, -footer))) {
			if (m_ScrollTop) ImGui::SetScrollY(0.0f);
			m_ScrollTop = false;
			ImGui::Spacing();
			// The scroll bar's room is kept even without one. A figure is as high as its
			// width says: a step that only just fits with the bar wouldn't without it, and
			// the bar would come and go every frame.
			const float width = ImGui::GetWindowWidth() - style.ScrollbarSize;
			const float cap = (page() ? 470.0f : 380.0f) * s;
			draw_visual(step, width, std::min(width * 0.56f, cap), 0.0f);
			draw_words(width);
		}
		ImGui::EndChild();
		draw_footer();
	}

	void LearnPanel::draw_lesson_wide(const Columns& c) {
		const float s = ui::ui_scale();
		advance();
		const ImVec2 origin = ImGui::GetCursorPos();
		const float height = ImGui::GetContentRegionAvail().y;
		float x = origin.x + c.margin;
		// A column: a child window of the page, its top level with the others'.
		const auto column = [&](const char* id, float width, ImGuiWindowFlags flags) {
			ImGui::SetCursorPos(ImVec2(x, origin.y));
			ImGui::BeginChild(id, ImVec2(width, height), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | flags);
			x += width + c.gap;
		};

		// The part's lessons, and this one's steps.
		if (c.index > 0.0f) {
			column("##Index", c.index, ImGuiWindowFlags_None);
			const bool stays = draw_index();
			ImGui::EndChild();
			if (!stays) return;
		}

		// The step's figure, as big as the page lets it be, its exercise under it. Room
		// is kept for the exercise in every step of a lesson that has one, so that the
		// figure keeps one size from step to step. (No scrollbar: one that came and
		// went as the room was measured would shake the figure.) A code exercise takes it all.
		const lessons::Lesson& lesson = m_Course.lessons[m_Lesson];
		column("##Stage", c.stage, ImGuiWindowFlags_NoScrollbar);
		{
			const bool exercises = std::any_of(lesson.steps.begin(), lesson.steps.end(),
				[](const lessons::Step& st) { return st.figure && !st.figure->goal.empty(); });
			const float room = exercises ? (m_ExerciseH > 0.0f ? m_ExerciseH : 88.0f * s) + 16.0f * s : 0.0f; // 88: a one-line task's box
			const float figure_h = std::max(200.0f * s, std::min(c.stage * 0.75f, ImGui::GetContentRegionAvail().y - room - 8.0f * s));
			draw_visual(lesson.steps[m_Step], ImGui::GetContentRegionAvail().x, figure_h, height);
		}
		ImGui::EndChild();

		// Its words, and the way through.
		column("##Text", c.text, ImGuiWindowFlags_None);
		if (draw_header(c.index <= 0.0f)) {
			const ImGuiStyle& style = ImGui::GetStyle();
			const float footer = ImGui::GetFrameHeight() + style.ItemSpacing.y * 2.0f + style.WindowPadding.y;
			if (ImGui::BeginChild("##Step", ImVec2(0.0f, -footer))) {
				if (m_ScrollTop) ImGui::SetScrollY(0.0f);
				m_ScrollTop = false;
				ImGui::Spacing();
				draw_words(ImGui::GetContentRegionAvail().x);
			}
			ImGui::EndChild();
			draw_footer();
		}
		ImGui::EndChild();
	}

} // namespace editor
