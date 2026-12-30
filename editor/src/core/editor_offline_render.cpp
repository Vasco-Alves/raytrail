#include "editor/core/editor_app.hpp"
#include "editor/ui/toast.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <raytrail/core/engine.hpp>
#include <raytrail/core/file_system.hpp>
#include <raytrail/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>

// Offline rendering: the PNG export and the animation render. Both flows own
// the raytracer while they run (m_IsExporting pauses the viewport pass and the
// viewport-size tracker), render at their own export resolution/samples, and
// restore the viewport configuration when they finish or get cancelled.

namespace editor {

	// "game://scenes/foo.json" -> "game://scenes/foo.anim.json"
	std::string EditorApp::anim_sidecar_path() const {
		std::string path = m_CurrentScenePath;
		if (auto pos = path.rfind(".json"); pos != std::string::npos) path.erase(pos);
		return path + ".anim.json";
	}

	void EditorApp::save_animation_sidecar() {
		if (m_CurrentScenePath.empty()) return;

		// Refresh each track's saved name from the live Tag (entities are
		// referenced by name in the sidecar, so renames must carry over).
		auto& reg = raytrail::get_registry();
		for (auto& tr : m_Animation.entity_tracks) {
			if (tr.entity == raytrail::entity::null || !reg.is_alive(tr.entity)) continue;
			if (auto* tag = reg.try_get_component<raytrail::components::TagComponent>(tr.entity))
				if (!tag->name.empty()) tr.entity_name = tag->name;
		}

		auto physical = raytrail::fs::resolve_if_virtual(anim_sidecar_path());

		if (m_Animation.empty()) {
			// No track: don't leave a stale sidecar behind.
			std::error_code ec;
			std::filesystem::remove(physical, ec);
			return;
		}
		std::ofstream ofs(physical);
		if (ofs) ofs << m_Animation.to_json().dump(2);
	}

	void EditorApp::load_animation_sidecar() {
		m_Animation = {};
		m_AnimationPanel.stop_preview();
		m_TrailViewPanel.set_on_keys(true); // a new animation's Trail View keys move its camera
		if (m_CurrentScenePath.empty()) return;

		std::ifstream ifs(raytrail::fs::resolve_if_virtual(anim_sidecar_path()));
		if (!ifs) return;
		try {
			nlohmann::json j;
			ifs >> j;
			m_Animation.from_json(j);
			// Entity ids change on every scene load — re-bind tracks by name.
			m_Animation.resolve_entities(raytrail::get_registry());
		} catch (...) {
			raytrail::logger::warn("Could not parse animation sidecar: " + anim_sidecar_path());
		}
	}

	// Switches the raytracer to the export configuration and hands rendering to
	// the "Rendering Animation" popup, which renders frame 0..N-1 back to back.
	void EditorApp::start_animation_render() {
		// Output folder: renders/anim_<timestamp>/frame_0001.png ...
		std::string renders_dir = (m_ProjectPath / "renders").string();
		if (!raytrail::fs::exists(renders_dir)) raytrail::fs::create_directory(renders_dir);

		auto now = std::time(nullptr);
		char time_str[64];
		std::tm tm_buf{};
#ifdef _WIN32
		localtime_s(&tm_buf, &now);
#else
		localtime_r(&now, &tm_buf);
#endif
		std::strftime(time_str, sizeof(time_str), "%Y%m%d_%H%M%S", &tm_buf);
		m_AnimOutDir = (m_ProjectPath / "renders" / (std::string("anim_") + time_str)).string();
		if (!raytrail::fs::exists(m_AnimOutDir)) raytrail::fs::create_directory(m_AnimOutDir);

		// Sanitize the settings (shared with the PNG export).
		if (m_Raytracer.export_width < 1)  m_Raytracer.export_width = 1;
		if (m_Raytracer.export_height < 1) m_Raytracer.export_height = 1;
		if (m_Raytracer.export_samples < 1) m_Raytracer.export_samples = 1;
		if (m_Raytracer.export_bounces < 1)  m_Raytracer.export_bounces = 1;
		if (m_Raytracer.export_bounces > 16) m_Raytracer.export_bounces = 16;
		if (m_AnimFps < 1)   m_AnimFps = 1;
		if (m_AnimFps > 240) m_AnimFps = 240;

		// Save the viewport state the render overrides (same fields as the PNG
		// export — the two offline flows are mutually exclusive).
		m_PreviewW = m_Raytracer.get_width();
		m_PreviewH = m_Raytracer.get_height();
		m_ExportSavedPreviewSamples = m_Raytracer.preview_samples;
		m_ExportSavedAccumulate = m_Raytracer.accumulate;
		m_ExportSavedBounces = m_Raytracer.max_bounces;

		m_Raytracer.accumulate = true;
		m_Raytracer.filter_finished_only = true;
		if (m_AnimTrailView) {
			// The Trail View rasterizes the scene at the export size; the path
			// tracer keeps the viewport's resolution (the picked pixel stays the
			// same pixel) and only renders the image on the render camera's plane.
			m_TrailImageSamples = std::clamp(m_TrailImageSamples, 1, 256);
			m_Raytracer.preview_samples = m_TrailImageSamples;
		} else {
			m_Raytracer.resize(m_Raytracer.export_width, m_Raytracer.export_height);
			m_Raytracer.preview_samples = m_Raytracer.export_samples;
			m_Raytracer.max_bounces = m_Raytracer.export_bounces;
		}

		// As many frames as the animation lasts at its speed.
		float dur = m_Animation.play_duration();
		m_AnimTotalFrames = dur > 0.0f ? (int)std::ceil(dur * (float)m_AnimFps) + 1 : 1;
		m_AnimRenderFrame = 0;
		// The path's playback moves on frame by frame, not with the screen.
		m_PathInspectorPanel.set_export_clock(m_AnimTrailView);

		// Put the playhead on frame 0 and start accumulating.
		apply_animation_at(0.0f);

		m_IsExporting = true;     // pauses the viewport pass + resolution tracker
		m_IsRenderingAnim = true; // routes progress UI to the animation popup
	}

