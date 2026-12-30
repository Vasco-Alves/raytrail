#include "editor/panels/viewport_panel.hpp"
#include "editor/panels/path_inspector_panel.hpp"
#include "editor/core/picking.hpp"
#include "editor/core/spawn.hpp"
#include "editor/ui/toast.hpp"
#include "editor/ui/ui.hpp"
#include <imgui.h>
#include <rlImGui.h>
#include <ImGuizmo.h>
#include <raymath.h>
#include "editor/core/editor_app.hpp"
#include "editor/ui/i18n.hpp"
#include <raytrail/core/events.hpp>
#include <raytrail/core/engine.hpp>
#include <raytrail/render/bvh.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace editor {

	namespace {

		// Writes a gizmo result (an entity's new LOCAL matrix) into its transform,
		// only the parts the tool changes. `follow_pivot` is for the other
		// selected entities, which turn and scale around the active entity's
		// pivot, so rotating or scaling moves them too.
		void apply_gizmo(raytrail::components::TransformComponent& t, const Matrix& local, int gizmo_type, bool follow_pivot) {
			const Vector3 position = { local.m12, local.m13, local.m14 };

			if (gizmo_type == ImGuizmo::TRANSLATE) {
				t.position = position;
			} else if (gizmo_type == ImGuizmo::ROTATE) {
				Vector3 right = { local.m0, local.m4, local.m8 };
				Vector3 up = { local.m1, local.m5, local.m9 };
				Vector3 forward = { local.m2, local.m6, local.m10 };

				float sx = Vector3Length(right);
				float sy = Vector3Length(up);
				float sz = Vector3Length(forward);

				Matrix rotMat = local;
				if (sx > 0) { rotMat.m0 /= sx; rotMat.m4 /= sx; rotMat.m8 /= sx; }
				if (sy > 0) { rotMat.m1 /= sy; rotMat.m5 /= sy; rotMat.m9 /= sy; }
				if (sz > 0) { rotMat.m2 /= sz; rotMat.m6 /= sz; rotMat.m10 /= sz; }

				t.rotation_quat = QuaternionNormalize(QuaternionFromMatrix(rotMat));
				// The angles nearest those it had a moment ago: a turn about y past 90
				// degrees stays a turn about y in the Inspector.
				t.rotation = raytrail::components::euler_near(t.rotation_quat, t.rotation);
				if (follow_pivot) t.position = position;
			} else if (gizmo_type == ImGuizmo::SCALE) {
				Vector3 right = { local.m0, local.m4, local.m8 };
				Vector3 up = { local.m1, local.m5, local.m9 };
				Vector3 forward = { local.m2, local.m6, local.m10 };

				float lx = Vector3Length(right);
				float ly = Vector3Length(up);
				float lz = Vector3Length(forward);

				t.scale = {
					lx > 0.0001f ? lx : t.scale.x,
					ly > 0.0001f ? ly : t.scale.y,
					lz > 0.0001f ? lz : t.scale.z
				};
				t.position = position;
			}
		}

		// The key to a debug view, in the viewport's bottom-left corner: what the
		// view shows and what its colours mean (the heat scale's range, the
		// normals' axes).
		void draw_view_legend(ImDrawList* dl, ImVec2 origin, ImVec2 size, const raytrail::systems::RaytracerSystem& rt) {
			using raytrail::systems::DebugView;
			const DebugView view = rt.debug_view;
			if (view == DebugView::Image) return;

			const float s = ui::ui_scale();
			const float pad = 8.0f * s;
			const float gap = 4.0f * s;
			const float line = ImGui::GetTextLineHeight();
			const ImU32 text = ImGui::GetColorU32(ui::col::text);
			const ImU32 dim = ImGui::GetColorU32(ui::col::text_dim);

			char light_title[128] = "";
			const bool by_bounce = view == DebugView::LightByBounce;
			const raytrail::systems::RaytracerSystem::ShownBounces shown = rt.shown_bounces();
			if (by_bounce) {
				const int b = shown.last;
				// Between two whole bounces (the animation going from one to the
				// next), the next one fades in.
				const int in = static_cast<int>(std::lround(shown.last_weight * 100.0f));
				if (shown.last_weight < 1.0f && rt.light_bounce_only)
					std::snprintf(light_title, sizeof(light_title), tr("Light by bounce: bounce %d fading out (%d%%), bounce %d in (%d%%)"),
						shown.first, 100 - in, b, in);
				else if (shown.last_weight < 1.0f && b == 1)
					std::snprintf(light_title, sizeof(light_title), tr("Light by bounce: the direct light, bounce 1 fading in (%d%%)"), in);
				else if (shown.last_weight < 1.0f)
					std::snprintf(light_title, sizeof(light_title), tr("Light by bounce: bounces 0 to %d, bounce %d fading in (%d%%)"), b - 1, b, in);
				else if (b == 0) std::snprintf(light_title, sizeof(light_title), "%s", tr("Light by bounce: the direct light (bounce 0)"));
				else if (rt.light_bounce_only) std::snprintf(light_title, sizeof(light_title), tr("Light by bounce: bounce %d alone"), b);
				else std::snprintf(light_title, sizeof(light_title), tr("Light by bounce: bounces 0 to %d"), b);
			}
			const bool noise = view == DebugView::Noise;
			const char* title = by_bounce ? light_title
				: view == DebugView::Normals ? tr("Normals: the way each surface faces")
				: view == DebugView::Albedo ? tr("Albedo: the base colour, without light")
				: view == DebugView::BvhCost ? tr("BVH Cost: tests per camera ray")
				: noise ? tr("Noise: how uncertain each pixel still is")
				: tr("Bounces per path, on average");
			const bool heat = view == DebugView::BvhCost || view == DebugView::Bounces || noise;
			// Light by bounce: a box per bounce up to Max Bounces, the ones shown
			// filled (one fading, as far as it has).
			const int bounces = std::max(0, rt.max_bounces);
			const float box = line;

			// The heat scale's ends: the cost at the top is that or more; the
			// bounces stop at Max Bounces.
			char hi[32] = "";
			if (view == DebugView::BvhCost) std::snprintf(hi, sizeof(hi), "%d+", (int)rt.debug_scale());
			else if (view == DebugView::Bounces) std::snprintf(hi, sizeof(hi), tr("%d = Max Bounces"), (int)rt.debug_scale());
			else if (noise) std::snprintf(hi, sizeof(hi), "%g%%+", rt.noise_max * 100.0f);
			// Noise: the samples so far, and how the error falls with more.
			char note[96] = "";
			if (noise) std::snprintf(note, sizeof(note), tr("after %d samples; four times as many halve it"), rt.get_sample_count());

			const float bar_h = 10.0f * s;
			float w = ImGui::CalcTextSize(title).x;
			float h = line;
			if (heat) {
				w = std::max(w, 180.0f * s);
				h += gap + bar_h + gap + line;
				if (noise) {
					w = std::max(w, ImGui::CalcTextSize(note).x);
					h += gap + line;
				}
			} else if (view == DebugView::Normals) {
				h += gap + line;
			} else if (by_bounce) {
				w = std::max(w, (bounces + 1) * (box + gap) + ImGui::CalcTextSize(fmt(tr("Max Bounces %d"), 10).c_str()).x);
				h += gap + box;
			}

			const ImVec2 p0 = { origin.x + 10.0f * s, origin.y + size.y - 10.0f * s - h - 2.0f * pad };
			dl->AddRectFilled(p0, { p0.x + w + 2.0f * pad, p0.y + h + 2.0f * pad },
				ImGui::GetColorU32(ui::col::alpha(ui::col::chrome, 0.85f)), 4.0f * s);

			ImVec2 c = { p0.x + pad, p0.y + pad };
			dl->AddText(c, text, title);
			c.y += line + gap;

			if (heat) {
				const int segments = 32;
				const float seg_w = w / segments;
				for (int i = 0; i < segments; ++i) {
					const Vector3 a = raytrail::raytracing::heat_color((float)i / segments);
					const Vector3 b = raytrail::raytracing::heat_color((float)(i + 1) / segments);
					const ImU32 ca = ImGui::ColorConvertFloat4ToU32(ImVec4(a.x, a.y, a.z, 1.0f));
					const ImU32 cb = ImGui::ColorConvertFloat4ToU32(ImVec4(b.x, b.y, b.z, 1.0f));
					dl->AddRectFilledMultiColor({ c.x + i * seg_w, c.y }, { c.x + (i + 1) * seg_w, c.y + bar_h }, ca, cb, cb, ca);
				}
				c.y += bar_h + gap;
				dl->AddText(c, dim, noise ? "0%" : "0");
				dl->AddText({ c.x + w - ImGui::CalcTextSize(hi).x, c.y }, dim, hi);
				if (noise) dl->AddText({ c.x, c.y + line + gap }, dim, note);
			} else if (view == DebugView::Normals) {
				// A surface facing each axis, in the colour it shows.
				struct Axis { const char* name; ImVec4 color; };
				const Axis axes[] = {
					{ "+X", { 1.0f, 0.5f, 0.5f, 1.0f } },
					{ "+Y", { 0.5f, 1.0f, 0.5f, 1.0f } },
					{ "+Z", { 0.5f, 0.5f, 1.0f, 1.0f } },
				};
				const float sq = line * 0.7f;
				float x = c.x;
				for (const Axis& a : axes) {
					const float y = c.y + (line - sq) * 0.5f;
					dl->AddRectFilled({ x, y }, { x + sq, y + sq }, ImGui::ColorConvertFloat4ToU32(a.color), 2.0f * s);
					x += sq + gap;
					dl->AddText({ x, c.y }, dim, a.name);
					x += ImGui::CalcTextSize(a.name).x + 3.0f * gap;
				}
			} else if (by_bounce) {
				float x = c.x;
				for (int k = 0; k <= bounces; ++k) {
					const float weight = shown.weight(k);
					const ImVec2 b0 = { x, c.y }, b1 = { x + box, c.y + box };
					if (weight >= 1.0f) {
						dl->AddRectFilled(b0, b1, ImGui::GetColorU32(ui::col::accent), 2.0f * s);
					} else {
						if (weight > 0.0f) dl->AddRectFilled({ b0.x, b1.y - box * weight }, b1, ImGui::GetColorU32(ui::col::accent), 2.0f * s);
						dl->AddRect(b0, b1, dim, 2.0f * s);
					}
					char num[16];
					std::snprintf(num, sizeof(num), "%d", k);
					const ImVec2 ts = ImGui::CalcTextSize(num);
					dl->AddText({ x + (box - ts.x) * 0.5f, c.y + (box - ts.y) * 0.5f }, weight >= 0.5f ? text : dim, num);
					x += box + gap;
				}
				char top[32];
				std::snprintf(top, sizeof(top), tr("Max Bounces %d"), bounces);
				dl->AddText({ x + gap, c.y + (box - line) * 0.5f }, dim, top);
			}
		}

		// What one side of the split screen does differently.
		const char* technique_tag(raytrail::systems::RaytracerSystem::Compare compare,
			const raytrail::systems::RaytracerSystem::Techniques& t) {
			using Compare = raytrail::systems::RaytracerSystem::Compare;
			switch (compare) {
			case Compare::Nee: return t.nee ? tr("Next event estimation") : tr("No next event estimation");
			case Compare::Cosine: return t.cosine ? tr("Diffuse bounces by the cosine") : tr("Uniform diffuse bounces");
			case Compare::Roulette: return t.roulette ? tr("Russian roulette") : tr("No Russian roulette");
			case Compare::Mis: return t.mis ? tr("Multiple importance sampling") : tr("No multiple importance sampling");
			case Compare::Spread: return t.spread ? tr("Random numbers spread evenly") : tr("Independent random numbers");
			case Compare::Bvh: return t.bvh ? "BVH" : tr("No BVH: every shape tested");
			default: return "";
			}
		}

		// A time, with as many decimals as say something.
		std::string milliseconds(float ms) {
			char text[32];
			std::snprintf(text, sizeof(text), ms < 1.0f ? "%.2f ms" : ms < 10.0f ? "%.1f ms" : "%.0f ms", ms);
			return text;
		}

		// The split screen (Raytracer Settings > Techniques > Compare): a line where the
		// compared side begins, and at its top a tag on each side, saying how that side
		// renders. With triangles past the line, a second row says what each side takes,
		// and a click on theirs opens a menu.
		struct SplitTag {
			std::string title, note;
			bool menu = false;
			ImVec2 min{}, max{};
		};
		SplitTag split_tag(std::string title, std::string note, bool menu, float x, float top, bool left) {
			const float s = ui::ui_scale(), pad = 6.0f * s, gap = 8.0f * s;
			SplitTag tag{ std::move(title), std::move(note), menu };
			if (menu) tag.title += "  " ICON_FA_ANGLE_DOWN;
			ImVec2 size = ImGui::CalcTextSize(tag.title.c_str());
			if (!tag.note.empty()) {
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				const ImVec2 below = ImGui::CalcTextSize(tag.note.c_str());
				ImGui::PopFont();
				size = ImVec2(std::max(size.x, below.x), size.y + below.y);
			}
			const float w = std::floor(size.x + 2.0f * pad);
			tag.min = ImVec2(std::floor(left ? x - gap - w : x + gap), top);
			tag.max = ImVec2(tag.min.x + w, std::floor(top + size.y + 1.2f * pad));
			return tag;
		}
		std::array<SplitTag, 2> split_tags(ImVec2 origin, float x, raytrail::systems::RaytracerSystem& rt, const ViewportPanel::TrianglesSide& triangles) {
			using raytrail::render::Shown;
			using Compare = raytrail::systems::RaytracerSystem::Compare;
			const float top = origin.y + 10.0f * ui::ui_scale();
			if (rt.compare == Compare::Filter) {
				// (What it can't do, said where it's missed.)
				const char* note = !rt.can_filter() ? tr("This GPU can't run it") : !rt.filtering() ? tr("Only the Image view is filtered") : "";
				const char *with = tr("Noise filter"), *without = tr("No noise filter");
				return { split_tag(rt.noise_filter ? with : without, rt.noise_filter ? note : "", false, x, top, true),
					split_tag(rt.noise_filter ? without : with, rt.noise_filter ? "" : note, false, x, top, false) };
			}
			if (rt.compare != Compare::Triangles)
				return { split_tag(technique_tag(rt.compare, rt.techniques), "", false, x, top, true),
					split_tag(technique_tag(rt.compare, rt.compared_techniques()), "", false, x, top, false) };
			const float ms = rt.sample_ms();
			const int samples = rt.get_sample_count();
			std::string rays, drawn;
			if (ms > 0.0f) rays = samples == 1 ? fmt(tr("1 sample, %s"), milliseconds(ms).c_str())
				: fmt(tr("%d samples, %s each"), samples, milliseconds(ms).c_str());
			if (triangles.shown == Shown::Triangles) drawn = fmt(tr("%s, each in a colour"), thousands(triangles.count).c_str());
			else if (triangles.shown == Shown::Distances) drawn = tr("The nearer, the lighter");
			else if (triangles.ms > 0.0f) drawn = fmt(tr("1 image, %s"), milliseconds(triangles.ms).c_str());
			return { split_tag(tr("Rays"), rays, false, x, top, true), split_tag(tr("Triangles"), drawn, true, x, top, false) };
		}

		// The line at `x`, lit while the mouse has it, and the tags.
		void draw_compare_split(ImDrawList* dl, ImVec2 origin, ImVec2 size, float x, bool hot, const std::array<SplitTag, 2>& tags, bool menu_hot) {
			const float s = ui::ui_scale(), pad = 6.0f * s;
			dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
			dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y), IM_COL32(0, 0, 0, 110), 4.0f * s);
			dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y), ImGui::GetColorU32(hot ? ui::col::accent : ui::col::text), 2.0f * s);
			for (const SplitTag& tag : tags) {
				dl->AddRectFilled(tag.min, tag.max, ImGui::GetColorU32(ui::col::alpha(tag.menu && menu_hot ? ui::col::raised : ui::col::chrome, 0.85f)), 4.0f * s);
				ImVec2 at(tag.min.x + pad, tag.min.y + 0.6f * pad);
				dl->AddText(at, ImGui::GetColorU32(ui::col::text), tag.title.c_str());
				if (tag.note.empty()) continue;
				at.y += ImGui::GetTextLineHeight();
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				dl->AddText(at, ImGui::GetColorU32(ui::col::text_dim), tag.note.c_str());
				ImGui::PopFont();
			}
			dl->PopClipRect();
		}

		// While the driver compiles the path tracer's shader (RaytracerSystem::
		// compiling), over the rasterized scene that stands in: what the view waits
		// for, and for how long it has.
		void draw_compiling_notice(ImDrawList* dl, ImVec2 origin, ImVec2 size, double seconds) {
			const float s = ui::ui_scale();
			const float pad = 12.0f * s, gap = 10.0f * s, ring = ImGui::GetTextLineHeight() * 0.45f;
			const float wrap = std::min(460.0f * s, size.x - 2.0f * (pad + gap) - 2.0f * ring - gap);
			if (wrap < 110.0f * s) return; // (the toolbar says it too)
			const char* title = tr("Compiling the path tracer for this GPU");
			const char* about = tr("Only the first time: the driver keeps it. Until then, this is the rasterizer's view.");
			// (Not from the start: a driver that stops the window while it compiles takes less.)
			const std::string count = seconds < 3.0 ? std::string() : fmt("%d s", static_cast<int>(seconds));
			const float count_w = ImGui::CalcTextSize("000 s").x, title_wrap = wrap - gap - count_w;
			const ImVec2 title_sz = ImGui::CalcTextSize(title, nullptr, false, title_wrap);
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const ImVec2 about_sz = ImGui::CalcTextSize(about, nullptr, false, wrap);
			ImGui::PopFont();

			const float text_w = std::max(title_sz.x + gap + count_w, about_sz.x);
			const float w = 2.0f * pad + 2.0f * ring + gap + text_w, h = 2.0f * pad + title_sz.y + 3.0f * s + about_sz.y;
			const ImVec2 a(std::floor(origin.x + (size.x - w) * 0.5f), std::floor(origin.y + size.y - h - 18.0f * s));
			dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
			dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), ImGui::GetColorU32(ui::col::alpha(ui::col::chrome, 0.92f)), 6.0f * s);
			dl->AddRect(a, ImVec2(a.x + w, a.y + h), ImGui::GetColorU32(ui::col::border), 6.0f * s);
			const float turn = static_cast<float>(std::fmod(ImGui::GetTime(), 1.0)) * 2.0f * PI;
			dl->PathArcTo(ImVec2(a.x + pad + ring, a.y + pad + 0.5f * ImGui::GetTextLineHeight()), ring, turn, turn + 1.5f * PI, 24);
			dl->PathStroke(ImGui::GetColorU32(ui::col::accent_text), 0, 2.0f * s);
			const float x = a.x + pad + 2.0f * ring + gap;
			dl->AddText(nullptr, 0.0f, ImVec2(x, a.y + pad), ImGui::GetColorU32(ui::col::text), title, nullptr, title_wrap);
			dl->AddText(ImVec2(a.x + w - pad - ImGui::CalcTextSize(count.c_str()).x, a.y + pad), ImGui::GetColorU32(ui::col::text_dim), count.c_str());
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			dl->AddText(nullptr, 0.0f, ImVec2(x, a.y + pad + title_sz.y + 3.0f * s), ImGui::GetColorU32(ui::col::text_dim), about, nullptr, wrap);
			ImGui::PopFont();
			dl->PopClipRect();
		}

		// The numbers behind a debug view at the pixel under the mouse, as a
		// tooltip: what the camera ray hits, what finding it cost, how many
		// times the pixel's paths bounce.
		void draw_view_readout(raytrail::systems::RaytracerSystem& rt, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, ImVec2 origin, ImVec2 size) {
			using raytrail::systems::DebugView;
			const DebugView view = rt.debug_view;
			const int w = rt.get_width(), h = rt.get_height();
			if (view == DebugView::Image || w < 1 || h < 1 || size.x <= 0.0f || size.y <= 0.0f) return;
			const ImVec2 m = ImGui::GetMousePos();
			const int x = (int)((m.x - origin.x) / size.x * (float)w);
			const int y = (int)((m.y - origin.y) / size.y * (float)h);
			if (x < 0 || y < 0 || x >= w || y >= h) return;

			// Bounces is an average over paths, and Noise the spread of their light;
			// the others need the camera ray only.
			const int paths = view == DebugView::Bounces ? 32 : view == DebugView::Noise ? 64 : 0;
			const auto probe = rt.probe_pixel(camera, cam_transform, x, y, w, h, paths);
			if (!ImGui::BeginTooltip()) return;
			if (probe.hit) {
				const auto* tag = raytrail::get_registry().try_get_component<raytrail::components::TagComponent>(probe.entity);
				ImGui::TextColored(ui::col::text_dim, "%s", tag && !tag->name.empty() ? tag->name.c_str() : tr("Unnamed object"));
			} else {
				ImGui::TextColored(ui::col::text_dim, "%s", tr("The sky: the camera ray hits nothing"));
			}
			switch (view) {
			case DebugView::Normals:
				if (probe.hit) ImGui::Text(tr("Normal  %.2f  %.2f  %.2f"), probe.normal.x, probe.normal.y, probe.normal.z);
				break;
			case DebugView::Albedo:
				if (probe.hit) {
					// Back to the colour as the material sets it (the tracer reads it as pow 2.2).
					const auto srgb = [](float v) { return (int)std::lround(std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f); };
					const int r = srgb(probe.base_color.x), g = srgb(probe.base_color.y), b = srgb(probe.base_color.z);
					ImGui::ColorButton("##Albedo", ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f), ImGuiColorEditFlags_NoTooltip);
					ImGui::SameLine();
					ImGui::Text(tr("Base colour  %d  %d  %d"), r, g, b);
				}
				break;
			case DebugView::BvhCost:
				ImGui::Text(tr("%d tests"), probe.cost.total());
				ImGui::TextColored(ui::col::text_dim, tr("%d BVH nodes entered, %d shapes and triangles tested"),
					probe.cost.nodes, probe.cost.primitives);
				break;
			case DebugView::Bounces:
				ImGui::Text(tr("%.2f bounces on average"), probe.bounces);
				ImGui::TextColored(ui::col::text_dim, tr("over %d paths through this pixel (Max Bounces %d)"), probe.paths, rt.max_bounces);
				break;
			case DebugView::Noise: {
				// How far one sample strays from the pixel's mean (over the probe's
				// paths), and what that leaves after the samples the image has: that
				// spread over the square root of their number, over the mean.
				if (probe.mean <= 1e-6f) {
					ImGui::TextUnformatted(tr("Black: no light, no noise"));
					break;
				}
				const int n = std::max(1, rt.get_sample_count());
				const float error = probe.sigma / std::sqrt(static_cast<float>(n)) / probe.mean;
				ImGui::Text(tr("\xC2\xB1 %.1f%% after %d samples"), error * 100.0f, n);
				ImGui::TextColored(ui::col::text_dim, tr("\xC2\xB1 %.1f%% after %d: four times the samples, half the error"),
					error * 50.0f, n * 4);
				if (rt.techniques_at(x, w).spread)
					ImGui::TextColored(ui::col::text_dim, "%s", tr("or less: its random numbers are spread evenly"));
				ImGui::TextColored(ui::col::text_dim, tr("one sample strays \xC2\xB1 %.0f%% from the mean (over %d paths)"),
					probe.sigma / probe.mean * 100.0f, probe.paths);
				break;
			}
			case DebugView::LightByBounce: {
				// The pixel's light by bounce, over its first paths (the path inspector's).
				constexpr int paths = 32;
				std::vector<raytrail::raytracing::PathRecord> records;
				records.reserve(paths);
				for (int k = 0; k < paths; ++k) records.push_back(rt.inspect_pixel(camera, cam_transform, x, y, w, h, k));
				ImGui::TextColored(ui::col::text_dim, tr("Its light by bounce, over %d paths"), paths);
				PathInspectorPanel::draw_light_by_bounce(light_by_bounce(records), rt, 140.0f * ui::ui_scale());
				break;
			}
			default:
				break;
			}
			ImGui::EndTooltip();
		}

	} // namespace

	void ViewportPanel::on_start() {
		m_Texture = LoadRenderTexture((int)m_Bounds.x, (int)m_Bounds.y);
	}

	void ViewportPanel::on_shutdown() const {
		UnloadRenderTexture(m_Texture);
	}

	const char* const ViewportPanel::kTrianglesShown[3] = { N_("The image"), N_("Each triangle"), N_("The distances") };

	void ViewportPanel::begin_render() { begin_render((int)m_Bounds.x, (int)m_Bounds.y); }

	void ViewportPanel::begin_render(int width, int height) {
		if ((m_Texture.texture.width != width || m_Texture.texture.height != height) && width > 0 && height > 0) {
			UnloadRenderTexture(m_Texture);
			m_Texture = LoadRenderTexture(width, height);
		}
		BeginTextureMode(m_Texture);
	}

	void ViewportPanel::end_render() {
		EndTextureMode();
	}

	Ray ViewportPanel::mouse_ray(Vector2 viewport_pos, const raytrail::components::TransformComponent& cam_transform,
		const raytrail::components::CameraComponent& camera) const {
		const ImVec2 mouse_pos = ImGui::GetMousePos();
		const Vector2 rel_mouse = { mouse_pos.x - viewport_pos.x, mouse_pos.y - viewport_pos.y };
		const float nx = (2.0f * rel_mouse.x) / m_Bounds.x - 1.0f;
		const float ny = 1.0f - (2.0f * rel_mouse.y) / m_Bounds.y;

		const Matrix view = MatrixLookAt(cam_transform.position, camera.target, camera.up);
		const Matrix proj = MatrixPerspective(camera.fov * DEG2RAD, m_Bounds.x / m_Bounds.y, 0.01f, 1000.0f);
		const Matrix inv = MatrixInvert(MatrixMultiply(view, proj));

		const float wx = inv.m0 * nx + inv.m4 * ny + inv.m8 + inv.m12;
		const float wy = inv.m1 * nx + inv.m5 * ny + inv.m9 + inv.m13;
		const float wz = inv.m2 * nx + inv.m6 * ny + inv.m10 + inv.m14;
		const float ww = inv.m3 * nx + inv.m7 * ny + inv.m11 + inv.m15;

		Ray ray;
		ray.position = cam_transform.position;
		ray.direction = Vector3Normalize(Vector3Subtract({ wx / ww, wy / ww, wz / ww }, ray.position));
		return ray;
	}

	void ViewportPanel::handle_asset_drop(const std::string& vfs_path, const Ray& ray, editor::CommandHistory& command_history) {
		std::string ext = std::filesystem::path(vfs_path).extension().string();
		std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		const std::string file = std::filesystem::path(vfs_path).filename().string();
		auto& reg = raytrail::get_registry();

		// The exact surface under the mouse: the path tracer's CPU BVH, built for
		// this one drop (model BVHs are cached, so it's only the top level).
		raytrail::raytracing::BVH bvh;
		bvh.build(reg);
		const Vector3 d = ray.direction;
		const Vector3 inv_dir = {
			1.0f / (std::abs(d.x) > 1e-8f ? d.x : 1e-8f),
			1.0f / (std::abs(d.y) > 1e-8f ? d.y : 1e-8f),
			1.0f / (std::abs(d.z) > 1e-8f ? d.z : 1e-8f) };
		const auto hit = bvh.traverse(ray.position, d, inv_dir, FLT_MAX);

		if (ext == ".glb" || ext == ".obj") {
			// On the surface under the mouse; over empty space, on the ground plane
			// (or a few units ahead when the mouse points above the horizon).
			Vector3 at;
			if (hit) at = hit->hit_point;
			else if (d.y < -1e-4f) at = Vector3Add(ray.position, Vector3Scale(d, -ray.position.y / d.y));
			else at = Vector3Add(ray.position, Vector3Scale(d, 8.0f));
			const auto id = spawn_model(reg, command_history, vfs_path, at);
			raytrail::get_event_bus().publish<raytrail::events::EntitySelectedEvent>(id);
		} else if (ext == ".lua") {
			if (!hit || hit->entity == raytrail::entity::null) {
				ui::toast(ui::ToastKind::Warning, fmt(tr("Drop %s onto an object to attach it."), file.c_str()));
				return;
			}
			std::string name = tr("the object");
			if (auto* tag = reg.try_get_component<raytrail::components::TagComponent>(hit->entity))
				if (!tag->name.empty()) name = tag->name;
			if (attach_script(reg, command_history, hit->entity, vfs_path))
				ui::toast(ui::ToastKind::Success, fmt(tr("Attached %s to %s."), file.c_str(), name.c_str()));
			else
				ui::toast(ui::ToastKind::Info, fmt(tr("%s already runs %s."), name.c_str(), file.c_str()));
			raytrail::get_event_bus().publish<raytrail::events::EntitySelectedEvent>(hit->entity);
		} else {
			ui::toast(ui::ToastKind::Info, tr("Drop models (.glb, .obj) here to place them, or .lua scripts onto an object."));
		}
	}

	void ViewportPanel::on_imgui_render(raytrail::components::TransformComponent& cam_transform, raytrail::components::CameraComponent& camera, raytrail::Entity selected_entity, const std::vector<raytrail::entity::entity_id>& selection_roots, int gizmo_type, editor::CommandHistory& command_history, Texture2D* raytraced_texture, bool is_render_mode, bool is_play_mode, raytrail::systems::RaytracerSystem* raytracer, PathInspectorPanel* path_inspector) {
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 0, 0 });
		ImGui::Begin(window_title("Scene View"));

		m_IsFocused = ImGui::IsWindowFocused();
		m_IsHovered = ImGui::IsWindowHovered();

		ImVec2 viewportPanelSize = ImGui::GetContentRegionAvail();
		m_Bounds = { viewportPanelSize.x, viewportPanelSize.y };
		ImVec2 viewportPos = ImGui::GetCursorScreenPos();

		// ==========================================
		// RENDER OUTPUT TOGGLE
		// ==========================================
		// The caller passes the raytraced texture only when it should replace the raster view (Render mode, or Play mode through the path tracer).
		if (raytraced_texture && raytraced_texture->id != 0) {
			// Draw the Raytracer texture, stretched to perfectly fit the viewport bounds
			rlImGuiImageSize(raytraced_texture, (int)m_Bounds.x, (int)m_Bounds.y);
		} else {
			// Standard OpenGL Real-Time Viewport
			rlImGuiImageRenderTexture(&m_Texture);
		}

		// Content Browser drops (Edit mode): models land where the mouse points,
		// scripts attach to the object under it.
		if (!is_render_mode && !is_play_mode && ImGui::BeginDragDropTarget()) {
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
				handle_asset_drop((const char*)payload->Data,
					mouse_ray({ viewportPos.x, viewportPos.y }, cam_transform, camera), command_history);
			}
			ImGui::EndDragDropTarget();
		}

		// The split screen's line, where the compared side begins (Raytracer
		// Settings > Techniques > Compare), at the column the image splits at.
		// While the mouse is on it, or drags it, clicks are the line's.
		const bool compiling = raytracer && raytracer->compiling(); // (its image isn't there yet: nor what's drawn over it)
		const bool comparing = is_render_mode && raytracer && !compiling &&
			raytracer->compare != raytrail::systems::RaytracerSystem::Compare::None;
		const bool by_triangles = comparing && raytracer->compare == raytrail::systems::RaytracerSystem::Compare::Triangles;
		float split_x = 0.0f;
		bool split_hot = false, menu_hot = false;
		std::array<SplitTag, 2> tags;
		if (comparing) {
			const int w = std::max(1, raytracer->get_width());
			const float split = static_cast<float>(raytracer->split_column(w)) / static_cast<float>(w);
			const ImVec2 image(std::floor(m_Bounds.x), std::floor(m_Bounds.y));
			split_x = viewportPos.x + image.x * split;
			const ImVec2 mouse = ImGui::GetMousePos();
			split_hot = m_SplitDragging || (ImGui::IsWindowHovered() && std::abs(mouse.x - split_x) <= 6.0f * ui::ui_scale()
				&& mouse.y >= viewportPos.y && mouse.y <= viewportPos.y + m_Bounds.y);
			tags = split_tags(viewportPos, split_x, *raytracer, triangles);
			menu_hot = tags[1].menu && !split_hot && ImGui::IsWindowHovered()
				&& mouse.x >= tags[1].min.x && mouse.x < tags[1].max.x && mouse.y >= tags[1].min.y && mouse.y < tags[1].max.y;
			// The triangles' image, over the traced one (a render texture is stored bottom-up).
			if (by_triangles && split < 1.0f)
				ImGui::GetWindowDrawList()->AddImage(ImTextureID(m_Texture.texture.id), ImVec2(split_x, viewportPos.y),
					ImVec2(viewportPos.x + image.x, viewportPos.y + image.y), ImVec2(split, 1.0f), ImVec2(1.0f, 0.0f));
		}
		const bool split_has_mouse = split_hot || menu_hot; // what's under it isn't the image, for a click or a readout

		// The path inspector's path, over the path-traced image, and the key to a debug view.
		if (is_render_mode && path_inspector)
			path_inspector->draw_overlay(ImGui::GetWindowDrawList(), viewportPos, ImVec2(m_Bounds.x, m_Bounds.y), camera, cam_transform);
		if (comparing) draw_compare_split(ImGui::GetWindowDrawList(), viewportPos, ImVec2(m_Bounds.x, m_Bounds.y), split_x, split_hot, tags, menu_hot);
		// Its rays under the mouse light up (a click, below, selects one), unless a click picks.
		if (is_render_mode && path_inspector && !path_inspector->picking() && !split_has_mouse && ImGui::IsWindowHovered()) {
			const ImVec2 mouse = ImGui::GetMousePos();
			path_inspector->hover_ray(PathProjector(camera, cam_transform, { viewportPos.x, viewportPos.y }, { m_Bounds.x, m_Bounds.y }),
				{ mouse.x, mouse.y });
		}
		if (is_render_mode && raytracer && !compiling)
			draw_view_legend(ImGui::GetWindowDrawList(), viewportPos, ImVec2(m_Bounds.x, m_Bounds.y), *raytracer);

		if (compiling) {
			if (m_CompilingSince < 0.0) m_CompilingSince = ImGui::GetTime();
			draw_compiling_notice(ImGui::GetWindowDrawList(), viewportPos, ImVec2(m_Bounds.x, m_Bounds.y), ImGui::GetTime() - m_CompilingSince);
		} else {
			m_CompilingSince = -1.0;
		}

		// Mode identity: frame the viewport in the mode's color so the editor state reads at a glance (green = playing, purple = rendering).
		if (is_render_mode || is_play_mode) {
			ImU32 frame_col = ImGui::GetColorU32(is_render_mode ? ui::col::accent : ui::col::success);
			ImGui::GetWindowDrawList()->AddRect(
				ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), frame_col, 0.0f, 0, 3.0f);
		}

		// A debug view's numbers under the mouse (not while flying the camera, nor over the
		// triangles' side: it shows no such view).
		if (is_render_mode && raytracer && ImGui::IsItemHovered() && !split_has_mouse && !ImGui::IsMouseDown(ImGuiMouseButton_Right)
			&& !(by_triangles && ImGui::GetMousePos().x >= split_x))
			draw_view_readout(*raytracer, camera, cam_transform, viewportPos, ImVec2(m_Bounds.x, m_Bounds.y));

		// ==========================================
		// EDITOR TOOLS (gizmos + click-picking) — Edit mode only.
		// Disabled in Render (the path tracer owns the view) and in Play (the
		// mouse belongs to the game, so a click shouldn't select or drag entities).
		// ==========================================
		if (!is_render_mode && !is_play_mode) {

			// ==========================================
			// IMGUIZMO INTEGRATION
			// ==========================================
			if (selected_entity.is_valid() && gizmo_type != -1) {
				if (auto* t = selected_entity.try_get_component<raytrail::components::TransformComponent>()) {
					ImGuizmo::SetOrthographic(false);
					ImGuizmo::SetDrawlist();
					ImGuizmo::SetRect(viewportPos.x, viewportPos.y, m_Bounds.x, m_Bounds.y);

					Matrix view = MatrixLookAt(
						{ cam_transform.position.x, cam_transform.position.y, cam_transform.position.z },
						{ camera.target.x, camera.target.y, camera.target.z },
						{ camera.up.x, camera.up.y, camera.up.z }
					);
					Matrix proj = MatrixPerspective(camera.fov * DEG2RAD, m_Bounds.x / m_Bounds.y, 0.01f, 1000.0f);

					Matrix viewGL = MatrixTranspose(view);
					Matrix projGL = MatrixTranspose(proj);

					Matrix worldGL = MatrixTranspose(t->model_matrix);
					float transform_matrix[16];
					for (int i = 0; i < 16; i++) transform_matrix[i] = ((float*)&worldGL)[i];

					bool snap_active = ImGui::GetIO().KeyCtrl;
					float snap_value = (gizmo_type == ImGuizmo::ROTATE) ? 45.0f : 0.5f;
					float snap[3] = { snap_value, snap_value, snap_value };

					// --- UNDO / REDO TRACKING ---
					// The gizmo sits on the active entity; the rest of the selection
					// (`selection_roots`: no selected ancestor, since descendants
					// follow their parents) takes the same world-space change. The
					// whole drag is one undo step.
					static bool was_using_gizmo = false;
					static std::vector<std::pair<raytrail::Entity, raytrail::components::TransformComponent>> start_states;

					ImGuizmo::Manipulate((float*)&viewGL, (float*)&projGL, (ImGuizmo::OPERATION)gizmo_type, ImGuizmo::LOCAL, transform_matrix, nullptr, snap_active ? snap : nullptr);

					auto& reg = raytrail::get_registry();
					if (ImGuizmo::IsUsing()) {
						if (!was_using_gizmo) {
							// User JUST clicked the gizmo: record where everything starts.
							start_states.clear();
							for (auto e : selection_roots)
								if (auto* mt = reg.try_get_component<raytrail::components::TransformComponent>(e))
									start_states.push_back({ reg.get_entity(e), *mt });
							was_using_gizmo = true;
						}

						Matrix modifiedWorldGL;
						for (int i = 0; i < 16; i++) ((float*)&modifiedWorldGL)[i] = transform_matrix[i];
						const Matrix modifiedWorld = MatrixTranspose(modifiedWorldGL);

						// This frame's change, applied after an entity's world matrix:
						// into the active entity's old frame, out through its new one.
						const Matrix delta = MatrixMultiply(MatrixInvert(t->model_matrix), modifiedWorld);

						for (auto e : selection_roots) {
							auto* mt = reg.try_get_component<raytrail::components::TransformComponent>(e);
							if (!mt) continue;
							const bool is_active = (e == selected_entity.get_id());
							const Matrix world = is_active ? modifiedWorld : MatrixMultiply(mt->model_matrix, delta);

							Matrix local = world;
							if (mt->parent != raytrail::entity::null)
								if (auto* parent_t = reg.try_get_component<raytrail::components::TransformComponent>(mt->parent))
									local = MatrixMultiply(world, MatrixInvert(parent_t->model_matrix));
							apply_gizmo(*mt, local, gizmo_type, /*follow_pivot*/ !is_active);
						}
					} else if (was_using_gizmo) {
						// User JUST released the mouse: push what moved.
						was_using_gizmo = false;
						auto batch = std::make_unique<editor::BatchCommand>();
						for (auto& [entity, start] : start_states) {
							if (!entity.is_valid() || !entity.has_component<raytrail::components::TransformComponent>()) continue;
							batch->add(std::make_unique<editor::ModifyComponentCommand<raytrail::components::TransformComponent>>(
								entity, start, entity.get_component<raytrail::components::TransformComponent>()));
						}
						if (!batch->empty()) command_history.AddCommand(std::move(batch));
						start_states.clear();
					}
				}
			}

			// ==========================================
			// 3D MOUSE PICKING (RAYCAST)
			// ==========================================
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered() && !ImGuizmo::IsOver()) {
				ImVec2 mouse_pos = ImGui::GetMousePos();
				Vector2 rel_mouse = { mouse_pos.x - viewportPos.x, mouse_pos.y - viewportPos.y };

				if (rel_mouse.x >= 0 && rel_mouse.x <= m_Bounds.x && rel_mouse.y >= 0 && rel_mouse.y <= m_Bounds.y) {
					const Ray ray = mouse_ray({ viewportPos.x, viewportPos.y }, cam_transform, camera);

					// What the click lands on: the nearest surface under it.
					const raytrail::entity::entity_id hit_entity = pick_entity(raytrail::get_registry(), ray);
					// Ctrl or Shift+click adds the object to the selection or
					// removes it (clicking empty space then keeps the selection).
					const ImGuiIO& io = ImGui::GetIO();
					if (io.KeyCtrl || io.KeyShift) {
						if (hit_entity != raytrail::entity::null)
							raytrail::get_event_bus().publish<raytrail::events::EntitySelectedEvent>(hit_entity, true);
					} else {
						raytrail::get_event_bus().publish<raytrail::events::EntitySelectedEvent>(hit_entity);
					}
				}
			}

		} // <-- End of !is_render_mode block

		// Dragging the split screen's line moves where the compared side begins.
		if (comparing) {
			if (split_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
			if (split_hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_SplitDragging = true;
			if (m_SplitDragging && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
				m_SplitDragging = false;
			} else if (m_SplitDragging && ImGui::GetIO().MouseDelta.x != 0.0f && m_Bounds.x > 0.0f) {
				raytracer->compare_split = std::clamp((ImGui::GetMousePos().x - viewportPos.x) / m_Bounds.x, 0.02f, 0.98f);
				// (With triangles, or the noise filter, the samples are the same on both sides.)
				if (!by_triangles && raytracer->compare != raytrail::systems::RaytracerSystem::Compare::Filter) raytracer->reset_accumulation();
			}
		} else {
			m_SplitDragging = false;
		}
		// What the triangles' side shows, from its tag's menu.
		if (menu_hot) {
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ImGui::OpenPopup("##TrianglesShown");
		}
		if (by_triangles) {
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * ui::ui_scale(), 8.0f * ui::ui_scale()));
			ImGui::SetNextWindowPos(ImVec2(tags[1].min.x, tags[1].max.y + 4.0f * ui::ui_scale()));
			if (ImGui::BeginPopup("##TrianglesShown")) {
				for (int i = 0; i < IM_ARRAYSIZE(kTrianglesShown); ++i)
					if (ImGui::MenuItem(tr(kTrianglesShown[i]), nullptr, static_cast<int>(triangles.shown) == i))
						triangles.shown = static_cast<raytrail::render::Shown>(i);
				ImGui::EndPopup();
			}
			ImGui::PopStyleVar();
		}

		// ==========================================
		// CLICK-TO-FOCUS (Render mode → set the DoF focal plane from the clicked point)
		// ==========================================
		if (is_render_mode && raytracer && !split_has_mouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered()) {
			ImVec2 mouse_pos = ImGui::GetMousePos();
			Vector2 rel_mouse = { mouse_pos.x - viewportPos.x, mouse_pos.y - viewportPos.y };

			if (rel_mouse.x >= 0 && rel_mouse.x <= m_Bounds.x && rel_mouse.y >= 0 && rel_mouse.y <= m_Bounds.y) {
				if (path_inspector && path_inspector->picking()) {
					// The path inspector is picking: this pixel's path, not the focus.
					path_inspector->pick(rel_mouse.x / m_Bounds.x, rel_mouse.y / m_Bounds.y);
				} else if (path_inspector && path_inspector->select_ray(
					PathProjector(camera, cam_transform, { viewportPos.x, viewportPos.y }, { m_Bounds.x, m_Bounds.y }), { mouse_pos.x, mouse_pos.y })) {
					// A ray of the inspected paths: selected, its properties in the panel (the focus stays).
				} else {
					const Ray ray = mouse_ray({ viewportPos.x, viewportPos.y }, cam_transform, camera);
					raytracer->focus_on_ray(raytrail::get_registry(), ray.position, ray.direction);
				}
			}
		}

		ImGui::End();
		ImGui::PopStyleVar();
	}
}