#include "editor/panels/animation_panel.hpp"
#include "editor/panels/path_inspector_panel.hpp"
#include "editor/panels/trail_view_panel.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <raytrail/core/engine.hpp>

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace editor {

	namespace {
		// Components that are safe to animate: pure data, no native handles
		// (asset-backed components would re-acquire their handle every frame).
		constexpr const char* kAnimatable[] = {
			"Transform", "Material", "MeshRenderer", "Light", "DirectionalLight", "Camera"
		};

		// --- Timeline metrics & colors ---
		constexpr float kLabelW = 200.0f; // track-name column width
		constexpr float kRulerH = 22.0f;
		constexpr float kRowH = 26.0f;
		constexpr float kRowGap = 2.0f;   // breathing room between track rows
		constexpr float kKeyRadius = 5.0f;
		constexpr float kHitRadius = 8.0f;

		const ImU32 kColRulerBg = IM_COL32(26, 26, 30, 255);
		const ImU32 kColLabelBg = IM_COL32(22, 22, 26, 255);
		const ImU32 kColRowA = IM_COL32(33, 33, 38, 255);
		const ImU32 kColRowB = IM_COL32(38, 38, 44, 255);
		const ImU32 kColTick = IM_COL32(95, 95, 105, 255);
		const ImU32 kColTickText = IM_COL32(150, 150, 158, 255);
		const ImU32 kColPlayhead = IM_COL32(255, 180, 60, 255);
		const ImU32 kColCamKey = IM_COL32(255, 170, 70, 255);
		const ImU32 kColEnvKey = IM_COL32(110, 220, 170, 255);
		const ImU32 kColLightKey = IM_COL32(255, 140, 120, 255);
		const ImU32 kColTrailKey = IM_COL32(175, 145, 255, 255);
		const ImU32 kColPlaybackKey = IM_COL32(235, 235, 245, 255);
		const ImU32 kColSamplesKey = IM_COL32(255, 210, 90, 255);
		const ImU32 kColWalkKey = IM_COL32(150, 228, 255, 255);
		const ImU32 kColEntityKey = IM_COL32(120, 180, 255, 255);
		const ImU32 kColKeySelected = IM_COL32(255, 255, 255, 255);

		// Whole-animation snapshot command. Animation data is small, so undo
		// simply swaps full before/after copies (live entity ids ride along).
		class AnimationEditCommand : public ICommand {
		public:
			AnimationEditCommand(SceneAnimation* target, SceneAnimation before, SceneAnimation after)
				: m_Target(target), m_Before(std::move(before)), m_After(std::move(after)) {}
			void Execute() override { *m_Target = m_After; }
			void Undo() override { *m_Target = m_Before; }
		private:
			SceneAnimation* m_Target;
			SceneAnimation m_Before;
			SceneAnimation m_After;
		};

		// Smallest "nice" tick step that keeps labels at least min_px apart.
		float nice_tick_step(float pixels_per_second, float min_px = 64.0f) {
			const float steps[] = { 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f };
			for (float s : steps)
				if (s * pixels_per_second >= min_px) return s;
			return 120.0f;
		}

		void draw_diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 fill, bool selected) {
			ImVec2 pts[4] = { {c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y} };
			dl->AddQuadFilled(pts[0], pts[1], pts[2], pts[3], fill);
			if (selected) {
				float r2 = r + 2.0f;
				ImVec2 o[4] = { {c.x, c.y - r2}, {c.x + r2, c.y}, {c.x, c.y + r2}, {c.x - r2, c.y} };
				dl->AddQuad(o[0], o[1], o[2], o[3], kColKeySelected, 1.5f);
			}
		}

		// Puts a key at time t into a track: replacing a key already sitting
		// at that time (keeping its easing) instead of stacking a duplicate.
		template <class Key>
		void put_key(std::vector<Key>& keys, Key k) {
			auto same = std::find_if(keys.begin(), keys.end(), [&](const Key& e) { return std::abs(e.time - k.time) < 0.001f; });
			if (same != keys.end()) {
				k.easing = same->easing;
				*same = k;
			} else {
				keys.push_back(k);
			}
			sort_by_time(keys);
		}

		// Capture the camera + lens settings into a key at time t.
		void capture_camera_key(SceneAnimation& anim, float t,
			const raytrail::components::TransformComponent& cam_transform,
			const raytrail::components::CameraComponent& camera,
			const raytrail::systems::RaytracerSystem& raytracer) {
			CameraKeyframe k;
			k.time = t;
			k.position = cam_transform.position;
			k.target = camera.target;
			k.fov = camera.fov;
			k.exposure = raytracer.exposure;
			k.aperture = raytracer.aperture;
			k.focus_distance = raytracer.focus_distance;
			put_key(anim.keys, k);
		}

		// Capture the scene's environment (sky + ambient) into a key at time t.
		void capture_env_key(SceneAnimation& anim, float t, raytrail::Registry& reg) {
			const raytrail::scene::Environment& env = raytrail::scene::environment(reg);
			EnvironmentKeyframe k;
			k.time = t;
			k.ambient_strength = env.ambient;
			k.sky_horizon = env.horizon;
			k.sky_zenith = env.zenith;
			k.sky_intensity = env.intensity;
			k.sky_rotation = env.rotation;
			put_key(anim.env_keys, k);
		}

		// Capture the View, as the Light by bounce track keys it, at time t: the
		// bounces it shows, or the whole image (every bounce, up to Max Bounces).
		void capture_light_key(SceneAnimation& anim, float t, const raytrail::systems::RaytracerSystem& raytracer) {
			LightBounceKeyframe k;
			k.time = t;
			const bool by_bounce = raytracer.debug_view == raytrail::systems::DebugView::LightByBounce;
			k.bounce = by_bounce ? raytracer.light_bounce : static_cast<float>(std::max(0, raytracer.max_bounces));
			k.only = by_bounce && raytracer.light_bounce_only;
			put_key(anim.light_keys, k);
		}

		// Capture the path inspector's state into its tracks' keys at time t.
		// The Trail View's camera goes (back) on its keys: it's on the one just
		// captured, so it stays where it is.
		void capture_trail_key(SceneAnimation& anim, float t, TrailViewPanel& trail) {
			TrailCameraKeyframe k;
			k.time = t;
			k.camera = trail.orbit();
			put_key(anim.trail_keys, k);
			trail.set_on_keys(true);
		}
		void capture_playback_key(SceneAnimation& anim, float t, const PathInspectorPanel& inspector) {
			PlaybackKeyframe k;
			k.time = t;
			k.progress = inspector.playback_progress();
			put_key(anim.playback_keys, k);
		}
		void capture_samples_key(SceneAnimation& anim, float t, const PathInspectorPanel& inspector) {
			SamplesKeyframe k;
			k.time = t;
			k.count = static_cast<float>(inspector.sample_count());
			put_key(anim.samples_keys, k);
		}
		void capture_walk_key(SceneAnimation& anim, float t, const PathInspectorPanel& inspector) {
			PlaybackKeyframe k;
			k.time = t;
			k.progress = inspector.walk_progress();
			put_key(anim.walk_keys, k);
		}

		// Capture the tracked component's current state into a key at time t.
		void capture_entity_key(EntityTrack& tr, float t, raytrail::Registry& reg) {
			const auto* meta = raytrail::ecs::find(tr.component);
			if (!meta || tr.entity == raytrail::entity::null || !reg.is_alive(tr.entity)) return;
			if (!meta->has(reg, tr.entity)) return;

			EntityKey k;
			k.time = t;
			k.value = meta->save(reg, tr.entity);

			auto same = std::find_if(tr.keys.begin(), tr.keys.end(),
				[&](const EntityKey& e) { return std::abs(e.time - t) < 0.001f; });
			if (same != tr.keys.end()) same->value = k.value;
			else tr.keys.push_back(std::move(k));
			tr.sort_keys();
		}

		// A track with a fixed row (everything but the entity tracks): how to
		// reach its keys' times and easings, and how to capture, sort and erase
		// them, whatever type its keys are.
		struct FixedTrack {
			int id = 0;                // its selection id
			const char* name = "";
			const char* capture_tip = "";
			ImU32 colour = 0;
			bool can_capture = true;   // what it captures is there to capture
			const char* disabled_tip = ""; // and how to get it there when it isn't
			std::function<int()> count;
			std::function<float& (int)> time;
			std::function<int& (int)> easing;
			std::function<void(int)> erase;
			std::function<void()> sort;
			std::function<void(float)> capture;
		};

		template <class Key>
		FixedTrack fixed_track(int id, const char* name, const char* tip, ImU32 colour, std::vector<Key>& keys,
			std::function<void(float)> capture, bool can_capture = true, const char* disabled_tip = "") {
			FixedTrack f;
			f.id = id;
			f.name = name;
			f.capture_tip = tip;
			f.colour = colour;
			f.can_capture = can_capture;
			f.disabled_tip = disabled_tip;
			f.count = [&keys] { return static_cast<int>(keys.size()); };
			f.time = [&keys](int i) -> float& { return keys[i].time; };
			f.easing = [&keys](int i) -> int& { return keys[i].easing; };
			f.erase = [&keys](int i) { keys.erase(keys.begin() + i); };
			f.sort = [&keys] { sort_by_time(keys); };
			f.capture = std::move(capture);
			return f;
		}
	}

	void apply_inspector_tracks(const SceneAnimation& anim, float t, const InspectorTargets& targets) {
		// The Trail View's camera only while it's on its keys: the user can
		// take it and look around while the rest plays on.
		if (targets.trail && targets.trail->on_keys() && !anim.trail_keys.empty())
			targets.trail->set_orbit(anim.evaluate_trail(t));
		if (targets.inspector && !anim.playback_keys.empty()) targets.inspector->set_playback_progress(anim.evaluate_playback(t));
		if (targets.inspector && !anim.samples_keys.empty())
			targets.inspector->set_sample_count(static_cast<int>(std::lround(anim.evaluate_samples(t))));
		if (targets.inspector && !anim.walk_keys.empty()) targets.inspector->set_walk_progress(anim.evaluate_walk(t));
	}

	void AnimationPanel::apply(SceneAnimation& anim, float t,
		raytrail::components::TransformComponent& cam_transform,
		raytrail::components::CameraComponent& camera,
		raytrail::systems::RaytracerSystem& raytracer,
		bool in_render_mode,
		const InspectorTargets& targets) {

		if (!anim.keys.empty())
			apply_keyframe(anim.evaluate(t), cam_transform, camera, raytracer);
		if (!anim.env_keys.empty())
			apply_environment(anim.evaluate_env(t), raytrail::get_registry());
		if (!anim.light_keys.empty())
			apply_light_bounce(anim.evaluate_light(t), raytracer);
		apply_entity_tracks(anim, t, raytrail::get_registry());
		apply_inspector_tracks(anim, t, targets);

		// The path tracer accumulates against a frozen scene — moving the
		// playhead restarts the average. Entity tracks change geometry and
		// materials, so they additionally need fresh model matrices and a
		// BVH/SSBO rebuild before the next sample.
		if (in_render_mode) {
			if (anim.entity_tracks.empty()) {
				raytracer.reset_accumulation();
			} else {
				raytrail::world_update(0.0f); // transforms only (not playing)
				raytracer.reset_accumulation(&raytrail::get_registry());
			}
		}
	}

	void AnimationPanel::update_preview(float dt, SceneAnimation& anim,
		raytrail::components::TransformComponent& cam_transform,
		raytrail::components::CameraComponent& camera,
		raytrail::systems::RaytracerSystem& raytracer,
		bool in_render_mode,
		const InspectorTargets& targets) {
		if (m_Previewing && !anim.is_renderable()) m_Previewing = false;
		if (!m_Previewing) {
			// Paused, a Trail View camera on its keys stays on them at the
			// playhead: put back on them, or its keys edited, it goes there.
			if (targets.trail && targets.trail->on_keys() && !anim.trail_keys.empty())
				targets.trail->set_orbit(anim.evaluate_trail(m_Time));
			return;
		}

		m_Time += dt * anim.speed;
		if (m_Time > anim.duration()) {
			if (m_Loop) m_Time = 0.0f;
			else { m_Time = anim.duration(); m_Previewing = false; }
		}
		apply(anim, m_Time, cam_transform, camera, raytracer, in_render_mode, targets);
	}

	void AnimationPanel::on_imgui_render(SceneAnimation& anim,
		raytrail::components::TransformComponent& cam_transform,
		raytrail::components::CameraComponent& camera,
		raytrail::systems::RaytracerSystem& raytracer,
		raytrail::Entity selected_entity,
		bool in_render_mode,
		editor::CommandHistory& history,
		const std::function<void()>& request_render,
		const InspectorTargets& targets) {

		auto& reg = raytrail::get_registry();

		// Pushes an undoable whole-animation edit: copy, mutate, commit.
		auto undoable = [&](auto&& mutate) {
			SceneAnimation before = anim;
			mutate();
			history.AddCommand(std::make_unique<AnimationEditCommand>(&anim, std::move(before), anim));
			};
		// Undo tracking for continuous widgets (drag fields): call right after.
		auto track_value_edit = [&]() {
			if (ImGui::IsItemActivated()) { m_BeforeEdit = anim; m_BeforeEditValid = true; }
			if (ImGui::IsItemDeactivatedAfterEdit() && m_BeforeEditValid) {
				history.AddCommand(std::make_unique<AnimationEditCommand>(&anim, m_BeforeEdit, anim));
				m_BeforeEditValid = false;
			}
			};

		// The tracks with a fixed row, in their order on the timeline; entity
		// tracks follow. The path inspector's capture what its panels show, so
		// they can only be captured while those are there (Render mode, with
		// the Path Inspector; the Trail View for its camera). Light by Bounce
		// captures the View: the image, or its Light by bounce.
		const bool view_shows_light = raytrail::systems::RaytracerSystem::shows_light(raytracer.debug_view);
		const std::vector<FixedTrack> fixed = {
			fixed_track(kSelCamera, tr("Camera"), tr("Capture a camera + lens key at the playhead"), kColCamKey, anim.keys,
				[&](float t) { capture_camera_key(anim, t, cam_transform, camera, raytracer); }),
			fixed_track(kSelEnv, tr("Environment"), tr("Capture the sky + ambient (Raytracer Settings > Environment) at the playhead"),
				kColEnvKey, anim.env_keys, [&](float t) { capture_env_key(anim, t, reg); }),
			fixed_track(kSelLight, tr("Light by Bounce"), tr("Capture the bounces the View shows (Raytracer Settings > View > Light by "
				"bounce; the image is every bounce) at the playhead. Between two keys the next bounce fades in."),
				kColLightKey, anim.light_keys, [&](float t) { capture_light_key(anim, t, raytracer); }, view_shows_light,
				tr("Show the image or Light by bounce (Raytracer Settings > View) to capture it")),
			fixed_track(kSelTrail, tr("Trail View"), tr("Capture the Trail View's camera at the playhead"), kColTrailKey, anim.trail_keys,
				[&](float t) { if (targets.trail) capture_trail_key(anim, t, *targets.trail); }, targets.trail != nullptr,
				tr("Open the Trail View (Render mode, Path Inspector) to capture its camera")),
			fixed_track(kSelPlayback, tr("Path Playback"), tr("Capture how far the inspected path has played back, at the playhead"),
				kColPlaybackKey, anim.playback_keys,
				[&](float t) { if (targets.inspector) capture_playback_key(anim, t, *targets.inspector); }, targets.inspector != nullptr,
				tr("Open the Path Inspector (Render mode) to capture it")),
			fixed_track(kSelSamples, tr("Path Samples"), tr("Capture how many samples the Path Inspector draws, at the playhead"),
				kColSamplesKey, anim.samples_keys,
				[&](float t) { if (targets.inspector) capture_samples_key(anim, t, *targets.inspector); }, targets.inspector != nullptr,
				tr("Open the Path Inspector (Render mode) to capture it")),
			fixed_track(kSelWalk, tr("BVH Walk"), tr("Capture how far the BVH walk has played back, at the playhead"),
				kColWalkKey, anim.walk_keys,
				[&](float t) { if (targets.inspector) capture_walk_key(anim, t, *targets.inspector); },
				targets.inspector != nullptr && targets.inspector->walking(),
				tr("Walk a ray's BVH (Path Inspector, a ray's properties: Walk the BVH) to capture it")),
		};
		const int fixed_rows = static_cast<int>(fixed.size());
		const auto find_fixed = [&](int id) -> const FixedTrack* {
			for (const FixedTrack& f : fixed)
				if (f.id == id) return &f;
			return nullptr;
		};

		ImGui::Begin(window_title("Animation"));

		// ==================================================================
		// TRANSPORT ROW: play / loop / time / speed / fit, render button (right)
		// ==================================================================
		bool can_play = anim.is_renderable();
		if (!can_play) ImGui::BeginDisabled();
		// As wide as the wider of its two labels, in any language, so it doesn't jump.
		const float play_w = std::max(ImGui::CalcTextSize(tr(ICON_FA_STOP, "Stop")).x, ImGui::CalcTextSize(tr(ICON_FA_PLAY, "Play")).x) +
			ImGui::GetStyle().FramePadding.x * 4.0f;
		if (ui::button(m_Previewing ? tr(ICON_FA_STOP, "Stop") : tr(ICON_FA_PLAY, "Play"), ui::Kind::Secondary, ImVec2(play_w, 0))) {
			m_Previewing = !m_Previewing;
			if (m_Previewing && m_Time >= anim.duration()) m_Time = 0.0f;
		}
		if (!can_play) ImGui::EndDisabled();
		if (in_render_mode && ImGui::IsItemHovered())
			ImGui::SetTooltip("%s", tr("Plays inside the path tracer: 1 noisy sample per frame.\nStop on a frame to let it accumulate and clean up."));

		ImGui::SameLine();
		if (ui::icon_button(ICON_FA_REPEAT, m_Loop)) m_Loop = !m_Loop;
		ui::tooltip(m_Loop ? tr("Loop: on") : tr("Loop: off"));

		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::Text(tr("%.2fs / %.2fs"), m_Time, anim.duration());

		// The animation's speed: the preview and the render both follow it.
		ImGui::SameLine();
		ImGui::SetNextItemWidth(130.0f * ui::ui_scale());
		float speed = anim.speed;
		ImGui::SliderFloat("##speed", &speed, 0.1f, 4.0f, tr("speed %.2gx"), ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemActivated()) { m_BeforeEdit = anim; m_BeforeEditValid = true; }
		anim.speed = speed;
		if (ImGui::IsItemDeactivatedAfterEdit() && m_BeforeEditValid) {
			history.AddCommand(std::make_unique<AnimationEditCommand>(&anim, m_BeforeEdit, anim));
			m_BeforeEditValid = false;
		}
		ui::tooltip(tr("How fast the whole animation plays: in the preview, and in the rendered frames (at 0.5 it takes twice as long). "
			"Ctrl+click to type it."));

		ImGui::SameLine();
		if (ui::button(tr("Fit"), ui::Kind::Ghost)) m_Zoom = 1.0f;
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Reset timeline zoom (Ctrl+scroll over the timeline zooms)"));

		// Render button, right-aligned: as wide as its words, in any language and at
		// any UI scale, and after the ones before it where there's no room for all.
		const bool can_render = anim.is_renderable() && in_render_mode;
		const char* render_label = tr(ICON_FA_FILM, "Render Animation...");
		const float render_w = ImGui::CalcTextSize(render_label).x + ImGui::GetStyle().FramePadding.x * 4.0f;
		ImGui::SameLine();
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - render_w));
		if (!can_render) ImGui::BeginDisabled();
		if (ui::button(render_label, ui::Kind::Primary, ImVec2(render_w, 0))) {
			m_Previewing = false;
			request_render();
		}
		if (!can_render) ImGui::EndDisabled();

		// ==================================================================
		// ADD TRACK ROW
		// ==================================================================
		if (selected_entity.is_valid()) {
			std::vector<const char*> present;
			for (const char* name : kAnimatable) {
				const auto* meta = raytrail::ecs::find(name);
				if (meta && meta->has(reg, selected_entity.get_id())) present.push_back(name);
			}

			std::string sel_name = tr("Entity");
			if (auto* tag = selected_entity.try_get_component<raytrail::components::TagComponent>())
				if (!tag->name.empty()) sel_name = tag->name;

			if (!present.empty()) {
				if (m_NewTrackComp >= (int)present.size()) m_NewTrackComp = 0;

				ImGui::SetNextItemWidth(130.0f * ui::ui_scale());
				ImGui::Combo("##trackcomp", &m_NewTrackComp, present.data(), (int)present.size());

				bool exists = false;
				for (const auto& track : anim.entity_tracks)
					if (track.entity == selected_entity.get_id() && track.component == present[m_NewTrackComp]) { exists = true; break; }

				ImGui::SameLine();
				if (exists) ImGui::BeginDisabled();
				const std::string add_label = fmt(tr("Add Track: %s"), sel_name.c_str());
				if (ImGui::Button(add_label.c_str())) {
					undoable([&] {
						EntityTrack track;
						track.entity = selected_entity.get_id();
						track.entity_name = sel_name;
						track.component = present[m_NewTrackComp];
						anim.entity_tracks.push_back(std::move(track));
						});
				}
				if (exists) { ImGui::EndDisabled(); ImGui::SameLine(); ImGui::TextDisabled("%s", tr("(tracked)")); }
			} else {
				ImGui::TextDisabled("%s", tr("Selection has no animatable components."));
			}
		} else {
			ImGui::TextDisabled("%s", tr("Select an entity to add a component track. \"+\" captures a key at the playhead."));
		}

		// ==================================================================
		// THE TIMELINE
		// ==================================================================
		// Fixed rows first (camera, environment, the path inspector's); entity tracks follow.
		int track_count = fixed_rows + (int)anim.entity_tracks.size();
		float body_h = kRulerH + track_count * kRowH;
		float child_h = std::min(body_h + 16.0f, 320.0f);

		ImGui::BeginChild("##timeline", ImVec2(0, child_h), true, ImGuiWindowFlags_HorizontalScrollbar);

		ImDrawList* dl = ImGui::GetWindowDrawList();
		ImVec2 view_avail = ImGui::GetContentRegionAvail();
		float view_left = ImGui::GetWindowPos().x;
		float view_right = view_left + ImGui::GetWindowSize().x;
		float t_max = std::max(anim.duration() + 1.0f, 5.0f);

		// Zoom: 1 = the whole animation fits the visible width.
		float time_view_w = std::max(view_avail.x - kLabelW, 80.0f);
		float time_content_w = time_view_w * m_Zoom;
		float content_w = kLabelW + time_content_w;

		ImVec2 origin = ImGui::GetCursorScreenPos(); // scroll-adjusted content origin
		float area_x = origin.x + kLabelW;           // time area left (content coords)

		auto time_to_x = [&](float t) { return area_x + (t / t_max) * time_content_w; };
		auto x_to_time = [&](float x) { return std::clamp(((x - area_x) / time_content_w) * t_max, 0.0f, t_max); };

		// 1) A non-interactive Dummy establishes the scrollable content extent.
		ImGui::SetCursorScreenPos(origin);
		ImGui::Dummy(ImVec2(content_w, body_h));

		// 2) The interaction surface is pinned over the VISIBLE time area only —
		//    it never overlaps the label column, so the per-track buttons there
		//    receive their clicks (an overlapping button submitted first would
		//    otherwise claim every mouse-down).
		ImGui::SetCursorScreenPos({ view_left + kLabelW, origin.y });
		ImGui::InvisibleButton("##timearea", ImVec2(std::max(time_view_w, 10.0f), body_h));
		bool area_active = ImGui::IsItemActive();
		ImVec2 mouse = ImGui::GetMousePos();

		// Ctrl+scroll = zoom.
		if (ImGui::IsItemHovered() && ImGui::GetIO().KeyCtrl) {
			float wheel = ImGui::GetIO().MouseWheel;
			if (wheel != 0.0f) m_Zoom = std::clamp(m_Zoom * (1.0f + 0.15f * wheel), 1.0f, 20.0f);
		}

		// --- Backgrounds (pinned horizontally, scrolled vertically) ---
		dl->AddRectFilled({ view_left, origin.y }, { view_right, origin.y + kRulerH }, kColRulerBg);
		for (int r = 0; r < track_count; ++r) {
			float ry = origin.y + kRulerH + r * kRowH;
			dl->AddRectFilled({ view_left + kLabelW, ry + kRowGap }, { view_right, ry + kRowH - kRowGap },
				(r & 1) ? kColRowB : kColRowA);
		}

		// --- Scrolled time content, clipped so it never draws under the labels ---
		dl->PushClipRect({ view_left + kLabelW, origin.y }, { view_right, origin.y + body_h }, true);

		float step = nice_tick_step(time_content_w / t_max);
		for (float t = 0.0f; t <= t_max + 0.0001f; t += step) {
			float x = time_to_x(t);
			dl->AddLine({ x, origin.y + kRulerH * 0.45f }, { x, origin.y + body_h }, kColTick, 1.0f);
			char buf[16];
			snprintf(buf, sizeof(buf), "%.4gs", t);
			dl->AddText({ x + 3.0f, origin.y + 2.0f }, kColTickText, buf);
		}

		// Keys.
		for (int r = 0; r < fixed_rows; ++r) {
			const FixedTrack& f = fixed[r];
			for (int i = 0; i < f.count(); ++i) {
				ImVec2 c{ time_to_x(f.time(i)), origin.y + kRulerH + r * kRowH + kRowH * 0.5f };
				draw_diamond(dl, c, kKeyRadius, f.colour, m_SelTrack == f.id && m_SelKey == i);
			}
		}
		for (int ti = 0; ti < (int)anim.entity_tracks.size(); ++ti) {
			for (int i = 0; i < (int)anim.entity_tracks[ti].keys.size(); ++i) {
				ImVec2 c{ time_to_x(anim.entity_tracks[ti].keys[i].time),
						  origin.y + kRulerH + (fixed_rows + ti) * kRowH + kRowH * 0.5f };
				draw_diamond(dl, c, kKeyRadius, kColEntityKey, m_SelTrack == ti && m_SelKey == i);
			}
		}

		// Playhead.
		{
			float px = time_to_x(std::clamp(m_Time, 0.0f, t_max));
			dl->AddLine({ px, origin.y }, { px, origin.y + body_h }, kColPlayhead, 2.0f);
			dl->AddTriangleFilled({ px - 5.0f, origin.y }, { px + 5.0f, origin.y }, { px, origin.y + 9.0f }, kColPlayhead);

			// Keep the playhead visible while previewing.
			if (m_Previewing) {
				float rel = kLabelW + (m_Time / t_max) * time_content_w; // content coords
				float sx = ImGui::GetScrollX();
				if (rel < sx + kLabelW + 10.0f || rel > sx + view_avail.x - 20.0f)
					ImGui::SetScrollX(std::max(0.0f, rel - kLabelW - time_view_w * 0.3f));
			}
		}

		dl->PopClipRect();

		// --- Hit testing (track ids: a fixed track's id, or an entity index) ---
		auto hit_test = [&](int& out_track, int& out_key) -> bool {
			auto test = [&](int row, float key_time, int track, int key) {
				ImVec2 c{ time_to_x(key_time), origin.y + kRulerH + row * kRowH + kRowH * 0.5f };
				float dx = mouse.x - c.x, dy = mouse.y - c.y;
				if (dx * dx + dy * dy <= kHitRadius * kHitRadius) { out_track = track; out_key = key; return true; }
				return false;
				};
			for (int r = 0; r < fixed_rows; ++r)
				for (int i = 0; i < fixed[r].count(); ++i)
					if (test(r, fixed[r].time(i), fixed[r].id, i)) return true;
			for (int ti = 0; ti < (int)anim.entity_tracks.size(); ++ti)
				for (int i = 0; i < (int)anim.entity_tracks[ti].keys.size(); ++i)
					if (test(fixed_rows + ti, anim.entity_tracks[ti].keys[i].time, ti, i)) return true;
			return false;
			};

		// Accessors for the selected key (nullptr when invalid).
		auto sel_time_ptr = [&]() -> float* {
			if (const FixedTrack* f = find_fixed(m_SelTrack)) return m_SelKey >= 0 && m_SelKey < f->count() ? &f->time(m_SelKey) : nullptr;
			if (m_SelTrack >= 0 && m_SelTrack < (int)anim.entity_tracks.size()
				&& m_SelKey >= 0 && m_SelKey < (int)anim.entity_tracks[m_SelTrack].keys.size())
				return &anim.entity_tracks[m_SelTrack].keys[m_SelKey].time;
			return nullptr;
			};
		auto sel_easing_ptr = [&]() -> int* {
			if (const FixedTrack* f = find_fixed(m_SelTrack)) return m_SelKey >= 0 && m_SelKey < f->count() ? &f->easing(m_SelKey) : nullptr;
			if (m_SelTrack >= 0 && m_SelTrack < (int)anim.entity_tracks.size()
				&& m_SelKey >= 0 && m_SelKey < (int)anim.entity_tracks[m_SelTrack].keys.size())
				return &anim.entity_tracks[m_SelTrack].keys[m_SelKey].easing;
			return nullptr;
			};
		auto resort_selected_track = [&]() {
			float* tp = sel_time_ptr();
			if (!tp) return;
			float sel_time = *tp;
			if (const FixedTrack* f = find_fixed(m_SelTrack)) {
				f->sort();
				for (int i = 0; i < f->count(); ++i)
					if (f->time(i) == sel_time) { m_SelKey = i; break; }
			} else if (m_SelTrack >= 0 && m_SelTrack < (int)anim.entity_tracks.size()) {
				auto& keys = anim.entity_tracks[m_SelTrack].keys;
				anim.entity_tracks[m_SelTrack].sort_keys();
				for (int i = 0; i < (int)keys.size(); ++i)
					if (keys[i].time == sel_time) { m_SelKey = i; break; }
			}
			};
		// Re-captures or deletes the selected key, whatever track it is on.
		auto capture_selected = [&](float kt) {
			if (const FixedTrack* f = find_fixed(m_SelTrack)) f->capture(kt);
			else if (m_SelTrack >= 0 && m_SelTrack < (int)anim.entity_tracks.size()) capture_entity_key(anim.entity_tracks[m_SelTrack], kt, reg);
			};
		auto erase_selected = [&]() {
			if (const FixedTrack* f = find_fixed(m_SelTrack)) f->erase(m_SelKey);
			else if (m_SelTrack >= 0 && m_SelTrack < (int)anim.entity_tracks.size())
				anim.entity_tracks[m_SelTrack].keys.erase(anim.entity_tracks[m_SelTrack].keys.begin() + m_SelKey);
			};
		const auto selected_can_capture = [&]() {
			const FixedTrack* f = find_fixed(m_SelTrack);
			return !f || f->can_capture;
			};

		if (ImGui::IsItemActivated()) {
			int t, k;
			if (hit_test(t, k)) {
				m_SelTrack = t;
				m_SelKey = k;
				m_DraggingKey = true;
				float* tp = sel_time_ptr();
				m_DragStartTime = tp ? *tp : 0.0f;
				m_BeforeEdit = anim; // undo snapshot for the drag
				m_BeforeEditValid = true;
				if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
					// Double-click: jump the playhead to the key.
					m_Time = m_DragStartTime;
					apply(anim, m_Time, cam_transform, camera, raytracer, in_render_mode, targets);
					m_DraggingKey = false;
					m_BeforeEditValid = false;
				}
			} else {
				m_DraggingPlayhead = true; // the surface only covers the time area
			}
		}

		if (area_active && m_DraggingKey) {
			if (float* tp = sel_time_ptr()) *tp = x_to_time(mouse.x);
		}

		if (area_active && m_DraggingPlayhead) {
			float nt = x_to_time(mouse.x);
			if (std::abs(nt - m_Time) > 1e-5f) {
				m_Time = nt;
				if (!anim.empty()) apply(anim, m_Time, cam_transform, camera, raytracer, in_render_mode, targets);
			}
		}

		if (ImGui::IsItemDeactivated()) {
			if (m_DraggingKey) {
				float* tp = sel_time_ptr();
				bool moved = tp && std::abs(*tp - m_DragStartTime) > 1e-5f;
				resort_selected_track();
				if (moved && m_BeforeEditValid) {
					history.AddCommand(std::make_unique<AnimationEditCommand>(&anim, m_BeforeEdit, anim));
				}
				m_BeforeEditValid = false;
			}
			m_DraggingKey = false;
			m_DraggingPlayhead = false;
		}

		// Right-click a key: select it and open its context menu.
		if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
			int t, k;
			if (hit_test(t, k)) {
				m_SelTrack = t;
				m_SelKey = k;
				ImGui::OpenPopup("##key_ctx");
			}
		}

		// --- Pinned track labels + per-track buttons (after the interaction
		//     surface so they win the overlap when the timeline is scrolled). ---
		dl->AddRectFilled({ view_left, origin.y + kRulerH }, { view_left + kLabelW, origin.y + body_h }, kColLabelBg);
		dl->AddRectFilled({ view_left, origin.y }, { view_left + kLabelW, origin.y + kRulerH }, kColRulerBg);

		// Track name, clipped to the label column (full name in a tooltip when
		// it doesn't fit). The clip keeps long names from spilling onto the
		// timeline; the right margin keeps clear of the row's +/x buttons.
		auto label_row = [&](int row, const char* text, bool dim, float button_w) {
			float y = origin.y + kRulerH + row * kRowH + 4.0f;
			float clip_right = view_left + kLabelW - button_w - 6.0f;
			bool truncated = ImGui::CalcTextSize(text).x > (clip_right - (view_left + 6.0f));

			ImGui::PushClipRect({ view_left, y - 4.0f }, { clip_right, y + kRowH - 4.0f }, true);
			ImGui::SetCursorScreenPos({ view_left + 6.0f, y });
			if (dim) ImGui::TextDisabled("%s", text);
			else     ImGui::Text("%s", text);
			ImGui::PopClipRect();

			if (truncated && ImGui::IsItemHovered() && ImGui::GetMousePos().x < clip_right)
				ImGui::SetTooltip("%s", text);
			};

		// The row buttons are compact: the label column reserves fixed room for them.
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(5.0f, 1.0f));

		// Fixed rows: the name and a "+" that captures a key at the playhead.
		for (int r = 0; r < fixed_rows; ++r) {
			const FixedTrack& f = fixed[r];
			label_row(r, f.name, f.count() == 0, 26.0f);
			ImGui::SetCursorScreenPos({ view_left + kLabelW - 26.0f, origin.y + kRulerH + r * kRowH + 1.0f });
			ImGui::PushID(f.id);
			if (!f.can_capture) ImGui::BeginDisabled();
			if (ImGui::SmallButton("+")) {
				const float t = m_Time;
				undoable([&] { f.capture(t); });
			}
			if (!f.can_capture) ImGui::EndDisabled();
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				ImGui::SetTooltip("%s", f.can_capture ? f.capture_tip : f.disabled_tip);
			ImGui::PopID();
		}

		// Entity track rows.
		int delete_track = -1;
		for (int ti = 0; ti < (int)anim.entity_tracks.size(); ++ti) {
			auto& track = anim.entity_tracks[ti];

			std::string display = track.entity_name;
			bool alive = (track.entity != raytrail::entity::null) && reg.is_alive(track.entity);
			if (alive) {
				if (auto* tag = reg.try_get_component<raytrail::components::TagComponent>(track.entity))
					if (!tag->name.empty()) display = tag->name;
			} else {
				display += std::string(" ") + tr("(missing)");
			}
			display += " · " + track.component;

			label_row(fixed_rows + ti, display.c_str(), !alive, 52.0f); // room for + and x

			ImGui::PushID(100 + ti);
			ImGui::SetCursorScreenPos({ view_left + kLabelW - 52.0f, origin.y + kRulerH + (fixed_rows + ti) * kRowH + 1.0f });
			if (!alive) ImGui::BeginDisabled();
			if (ImGui::SmallButton("+")) {
				undoable([&] { capture_entity_key(track, m_Time, reg); });
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Capture this component's current state at the playhead"));
			if (!alive) ImGui::EndDisabled();
			ImGui::SameLine(0.0f, 2.0f);
			ImGui::PushStyleColor(ImGuiCol_Text, ui::col::danger);
			if (ImGui::SmallButton(ICON_FA_XMARK)) delete_track = ti;
			ImGui::PopStyleColor();
			ui::tooltip(tr("Delete this track"));
			ImGui::PopID();
		}
		ImGui::PopStyleVar();

		// --- Key context menu ---
		if (ImGui::BeginPopup("##key_ctx")) {
			int* easing = sel_easing_ptr();
			if (!easing) {
				ImGui::CloseCurrentPopup();
			} else {
				if (ImGui::MenuItem(tr("Update From Current Scene"), nullptr, false, selected_can_capture())) {
					float kt = *sel_time_ptr();
					undoable([&] { capture_selected(kt); });
				}
				ImGui::Separator();
				if (ImGui::MenuItem(tr("Linear"), nullptr, *easing == 0)) undoable([&] { *sel_easing_ptr() = 0; });
				if (ImGui::MenuItem(tr("Smooth"), nullptr, *easing == 1)) undoable([&] { *sel_easing_ptr() = 1; });
				ImGui::Separator();
				ImGui::PushStyleColor(ImGuiCol_Text, ui::col::danger);
				if (ImGui::MenuItem(tr(ICON_FA_TRASH_CAN, "Delete Key"))) {
					undoable([&] { erase_selected(); });
					m_SelTrack = kSelNone; m_SelKey = -1;
				}
				ImGui::PopStyleColor();
			}
			ImGui::EndPopup();
		}

		ImGui::EndChild();

		if (delete_track >= 0) {
			undoable([&] { anim.entity_tracks.erase(anim.entity_tracks.begin() + delete_track); });
			if (m_SelTrack == delete_track) { m_SelTrack = kSelNone; m_SelKey = -1; }
			else if (m_SelTrack > delete_track) m_SelTrack--;
		}

		// ==================================================================
		// SELECTED KEY EDITOR
		// ==================================================================
		float* time_ptr = sel_time_ptr();
		int* easing_ptr = sel_easing_ptr();

		if (time_ptr && easing_ptr) {
			char what[64];
			if (const FixedTrack* f = find_fixed(m_SelTrack)) std::snprintf(what, sizeof(what), tr("%s key:"), f->name);
			else std::snprintf(what, sizeof(what), "%s", tr("Key:"));
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s", what);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(90.0f * ui::ui_scale());
			ImGui::DragFloat("##seltime", time_ptr, 0.05f, 0.0f, 3600.0f, "%.2fs");
			if (ImGui::IsItemActivated()) { m_BeforeEdit = anim; m_BeforeEditValid = true; }
			if (ImGui::IsItemDeactivatedAfterEdit()) {
				// Keys must stay time-ordered BEFORE the undo state is captured.
				resort_selected_track();
				if (m_BeforeEditValid) {
					history.AddCommand(std::make_unique<AnimationEditCommand>(&anim, m_BeforeEdit, anim));
					m_BeforeEditValid = false;
				}
			}

			ImGui::SameLine();
			ImGui::SetNextItemWidth(90.0f * ui::ui_scale());
			const char* easings[] = { tr("Linear"), tr("Smooth") };
			int easing_before = *easing_ptr;
			if (ImGui::Combo("##seleasing", easing_ptr, easings, 2)) {
				int chosen = *easing_ptr;
				*easing_ptr = easing_before; // revert so the undo snapshot is pre-change
				undoable([&] { *sel_easing_ptr() = chosen; });
			}

			ImGui::SameLine();
			if (ImGui::Button(tr("Go To"))) {
				m_Time = *time_ptr;
				apply(anim, m_Time, cam_transform, camera, raytracer, in_render_mode, targets);
			}

			ImGui::SameLine();
			if (!selected_can_capture()) ImGui::BeginDisabled();
			if (ImGui::Button(tr("Update From Scene"))) {
				float kt = *time_ptr;
				undoable([&] { capture_selected(kt); });
			}
			if (!selected_can_capture()) ImGui::EndDisabled();

			ImGui::SameLine();
			if (ui::button(tr(ICON_FA_TRASH_CAN, "Delete"), ui::Kind::Danger)) {
				undoable([&] { erase_selected(); });
				m_SelTrack = kSelNone; m_SelKey = -1;
			}

			// --- Direct value editing (entity keys hold whole component snapshots) ---
			if (m_SelTrack == kSelCamera && m_SelKey >= 0 && m_SelKey < (int)anim.keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					auto& k = anim.keys[m_SelKey];
					ImGui::DragFloat3(tr("Position"), &k.position.x, 0.1f);      track_value_edit();
					ImGui::DragFloat3(tr("Look-at Target"), &k.target.x, 0.1f);  track_value_edit();
					ImGui::DragFloat(tr("FOV"), &k.fov, 0.5f, 1.0f, 179.0f);     track_value_edit();
					ImGui::DragFloat(tr("Exposure"), &k.exposure, 0.02f, 0.0f, 3.0f);            track_value_edit();
					ImGui::DragFloat(tr("Aperture"), &k.aperture, 0.005f, 0.0f, 0.5f, "%.3f");   track_value_edit();
					ImGui::DragFloat(tr("Focus Distance"), &k.focus_distance, 0.1f, 0.1f, 100.0f); track_value_edit();
					ImGui::TreePop();
				}
			} else if (m_SelTrack == kSelEnv && m_SelKey >= 0 && m_SelKey < (int)anim.env_keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					auto& k = anim.env_keys[m_SelKey];
					ImGui::DragFloat(tr("Ambient Fill"), &k.ambient_strength, 0.005f, 0.0f, 1.0f, "%.3f"); track_value_edit();
					ImGui::ColorEdit3(tr("Sky Horizon"), &k.sky_horizon.x);  track_value_edit();
					ImGui::ColorEdit3(tr("Sky Zenith"), &k.sky_zenith.x);    track_value_edit();
					ImGui::DragFloat(tr("Sky Intensity"), &k.sky_intensity, 0.02f, 0.0f, 2.0f);  track_value_edit();
					ImGui::DragFloat(tr("Sky Rotation"), &k.sky_rotation, 1.0f, -3600.0f, 3600.0f, "%.0f\xC2\xB0");  track_value_edit();
					ImGui::TreePop();
				}
			} else if (m_SelTrack == kSelLight && m_SelKey >= 0 && m_SelKey < (int)anim.light_keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					auto& k = anim.light_keys[m_SelKey];
					const float top = static_cast<float>(std::max(1, raytracer.max_bounces));
					ImGui::SliderFloat(k.only ? tr("Bounce") : tr("Up to bounce"), &k.bounce, 0.0f, top, "%.2f");
					track_value_edit();
					ui::tooltip(tr("0 is the direct light; Max Bounces (Raytracer Settings > Sampling), the whole image. "
						"Between two whole bounces, the next one shows in part."));
					bool only = k.only;
					if (ImGui::Checkbox(tr("This one only"), &only)) undoable([&] { anim.light_keys[m_SelKey].only = only; });
					ui::tooltip(tr("Off: every bounce up to this one, the image as it builds up. On: this bounce alone, the light "
						"it adds. It holds until the next key."));
					ImGui::TreePop();
				}
			} else if (m_SelTrack == kSelTrail && m_SelKey >= 0 && m_SelKey < (int)anim.trail_keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					auto& k = anim.trail_keys[m_SelKey].camera;
					ImGui::DragFloat3(tr("Orbits"), &k.target.x, 0.1f);  track_value_edit();
					float yaw = k.yaw * RAD2DEG, pitch = k.pitch * RAD2DEG;
					if (ImGui::DragFloat(tr("Around (deg)"), &yaw, 0.5f)) k.yaw = yaw * DEG2RAD;
					track_value_edit();
					if (ImGui::DragFloat(tr("Above (deg)"), &pitch, 0.5f, -85.0f, 85.0f)) k.pitch = pitch * DEG2RAD;
					track_value_edit();
					ImGui::DragFloat(tr("Distance"), &k.distance, 0.05f, 0.2f, 500.0f);  track_value_edit();
					ImGui::TreePop();
				}
			} else if (m_SelTrack == kSelPlayback && m_SelKey >= 0 && m_SelKey < (int)anim.playback_keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					float percent = anim.playback_keys[m_SelKey].progress * 100.0f;
					if (ImGui::SliderFloat(tr("Played"), &percent, 0.0f, 100.0f, tr("%.0f%% of the path")))
						anim.playback_keys[m_SelKey].progress = percent / 100.0f;
					track_value_edit();
					ImGui::TreePop();
				}
			} else if (m_SelTrack == kSelWalk && m_SelKey >= 0 && m_SelKey < (int)anim.walk_keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					float percent = anim.walk_keys[m_SelKey].progress * 100.0f;
					if (ImGui::SliderFloat(tr("Walked"), &percent, 0.0f, 100.0f, tr("%.0f%% of the walk")))
						anim.walk_keys[m_SelKey].progress = percent / 100.0f;
					track_value_edit();
					ImGui::TreePop();
				}
			} else if (m_SelTrack == kSelSamples && m_SelKey >= 0 && m_SelKey < (int)anim.samples_keys.size()) {
				if (ImGui::TreeNode(tr("Key Values"))) {
					ImGui::SliderFloat(tr("Samples"), &anim.samples_keys[m_SelKey].count, 4.0f, 128.0f, tr("%.0f paths"), ImGuiSliderFlags_Logarithmic);
					track_value_edit();
					ImGui::TreePop();
				}
			} else if (m_SelTrack >= 0) {
				ImGui::TextDisabled("%s", tr("Entity keys hold a full component snapshot - use \"Update From Scene\" to change them."));
			}
		} else {
			ImGui::TextDisabled("%s", tr("Click a key to select it - drag to retime, double-click to jump, right-click for options."));
		}

		if (!anim.is_renderable())
			ImGui::TextDisabled("%s", tr("Add at least 2 keys to a track to animate."));
		else if (!in_render_mode)
			ImGui::TextDisabled("%s", tr("Enter RENDER mode to render the animation."));

		ImGui::End();
	}

} // namespace editor