	InspectorTargets EditorApp::inspector_targets() {
		InspectorTargets targets;
		// Rendering the Trail View drives it, whatever panels are open.
		if (m_IsRenderingAnim && m_AnimTrailView) return { &m_PathInspectorPanel, &m_TrailViewPanel };
		if (m_SceneState != SceneState::Render || !active_panels().path_inspector) return targets;
		targets.inspector = &m_PathInspectorPanel;
		if (active_panels().trail_view) targets.trail = &m_TrailViewPanel;
		return targets;
	}

	void EditorApp::apply_animation_at(float t) {
		if (!m_Animation.keys.empty())
			apply_keyframe(m_Animation.evaluate(t), m_EditorCameraTransform, m_EditorCamera, m_Raytracer);
		if (!m_Animation.env_keys.empty())
			apply_environment(m_Animation.evaluate_env(t), raytrail::get_registry());
		if (!m_Animation.light_keys.empty())
			apply_light_bounce(m_Animation.evaluate_light(t), m_Raytracer);
		apply_inspector_tracks(m_Animation, t, inspector_targets());

		if (m_Animation.entity_tracks.empty()) {
			m_Raytracer.reset_accumulation();
		} else {
			apply_entity_tracks(m_Animation, t, raytrail::get_registry());
			raytrail::world_update(0.0f); // rebuild model matrices before the BVH
			m_Raytracer.reset_accumulation(&raytrail::get_registry());
		}
	}

	// All offline-render popups: the export/animation settings dialogs and the
	// two progress dialogs that actually drive the renders chunk by chunk.
	void EditorApp::draw_offline_render_modals() {
		using namespace ui;
		const float s = ui_scale();
		const ImVec2 button_size(150.0f * s, 0.0f);

		// Output size row shared by both dialogs: width x height plus the
		// common presets, so nobody has to remember 3840 x 2160.
		auto resolution_rows = [&]() {
			property(tr("Resolution"));
			const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
			ImGui::SetNextItemWidth(half);
			ImGui::InputInt("##Width", &m_Raytracer.export_width, 0);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(half);
			ImGui::InputInt("##Height", &m_Raytracer.export_height, 0);

			property(tr("Presets"));
			struct Preset { const char* label; int w, h; };
			static const Preset presets[] = { { "HD", 1280, 720 }, { "Full HD", 1920, 1080 }, { "QHD", 2560, 1440 }, { "4K", 3840, 2160 } };
			const float pw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.0f) / 4.0f;
			for (int i = 0; i < IM_ARRAYSIZE(presets); ++i) {
				if (i > 0) ImGui::SameLine();
				const bool current = m_Raytracer.export_width == presets[i].w && m_Raytracer.export_height == presets[i].h;
				if (button(presets[i].label, current ? Kind::Primary : Kind::Secondary, ImVec2(pw, 0.0f))) {
					m_Raytracer.export_width = presets[i].w;
					m_Raytracer.export_height = presets[i].h;
				}
				char tip[32];
				snprintf(tip, sizeof(tip), "%d x %d", presets[i].w, presets[i].h);
				tooltip(tip);
			}
		};

