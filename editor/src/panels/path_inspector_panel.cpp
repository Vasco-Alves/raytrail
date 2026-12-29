#include "editor/panels/path_inspector_panel.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <imgui_internal.h> // FindWindowByName: open next to the Raytracer Settings

#include <raytrail/core/engine.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <raymath.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace editor {

	namespace {

		using raytrail::raytracing::PathRecord;
		using raytrail::raytracing::PathVertex;
		using raytrail::raytracing::ShadowSample;

		ImVec2 im(Vector2 v) { return { v.x, v.y }; }
		ImU32 imcol(::Color c) { return IM_COL32(c.r, c.g, c.b, c.a); }

		std::string entity_name(uint32_t id) {
			auto& reg = raytrail::get_registry();
			if (id != 0 && reg.is_alive(id)) {
				if (const auto* tag = reg.try_get_component<raytrail::components::TagComponent>(id)) {
					if (!tag->name.empty()) return tag->name;
				}
			}
			return fmt(tr("Entity #%u"), static_cast<unsigned>(id));
		}

		std::string rgb(const Vector3& c) {
			char buf[64];
			std::snprintf(buf, sizeof(buf), "%.3f  %.3f  %.3f", c.x, c.y, c.z);
			return buf;
		}
		std::string xyz(const Vector3& p) { return rgb(p); }

		// The angle, in degrees, whose cosine is c.
		float degrees(float c) { return std::acos(std::clamp(c, -1.0f, 1.0f)) * RAD2DEG; }

		// How near the mouse has to be to a ray to point at it, in pixels before the UI scale.
		constexpr float kRayReach = 8.0f;

		Vector3 mul(const Vector3& a, const Vector3& b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }

		// A colour swatch for a linear colour, through the image's tonemap
		// (exposure, ACES, gamma) so it looks as it does on screen.
		void swatch(const char* id, const Vector3& linear, float exposure) {
			const auto aces = [&](float x) {
				x *= exposure;
				const float y = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
				return std::sqrt(std::clamp(y, 0.0f, 1.0f));
			};
			ImGui::ColorButton(id, ImVec4(aces(linear.x), aces(linear.y), aces(linear.z), 1.0f),
				ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha, ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		}

		// A share of some light (multiple importance sampling) as a percentage,
		// never 0% or 100% for one strictly between.
		std::string share_text(float share) {
			if (share > 0.0f && share < 0.01f) return "<1%";
			if (share < 1.0f && share > 0.99f) return ">99%";
			char buf[16];
			std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(share * 100.0f)));
			return buf;
		}

		const char* light_name(ShadowSample::Light light) {
			switch (light) {
			case ShadowSample::Light::Point: return tr("Point light");
			case ShadowSample::Light::Directional: return tr("Directional light");
			case ShadowSample::Light::Environment: return tr("Sky");
			default: return tr("Emitter");
			}
		}

		// A sampled light by its kind and number ("Point light 2"); the sky, the
		// one there is, by its name.
		std::string light_label(const ShadowSample& s) {
			if (s.light == ShadowSample::Light::Environment) return light_name(s.light);
			return std::string(light_name(s.light)) + " " + std::to_string(s.index + 1);
		}

		// How a bounce left its vertex, for the playback's captions.
		const char* bounce_name(PathVertex::Next how) {
			switch (how) {
			case PathVertex::Next::Diffuse: return tr("diffuse");
			case PathVertex::Next::Specular: return tr("specular");
			case PathVertex::Next::Mirror: return tr("mirror");
			case PathVertex::Next::Reflect: return tr("off the glass");
			case PathVertex::Next::Refract: return tr("through the glass");
			default: return "";
			}
		}

		// Why a vertex that sent no bounce on is where its path stops.
		const char* no_bounce(const PathVertex& v) {
			if (v.below_surface) return tr("the bounce direction drawn pointed into the surface");
			return tr("GI is off, and no mirror reflection leaves this surface");
		}

		// A window has the keyboard focus: the Scene View after a click in it
		// (such as the one that picks a pixel), or the Trail View.
		bool window_focused(const char* name) {
			const ImGuiWindow* window = ImGui::FindWindowByName(name);
			const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
			return window && focused && focused->RootWindow == window->RootWindow;
		}

		// Why the path stops after its last vertex.
		std::string ending(const PathRecord& r) {
			const PathVertex& v = r.vertices.back();
			if (v.hit == PathVertex::Hit::Sky) return tr("The path ends here: it left the scene.");
			if (v.hit == PathVertex::Hit::Emitter) return tr("The path ends here, on a light.");
			if (v.roulette_stop) return tr("The path ends here: the Russian roulette stopped it.");
			if (v.next != PathVertex::Next::None) return tr("The path ends here: one more bounce would go past Max Bounces.");
			return fmt(tr("The path ends here: %s."), no_bounce(v));
		}

		// How a surface draws its bounces: its lobes and the chance of each,
		// as trace_ray picks them under the current settings.
		std::string lobe_text(const PathVertex& v, const raytrail::systems::RaytracerSystem& rt) {
			if (v.hit == PathVertex::Hit::Glass) return tr("reflection or refraction, one or the other by Fresnel's odds");
			if (v.hit != PathVertex::Hit::Surface) return tr("none: the path ends there");
			if (!rt.enable_indirect)
				return rt.enable_reflections ? tr("the mirror direction only (GI off)") : tr("no bounce (GI and reflections off)");
			const raytrail::raytracing::Shading s = raytrail::raytracing::make_shading(
				v.normal, Vector3Negate(v.ray_direction), v.base_color, v.roughness, v.metallic);
			const float p_spec = rt.enable_reflections ? s.p_spec : 0.0f;
			char buf[128];
			if (p_spec <= 0.0f) std::snprintf(buf, sizeof(buf), "%s", tr("diffuse only, by the cosine"));
			else if (p_spec >= 1.0f) std::snprintf(buf, sizeof(buf), tr("specular only: GGX, alpha %.3f"), s.alpha);
			else std::snprintf(buf, sizeof(buf), tr("diffuse %.0f%%, specular %.0f%% (GGX, alpha %.3f)"),
				(1.0f - p_spec) * 100.0f, p_spec * 100.0f, s.alpha);
			return buf;
		}

		// The mean after each sample, inside the band where it is expected to
		// stay: the final mean plus or minus one standard error, sigma /
		// sqrt(k) after k samples. The funnel every Monte Carlo estimate
		// settles in.
		void draw_convergence(const SampleStats& stats) {
			const int n = static_cast<int>(stats.running.size());
			const float scale = ui::ui_scale();
			const float w = ImGui::GetContentRegionAvail().x;
			const float h = 72.0f * scale;
			const ImVec2 p0 = ImGui::GetCursorScreenPos();
			ImGui::Dummy(ImVec2(w, h));
			if (n < 2 || w < 20.0f) return;
			const bool hovered = ImGui::IsItemHovered();
			ImDrawList* dl = ImGui::GetWindowDrawList();
			const ImVec2 p1(p0.x + w, p0.y + h);
			dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ui::col::field), 3.0f * scale);

			const float mean = stats.running.back();
			float lo = mean - stats.sigma, hi = mean + stats.sigma;
			for (const float v : stats.running) {
				lo = std::min(lo, v);
				hi = std::max(hi, v);
			}
			if (hi - lo < 1e-6f) {
				const float d = std::max(0.05f, std::abs(mean) * 0.1f);
				lo -= d;
				hi += d;
			}
			const float pad = 4.0f * scale;
			const auto X = [&](int k) { return p0.x + pad + (w - 2.0f * pad) * static_cast<float>(k) / static_cast<float>(n - 1); };
			const auto Y = [&](float v) { return p1.y - pad - (h - 2.0f * pad) * (v - lo) / (hi - lo); };

			const ImU32 band = ImGui::GetColorU32(ui::col::alpha(ui::col::accent, 0.22f));
			for (int k = 0; k + 1 < n; ++k) {
				const float e0 = stats.sigma / std::sqrt(static_cast<float>(k + 1));
				const float e1 = stats.sigma / std::sqrt(static_cast<float>(k + 2));
				dl->AddQuadFilled(ImVec2(X(k), Y(mean + e0)), ImVec2(X(k + 1), Y(mean + e1)),
					ImVec2(X(k + 1), Y(mean - e1)), ImVec2(X(k), Y(mean - e0)), band);
			}
			dl->AddLine(ImVec2(p0.x + pad, Y(mean)), ImVec2(p1.x - pad, Y(mean)), ImGui::GetColorU32(ui::col::text_faint), 1.0f);
			const ImU32 line = ImGui::GetColorU32(ui::col::accent_text);
			for (int k = 0; k + 1 < n; ++k)
				dl->AddLine(ImVec2(X(k), Y(stats.running[k])), ImVec2(X(k + 1), Y(stats.running[k + 1])), line, 1.5f * scale);

			if (hovered) {
				const float t = (ImGui::GetMousePos().x - (p0.x + pad)) / (w - 2.0f * pad);
				const int k = std::clamp(static_cast<int>(std::lround(t * static_cast<float>(n - 1))), 0, n - 1);
				dl->AddCircleFilled(ImVec2(X(k), Y(stats.running[k])), 3.0f * scale, ImGui::GetColorU32(ui::col::text));
				ImGui::SetTooltip(tr("After %d sample%s: %.4f (luminance)\nThe band: the final mean, give or take one standard error,\n"
					"which shrinks as 1 / sqrt(samples)."), k + 1, k == 0 ? "" : "s", stats.running[k]);
			}
		}

	}

	void PathInspectorPanel::pick(float u, float v) {
		u = std::clamp(u, 0.0f, 1.0f);
		v = std::clamp(v, 0.0f, 1.0f);
		m_Follow = false;
		release_steps();
		if (m_Picking == Pick::Point) {
			// The point's ray needs the camera: on_imgui_render makes it next frame.
			m_PendingU = u;
			m_PendingV = v;
			m_PointPending = true;
		} else {
			m_U = u;
			m_V = v;
			m_HasPick = true;
			m_Mode = Mode::Pixel;
			++m_PickId;
			m_Selected = {};
			stop_walk();
		}
		m_Hovered = -1;
	}

	void PathInspectorPanel::inspect_world(Vector3 at) {
		m_PointAtPending = false;
		m_Follow = true;
		m_FollowAt = at;
		m_HasPick = true;
		m_Mode = Mode::Pixel;
		m_PointPending = false;
		++m_PickId;
		m_Selected = {};
		stop_walk();
		m_Hovered = -1;
	}

	void PathInspectorPanel::hover_ray(const PathProjector& projection, Vector2 mouse) {
		m_RayHoverNext = ray_at(m_Overlay, projection, mouse, kRayReach * ui::ui_scale());
		if (m_RayHoverNext) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	}

	bool PathInspectorPanel::select_ray(const PathProjector& projection, Vector2 mouse) {
		const RayId id = ray_at(m_Overlay, projection, mouse, kRayReach * ui::ui_scale());
		if (!id) {
			m_Selected = {};
			return false;
		}
		// A faint sample's ray: that sample becomes the path shown (traced on
		// the next update), and the ray is the same ray of it.
		if (id.sample >= 0) m_Sample = id.sample;
		m_Selected = { id.kind, -1, id.vertex, id.shadow };
		m_RevealRay = true;
		if (m_WalkOn && m_Selected.kind != RayId::Kind::Vertex && !(m_Selected == m_WalkRay)) start_walk(m_Selected);
		return true;
	}

	RayId PathInspectorPanel::selected_ray() const {
		const RayId& s = m_Selected;
		if (!s || s.vertex < 0 || s.vertex >= static_cast<int>(m_Record.vertices.size())) return {};
		if (s.kind == RayId::Kind::Shadow
			&& (s.shadow < 0 || s.shadow >= static_cast<int>(m_Record.vertices[static_cast<size_t>(s.vertex)].shadows.size()))) return {};
		if (s.kind == RayId::Kind::Vertex && m_Record.vertices[static_cast<size_t>(s.vertex)].hit == PathVertex::Hit::Sky) return {};
		return s;
	}

	void PathInspectorPanel::inspect_point(const raytrail::raytracing::Ray& ray, float u) {
		m_PointRay = ray;
		m_PointU = u;
		m_HasPoint = true;
		m_PointPending = false;
		m_Mode = Mode::Point;
		m_Follow = false;
		release_steps();
		++m_PointId;
		++m_PickId;
		m_Hovered = -1;
		m_Selected = {};
		stop_walk();
	}

	void PathInspectorPanel::clear() {
		m_HasPick = false;
		m_HasPoint = false;
		m_PointPending = false;
		m_Follow = false;
		m_PointAtPending = false;
		m_StepsRequest = -1;
		release_steps();
		m_PlayRequest = false;
		m_Mode = Mode::Pixel;
		m_Picking = Pick::None;
		m_Record = PathRecord{};
		m_Samples.clear();
		m_Stats = SampleStats{};
		m_Steps.clear();
		m_Overlay = PathOverlay{};
		m_Key = TraceKey{};
		m_Hovered = -1;
		m_Selected = m_RayHover = m_RayHoverNext = {};
		const float speed = m_Playback.speed;
		m_Playback = PathPlayback{};
		m_Playback.speed = speed;
		m_Played = false;
		stop_walk();
	}

	void PathInspectorPanel::update_paths(raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		const int w = raytracer.get_width(), h = raytracer.get_height();

		// A point clicked in the view: the camera's ray through it, kept fixed
		// in the world from now on.
		if (m_PointPending && w > 0 && h > 0) {
			const PathProjector proj(camera, cam_transform, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
			inspect_point({ proj.eye, proj.direction({ m_PendingU * static_cast<float>(w), m_PendingV * static_cast<float>(h) }) }, m_PendingU);
		}
		// A point of the world given (a lesson's): the camera's ray to it.
		if (m_PointAtPending && w > 0 && h > 0) {
			const PathProjector proj(camera, cam_transform, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
			const Vector3 to = Vector3Subtract(m_PointAt, proj.eye);
			if (Vector3Length(to) > 1e-4f) {
				const float u = std::clamp(proj.screen(m_PointAt).x / static_cast<float>(w), 0.0f, 1.0f);
				// A walk asked for with the point goes on with it.
				const bool walk = m_WalkOn;
				const RayId walk_ray = m_WalkRay;
				inspect_point({ proj.eye, Vector3Normalize(to) }, u);
				if (walk) start_walk(walk_ray);
			}
			m_PointAtPending = false;
		}
		// A point of the world followed: the pixel that sees it, as the camera
		// and the image are now.
		if (m_Follow && m_Mode == Mode::Pixel && w > 0 && h > 0) {
			const PathProjector proj(camera, cam_transform, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
			if (proj.depth(m_FollowAt) > PathProjector::kNear) {
				const Vector2 s = proj.screen(m_FollowAt);
				m_U = std::clamp(s.x / static_cast<float>(w), 0.0f, 1.0f);
				m_V = std::clamp(s.y / static_cast<float>(h), 0.0f, 1.0f);
			}
		}

		TraceKey key;
		key.restarts = raytracer.get_restart_count();
		key.mode = m_Mode;
		key.w = w;
		key.h = h;
		key.sample = m_Sample;
		key.samples = m_ShowSamples ? m_SampleCount : 0;
		bool traced = false;
		if (m_Mode == Mode::Pixel && m_HasPick && w > 0 && h > 0) {
			key.x = std::min(static_cast<int>(m_U * static_cast<float>(w)), w - 1);
			key.y = std::min(static_cast<int>(m_V * static_cast<float>(h)), h - 1);
			traced = true;
		} else if (m_Mode == Mode::Point && m_HasPoint) {
			key.point = m_PointId;
			traced = true;
		}
		if (key == m_Key) return;
		const bool new_path = key.mode != m_Key.mode || key.x != m_Key.x || key.y != m_Key.y
			|| key.point != m_Key.point || key.sample != m_Key.sample;
		m_Key = key;

		// A few dozen paths cost next to nothing on the CPU, and only when the
		// image restarts (an edit, a setting, the camera), the pixel or the
		// samples change: the paths follow the scene without costing a frame.
		// A point: with the techniques of the side of the image it was picked on.
		const bool compared_side = w > 0 && std::min(static_cast<int>(m_PointU * static_cast<float>(w)), w - 1) >= raytracer.compare_column(w);
		const auto trace = [&](int k) {
			return m_Mode == Mode::Pixel ? raytracer.inspect_pixel(camera, cam_transform, key.x, key.y, w, h, k)
				: raytracer.inspect_ray(m_PointRay, k, compared_side);
		};
		m_Record = PathRecord{};
		m_Samples.clear();
		m_Direct = m_Indirect = Vector3{};
		std::vector<Vector3> values;
		if (traced) {
			m_Record = trace(m_Sample);
			m_Samples.reserve(static_cast<size_t>(key.samples));
			values.reserve(static_cast<size_t>(key.samples));
			for (int k = 0; k < key.samples; ++k) {
				m_Samples.push_back(trace(k));
				const PathRecord& r = m_Samples.back();
				values.push_back(r.clamped);
				// A point's light: what its own light samples add (the first
				// vertex's light, the path's weight being 1 there), and the rest,
				// which its bounces bring back.
				if (m_Mode == Mode::Point && !r.empty()) {
					m_Direct = Vector3Add(m_Direct, r.vertices[0].emitted);
					m_Indirect = Vector3Add(m_Indirect, Vector3Subtract(r.radiance, r.vertices[0].emitted));
				}
			}
			if (key.samples > 0) {
				m_Direct = Vector3Scale(m_Direct, 1.0f / static_cast<float>(key.samples));
				m_Indirect = Vector3Scale(m_Indirect, 1.0f / static_cast<float>(key.samples));
			}
		}
		m_Stats = sample_stats(values);

		m_Steps = path_steps(m_Record);
		// Playing on, another pixel, point or sample plays from its start.
		if (new_path && m_Playback.playing()) m_Playback.restart();
		if (m_StepsHeld > 0) hold_steps();
		if (m_WalkOn) m_WalkDirty = true;
	}

	void PathInspectorPanel::on_imgui_render(raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform,
		bool& show_trail_view) {
		// Before the window: the viewport draws the paths even while this tab is hidden.
		update_paths(raytracer, camera, cam_transform);
		update_walk(raytracer);
		apply_progress_request();
		const int steps = static_cast<int>(m_Steps.size());
		if (!m_ExportClock) {
			m_Playback.update(ImGui::GetIO().DeltaTime, steps);
			m_WalkPlayback.update(ImGui::GetIO().DeltaTime, static_cast<int>(m_WalkSteps.size()));
		}
		// The ray the views found under the mouse last frame (none if none did).
		m_RayHover = m_RayHoverNext;
		m_RayHoverNext = {};

		// Open as a tab next to the Raytracer Settings the first time, and in
		// front when a ray was just selected, to show its properties.
		if (ImGuiWindow* settings = ImGui::FindWindowByName("###Raytracer Settings"); settings && settings->DockId)
			ImGui::SetNextWindowDockID(settings->DockId, ImGuiCond_FirstUseEver);
		if (m_RevealRay && selected_ray()) ImGui::SetNextWindowFocus();
		const bool visible = ImGui::Begin(window_title("Path Inspector"));
		if (visible) draw_panel(raytracer, show_trail_view);
		ImGui::End();
		m_RevealRay = false;

		// What the views draw this frame, now that the list has said which
		// vertex the mouse is over (none while the panel is hidden).
		if (!visible) m_Hovered = -1;
		build_overlay(cam_transform.world_position());
	}

	float PathInspectorPanel::playback_progress() const {
		const int steps = static_cast<int>(m_Steps.size());
		return steps > 0 ? m_Playback.position(steps) / static_cast<float>(steps) : 1.0f;
	}

	void PathInspectorPanel::hold_steps() {
		const int steps = static_cast<int>(m_Steps.size());
		if (m_StepsHeld <= 0 || steps == 0) return;
		m_Playback.seek(static_cast<float>(m_StepsHeld), steps);
		// The samples as deep as the last step shown: the path may have ended
		// before the step asked for, and its end would show them whole.
		m_SampleDepth = m_Steps[static_cast<size_t>(std::min(m_StepsHeld, steps) - 1)].vertex;
		m_HeldPosition = m_Playback.position(steps);
	}

	void PathInspectorPanel::apply_progress_request() {
		// What a lesson asked of the path, once there is one to show.
		if (const int steps = static_cast<int>(m_Steps.size()); steps > 0) {
			if (m_StepsRequest == 0) {
				m_Playback.last();
				release_steps();
			} else if (m_StepsRequest > 0) {
				m_StepsHeld = m_StepsRequest;
				hold_steps();
			}
			m_StepsRequest = -1;
			if (m_PlayRequest) {
				m_Playback.restart();
				m_Playback.play(steps);
				m_Played = true;
				m_PlayRequest = false;
			}
		}
		if (m_ProgressRequest >= 0.0f) {
			const int steps = static_cast<int>(m_Steps.size());
			m_Playback.seek(m_ProgressRequest * static_cast<float>(steps), steps);
			m_ProgressRequest = -1.0f;
		}
		if (m_WalkProgressRequest >= 0.0f) {
			const int steps = static_cast<int>(m_WalkSteps.size());
			if (m_WalkOn) m_WalkPlayback.seek(m_WalkProgressRequest * static_cast<float>(steps), steps);
			m_WalkProgressRequest = -1.0f;
		}
	}

	void PathInspectorPanel::refresh(raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		update_paths(raytracer, camera, cam_transform);
		update_walk(raytracer);
		apply_progress_request();
		build_overlay(cam_transform.world_position());
	}

	float PathInspectorPanel::walk_progress() const {
		const int steps = static_cast<int>(m_WalkSteps.size());
		return m_WalkOn && steps > 0 ? m_WalkPlayback.position(steps) / static_cast<float>(steps) : 1.0f;
	}

	void PathInspectorPanel::start_walk(const RayId& ray) {
		if (ray.kind != RayId::Kind::Path && ray.kind != RayId::Kind::Shadow) return;
		m_WalkOn = true;
		m_WalkRay = { ray.kind, -1, ray.vertex, ray.shadow };
		m_WalkDirty = true;
		m_WalkStart = true;
	}

	void PathInspectorPanel::stop_walk() {
		m_WalkOn = false;
		m_WalkRay = {};
		m_WalkDirty = m_WalkStart = false;
		m_Walk = raytrail::raytracing::BvhWalk{};
		m_WalkSteps.clear();
		m_WalkPlayback.pause();
	}

	void PathInspectorPanel::update_walk(raytrail::systems::RaytracerSystem& raytracer) {
		using raytrail::raytracing::BvhWalk;
		if (!m_WalkOn || !m_WalkDirty) return;
		m_WalkDirty = false;
		// The ray, on the path shown: a camera or bounce ray looks for the
		// nearest hit, however far; a shadow ray as its light sample looked,
		// within its range: any opaque hit, or for an emitter (which it must
		// reach itself) the nearest.
		const RayId& r = m_WalkRay;
		const int vertices = static_cast<int>(m_Record.vertices.size());
		if (r.vertex < 0 || r.vertex >= vertices) {
			stop_walk();
			return;
		}
		const PathVertex& v = m_Record.vertices[static_cast<size_t>(r.vertex)];
		if (r.kind == RayId::Kind::Path) {
			m_Walk = raytracer.walk_bvh({ v.ray_origin, v.ray_direction }, FLT_MAX, BvhWalk::Query::Nearest);
		} else {
			if (r.shadow < 0 || r.shadow >= static_cast<int>(v.shadows.size())) {
				stop_walk();
				return;
			}
			const ShadowSample& s = v.shadows[static_cast<size_t>(r.shadow)];
			m_Walk = raytracer.walk_bvh({ s.origin, s.direction }, s.range,
				s.light == ShadowSample::Light::Emitter ? BvhWalk::Query::Nearest : BvhWalk::Query::Any);
		}
		m_WalkSteps = walk_steps(m_Walk);
		if (m_WalkStart) {
			m_WalkStart = false;
			m_WalkPlayback.restart();
			m_WalkPlayback.play(static_cast<int>(m_WalkSteps.size()));
		}
	}

	void PathInspectorPanel::build_overlay(const Vector3& eye) {
		PathOverlayInput in;
		in.record = &m_Record;
		in.samples = m_ShowSamples ? &m_Samples : nullptr;
		in.steps = &m_Steps;
		in.playback = &m_Playback;
		in.point = m_Mode == Mode::Point;
		in.hovered = m_Hovered;
		in.hovered_ray = m_RayHover;
		in.selected_ray = selected_ray();
		in.eye = eye;
		// A lesson's depth for the samples, while the playback stays where it put
		// it: played or stepped through, the playback is the user's again.
		const int steps = static_cast<int>(m_Steps.size());
		if (m_StepsHeld > 0 && (m_Playback.playing() || m_Playback.position(steps) != m_HeldPosition)) release_steps();
		in.sample_depth = m_SampleDepth;
		m_Overlay = build_path_overlay(in);
		m_Overlay.pixel = m_Mode == Mode::Pixel && !m_Record.empty();
		m_Overlay.uv = { m_U, m_V };
		m_Overlay.pick = m_PickId;

		if (m_WalkOn && !m_WalkSteps.empty() && m_WalkRay.vertex >= 0 && m_WalkRay.vertex < static_cast<int>(m_Record.vertices.size())) {
			// The walked ray in its own colour, as the path draws it.
			const PathVertex& v = m_Record.vertices[static_cast<size_t>(m_WalkRay.vertex)];
			const bool shadow = m_WalkRay.kind == RayId::Kind::Shadow && m_WalkRay.shadow >= 0
				&& m_WalkRay.shadow < static_cast<int>(v.shadows.size());
			WalkOverlayInput wi;
			wi.walk = &m_Walk;
			wi.steps = &m_WalkSteps;
			wi.playback = &m_WalkPlayback;
			wi.ray = shadow ? shadow_colour(v.shadows[static_cast<size_t>(m_WalkRay.shadow)])
				: arriving_colour(m_Record, static_cast<size_t>(m_WalkRay.vertex));
			const PathOverlay walk = build_walk_overlay(wi);
			// The path under it, faint (its rays can still be pointed at and
			// clicked: another ray walks then), and no following its playback.
			for (PathOverlay::Line& l : m_Overlay.lines) l.colour.a = static_cast<unsigned char>(l.colour.a / 4);
			for (PathOverlay::Dot& d : m_Overlay.dots) d.colour.a = static_cast<unsigned char>(d.colour.a / 4);
			m_Overlay.lines.insert(m_Overlay.lines.end(), walk.lines.begin(), walk.lines.end());
			m_Overlay.dots.insert(m_Overlay.dots.end(), walk.dots.begin(), walk.dots.end());
			m_Overlay.labels.insert(m_Overlay.labels.end(), walk.labels.begin(), walk.labels.end());
			m_Overlay.vertices.insert(m_Overlay.vertices.end(), walk.vertices.begin(), walk.vertices.end());
			m_Overlay.focused = false;
			m_Overlay.boxed = walk.boxed;
			m_Overlay.box_centre = walk.box_centre;
			m_Overlay.box_radius = walk.box_radius;
		}
	}

	void PathInspectorPanel::draw_panel(const raytrail::systems::RaytracerSystem& raytracer, bool& show_trail_view) {
		const int steps = static_cast<int>(m_Steps.size());
		const bool point = m_Mode == Mode::Point;

		// Pick a pixel or a point (the next click in the view does), and the Trail View.
		const float cube = ImGui::GetFrameHeight();
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float half = (ImGui::GetContentRegionAvail().x - cube - spacing * 2.0f) * 0.5f;
		const bool picking_pixel = m_Picking == Pick::Pixel, picking_point = m_Picking == Pick::Point;
		if (ui::button(picking_pixel ? tr(ICON_FA_CROSSHAIRS, "Click a pixel") : tr(ICON_FA_CROSSHAIRS, "Pick a pixel"),
			picking_pixel ? ui::Kind::Primary : ui::Kind::Secondary, ImVec2(std::max(1.0f, half), 0.0f)))
			m_Picking = picking_pixel ? Pick::None : Pick::Pixel;
		ui::tooltip(picking_pixel ? tr("Clicks in the view trace a pixel. Click here to go back to click-to-focus.")
			: tr("Clicks in the view will trace a pixel's paths, each sample through its own spot of the pixel."));
		ImGui::SameLine();
		if (ui::button(picking_point ? tr(ICON_FA_LOCATION_DOT, "Click a point") : tr(ICON_FA_LOCATION_DOT, "Pick a point"),
			picking_point ? ui::Kind::Primary : ui::Kind::Secondary, ImVec2(std::max(1.0f, half), 0.0f)))
			m_Picking = picking_point ? Pick::None : Pick::Point;
		ui::tooltip(picking_point ? tr("Clicks in the view pick the point under the mouse. Click here to go back to click-to-focus.")
			: tr("Clicks in the view will pick a point of the world: the paths that leave it show the shape of its lobe, "
			"and their mean is the light it sends back, estimated by Monte Carlo."));
		ImGui::SameLine();
		if (ui::icon_button(ICON_FA_CUBE, show_trail_view, cube)) show_trail_view = !show_trail_view;
		ui::tooltip(show_trail_view ? tr("Close the Trail View") : tr("Trail View: the scene from a camera of its own, with the paths in 3D "
			"and the render camera's image on its image plane."));

		if (m_Record.empty()) {
			ui::empty_state(ICON_FA_ROUTE, tr("No path yet"),
				tr("Pick a pixel to see how the path tracer made it: every ray, what each surface did, the lights it "
				"checked and what each step added. Or pick a point to see the paths that leave it."));
			return;
		}
		if (point && m_Record.vertices[0].hit == PathVertex::Hit::Sky) {
			ui::empty_state(ICON_FA_LOCATION_DOT, tr("No surface there"),
				tr("The ray through that spot leaves the scene. Pick a point on a surface."));
			return;
		}

		// The playback's keys, while this panel, the view or the Trail View has
		// the focus (not while flying the camera, nor typing).
		if ((ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || window_focused("###Scene View") || window_focused("###Trail View"))
			&& !ImGui::GetIO().WantTextInput && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
			if (m_WalkOn) {
				// The BVH walk, while it shows.
				const int walk = static_cast<int>(m_WalkSteps.size());
				if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) m_WalkPlayback.prev(walk);
				if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) m_WalkPlayback.next(walk);
				if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) m_WalkPlayback.toggle(walk);
				if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) m_WalkPlayback.first(walk);
				if (ImGui::IsKeyPressed(ImGuiKey_End, false)) m_WalkPlayback.last();
			} else {
				if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { m_Playback.prev(steps); m_Played = true; }
				if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { m_Playback.next(steps); m_Played = true; }
				if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) { m_Playback.toggle(steps); m_Played = true; }
				if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) { m_Playback.first(steps); m_Played = true; }
				if (ImGui::IsKeyPressed(ImGuiKey_End, false)) { m_Playback.last(); m_Played = false; }
			}
		}

		ImGui::Spacing();
		ImGui::AlignTextToFramePadding();
		if (point) ImGui::Text(tr("Point on %s"), entity_name(m_Record.vertices[0].entity).c_str());
		else ImGui::Text(tr("Pixel %d, %d"), m_Record.x, m_Record.y);
		ImGui::SameLine();
		ui::dim_text(tr("sample"));
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetFrameHeight() * 4.0f);
		if (ImGui::InputInt("##sample", &m_Sample)) m_Sample = std::max(0, m_Sample);
		ui::tooltip(point ? tr("Each sample leaves the point in its own random direction; step through them.")
			: tr("Each sample of a pixel takes its own random path; step through them."));

		if (ui::begin_properties("##path_summary")) {
			ui::property(tr("Sample value"), tr("What this path brings back: the sum of what each vertex adds."));
			swatch("##value", m_Record.clamped, raytracer.exposure);
			ImGui::SameLine();
			ImGui::TextUnformatted(rgb(m_Record.radiance).c_str());
			if (m_Record.clamped.x != m_Record.radiance.x || m_Record.clamped.y != m_Record.radiance.y
				|| m_Record.clamped.z != m_Record.radiance.z) {
				ui::property(tr("After the clamp"), tr("Firefly clamp (Raytracer Settings): a sample brighter than this is scaled down."));
				ImGui::TextUnformatted(rgb(m_Record.clamped).c_str());
			}
			ui::property(tr("Vertices"));
			ImGui::Text("%d", static_cast<int>(m_Record.vertices.size()));
			ui::end_properties();
		}

		// The ray or the vertex clicked in a view: all the ray's properties, or
		// the light arriving at the vertex.
		ImGui::Spacing();
		if (const RayId selected = selected_ray()) {
			if (m_RevealRay) ImGui::SetScrollHereY(0.0f);
			if (selected.kind == RayId::Kind::Vertex) {
				if (ui::section_header("##Arriving", ICON_FA_ARROWS_TO_DOT, tr("Light Arriving"))) {
					draw_arriving(raytracer);
					ImGui::Spacing();
				}
			} else if (ui::section_header("##Ray", ICON_FA_ARROW_RIGHT_LONG, tr("Ray"))) {
				draw_ray(raytracer);
				ImGui::Spacing();
			}
		} else {
			ImGui::PushTextWrapPos(0.0f);
			ui::dim_text(tr("Click a ray in the view or the Trail View to see all its properties, or a numbered point to see the "
				"light that arrives there."));
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
		}
		if (m_WalkOn && ui::section_header("##BvhWalk", ICON_FA_SITEMAP, tr("BVH Walk"))) {
			draw_walk();
			ImGui::Spacing();
		}

		if (ui::section_header("##StepByStep", ICON_FA_LIST_OL, tr("Step by Step"))) {
			draw_playback();
			ImGui::Spacing();
		}
		if (ui::section_header("##Samples", ICON_FA_LAYER_GROUP, tr("Samples"))) {
			draw_samples(raytracer);
			ImGui::Spacing();
		}
		if (ui::section_header("##Vertices", ICON_FA_ROUTE, tr("Vertices"))) {
			// While a path plays back, the vertex it is on stands out, and the
			// ones it hasn't reached yet are faint.
			const bool playing_back = !m_Playback.at_end(steps);
			const int current = m_Playback.current(steps);
			const int on_vertex = playing_back && current >= 0 ? m_Steps[current].vertex : -1;

			// draw_vertex sets m_Hovered for the vertex whose header is under the mouse.
			m_Hovered = -1;
			for (size_t i = 0; i < m_Record.vertices.size(); ++i) {
				const int vi = static_cast<int>(i);
				ImVec4 title = ui::col::text;
				if (playing_back) title = vi == on_vertex ? ui::col::accent_text : vi < on_vertex ? ui::col::text : ui::col::text_faint;
				ImGui::PushID(vi);
				draw_vertex(m_Record.vertices[i], vi, i + 1 == m_Record.vertices.size(), title);
				ImGui::PopID();
			}

			ImGui::Spacing();
			ImGui::PushTextWrapPos(0.0f);
			ImGui::TextColored(ui::col::text_dim, "%s", tr("Rays: white the first (from the camera, or to the point), orange diffuse, "
				"blue specular, green through glass; shadow rays yellow when they reach the light, red when blocked. "
				"Faint: the other samples' paths. At a point, a dot on each sample's first bounce, all as far from it, "
				"draws its lobe, and the violet line is the surface's normal."));
			ImGui::PopTextWrapPos();
		}
	}

	void PathInspectorPanel::draw_playback() {
		const int steps = static_cast<int>(m_Steps.size());
		const float b = ImGui::GetFrameHeight();
		const float gap = 2.0f * ui::ui_scale();
		const bool point = m_Mode == Mode::Point;

		if (ui::icon_button(ICON_FA_BACKWARD_FAST, false, b)) { m_Playback.first(steps); m_Played = true; }
		ui::tooltip(point ? tr("First step: the ray to the point") : tr("First step: the camera ray"), tr("Home"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_BACKWARD_STEP, false, b)) { m_Playback.prev(steps); m_Played = true; }
		ui::tooltip(tr("One step back"), tr("Left"));
		ImGui::SameLine(0.0f, gap);
		const bool playing = m_Playback.playing();
		if (ui::icon_button(playing ? ICON_FA_PAUSE : ICON_FA_PLAY, playing, b)) { m_Playback.toggle(steps); m_Played = true; }
		ui::tooltip(playing ? tr("Pause") : point ? tr("Play the path: the ray to the point, then each bounce and its shadow rays")
			: tr("Play the path: the camera ray, then each bounce and its shadow rays"), tr("Space"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_FORWARD_STEP, false, b)) { m_Playback.next(steps); m_Played = true; }
		ui::tooltip(tr("One step on"), tr("Right"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_FORWARD_FAST, false, b)) { m_Playback.last(); m_Played = false; }
		ui::tooltip(tr("The whole path"), tr("End"));

		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		const bool overview = m_Playback.at_end(steps) && !m_Played;
		if (overview) ImGui::TextColored(ui::col::text_dim, tr("%d step%s"), steps, steps == 1 ? "" : "s");
		else ImGui::Text(tr("Step %d of %d"), std::max(1, m_Playback.current(steps) + 1), steps);

		ImGui::SameLine();
		if (ImGui::GetContentRegionAvail().x < 60.0f * ui::ui_scale()) ImGui::NewLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::SliderFloat("##speed", &m_Playback.speed, 0.25f, 4.0f, "%.2gx", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		ui::tooltip(tr("Playback speed, in steps per second."));

		// What the step on screen does, or what there is to play.
		std::string caption;
		if (overview) {
			int shadows = 0;
			for (const PathVertex& v : m_Record.vertices) shadows += static_cast<int>(v.shadows.size());
			const int rays = static_cast<int>(m_Record.vertices.size());
			char buf[320];
			std::snprintf(buf, sizeof(buf), tr("%d ray%s and %d shadow ray%s. Play the path, or step through it, to see the "
				"tracer take them in order: %s, then each bounce and the shadow rays it sends to the lights."),
				rays, rays == 1 ? "" : "s", shadows, shadows == 1 ? "" : "s", point ? tr("the ray to the point") : tr("the camera ray"));
			caption = buf;
		} else {
			caption = step_caption(std::max(0, m_Playback.current(steps)));
		}
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(ui::col::text_dim, "%s", caption.c_str());
		ImGui::PopTextWrapPos();
	}

	std::string PathInspectorPanel::step_caption(int step) const {
		if (step < 0 || step >= static_cast<int>(m_Steps.size())) return {};
		const PathStep& st = m_Steps[step];
		const PathVertex& v = m_Record.vertices[st.vertex];
		const std::string name = entity_name(v.entity);
		char buf[384];
		if (st.kind == PathStep::Kind::Ray) {
			char ray[64];
			if (st.vertex == 0) std::snprintf(ray, sizeof(ray), "%s", m_Mode == Mode::Point ? tr("The ray to the point") : tr("Camera ray"));
			else std::snprintf(ray, sizeof(ray), tr("Bounce %d, %s"), st.vertex, bounce_name(m_Record.vertices[st.vertex - 1].next));
			switch (v.hit) {
			case PathVertex::Hit::Sky:
				if (st.vertex == 0) std::snprintf(buf, sizeof(buf), tr("%s: it hits nothing, so the pixel shows the sky."), ray);
				else if (!v.counted) std::snprintf(buf, sizeof(buf), tr("%s: it leaves the scene toward the sky, already counted: the last "
					"opaque surface took the sky's light by sampling its map."), ray);
				else if (v.mis < 1.0f) std::snprintf(buf, sizeof(buf), tr("%s: it leaves the scene, and the sky adds %s of its light: the last "
					"opaque surface sampled the sky's map too and counted the rest (multiple importance sampling)."), ray,
					share_text(v.mis).c_str());
				else std::snprintf(buf, sizeof(buf), tr("%s: it leaves the scene, and the sky adds its light."), ray);
				break;
			case PathVertex::Hit::Emitter:
				if (!v.counted) std::snprintf(buf, sizeof(buf), tr("%s: lands on the light %s, already counted: the last opaque "
					"surface took its light by sampling it."), ray, name.c_str());
				else if (v.mis < 1.0f) std::snprintf(buf, sizeof(buf), tr("%s: lands on the light %s, which adds %s of its glow: the last "
					"opaque surface sampled it too and counted the rest (multiple importance sampling)."), ray, name.c_str(),
					share_text(v.mis).c_str());
				else std::snprintf(buf, sizeof(buf), tr("%s: lands on the light %s, which adds its glow."), ray, name.c_str());
				break;
			case PathVertex::Hit::Glass:
				std::snprintf(buf, sizeof(buf), tr("%s: lands on %s (glass), %.2f away."), ray, name.c_str(), v.distance);
				break;
			default:
				std::snprintf(buf, sizeof(buf), tr("%s: lands on %s, %.2f away."), ray, name.c_str(), v.distance);
				break;
			}
		} else {
			int reach = 0, glass = 0, blocked = 0;
			for (const ShadowSample& s : v.shadows) {
				const float vis = std::max({ s.visibility.x, s.visibility.y, s.visibility.z });
				if (vis <= 0.0f) ++blocked;
				else if (vis < 0.999f) ++glass;
				else ++reach;
			}
			std::string parts;
			const auto add = [&](int n, const char* one, const char* many) {
				if (n == 0) return;
				char part[64];
				if (n == 1) std::snprintf(part, sizeof(part), "%s", one);
				else std::snprintf(part, sizeof(part), "%d %s", n, many);
				if (!parts.empty()) parts += ", ";
				parts += part;
			};
			add(reach, tr("1 reaches its light"), tr("reach their lights"));
			add(glass, tr("1 gets through glass"), tr("get through glass"));
			add(blocked, tr("1 is blocked"), tr("are blocked"));
			const int n = static_cast<int>(v.shadows.size());
			std::snprintf(buf, sizeof(buf), tr("At %s the tracer samples the lights with %d shadow ray%s: %s."),
				name.c_str(), n, n == 1 ? "" : "s", parts.c_str());
		}
		std::string caption = buf;
		if (step + 1 == static_cast<int>(m_Steps.size())) caption += " " + ending(m_Record);
		return caption;
	}

	void PathInspectorPanel::draw_samples(const raytrail::systems::RaytracerSystem& raytracer) {
		const bool point = m_Mode == Mode::Point;
		if (ui::begin_properties("##samples")) {
			ui::property(tr("Show"), point
				? tr("Draws the paths of the point's first samples, faint: each leaves the point in a direction drawn from "
				"its lobe, and a dot on each, all as far from the point, draws the lobe's shape. While a path plays "
				"back, they follow it one bounce at a time.")
				: tr("Draws the paths of the pixel's first samples over the image, faint, to show how they spread: where "
				"the camera rays land inside the pixel, and how each surface scatters the bounces. While a path plays "
				"back, they follow it one bounce at a time."));
			ImGui::Checkbox("##show_samples", &m_ShowSamples);
			ImGui::SameLine();
			ImGui::BeginDisabled(!m_ShowSamples);
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::SliderInt("##sample_count", &m_SampleCount, 4, 128, tr("%d paths"), ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
			ImGui::EndDisabled();
			ui::tooltip(point ? tr("How many samples to take at the point.") : tr("How many of the pixel's samples to draw: its "
				"first ones, as a fresh accumulation takes them."));

			if (m_ShowSamples && !m_Samples.empty()) {
				char label[32];
				std::snprintf(label, sizeof(label), tr("Mean of %d"), static_cast<int>(m_Samples.size()));
				ui::property(label, point
					? tr("The Monte Carlo estimate of the light the point sends back along its ray: the average of what its "
					"samples bring back (after the firefly clamp).")
					: tr("The average of these samples, after the firefly clamp. The image is the average of each pixel's "
					"samples, so the pixel converges to this as it accumulates."));
				swatch("##mean", m_Stats.mean, raytracer.exposure);
				ImGui::SameLine();
				ImGui::TextUnformatted(rgb(m_Stats.mean).c_str());

				ui::property(tr("Error"), tr("How far the mean may still be off, in luminance: one sample strays about sigma from "
					"it, so the mean of N strays about sigma / sqrt(N), its standard error. Four times the samples halve it. "
					"With the random numbers spread evenly (Raytracer Settings > Techniques), the mean is nearer than that."));
				ImGui::Text(tr("\xC2\xB1 %.4f"), m_Stats.std_error);
				ImGui::SameLine();
				ImGui::TextColored(ui::col::text_dim, tr(" one sample \xC2\xB1 %.4f"), m_Stats.sigma);

				if (point) {
					ui::property(tr("Direct"), tr("The light the point's own light samples add (next event estimation), plus the "
						"ambient fill. Only the soft shadows' random spots on the lights make it vary."));
					swatch("##direct", m_Direct, raytracer.exposure);
					ImGui::SameLine();
					ImGui::TextUnformatted(rgb(m_Direct).c_str());
					ui::property(tr("Indirect"), tr("The light the bounces bring back from the rest of the scene: where the noise "
						"comes from, since each sample bounces somewhere else."));
					swatch("##indirect", m_Indirect, raytracer.exposure);
					ImGui::SameLine();
					ImGui::TextUnformatted(rgb(m_Indirect).c_str());
					ui::property(tr("Lobe"), tr("How the surface draws its bounce directions under the current settings: the "
						"diffuse lobe by the cosine, the specular one through GGX's visible normals, each about as often "
						"as it reflects light."));
					ImGui::TextWrapped("%s", lobe_text(m_Record.vertices[0], raytracer).c_str());
				}
			}
			ui::end_properties();
		}
		if (m_ShowSamples && m_Stats.running.size() > 1) {
			ui::dim_text(tr("The mean, sample after sample"));
			draw_convergence(m_Stats);
		}
		// What that light is made of: the direct light, then what each bounce
		// ray brings back (the bounces a Light by bounce view shows stand out).
		if (m_ShowSamples && !m_Samples.empty()) {
			ImGui::Spacing();
			ui::dim_text(tr("Its light, bounce by bounce"));
			ui::tooltip(point
				? tr("The light the point sends back, split by where it comes from: its own direct light (bounce 0), then "
				"what each bounce ray brings back. Each adds less, as every surface absorbs part of the light. "
				"Raytracer Settings > View > Light by bounce shows it over the whole image.")
				: tr("The pixel's light, split by where it comes from: the direct light the camera ray finds (bounce 0), then "
				"what each bounce ray brings back. Each adds less, as every surface absorbs part of the light. "
				"Raytracer Settings > View > Light by bounce shows it over the whole image."));
			draw_light_by_bounce(light_by_bounce(m_Samples), raytracer);
		}
	}

	void PathInspectorPanel::draw_vertex(const PathVertex& v, int index, bool last, const ImVec4& title_colour) {
		std::string title;
		switch (v.hit) {
		case PathVertex::Hit::Sky: title = tr("Sky"); break;
		case PathVertex::Hit::Emitter: title = fmt(tr("Emitter: %s"), entity_name(v.entity).c_str()); break;
		case PathVertex::Hit::Glass: title = fmt(tr("Glass: %s"), entity_name(v.entity).c_str()); break;
		default: title = entity_name(v.entity); break;
		}
		char label[160];
		std::snprintf(label, sizeof(label), "%d  %s", index + 1, title.c_str());
		ImGui::PushStyleColor(ImGuiCol_Text, title_colour);
		const bool open = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAvailWidth | (index == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0));
		ImGui::PopStyleColor();
		const bool header_hovered = ImGui::IsItemHovered();
		if (!open) {
			if (header_hovered) m_Hovered = index;
			return;
		}

		const Vector3 added = mul(v.throughput, v.emitted);
		if (ui::begin_properties("##vertex")) {
			if (v.hit != PathVertex::Hit::Sky) {
				ui::property(tr("Surface"));
				swatch("##base", v.base_color, 1.0f);
				ImGui::SameLine();
				ImGui::Text(tr("rough %.2f  metal %.2f%s"), v.roughness, v.metallic, v.transmission > 0.0f ? tr("  glass") : "");
				ui::property(tr("Distance"), tr("How far the ray travelled to get here."));
				ImGui::Text("%.3f", v.distance);
			}
			ui::property(tr("Path weight"), tr("What the path carries here: the product of the weights of the bounces before."));
			ImGui::TextUnformatted(rgb(v.throughput).c_str());

			switch (v.hit) {
			case PathVertex::Hit::Sky:
				ui::property(tr("Sky light"), !v.counted ? tr("Not counted: the last opaque surface already took the sky's light here "
					"by sampling its map.")
					: v.mis < 1.0f ? tr("A share of the sky's radiance in the ray's direction (multiple importance sampling): the last "
					"opaque surface sampled the sky's map too, and its shadow ray counted the rest.")
					: tr("The sky's radiance in the ray's direction."));
				break;
			case PathVertex::Hit::Emitter:
				ui::property(tr("Emitted"), !v.counted ? tr("Not counted: the last opaque surface already took this emitter's light by sampling it.")
					: v.mis < 1.0f ? tr("A share of the emitter's radiance (multiple importance sampling): the last opaque surface sampled "
					"this emitter too, and its shadow ray counted the rest. Each way keeps the share the power heuristic gives it, "
					"by how likely it was to find this direction.")
					: tr("The emitter's radiance, seen directly or in a reflection."));
				break;
			case PathVertex::Hit::Glass:
				ui::property(tr("Light here"), tr("Glass adds no light of its own: it only passes the path on."));
				break;
			default:
				ui::property(tr("Light here"), tr("Direct light from the lights it sampled, plus the ambient fill."));
				break;
			}
			if (v.hit == PathVertex::Hit::Emitter && !v.counted) ImGui::TextUnformatted(tr("already counted"));
			else if (v.hit == PathVertex::Hit::Emitter && v.mis < 1.0f) ImGui::Text(tr("%s  (%s of it)"), rgb(v.emitted).c_str(), share_text(v.mis).c_str());
			else ImGui::TextUnformatted(rgb(v.emitted).c_str());
			ui::property(tr("Adds to pixel"), tr("Path weight x light here."));
			ImGui::TextUnformatted(rgb(added).c_str());

			// How the path went on, or why it stopped.
			ui::property(tr("Then"));
			char then[160] = "";
			switch (v.next) {
			case PathVertex::Next::Diffuse:
				std::snprintf(then, sizeof(then), tr("diffuse bounce (chance %.0f%%), pdf %.3f"), (1.0f - v.p_spec) * 100.0f, v.pdf);
				break;
			case PathVertex::Next::Specular:
				std::snprintf(then, sizeof(then), tr("specular bounce, GGX (chance %.0f%%), pdf %.3f"), v.p_spec * 100.0f, v.pdf);
				break;
			case PathVertex::Next::Mirror: std::snprintf(then, sizeof(then), "%s", tr("mirror reflection (GI off)")); break;
			case PathVertex::Next::Reflect: std::snprintf(then, sizeof(then), "%s", tr("reflection off the glass")); break;
			case PathVertex::Next::Refract: std::snprintf(then, sizeof(then), "%s", tr("refraction into the glass")); break;
			default:
				if (v.hit == PathVertex::Hit::Sky) std::snprintf(then, sizeof(then), "%s", tr("the path left the scene"));
				else if (v.hit == PathVertex::Hit::Emitter) std::snprintf(then, sizeof(then), "%s", tr("the path ends on the light"));
				else std::snprintf(then, sizeof(then), tr("no bounce: %s"), no_bounce(v));
				break;
			}
			ImGui::TextWrapped("%s", then);
			if (v.next != PathVertex::Next::None) {
				ui::property(tr("Bounce weight"), tr("f x cos / pdf: how much of the light found further along this surface passes on."));
				ImGui::TextUnformatted(rgb(v.weight).c_str());
				if (v.roulette_stop) {
					ui::property(tr("Roulette"), tr("Russian roulette: a path that carries little light is stopped at random, "
						"and the survivors are weighted up so the average stays right."));
					ImGui::TextUnformatted(tr("stopped the path here"));
				} else if (v.survival < 1.0f) {
					ui::property(tr("Roulette"), tr("Russian roulette: the chance the path survived, and its weight was divided by it."));
					ImGui::Text(tr("survived (chance %.0f%%)"), v.survival * 100.0f);
				} else if (last) {
					ui::property(tr("Max Bounces"), tr("The next ray would have gone past Max Bounces (Raytracer Settings)."));
					ImGui::TextUnformatted(tr("the path stops here"));
				}
			}
			ui::end_properties();
		}

		if (!v.shadows.empty()) {
			ui::dim_text(tr("Lights sampled (shadow rays)"));
			if (ui::begin_properties("##lights")) {
				for (size_t k = 0; k < v.shadows.size(); ++k) {
					const ShadowSample& s = v.shadows[k];
					const std::string name = light_label(s);
					ui::property(name.c_str());
					const float vis = std::max({ s.visibility.x, s.visibility.y, s.visibility.z });
					if (vis <= 0.0f) ImGui::TextColored(ui::col::danger, "%s", tr("blocked"));
					else if (s.mis < 1.0f) ImGui::Text(tr("%s  +%s  (%s share)"), vis < 0.999f ? tr("through glass") : tr("reaches it"),
						rgb(s.radiance).c_str(), share_text(s.mis).c_str());
					else ImGui::Text("%s  +%s", vis < 0.999f ? tr("through glass") : tr("reaches it"), rgb(s.radiance).c_str());
				}
				ui::end_properties();
			}
		}

		// Any surface of a path can be looked at as a point: the light it sends
		// back along the ray that reached it, sample by sample.
		const bool surface = v.hit == PathVertex::Hit::Surface || v.hit == PathVertex::Hit::Glass;
		if (surface && !(m_Mode == Mode::Point && index == 0)) {
			if (ui::button(tr(ICON_FA_LOCATION_DOT, "Inspect this point"), ui::Kind::Ghost))
				inspect_point({ v.ray_origin, v.ray_direction }, pick_u());
			ui::tooltip(tr("See the paths that leave this point along this ray: the shape of its lobe, and the Monte Carlo "
				"estimate of the light it sends back that way."));
		}
		ImGui::TreePop();
		if (header_hovered) m_Hovered = index;
	}

	void PathInspectorPanel::draw_ray(const raytrail::systems::RaytracerSystem& raytracer) {
		const RayId id = selected_ray();
		if (!id) return;
		const bool point = m_Mode == Mode::Point;
		const int i = id.vertex;
		const PathVertex& v = m_Record.vertices[static_cast<size_t>(i)];
		const auto vertex_name = [&](int k) {
			return fmt(tr("vertex %d, %s"), k + 1, entity_name(m_Record.vertices[static_cast<size_t>(k)].entity).c_str());
		};
		// A colour, its swatch, and its share of the sample's value (in luminance).
		const float sample_luminance = raytrail::raytracing::luminance(m_Record.radiance);
		const auto value = [&](const char* swatch_id, const Vector3& c, bool share) {
			swatch(swatch_id, c, raytracer.exposure);
			ImGui::SameLine();
			ImGui::TextUnformatted(rgb(c).c_str());
			if (share && sample_luminance > 0.0f)
				ImGui::TextColored(ui::col::text_dim, tr("%.0f%% of the sample's value"),
					100.0f * raytrail::raytracing::luminance(c) / sample_luminance);
		};
		const auto words = [](const std::string& text) { ImGui::TextWrapped("%s", text.c_str()); };
		const auto angle = [](float c) { ImGui::Text(tr("%.1f\xC2\xB0 from the normal  (cos %.3f)"), degrees(c), c); };

		// What it is, and a button to let it go.
		char title[128];
		if (id.kind == RayId::Kind::Path) {
			if (i == 0) std::snprintf(title, sizeof(title), "%s", point ? tr("The ray to the point") : tr("The camera ray"));
			else std::snprintf(title, sizeof(title), tr("Bounce %d, %s"), i, bounce_name(m_Record.vertices[static_cast<size_t>(i - 1)].next));
		} else {
			const ShadowSample& sh = v.shadows[static_cast<size_t>(id.shadow)];
			if (sh.light == ShadowSample::Light::Environment) std::snprintf(title, sizeof(title), "%s", tr("Shadow ray to the sky"));
			else std::snprintf(title, sizeof(title), tr("Shadow ray to %s %d"), light_name(sh.light), sh.index + 1);
		}
		const float b = ImGui::GetFrameHeight();
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ui::col::accent_text, "%s", title);
		ImGui::SameLine();
		ImGui::TextColored(ui::col::text_dim, tr("of sample %d"), m_Sample);
		ImGui::SameLine();
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b));
		if (ui::icon_button(ICON_FA_XMARK, false, b)) {
			m_Selected = {};
			return;
		}
		ui::tooltip(tr("Let go of the ray (so does a click where there is none)"));

		if (!ui::begin_properties("##ray")) return;
		if (id.kind == RayId::Kind::Path) {
			const PathVertex* from = i > 0 ? &m_Record.vertices[static_cast<size_t>(i - 1)] : nullptr;
			const Vector3 d = v.ray_direction;
			const bool sky = v.hit == PathVertex::Hit::Sky;

			ui::property(tr("From"), tr("Where the ray starts."));
			words(from ? vertex_name(i - 1) : point ? tr("where the camera was (every sample takes this ray)") : tr("the camera's eye"));
			ui::property(tr("To"), tr("What the ray found."));
			words(sky ? tr("nothing: it leaves the scene, toward the sky") : vertex_name(i));
			ui::property(tr("Origin"));
			ImGui::TextUnformatted(xyz(v.ray_origin).c_str());
			ui::property(tr("Direction"), tr("A unit vector."));
			ImGui::TextUnformatted(xyz(d).c_str());
			ui::property(tr("Length"), tr("How far it went to what it found."));
			if (sky) ImGui::TextUnformatted(tr("endless"));
			else ImGui::Text("%.3f", v.distance);
			if (!sky) {
				ui::property(tr("End"), tr("Where it landed."));
				ImGui::TextUnformatted(xyz(v.position).c_str());
			}
			if (from) {
				ui::property(tr("Leaves at"), tr("The angle between the ray and the normal of the surface it leaves. Its cosine weighs "
					"the light the ray brings back to that surface (Lambert's cosine law)."));
				angle(std::abs(Vector3DotProduct(from->normal, d)));
			}
			if (!sky) {
				ui::property(tr("Arrives at"), tr("The angle between the ray and the normal of the surface it reaches."));
				angle(std::abs(Vector3DotProduct(v.normal, d)));
			}

			// How the tracer chose it, and what that choice weighs.
			ui::property(tr("Chosen"), tr("How the tracer picked this direction."));
			if (!from) {
				ImGui::TextWrapped("%s", point ? tr("fixed: the ray that reached the point, the same for every sample")
					: raytracer.aperture > 0.0f ? tr("through a random spot of the pixel (anti-aliasing) and of the lens (depth of field)")
					: tr("through a random spot of the pixel (anti-aliasing)"));
			} else {
				switch (from->next) {
				case PathVertex::Next::Diffuse:
					ImGui::TextWrapped(tr("drawn from the diffuse lobe, by the cosine (chance %.0f%%)"), (1.0f - from->p_spec) * 100.0f);
					break;
				case PathVertex::Next::Specular:
					ImGui::TextWrapped(tr("drawn from the specular lobe, through GGX's visible normals (chance %.0f%%)"), from->p_spec * 100.0f);
					break;
				case PathVertex::Next::Mirror: ImGui::TextWrapped("%s", tr("the mirror direction (GI off)")); break;
				case PathVertex::Next::Reflect: ImGui::TextWrapped("%s", tr("reflected off the glass, by Fresnel's odds")); break;
				case PathVertex::Next::Refract: ImGui::TextWrapped("%s", tr("refracted into the glass, by Fresnel's odds")); break;
				default: break;
				}
				if (from->next == PathVertex::Next::Diffuse || from->next == PathVertex::Next::Specular) {
					ui::property(tr("Density"), tr("The pdf of this direction under the lobe it was drawn from: how likely the tracer was "
						"to pick it, per steradian. What the ray brings back is divided by it, so rarer directions count for more."));
					ImGui::Text("%.4f", from->pdf);
				}
				ui::property(tr("Bounce weight"), tr("f x cos / pdf at the surface it leaves: how much of the light the ray brings back "
					"passes on toward the camera."));
				ImGui::TextUnformatted(rgb(from->weight).c_str());
				if (from->survival < 1.0f) {
					ui::property(tr("Roulette"), tr("The path survived the Russian roulette there with this chance, and its weight was "
						"divided by it."));
					ImGui::Text(tr("survived (chance %.0f%%)"), from->survival * 100.0f);
				}
			}

			// What it carries, and what it brings back.
			ui::property(tr("Carries"), tr("The path's weight on this ray: the product of the bounce weights before it. Whatever "
				"light it brings back is multiplied by it."));
			ImGui::TextUnformatted(rgb(v.throughput).c_str());
			ui::property(tr("Brings back"), tr("What the pixel gets through this ray: the light added where it lands and at every "
				"vertex after it, each times the path's weight there."));
			value("##back", brought_back(m_Record, i), true);
			ui::property(tr("Radiance"), tr("The light arriving back along this ray, as this one sample estimates it: what it brings "
				"back, before the path's weight. At the surface it leaves, it's the incoming light the rendering equation "
				"integrates; averaged over many samples, the estimate converges to it."));
			value("##radiance", radiance_along(m_Record, i), false);
		} else {
			const ShadowSample& sh = v.shadows[static_cast<size_t>(id.shadow)];
			const bool open = !(sh.length < 1e30f);
			const float vis = std::max({ sh.visibility.x, sh.visibility.y, sh.visibility.z });

			ui::property(tr("From"), tr("The surface whose light this ray samples (next event estimation)."));
			words(vertex_name(i));
			ui::property(tr("To"), tr("The light it samples."));
			if (sh.light == ShadowSample::Light::Environment) words(tr("The sky, far away: a direction drawn where its light is"));
			else words(fmt(open ? tr("%s %d, far away: a direction") : tr("%s %d, a point on it"), light_name(sh.light), sh.index + 1));
			ui::property(tr("Origin"), tr("The shading point, nudged off the surface so the ray doesn't hit it."));
			ImGui::TextUnformatted(xyz(sh.origin).c_str());
			ui::property(tr("Direction"), tr("A unit vector, toward the point sampled on the light."));
			ImGui::TextUnformatted(xyz(sh.direction).c_str());
			ui::property(tr("Length"), tr("To the point sampled on the light."));
			if (open) ImGui::TextUnformatted(sh.light == ShadowSample::Light::Environment ? tr("endless (the sky)") : tr("endless (a directional light)"));
			else ImGui::Text("%.3f", sh.length);
			if (!open) {
				ui::property(tr("End"), tr("The point sampled on the light."));
				ImGui::TextUnformatted(xyz(Vector3Add(sh.origin, Vector3Scale(sh.direction, sh.length))).c_str());
			}
			ui::property(tr("Angle"), tr("The angle between the shadow ray and the surface's normal. Its cosine weighs the light "
				"that arrives (Lambert's cosine law)."));
			angle(Vector3DotProduct(v.normal, sh.direction));
			ui::property(tr("Result"), tr("Whether the light is seen from the surface: blocked, reached, or reached through glass "
				"(tinted by it)."));
			if (vis <= 0.0f) {
				ImGui::PushStyleColor(ImGuiCol_Text, ui::col::danger);
				words(tr("blocked: none of its light gets here"));
				ImGui::PopStyleColor();
			} else if (vis < 0.999f) {
				words(fmt(tr("reaches it through glass, tinted %s"), rgb(sh.visibility).c_str()));
			} else {
				ImGui::TextUnformatted(tr("reaches it"));
			}
			if (sh.mis < 1.0f) {
				ui::property(tr("Share"), tr("Multiple importance sampling: a bounce from the surface could find this emitter too. The "
					"shadow ray keeps this share of its light, the bounce counts the rest when it hits it: each way the share the "
					"power heuristic gives it, by how likely it was to find this direction. A small emitter goes to the shadow "
					"ray, a sharp reflection to the bounce."));
				ImGui::TextUnformatted(share_text(sh.mis).c_str());
			}
			ui::property(tr("Adds here"), tr("The light it brings to the surface: the light x the BRDF x the cosine x the visibility "
				"(x its share, with multiple importance sampling)."));
			value("##shadow_here", sh.radiance, false);
			ui::property(tr("To the pixel"), tr("What it adds to the pixel: the light it brings, times the path's weight at the surface."));
			value("##shadow_pixel", Vector3Multiply(v.throughput, sh.radiance), true);
		}
		ui::end_properties();

		// Its BVH walk.
		ImGui::Spacing();
		const RayId walked{ id.kind, -1, id.vertex, id.shadow };
		const bool walking = m_WalkOn && m_WalkRay == walked;
		if (ui::button(walking ? tr(ICON_FA_SITEMAP, "Stop walking the BVH") : tr(ICON_FA_SITEMAP, "Walk the BVH"),
			walking ? ui::Kind::Primary : ui::Kind::Secondary, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
			if (walking) stop_walk();
			else start_walk(walked);
		}
		ui::tooltip(walking ? tr("Stop the walk: the views show the path again")
			: id.kind == RayId::Kind::Shadow
			? tr("See how the BVH finds what blocks this ray, box by box: the boxes it enters, those it leaves out, the shapes "
			"it tests. A shadow ray stops at the first opaque surface it finds.")
			: tr("See how the BVH finds what this ray hits, box by box: the boxes it enters, nearest first, those it leaves "
			"out, the shapes it tests, and how the nearest hit so far cuts the rest short."));
	}

	std::string PathInspectorPanel::walk_title() const {
		const RayId& r = m_WalkRay;
		if (r.vertex < 0 || r.vertex >= static_cast<int>(m_Record.vertices.size())) return tr("The ray");
		const PathVertex& v = m_Record.vertices[static_cast<size_t>(r.vertex)];
		if (r.kind == RayId::Kind::Shadow) {
			if (r.shadow < 0 || r.shadow >= static_cast<int>(v.shadows.size())) return tr("A shadow ray");
			const ShadowSample& s = v.shadows[static_cast<size_t>(r.shadow)];
			return fmt(tr("Shadow ray to %s %d"), light_name(s.light), s.index + 1);
		}
		if (r.vertex == 0) return m_Mode == Mode::Point ? tr("The ray to the point") : tr("The camera ray");
		return fmt(tr("Bounce %d, %s"), r.vertex, bounce_name(m_Record.vertices[static_cast<size_t>(r.vertex - 1)].next));
	}

	void PathInspectorPanel::draw_walk() {
		using raytrail::raytracing::BvhWalk;
		const int steps = static_cast<int>(m_WalkSteps.size());
		const float b = ImGui::GetFrameHeight();
		const float gap = 2.0f * ui::ui_scale();

		// The ray walked, and a button to stop.
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ui::col::accent_text, "%s", walk_title().c_str());
		ImGui::SameLine();
		ImGui::TextColored(ui::col::text_dim, "%s", m_Walk.query == BvhWalk::Query::Any ? tr("any hit") : tr("nearest hit"));
		ui::tooltip(m_Walk.query == BvhWalk::Query::Any
			? tr("A shadow ray toward a point or directional light: any opaque surface in the way blocks the light, so the walk "
			"stops at the first it finds, the nearest or not, and goes on past glass.")
			: tr("The walk looks for the nearest surface the ray hits: a camera or bounce ray, or a shadow ray toward an emitter, "
			"which has to reach the emitter itself."));
		ImGui::SameLine();
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b));
		if (ui::icon_button(ICON_FA_XMARK, false, b)) {
			stop_walk();
			return;
		}
		ui::tooltip(tr("Stop the walk: the views show the path again"));

		// Its playback, as a path's.
		if (ui::icon_button(ICON_FA_BACKWARD_FAST, false, b)) m_WalkPlayback.first(steps);
		ui::tooltip(tr("First step: the root's box"), tr("Home"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_BACKWARD_STEP, false, b)) m_WalkPlayback.prev(steps);
		ui::tooltip(tr("One step back"), tr("Left"));
		ImGui::SameLine(0.0f, gap);
		const bool playing = m_WalkPlayback.playing();
		if (ui::icon_button(playing ? ICON_FA_PAUSE : ICON_FA_PLAY, playing, b)) m_WalkPlayback.toggle(steps);
		ui::tooltip(playing ? tr("Pause") : tr("Play the walk: from the root's box down to the leaves, box by box"), tr("Space"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_FORWARD_STEP, false, b)) m_WalkPlayback.next(steps);
		ui::tooltip(tr("One step on"), tr("Right"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_FORWARD_FAST, false, b)) m_WalkPlayback.last();
		ui::tooltip(tr("The end: what the walk found, and every box it entered"), tr("End"));

		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		const int current = m_WalkPlayback.current(steps);
		ImGui::Text(tr("Step %d of %d"), std::max(0, current + 1), steps);
		ImGui::SameLine();
		if (ImGui::GetContentRegionAvail().x < 60.0f * ui::ui_scale()) ImGui::NewLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::SliderFloat("##walk_speed", &m_WalkPlayback.speed, 0.25f, 8.0f, "%.2gx", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		ui::tooltip(tr("Playback speed, in steps per second."));

		// What the step on screen does.
		std::string caption;
		if (current < 0) {
			char buf[256];
			std::snprintf(buf, sizeof(buf), tr("%d steps. The walk starts at the root's box, around the whole scene, and goes down "
				"the tree box by box, testing only the shapes in the boxes the ray crosses."), steps);
			caption = buf;
		} else {
			caption = walk_caption(current);
		}
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(ui::col::text_dim, "%s", caption.c_str());
		ImGui::PopTextWrapPos();

		// Its work so far, as the BVH Cost view counts it.
		const WalkTally tally = walk_tally(m_Walk, current >= 0 ? m_WalkSteps[static_cast<size_t>(current)].last : 0);
		if (ui::begin_properties("##walk_tally")) {
			ui::property(tr("Boxes entered"), tr("The nodes whose box the ray crosses, nearer than the nearest hit so far: the walk "
				"looks inside them."));
			ImGui::Text("%d", tally.nodes);
			ui::property(tr("Tests"), tr("The shapes, and the triangles of models, tested against the ray."));
			ImGui::Text("%d", tally.tests);
			ui::property(tr("Work"), tr("Boxes entered plus tests, so far and in all: the count the BVH Cost view shows (at a pixel, "
				"for its camera ray)."));
			ImGui::Text(tr("%d of %d"), tally.nodes + tally.tests, m_Walk.cost.total());
			ui::property(tr("On the stack"), tr("The boxes crossed and kept for later. The nearer goes on top, so it comes off first."));
			ImGui::Text("%d", tally.stacked);
			ui::end_properties();
		}

		ImGui::Spacing();
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(ui::col::text_dim, "%s", tr("Boxes: yellow the one the walk enters, blue those kept on the stack for later, "
			"red those left out or passed over (the ray misses them, or meets them beyond the nearest hit so far), grey those "
			"around it; a model's own boxes violet. Shapes and triangles: green the nearest hit so far, orange a hit beyond "
			"it (or glass a shadow ray goes through), red a miss."));
		ImGui::PopTextWrapPos();
	}

	std::string PathInspectorPanel::walk_caption(int step) const {
		using raytrail::raytracing::BvhWalk;
		using Kind = BvhWalk::Event::Kind;
		if (step < 0 || step >= static_cast<int>(m_WalkSteps.size())) return {};
		const WalkStep& st = m_WalkSteps[static_cast<size_t>(step)];
		const bool any = m_Walk.query == BvhWalk::Query::Any;
		const auto plural = [](int n, const char* one, const char* many) {
			return std::to_string(n) + " " + (n == 1 ? one : many);
		};
		const auto away = [](float t) {
			char b[48];
			std::snprintf(b, sizeof(b), tr("%.2f away"), t);
			return std::string(b);
		};
		char buf[768];

		// The end: what it found, and what that took.
		if (st.event < 0) {
			const WalkTally t = walk_tally(m_Walk, st.last);
			const std::string work = fmt(tr("entering %s and making %s"), plural(t.nodes, tr("box"), tr("boxes")).c_str(),
				plural(t.tests, tr("test"), tr("tests")).c_str());
			if (any) {
				if (m_Walk.hit) {
					std::snprintf(buf, sizeof(buf), tr("Done: %s blocks the light. The walk found it after %s, and stopped there: "
						"one opaque surface in the way is enough for a shadow ray, the nearest or not."), entity_name(m_Walk.entity).c_str(), work.c_str());
				} else {
					std::snprintf(buf, sizeof(buf), tr("Done: nothing opaque is in the way, so the light gets here. The walk made sure "
						"by %s.%s"), work.c_str(), m_Walk.glass ? tr(" The ray crossed glass, which lets light through: the tracer then "
						"follows it through, surface by surface, to see how much of the light gets here.") : "");
				}
			} else if (m_Walk.hit) {
				const bool camera_ray = m_Mode == Mode::Pixel && m_WalkRay.kind == RayId::Kind::Path && m_WalkRay.vertex == 0;
				std::snprintf(buf, sizeof(buf), tr("Done: the nearest hit is %s, %s. The walk found it by %s: %d in all, %s. "
					"Without a BVH, the ray would test every shape and every triangle of every model: %lld tests."),
					entity_name(m_Walk.entity).c_str(), away(m_Walk.t).c_str(), work.c_str(), t.nodes + t.tests,
					camera_ray ? tr("the count the BVH Cost view shows at this pixel") : tr("as the BVH Cost view counts the work"),
					m_Walk.tests_without);
			} else {
				std::snprintf(buf, sizeof(buf), tr("Done: the ray hits nothing, and leaves the scene. The walk made sure by %s: %d "
					"in all, where testing every shape and triangle would take %lld."), work.c_str(), t.nodes + t.tests, m_Walk.tests_without);
			}
			return buf;
		}

		const BvhWalk::Event& e = m_Walk.events[static_cast<size_t>(st.event)];
		const std::string name = entity_name(e.entity);
		// A node: which box it is, and where the ray enters it.
		const auto box = [&]() {
			if (e.depth == 0) return e.model ? fmt(tr("The root of %s's own BVH, around the whole model"), name.c_str())
				: std::string(tr("The root's box, around the whole scene"));
			const char* kind = e.count > 0 ? tr("A leaf") : tr("A box");
			if (e.model) return fmt(e.depth == 1 ? tr("%s %d level down in %s") : tr("%s %d levels down in %s"), kind, e.depth, name.c_str());
			return fmt(e.depth == 1 ? tr("%s %d level down") : tr("%s %d levels down"), kind, e.depth);
		};
		const auto enters = [&](float t) {
			return t < 0.0f ? std::string(tr("the ray starts inside it")) : fmt(tr("the ray enters it %s"), away(t).c_str());
		};
		const float best = e.best;
		const bool any_best = best < 1e30f;

		switch (e.kind) {
		case Kind::Enter: {
			if (e.count > 0 && !e.model) {
				std::snprintf(buf, sizeof(buf), tr("%s: %s. It holds %s."), box().c_str(), enters(e.t).c_str(),
					e.count == 1 ? tr("one shape, which the walk tests next") : fmt(tr("%d shapes, which the walk tests one by one"), e.count).c_str());
				return buf;
			}
			if (e.count > 0) {
				// A leaf of a model: its triangles, tested.
				const BvhWalk::Event* hit = nullptr;
				const BvhWalk::Event* beyond = nullptr;
				for (int i = st.event + 1; i < st.last; ++i) {
					const BvhWalk::Event& f = m_Walk.events[static_cast<size_t>(i)];
					if (f.kind != Kind::Triangle) continue;
					if (f.hit) hit = &f;
					else if (f.t < 1e30f && f.t > 0.0f) beyond = &f;
				}
				std::string outcome;
				if (hit) outcome = fmt(tr("one is hit %s, the nearest so far"), away(hit->t).c_str());
				else if (beyond) outcome = fmt(tr("the ray meets one only %s, beyond the nearest hit so far"), away(beyond->t).c_str());
				else outcome = e.count == 1 ? tr("the ray misses it") : tr("the ray misses them");
				std::snprintf(buf, sizeof(buf), tr("%s: %s. It holds %s, tested: %s."), box().c_str(), enters(e.t).c_str(),
					plural(e.count, tr("triangle"), tr("triangles")).c_str(), outcome.c_str());
				return buf;
			}
			if (any && !e.model) {
				std::snprintf(buf, sizeof(buf), tr("%s: %s. A shadow ray only asks whether anything is in the way, not what is "
					"nearest: both halves go on the stack untested, and each box is tested when its turn comes."), box().c_str(), enters(e.t).c_str());
				return buf;
			}
			std::vector<const BvhWalk::Event*> pushed, culled;
			for (int i = st.event + 1; i < st.last; ++i) {
				const BvhWalk::Event& f = m_Walk.events[static_cast<size_t>(i)];
				if (f.kind == Kind::Push) pushed.push_back(&f);
				else if (f.kind == Kind::Cull) culled.push_back(&f);
			}
			const std::string what = e.model ? tr("triangles") : tr("shapes");
			if (pushed.size() == 2) {
				const float near = std::min(pushed[0]->t, pushed[1]->t), far = std::max(pushed[0]->t, pushed[1]->t);
				std::snprintf(buf, sizeof(buf), tr("%s: %s. It splits in two, and the ray crosses both halves, %.2f and %.2f away: "
					"the walk goes into the nearer first, and keeps the other on the stack for later."), box().c_str(),
					enters(e.t).c_str(), near, far);
			} else if (pushed.size() == 1 && culled.size() == 1) {
				const BvhWalk::Event& c = *culled[0];
				const std::string other = c.t < 1e30f && any_best
					? fmt(tr("meets the other only %s, beyond the nearest hit so far (%s): nothing in it could be nearer, so it is "
						"left out with all its %s"), away(c.t).c_str(), away(best).c_str(), what.c_str())
					: fmt(tr("misses the other, which is left out with all its %s"), what.c_str());
				std::snprintf(buf, sizeof(buf), tr("%s: %s. It splits in two: the ray crosses one half, %s, and %s."), box().c_str(),
					enters(e.t).c_str(), away(pushed[0]->t).c_str(), other.c_str());
			} else {
				std::snprintf(buf, sizeof(buf), tr("%s: %s, but it misses both halves (or meets them beyond the nearest hit so far): "
					"none of the %s below can be hit."), box().c_str(), enters(e.t).c_str(), what.c_str());
			}
			return buf;
		}
		case Kind::Skip:
			if (e.t >= 1e30f) {
				if (e.depth == 0 && !e.model) std::snprintf(buf, sizeof(buf), "%s", tr("The ray misses the root's box, around the whole "
					"scene: it hits nothing, and not a single shape needs testing."));
				else if (e.depth == 0) std::snprintf(buf, sizeof(buf), tr("The ray misses %s's own box, the root of its BVH: the box "
					"the scene keeps for the model, lined up with the world's axes, fits it only loosely."), name.c_str());
				else std::snprintf(buf, sizeof(buf), tr("%s comes off the stack. Tested now, its box is missed: everything in it is "
					"passed over."), box().c_str());
			} else {
				std::snprintf(buf, sizeof(buf), tr("%s comes off the stack: the ray enters it %s, beyond the nearest hit so far (%s). "
					"Nothing in it can be nearer, so it is passed over with everything in it."), box().c_str(), away(e.t).c_str(),
					away(best).c_str());
			}
			return buf;
		case Kind::Test: {
			if (e.shape == BvhWalk::Shape::Model) {
				std::snprintf(buf, sizeof(buf), tr("%s is a model: its triangles have a BVH of their own, built around them in the "
					"model's space. The ray goes into it, carried there by the inverse of the model's matrix."), name.c_str());
				return buf;
			}
			const char* kind = e.shape == BvhWalk::Shape::Sphere ? tr("a sphere") : e.shape == BvhWalk::Shape::Cube ? tr("a cube")
				: e.shape == BvhWalk::Shape::Plane ? tr("a plane") : tr("a shape");
			const std::string at = away(e.t);
			std::string outcome;
			if (e.hit && any) outcome = e.glass ? fmt(tr("hit %s, but it's glass, which lets light through: the walk goes on"), at.c_str())
				: fmt(tr("hit %s. It's opaque, so it blocks the light: the shadow ray stops here"), at.c_str());
			else if (e.hit) outcome = fmt(tr("hit %s, the nearest so far. From now on, boxes beyond it are passed over"), at.c_str());
			else if (e.t < 1e30f && any) outcome = fmt(tr("the ray meets it only %s, past the light"), at.c_str());
			else if (e.t < 1e30f) outcome = fmt(tr("the ray meets it %s, beyond the nearest hit so far (%s)"), at.c_str(), away(best).c_str());
			else outcome = tr("missed");
			std::snprintf(buf, sizeof(buf), tr("Tests %s (%s): %s."), name.c_str(), kind, outcome.c_str());
			return buf;
		}
		case Kind::Result:
			if (e.hit && any && !e.glass) std::snprintf(buf, sizeof(buf), tr("Out of %s: a triangle is hit %s. It blocks the light: "
				"the shadow ray stops here."), name.c_str(), away(e.t).c_str());
			else if (e.hit) std::snprintf(buf, sizeof(buf), tr("Out of %s: its nearest triangle, %s, is the nearest hit so far."),
				name.c_str(), away(e.t).c_str());
			else if (any_best) std::snprintf(buf, sizeof(buf), tr("Out of %s: none of its triangles is hit nearer than %.2f."), name.c_str(), best);
			else std::snprintf(buf, sizeof(buf), tr("Out of %s: none of its triangles is hit."), name.c_str());
			return buf;
		default:
			return {};
		}
	}

	void PathInspectorPanel::draw_arriving(const raytrail::systems::RaytracerSystem& raytracer) {
		const RayId id = selected_ray();
		if (id.kind != RayId::Kind::Vertex) return;
		const int i = id.vertex;
		const PathVertex& v = m_Record.vertices[static_cast<size_t>(i)];
		const ArrivingLight a = arriving_light(m_Record, i);
		const bool point = m_Mode == Mode::Point;
		using raytrail::raytracing::luminance;
		// A colour, its swatch, and its share of what the point sends back (in luminance).
		const float sent = luminance(a.sent_back);
		const auto value = [&](const char* swatch_id, const Vector3& c, bool share) {
			swatch(swatch_id, c, raytracer.exposure);
			ImGui::SameLine();
			ImGui::TextUnformatted(rgb(c).c_str());
			if (share && sent > 0.0f) ImGui::TextColored(ui::col::text_dim, tr("%.0f%% of what it sends back"), 100.0f * luminance(c) / sent);
		};
		const auto angle = [](float c) { ImGui::Text(tr("%.1f\xC2\xB0 from the normal  (cos %.3f)"), degrees(c), c); };

		// What it is, and a button to let it go.
		char title[160];
		std::snprintf(title, sizeof(title), tr("Vertex %d, %s"), i + 1,
			v.hit == PathVertex::Hit::Emitter ? fmt(tr("emitter %s"), entity_name(v.entity).c_str()).c_str() : entity_name(v.entity).c_str());
		const float b = ImGui::GetFrameHeight();
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ui::col::accent_text, "%s", title);
		ImGui::SameLine();
		ImGui::TextColored(ui::col::text_dim, tr("of sample %d"), m_Sample);
		ImGui::SameLine();
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - b));
		if (ui::icon_button(ICON_FA_XMARK, false, b)) {
			m_Selected = {};
			return;
		}
		ui::tooltip(tr("Let go of the point (so does a click where there is nothing)"));

		ImGui::PushTextWrapPos(0.0f);
		ui::dim_text(v.hit == PathVertex::Hit::Emitter
			? tr("An emitter: the path ends here, on its light.")
			: tr("The light this sample finds arriving here: from each light, through a shadow ray, from all around (the ambient "
			"fill), and back along the bounce ray from what it hits. The surface sends part of it back along the ray that "
			"reached it, toward the camera: the rendering equation, estimated with one sample."));
		ImGui::PopTextWrapPos();

		if (!ui::begin_properties("##arriving")) return;
		ui::property(tr("Where"));
		ImGui::TextUnformatted(xyz(v.position).c_str());
		if (v.hit == PathVertex::Hit::Emitter) {
			ui::property(tr("Its light"), !v.counted ? tr("Not counted: the last opaque surface already took this emitter's light by sampling it.")
				: v.mis < 1.0f ? tr("A share of the emitter's radiance (multiple importance sampling): the last opaque surface sampled "
				"this emitter too, and its shadow ray counted the rest.")
				: tr("The emitter's radiance, seen directly or in a reflection."));
			if (!v.counted) ImGui::TextUnformatted(tr("already counted"));
			else {
				value("##own", a.own, false);
				if (v.mis < 1.0f) {
					ImGui::SameLine();
					ImGui::TextColored(ui::col::text_dim, tr("%s of it"), share_text(v.mis).c_str());
				}
			}
		} else {
			ui::property(tr("Surface"));
			swatch("##base", v.base_color, 1.0f);
			ImGui::SameLine();
			ImGui::Text(tr("rough %.2f  metal %.2f%s"), v.roughness, v.metallic, v.transmission > 0.0f ? tr("  glass") : "");

			// From the lights: what each sends back, through its shadow ray.
			if (v.hit == PathVertex::Hit::Glass) {
				ui::property(tr("From the lights"), tr("Glass samples no lights: all its light comes along the bounce ray."));
				ImGui::TextUnformatted(tr("none sampled"));
			}
			for (size_t k = 0; k < v.shadows.size(); ++k) {
				const ShadowSample& s = v.shadows[k];
				ImGui::PushID(static_cast<int>(k));
				char name[64];
				std::snprintf(name, sizeof(name), "%s %d", light_name(s.light), s.index + 1);
				ui::property(name, tr("A light sampled here (next event estimation): whether its shadow ray reaches it, the angle its "
					"light arrives at, and what that light sends back toward the camera (light x BRDF x cosine; for an emitter, "
					"with multiple importance sampling, the shadow ray's share of it: the bounce counts the rest)."));
				const float vis = std::max({ s.visibility.x, s.visibility.y, s.visibility.z });
				if (vis <= 0.0f) {
					ImGui::TextColored(ui::col::danger, "%s", tr("blocked: none of its light arrives"));
				} else {
					ImGui::TextUnformatted(vis < 0.999f ? tr("arrives through glass, tinted") : tr("arrives"));
					angle(Vector3DotProduct(v.normal, s.direction));
					value("##light", s.radiance, true);
					if (s.mis < 1.0f) ImGui::TextColored(ui::col::text_dim, tr("the shadow ray's share: %s"), share_text(s.mis).c_str());
				}
				ImGui::PopID();
			}
			if (v.hit == PathVertex::Hit::Surface) {
				ui::property(tr("Ambient fill"), tr("Light from all around, the sky's, approximated (Raytracer Settings > Environment > "
					"Ambient Fill): what it sends back."));
				value("##ambient", a.ambient, true);
			}

			// From the bounce ray: the light coming back along it.
			ui::property(tr("Bounce ray"), tr("The one direction this sample draws from the surface's lobe: the light found that way "
				"comes back along it, and arrives here."));
			if (v.next == PathVertex::Next::None) {
				ImGui::TextWrapped(tr("none: %s"), no_bounce(v));
			} else if (v.roulette_stop) {
				ImGui::TextWrapped("%s", tr("none: the Russian roulette stopped the path here"));
			} else if (i + 1 >= static_cast<int>(m_Record.vertices.size())) {
				ImGui::TextWrapped("%s", tr("none: the next ray would go past Max Bounces"));
			} else {
				const PathVertex& next = m_Record.vertices[static_cast<size_t>(i + 1)];
				const std::string from = next.hit == PathVertex::Hit::Sky ? std::string(tr("from the sky"))
					: fmt(tr("from vertex %d, %s"), i + 2, entity_name(next.entity).c_str());
				ImGui::TextWrapped("%s, %s", bounce_name(v.next), from.c_str());
				ui::property(tr("Arrives"), tr("The radiance coming back along the bounce ray, as this sample estimates it: what the "
					"rest of the path finds."));
				value("##bounce_in", a.bounce_in, false);
				ui::property(tr("At"), tr("The angle between the bounce ray and the normal: its cosine weighs the light arriving."));
				angle(std::abs(Vector3DotProduct(v.normal, next.ray_direction)));
				ui::property(tr("Sends back"), tr("What that light sends back toward the camera: it, times the bounce weight "
					"(f x cos / pdf, and the roulette's)."));
				value("##bounce", a.bounce, true);
			}
		}

		// All of it, and what reaches the pixel.
		ui::property(tr("In all"), tr("What this point sends back along the ray that reached it: the light arriving here that it "
			"reflects toward the camera, as this sample estimates it (the radiance along that ray)."));
		value("##sent", a.sent_back, false);
		ui::property(tr("To the pixel"), tr("Times the path's weight on arrival: what reaches the pixel from this point on."));
		const Vector3 to_pixel = brought_back(m_Record, i);
		swatch("##pixel", to_pixel, raytracer.exposure);
		ImGui::SameLine();
		ImGui::TextUnformatted(rgb(to_pixel).c_str());
		if (const float sample = luminance(m_Record.radiance); sample > 0.0f)
			ImGui::TextColored(ui::col::text_dim, tr("%.0f%% of the sample's value"), 100.0f * luminance(to_pixel) / sample);
		ui::end_properties();

		// The same point over many samples: what arrives from every direction.
		const bool surface = v.hit == PathVertex::Hit::Surface || v.hit == PathVertex::Hit::Glass;
		if (surface && !(point && i == 0)) {
			if (ui::button(tr(ICON_FA_LOCATION_DOT, "Inspect this point"), ui::Kind::Ghost)) inspect_point({ v.ray_origin, v.ray_direction }, pick_u());
			ui::tooltip(tr("One sample takes one direction. See the paths that leave this point along this ray, many samples: "
				"the light arriving from all around, and the Monte Carlo estimate of what it sends back."));
		}
	}

	void PathInspectorPanel::draw_light_by_bounce(const std::vector<Vector3>& layers, const raytrail::systems::RaytracerSystem& raytracer,
		float bar_width) {
		float total = 0.0f;
		for (const Vector3& l : layers) total += std::max(0.0f, raytrail::raytracing::luminance(l));
		if (total <= 0.0f) {
			ui::dim_text(tr("No light comes back."));
			return;
		}
		const float s = ui::ui_scale();
		const float h = ImGui::GetTextLineHeight();
		const float gap = ImGui::GetStyle().ItemSpacing.x;
		const float label_w = ImGui::CalcTextSize(fmt(tr("Bounce %d"), 10).c_str()).x;
		if (bar_width <= 0.0f)
			bar_width = std::max(40.0f * s, ImGui::GetContentRegionAvail().x - label_w - ImGui::CalcTextSize("100%").x - 3.0f * gap);
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const raytrail::systems::RaytracerSystem::ShownBounces shown_bounces = raytracer.shown_bounces();
		const auto mix = [](const ImVec4& a, const ImVec4& b, float t) {
			return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
		};
		for (size_t k = 0; k < layers.size(); ++k) {
			const int b = static_cast<int>(k);
			const float share = std::max(0.0f, raytrail::raytracing::luminance(layers[k])) / total;
			const float shown = shown_bounces.weight(b); // 1: shown, 0: not, between: fading
			const ImVec4 colour = mix(ui::col::text_faint, ui::col::text, shown);
			const float x0 = ImGui::GetCursorPosX();
			if (b == 0) ImGui::TextColored(colour, "%s", tr("Direct"));
			else ImGui::TextColored(colour, tr("Bounce %d"), b);
			ImGui::SameLine(x0 + label_w + gap);
			const ImVec2 p = ImGui::GetCursorScreenPos();
			dl->AddRectFilled(p, ImVec2(p.x + bar_width, p.y + h), ImGui::GetColorU32(ui::col::field), 2.0f * s);
			if (share > 0.0f)
				dl->AddRectFilled(p, ImVec2(p.x + std::max(1.0f, bar_width * share), p.y + h),
					ImGui::GetColorU32(mix(ui::col::alpha(ui::col::text_dim, 0.45f), ui::col::accent, shown)), 2.0f * s);
			ImGui::Dummy(ImVec2(bar_width, h));
			ImGui::SameLine();
			ImGui::TextColored(colour, "%.0f%%", share * 100.0f);
		}
	}

	void PathInspectorPanel::draw_projected(ImDrawList* dl, const PathProjector& proj, const PathOverlay& o, bool lines) {
		const float scale = ui::ui_scale();
		if (lines) {
			for (const PathOverlay::Line& l : o.lines) {
				Vector2 a, b;
				if (proj.segment(l.a, l.b, a, b)) dl->AddLine(im(a), im(b), imcol(l.colour), l.width * scale);
			}
		}
		for (const PathOverlay::Dot& d : o.dots)
			if (proj.depth(d.p) >= PathProjector::kNear) dl->AddCircleFilled(im(proj.screen(d.p)), d.radius * scale, imcol(d.colour));
		for (const PathOverlay::Label& l : o.labels) {
			if (proj.depth(l.p) < PathProjector::kNear) continue;
			const Vector2 s = proj.screen(l.p);
			dl->AddText(ImVec2(s.x + 8.0f * scale, s.y + 3.0f * scale), imcol(l.colour), tr(l.text)); // clear of a number at the same point
		}
		// The vertices the path has reached, numbered.
		for (const PathOverlay::Marker& m : o.markers) {
			if (proj.depth(m.p) < PathProjector::kNear) continue;
			const ImVec2 p = im(proj.screen(m.p));
			const float r = (m.hot ? 6.0f : 4.5f) * scale;
			if (m.glow > 0) dl->AddCircleFilled(p, r + 5.0f * scale, imcol(with_alpha(path_colours::glow, m.glow)));
			dl->AddCircleFilled(p, r, IM_COL32(20, 20, 24, 230));
			dl->AddCircle(p, r, IM_COL32(255, 255, 255, 255), 0, 1.5f * scale);
			char num[16];
			std::snprintf(num, sizeof(num), "%d", m.number);
			const ImVec2 at(p.x + 7.0f * scale, p.y - 16.0f * scale);
			const ImVec2 ts = ImGui::CalcTextSize(num);
			dl->AddRectFilled(ImVec2(at.x - 2.0f, at.y - 1.0f), ImVec2(at.x + ts.x + 2.0f, at.y + ts.y + 1.0f), IM_COL32(20, 20, 24, 200), 3.0f);
			dl->AddText(at, IM_COL32(255, 255, 255, 255), num);
		}
	}

	void PathInspectorPanel::draw_overlay(ImDrawList* dl, ImVec2 origin, ImVec2 size,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) const {
		if (m_Overlay.empty() || size.x <= 0.0f || size.y <= 0.0f) return;
		const PathProjector proj(camera, cam_transform, { origin.x, origin.y }, { size.x, size.y });
		const float scale = ui::ui_scale();
		dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
		draw_projected(dl, proj, m_Overlay, true);
		// The picked pixel.
		if (m_Overlay.pixel) {
			const ImVec2 px(origin.x + m_Overlay.uv.x * size.x, origin.y + m_Overlay.uv.y * size.y);
			dl->AddRect(ImVec2(px.x - 5.0f * scale, px.y - 5.0f * scale), ImVec2(px.x + 5.0f * scale, px.y + 5.0f * scale),
				IM_COL32(255, 255, 255, 230), 0.0f, 0, 1.5f * scale);
		}
		dl->PopClipRect();
	}

} // namespace editor