		// ==========================================
		// 2. EXPORT RENDER MODAL (Settings)
		// ==========================================
		if (m_ShowExportModal) ImGui::OpenPopup(window_title("Export Image"));
		ImGui::SetNextWindowSize(ImVec2(480.0f * s, 0.0f));
		if (ImGui::BeginPopupModal(window_title("Export Image"), &m_ShowExportModal, ImGuiWindowFlags_NoResize)) {
			ImGui::PushTextWrapPos(0.0f);
			dim_text(tr("Path-traces the current view at high resolution and saves a PNG in the project's renders/ folder."));
			// A debug view exports as it is shown (Raytracer Settings > View).
			if (m_Raytracer.debug_view == raytrail::systems::DebugView::LightByBounce)
				ImGui::TextColored(col::info, "%s", tr(ICON_FA_CIRCLE_INFO, "The View shows the light of some bounces only (Light by bounce): "
					"that is what gets saved."));
			else if (m_Raytracer.debug_view != raytrail::systems::DebugView::Image)
				ImGui::TextColored(col::info, "%s", tr(ICON_FA_CIRCLE_INFO, "The View is a debug view: it is what gets saved, not the image."));
			ImGui::PopTextWrapPos();
			ImGui::Spacing();

			// These apply ONLY to the export: the viewport keeps its own
			// resolution / samples / bounces and gets them back afterwards.
			if (begin_properties("##ExportProps")) {
				resolution_rows();
				property(tr("Samples"), tr("Rays per pixel. Noise falls with the square root, or faster:\n4x the samples = half the noise or less."));
				ImGui::InputInt("##Samples", &m_Raytracer.export_samples);
				draw_noise_filter_row(m_Raytracer.debug_view == raytrail::systems::DebugView::Image,
					tr("Filters the image once it has all its samples (the same setting as in Raytracer Settings > Sampling).\n"
						"A few samples look like many more, but fine reflections fade, and soft blotches stay where little\n"
						"light arrives: with more samples, less of either."));
				property(tr("Max Bounces"));
				ImGui::InputInt("##Bounces", &m_Raytracer.export_bounces);
				end_properties();
			}

			// Workload estimate: helps pick a backend before committing. GPU
			// work is dispatched in short row bands (so a heavy frame can't trip
			// the OS GPU watchdog), but very large exports still tax the UI.
			{
				double mpx = (double)m_Raytracer.export_width * (double)m_Raytracer.export_height / 1e6;
				double work = mpx * (double)std::max(1, m_Raytracer.export_bounces);
				// Output image + float accumulation + readback staging, and what the noise filter works in.
				int vram_mb = (int)(mpx * (24.0 + (m_Raytracer.filtering() ? raytrail::render::NoiseFilter::kBytesPerPixel : 0))) + 1;

				ImGui::Spacing();
				ImGui::PushFont(nullptr, kFontSizeSmall);
				ImGui::TextColored(col::text_faint, tr("%.1f MP per sample   ~%d MB VRAM   %d samples   %s backend"),
					mpx, vram_mb, m_Raytracer.export_samples,
					m_Raytracer.current_backend == raytrail::systems::RenderBackend::GPU ? "GPU" : "CPU");
				ImGui::PopFont();

				const char* warning = nullptr;
				if (m_Raytracer.current_backend == raytrail::systems::RenderBackend::GPU) {
					if (work > 120.0) warning = tr("Very heavy GPU export: the UI will be sluggish while it runs. "
						"If your GPU driver still resets, switch the Backend to CPU.");
					else if (work > 40.0) warning = tr("Heavy GPU export: rendered in bands; the UI may stutter.");
				} else if (work > 8.0) {
					warning = tr("The CPU will be slow at this size. The GPU backend renders in watchdog-safe "
						"bands and is usually the faster, safe choice.");
				}
				if (warning) {
					ImGui::TextColored(col::warning, ICON_FA_TRIANGLE_EXCLAMATION);
					ImGui::SameLine();
					ImGui::PushTextWrapPos(0.0f);
					ImGui::TextColored(col::warning, "%s", warning);
					ImGui::PopTextWrapPos();
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			if (button(tr(ICON_FA_IMAGE, "Render & Save"), Kind::Primary, button_size)) {

				// 1. Create directory and filename
				std::string renders_dir = (m_ProjectPath / "renders").string();
				if (!raytrail::fs::exists(renders_dir)) raytrail::fs::create_directory(renders_dir);

				auto now = std::time(nullptr);
				char time_str[64];
				std::tm tm_buf{};
#ifdef _WIN32
				localtime_s(&tm_buf, &now);
#else
				localtime_r(&now, &tm_buf);
#endif
				std::strftime(time_str, sizeof(time_str), "%Y%m%d_%H%M%S", &tm_buf);
				m_ExportPath = (m_ProjectPath / "renders" / (std::string("render_") + time_str + ".png")).string();

				// 2. Sanitize the export settings (InputInt allows anything).
				if (m_Raytracer.export_width < 1)  m_Raytracer.export_width = 1;
				if (m_Raytracer.export_height < 1) m_Raytracer.export_height = 1;
				if (m_Raytracer.export_samples < 1) m_Raytracer.export_samples = 1;
				if (m_Raytracer.export_bounces < 1)  m_Raytracer.export_bounces = 1;
				if (m_Raytracer.export_bounces > 16) m_Raytracer.export_bounces = 16;

				// 3. Save the viewport state the export overrides.
				m_PreviewW = m_Raytracer.get_width();
				m_PreviewH = m_Raytracer.get_height();
				m_ExportSavedPreviewSamples = m_Raytracer.preview_samples;
				m_ExportSavedAccumulate = m_Raytracer.accumulate;
				m_ExportSavedBounces = m_Raytracer.max_bounces;

				// 4. Switch the raytracer to the export configuration. resize()
				// preserves the shader + SSBOs and restarts accumulation; the
				// viewport pass and the viewport-size tracker pause while
				// m_IsExporting is set, so the export owns every render.
				m_Raytracer.resize(m_Raytracer.export_width, m_Raytracer.export_height);
				m_Raytracer.accumulate = true;
				m_Raytracer.filter_finished_only = true;
				m_Raytracer.preview_samples = m_Raytracer.export_samples;
				m_Raytracer.max_bounces = m_Raytracer.export_bounces;

				// 5. Hand rendering over to the progress modal.
				m_IsExporting = true;

				m_ShowExportModal = false;
				ImGui::CloseCurrentPopup();
			}

			ImGui::SameLine();
			if (button(tr("Cancel"), Kind::Secondary, ImVec2(110.0f * s, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_ShowExportModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		// ==========================================
		// RENDER ANIMATION MODAL (Settings)
		// ==========================================
		if (m_ShowAnimRenderModal) ImGui::OpenPopup(window_title("Render Animation"));
		ImGui::SetNextWindowSize(ImVec2(480.0f * s, 0.0f));
		if (ImGui::BeginPopupModal(window_title("Render Animation"), &m_ShowAnimRenderModal, ImGuiWindowFlags_NoResize)) {
			ImGui::PushTextWrapPos(0.0f);
			dim_text(m_AnimTrailView
				? tr("Renders every frame of the timeline in the Trail View (the scene rasterized, with the inspected paths in 3D), as numbered PNGs.")
				: tr("Renders every frame of the timeline with the path tracer, as numbered PNGs."));
			// The frames show the View (Raytracer Settings), as an image export does.
			if (!m_AnimTrailView) {
				if (!m_Animation.light_keys.empty())
					ImGui::TextColored(col::info, "%s", tr(ICON_FA_CIRCLE_INFO, "The Light by Bounce track sets the View: each frame shows "
						"the light of the bounces it keys there."));
				else if (m_Raytracer.debug_view == raytrail::systems::DebugView::LightByBounce)
					ImGui::TextColored(col::info, "%s", tr(ICON_FA_CIRCLE_INFO, "The View shows the light of some bounces only (Light by "
						"bounce): that is what gets saved."));
				else if (m_Raytracer.debug_view != raytrail::systems::DebugView::Image)
					ImGui::TextColored(col::info, "%s", tr(ICON_FA_CIRCLE_INFO, "The View is a debug view: it is what gets saved, not the image."));
			}
			ImGui::PopTextWrapPos();
			ImGui::Spacing();

			if (begin_properties("##AnimProps")) {
				// (With a Light by Bounce track, what's shown is the light of some bounces.)
				const auto filter_row = [&]() {
					draw_noise_filter_row(m_Raytracer.debug_view == raytrail::systems::DebugView::Image && m_Animation.light_keys.empty(),
						tr("Filters each frame's image once it has all its samples (the same setting as in Raytracer Settings > Sampling).\n"
							"Each frame on its own: with few samples, the soft blotches it leaves where little light arrives are others\n"
							"in the next one, and they move."));
				};
				property(tr("Render"), tr("What each frame shows: the path-traced image, or the Trail View with the Path Inspector's paths."));
				int output = m_AnimTrailView ? 1 : 0;
				const char* outputs[] = { tr("Path-traced image"), tr("Trail View (paths in 3D)") };
				if (ImGui::Combo("##AnimOutput", &output, outputs, IM_ARRAYSIZE(outputs))) m_AnimTrailView = output == 1;
				resolution_rows();
				if (m_AnimTrailView) {
					property(tr("Image Samples"), tr("Path-traced samples per frame for the image on the render camera's plane."));
					ImGui::InputInt("##TrailSamples", &m_TrailImageSamples);
					filter_row();
					// The frames' camera is the Trail View's, moved by what moves it
					// there (its toolbar sets the same).
					property(tr("Camera"), tr("What moves the Trail View's camera through the frames: its keys on the timeline's "
						"Trail View track, the ray a playback is on, or nothing (it stays where the Trail View has it)."));
					const bool has_keys = !m_Animation.trail_keys.empty();
					const int camera_mode = has_keys && m_TrailViewPanel.on_keys() ? 0 : m_TrailViewPanel.following() ? 1 : 2;
					const char* camera_modes[] = { tr("Its keys (Trail View track)"), tr("Following the ray"), tr("Held where it is now") };
					if (ImGui::BeginCombo("##TrailCamera", camera_modes[camera_mode])) {
						for (int i = 0; i < IM_ARRAYSIZE(camera_modes); ++i) {
							const ImGuiSelectableFlags flags = i == 0 && !has_keys ? ImGuiSelectableFlags_Disabled : 0;
							if (ImGui::Selectable(camera_modes[i], i == camera_mode, flags)) {
								m_TrailViewPanel.set_on_keys(i == 0);
								m_TrailViewPanel.set_following(i == 1);
							}
						}
						ImGui::EndCombo();
					}
				} else {
					property(tr("Samples / Frame"));
					ImGui::InputInt("##Samples", &m_Raytracer.export_samples);
					filter_row();
					property(tr("Max Bounces"));
					ImGui::InputInt("##Bounces", &m_Raytracer.export_bounces);
				}
				property(tr("Frame Rate"));
				ImGui::InputInt("##Fps", &m_AnimFps);
				end_properties();
			}

			int show_fps = std::max(1, m_AnimFps);
			int frames = (int)std::ceil(m_Animation.play_duration() * (float)show_fps) + 1;
			ImGui::Spacing();
			ImGui::PushFont(nullptr, kFontSizeSmall);
			ImGui::TextColored(col::text_dim, tr("%.2f s at speed %.2gx  ->  %d frames at %d fps"), m_Animation.play_duration(),
				m_Animation.speed, frames, show_fps);
			ImGui::TextColored(col::text_faint, "%s", tr("Output: renders/anim_<timestamp>/frame_0001.png ..."));
			ImGui::TextColored(col::text_faint, tr("Join: ffmpeg -framerate %d -i frame_%%04d.png -c:v libx264 -pix_fmt yuv420p out.mp4"), show_fps);
			ImGui::PopFont();

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			if (button(tr(ICON_FA_FILM, "Start Render"), Kind::Primary, button_size)) {
				start_animation_render();
				m_ShowAnimRenderModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (button(tr("Cancel"), Kind::Secondary, ImVec2(110.0f * s, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				m_ShowAnimRenderModal = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		// ==========================================
		// EXPORTING PROGRESS BAR (The Render Loop)
		// ==========================================
		if (m_IsExporting && !m_IsRenderingAnim) ImGui::OpenPopup(window_title("Rendering..."));

		if (ImGui::BeginPopupModal(window_title("Rendering..."), NULL, ImGuiWindowFlags_AlwaysAutoResize)) {

			// Restores everything the export overrode. resize() back to the
			// viewport resolution also restarts the viewport accumulation.
			auto finish_export = [&]() {
				m_Raytracer.filter_finished_only = false;
				m_Raytracer.resize(m_PreviewW, m_PreviewH);
				m_Raytracer.preview_samples = m_ExportSavedPreviewSamples;
				m_Raytracer.accumulate = m_ExportSavedAccumulate;
				m_Raytracer.max_bounces = m_ExportSavedBounces;
				m_IsExporting = false;
			};

			ImGui::TextColored(ui::col::accent_text, ICON_FA_IMAGE);
			ImGui::SameLine();
			ImGui::Text(tr("Rendering %d x %d"), m_Raytracer.export_width, m_Raytracer.export_height);
			ImGui::Spacing();

			// Progress reads the raytracer's own accumulation counter, so the
			// bar can never drift from what was actually rendered.
			int done = m_Raytracer.get_sample_count();
			float progress = (float)done / (float)m_Raytracer.export_samples;
			if (progress > 1.0f) progress = 1.0f;
			char overlay[64];
			if (m_Raytracer.compiling()) snprintf(overlay, sizeof(overlay), "%s", tr("Compiling..."));
			else snprintf(overlay, sizeof(overlay), tr("%d / %d samples"), done, m_Raytracer.export_samples);
			ImGui::ProgressBar(progress, ImVec2(340.0f * ui::ui_scale(), 0.0f), overlay);

			// Render a chunk of samples per UI frame, sized so each UI frame does
			// roughly constant work: small exports batch up to 10 samples, huge
			// ones take 1 per frame so the Cancel button stays responsive.
			long long px = (long long)m_Raytracer.export_width * (long long)m_Raytracer.export_height;
			int samples_per_frame = (int)std::clamp(4'000'000LL / std::max(1LL, px), 1LL, 10LL);
			for (int i = 0; i < samples_per_frame
				&& m_Raytracer.get_sample_count() < m_Raytracer.export_samples; ++i) {
				m_Raytracer.on_update(raytrail::get_registry(), m_EditorCamera, m_EditorCameraTransform);
				if (m_Raytracer.compiling()) break; // its shader: the next frame asks again
			}

			if (m_Raytracer.get_sample_count() >= m_Raytracer.export_samples) {
				if (m_Raytracer.export_to_png(m_ExportPath))
					ui::toast(ui::ToastKind::Success, fmt(tr("Render saved: %s"), std::filesystem::path(m_ExportPath).filename().string().c_str()));
				finish_export();
				ImGui::CloseCurrentPopup();
			}

			ImGui::Spacing();
			if (ui::button(tr("Cancel"), ui::Kind::Secondary, ImVec2(340.0f * ui::ui_scale(), 0.0f))) {
				finish_export(); // no PNG written
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}

		// ==========================================
		// ANIMATION RENDER PROGRESS (frame-by-frame loop)
		// ==========================================
		if (m_IsRenderingAnim) ImGui::OpenPopup(window_title("Rendering Animation"));
		if (ImGui::BeginPopupModal(window_title("Rendering Animation"), NULL, ImGuiWindowFlags_AlwaysAutoResize)) {

			auto finish_anim = [&]() {
				m_Raytracer.filter_finished_only = false;
				m_Raytracer.resize(m_PreviewW, m_PreviewH);
				m_Raytracer.preview_samples = m_ExportSavedPreviewSamples;
				m_Raytracer.accumulate = m_ExportSavedAccumulate;
				m_Raytracer.max_bounces = m_ExportSavedBounces;
				m_PathInspectorPanel.set_export_clock(false);
				m_IsRenderingAnim = false;
				m_IsExporting = false;
			};

			float fps = (float)std::max(1, m_AnimFps);
			ImGui::TextColored(ui::col::accent_text, ICON_FA_FILM);
			ImGui::SameLine();
			ImGui::Text(tr("Rendering %d frames at %d x %d"), m_AnimTotalFrames, m_Raytracer.export_width, m_Raytracer.export_height);
			ImGui::Spacing();

			float frame_prog = m_AnimTotalFrames > 0 ? (float)m_AnimRenderFrame / (float)m_AnimTotalFrames : 0.0f;
			char frame_overlay[64];
			snprintf(frame_overlay, sizeof(frame_overlay), tr("Frame %d / %d  (t = %.2f s)"), m_AnimRenderFrame + 1, m_AnimTotalFrames,
				std::min((float)m_AnimRenderFrame / fps * m_Animation.speed, m_Animation.duration()));
			ImGui::ProgressBar(frame_prog, ImVec2(360.0f * ui::ui_scale(), 0.0f), frame_overlay);

			const int target_samples = std::max(1, m_AnimTrailView ? m_TrailImageSamples : m_Raytracer.export_samples);
			int done_samples = m_Raytracer.get_sample_count();
			float sample_prog = (float)done_samples / (float)target_samples;
			if (sample_prog > 1.0f) sample_prog = 1.0f;
			char sample_overlay[64];
			if (m_Raytracer.compiling()) snprintf(sample_overlay, sizeof(sample_overlay), "%s", tr("Compiling..."));
			else snprintf(sample_overlay, sizeof(sample_overlay), tr("%d / %d samples"), done_samples, target_samples);
			ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ui::col::alpha(ui::col::accent, 0.55f));
			ImGui::ProgressBar(sample_prog, ImVec2(360.0f * ui::ui_scale(), 0.0f), sample_overlay);
			ImGui::PopStyleColor();

			// Same adaptive pacing as the PNG export: constant work per UI frame.
			// The Trail View renders the image on its render camera's plane
			// first, then the frame itself in one go.
			const int frame_samples = m_AnimTrailView ? m_TrailImageSamples : m_Raytracer.export_samples;
			long long px = m_AnimTrailView ? (long long)m_Raytracer.get_width() * (long long)m_Raytracer.get_height()
				: (long long)m_Raytracer.export_width * (long long)m_Raytracer.export_height;
			int spf = (int)std::clamp(4'000'000LL / std::max(1LL, px), 1LL, 10LL);
			for (int i = 0; i < spf
				&& m_Raytracer.get_sample_count() < frame_samples; ++i) {
				m_Raytracer.on_update(raytrail::get_registry(), m_EditorCamera, m_EditorCameraTransform);
				if (m_Raytracer.compiling()) break;
			}

			// Frame converged -> save it, move the playhead to the next frame.
			if (m_Raytracer.get_sample_count() >= frame_samples) {
				char frame_name[64];
				snprintf(frame_name, sizeof(frame_name), "frame_%04d.png", m_AnimRenderFrame + 1);
				const std::string frame_path = (std::filesystem::path(m_AnimOutDir) / frame_name).string();
				bool saved = false;
				if (m_AnimTrailView) {
					m_PathInspectorPanel.refresh(m_Raytracer, m_EditorCamera, m_EditorCameraTransform);
					saved = m_TrailViewPanel.export_frame(m_PathInspectorPanel, m_Raytracer, m_EditorCamera, m_EditorCameraTransform,
						m_Raytracer.export_width, m_Raytracer.export_height, 1.0f / fps, frame_path);
					m_PathInspectorPanel.advance_playback(1.0f / fps); // to where the next frame finds it
				} else {
					saved = m_Raytracer.export_to_png(frame_path);
				}
				if (!saved) {
					// Frames can't be written (folder gone, disk full): stop rather
					// than render the rest for nothing.
					raytrail::logger::error("Animation render stopped: frame " + std::to_string(m_AnimRenderFrame + 1)
						+ " could not be saved.");
					finish_anim();
					ImGui::CloseCurrentPopup();
				} else if (++m_AnimRenderFrame >= m_AnimTotalFrames) {
					raytrail::logger::info("Animation rendered to: " + m_AnimOutDir);
					raytrail::logger::info("Join it with: ffmpeg -framerate " + std::to_string(m_AnimFps)
						+ " -i frame_%04d.png -c:v libx264 -pix_fmt yuv420p out.mp4");
					ui::toast(ui::ToastKind::Success, fmt(tr("Animation rendered: %d frames in %s"), m_AnimTotalFrames, m_AnimOutDir.c_str()));
					finish_anim();
					ImGui::CloseCurrentPopup();
				} else {
					float t = std::min((float)m_AnimRenderFrame / fps * m_Animation.speed, m_Animation.duration());
					apply_animation_at(t);
				}
			}

			ImGui::Spacing();
			if (ui::button(tr("Cancel"), ui::Kind::Secondary, ImVec2(360.0f * ui::ui_scale(), 0.0f))) {
				raytrail::logger::info("Animation render cancelled. Finished frames kept in: " + m_AnimOutDir);
				finish_anim();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}

} // namespace editor
