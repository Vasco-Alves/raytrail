#include "editor/panels/path_inspector_panel.hpp"
#include "editor/ui/ui.hpp"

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

namespace editor {

	namespace {

		using raytrail::raytracing::PathRecord;
		using raytrail::raytracing::PathVertex;
		using raytrail::raytracing::ShadowSample;

		// Colours of the rays, by how each one was made.
		constexpr ImU32 kCameraRay = IM_COL32(242, 242, 242, 255);
		constexpr ImU32 kDiffuseRay = IM_COL32(255, 156, 64, 255);
		constexpr ImU32 kSpecularRay = IM_COL32(80, 210, 255, 255);
		constexpr ImU32 kGlassRay = IM_COL32(110, 240, 140, 255);
		constexpr ImU32 kShadowLit = IM_COL32(255, 226, 80, 170);
		constexpr ImU32 kShadowBlocked = IM_COL32(240, 80, 80, 170);
		constexpr ImU32 kShadowGlass = IM_COL32(255, 170, 60, 170);
		constexpr ImU32 kNormal = IM_COL32(200, 170, 255, 230);

		// How far to draw rays that leave the scene (to the sky, toward the sun).
		constexpr float kOpenRayLength = 200.0f;

		ImVec2 im(Vector2 v) { return { v.x, v.y }; }

		ImU32 with_alpha(ImU32 c, int alpha) {
			return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(std::clamp(alpha, 0, 255)) << IM_COL32_A_SHIFT);
		}

		ImU32 ray_colour(PathVertex::Next how) {
			switch (how) {
			case PathVertex::Next::Diffuse: return kDiffuseRay;
			case PathVertex::Next::Specular:
			case PathVertex::Next::Mirror: return kSpecularRay;
			case PathVertex::Next::Reflect:
			case PathVertex::Next::Refract: return kGlassRay;
			default: return kCameraRay;
			}
		}

		// The colour of the ray that reached vertex i of a path.
		ImU32 arriving_colour(const PathRecord& r, size_t i) {
			return i == 0 ? kCameraRay : ray_colour(r.vertices[i - 1].next);
		}

		ImU32 shadow_colour(const ShadowSample& s) {
			const float v = std::max({ s.visibility.x, s.visibility.y, s.visibility.z });
			if (v <= 0.0f) return kShadowBlocked;
			if (v < 0.999f) return kShadowGlass;
			return kShadowLit;
		}

		// Where the ray that reached a vertex ends: on the surface, or far along
		// it when it left the scene.
		Vector3 ray_end(const PathVertex& v) {
			return v.hit == PathVertex::Hit::Sky
				? Vector3Add(v.ray_origin, Vector3Scale(v.ray_direction, kOpenRayLength)) : v.position;
		}

		// Draws `reveal` of a ray (0..1: less while it grows in during a
		// playback), from `from` to `to`; `open` for a ray that leaves the
		// scene, drawn to `to` far along it.
		void draw_ray(ImDrawList* dl, const PathProjector& proj, const Vector3& from, const Vector3& to, bool open,
			float reveal, ImU32 colour, float thickness) {
			if (reveal <= 0.0f) return;
			Vector3 end = to;
			if (reveal < 1.0f) {
				const float e = reveal * reveal * (3.0f - 2.0f * reveal); // eased in and out
				if (open) {
					// Grown evenly on screen toward its vanishing point: z e / (1 - e)
					// along it, z being how far in front of the eye it starts.
					const Vector3 d = Vector3Subtract(to, from);
					const float length = Vector3Length(d);
					if (length <= 0.0f) return;
					const float z = std::max(1.0f, proj.depth(from));
					end = Vector3Add(from, Vector3Scale(d, std::min(1.0f, z * e / std::max(1e-3f, 1.0f - e) / length)));
				} else {
					end = Vector3Lerp(from, to, e);
				}
			}
			Vector2 a, b;
			if (proj.segment(from, end, a, b)) dl->AddLine(im(a), im(b), colour, thickness);
		}

		std::string entity_name(uint32_t id) {
			auto& reg = raytrail::get_registry();
			if (id != 0 && reg.is_alive(id)) {
				if (const auto* tag = reg.try_get_component<raytrail::components::TagComponent>(id)) {
					if (!tag->name.empty()) return tag->name;
				}
			}
			return "Entity #" + std::to_string(id);
		}

		std::string rgb(const Vector3& c) {
			char buf[64];
			std::snprintf(buf, sizeof(buf), "%.3f  %.3f  %.3f", c.x, c.y, c.z);
			return buf;
		}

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

		const char* light_name(ShadowSample::Light light) {
			switch (light) {
			case ShadowSample::Light::Point: return "Point light";
			case ShadowSample::Light::Directional: return "Directional light";
			default: return "Emitter";
			}
		}

		// How a bounce left its vertex, for the playback's captions.
		const char* bounce_name(PathVertex::Next how) {
			switch (how) {
			case PathVertex::Next::Diffuse: return "diffuse";
			case PathVertex::Next::Specular: return "specular";
			case PathVertex::Next::Mirror: return "mirror";
			case PathVertex::Next::Reflect: return "off the glass";
			case PathVertex::Next::Refract: return "through the glass";
			default: return "";
			}
		}

		// Why a vertex that sent no bounce on is where its path stops.
		const char* no_bounce(const PathVertex& v) {
			if (v.below_surface) return "the bounce direction drawn pointed into the surface";
			return "GI is off, and no mirror reflection leaves this surface";
		}

		// The Scene View has the keyboard focus: a click in the view gives it,
		// such as the one that picks a pixel.
		bool view_focused() {
			const ImGuiWindow* view = ImGui::FindWindowByName("Scene View");
			const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
			return view && focused && focused->RootWindow == view->RootWindow;
		}

		// Why the path stops after its last vertex.
		std::string ending(const PathRecord& r) {
			const PathVertex& v = r.vertices.back();
			if (v.hit == PathVertex::Hit::Sky) return "The path ends here: it left the scene.";
			if (v.hit == PathVertex::Hit::Emitter) return "The path ends here, on a light.";
			if (v.roulette_stop) return "The path ends here: the Russian roulette stopped it.";
			if (v.next != PathVertex::Next::None) return "The path ends here: one more bounce would go past Max Bounces.";
			return std::string("The path ends here: ") + no_bounce(v) + ".";
		}

		// How a surface draws its bounces: its lobes and the chance of each,
		// as trace_ray picks them under the current settings.
		std::string lobe_text(const PathVertex& v, const raytrail::systems::RaytracerSystem& rt) {
			if (v.hit == PathVertex::Hit::Glass) return "reflection or refraction, one or the other by Fresnel's odds";
			if (v.hit != PathVertex::Hit::Surface) return "none: the path ends there";
			if (!rt.enable_indirect)
				return rt.enable_reflections ? "the mirror direction only (GI off)" : "no bounce (GI and reflections off)";
			const raytrail::raytracing::Shading s = raytrail::raytracing::make_shading(
				v.normal, Vector3Negate(v.ray_direction), v.base_color, v.roughness, v.metallic);
			const float p_spec = rt.enable_reflections ? s.p_spec : 0.0f;
			char buf[128];
			if (p_spec <= 0.0f) std::snprintf(buf, sizeof(buf), "diffuse only, by the cosine");
			else if (p_spec >= 1.0f) std::snprintf(buf, sizeof(buf), "specular only: GGX, alpha %.3f", s.alpha);
			else std::snprintf(buf, sizeof(buf), "diffuse %.0f%%, specular %.0f%% (GGX, alpha %.3f)",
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
				ImGui::SetTooltip("After %d sample%s: %.4f (luminance)\nThe band: the final mean, give or take one standard error,\n"
					"which shrinks as 1 / sqrt(samples).", k + 1, k == 0 ? "" : "s", stats.running[k]);
			}
		}

	}

	void PathInspectorPanel::pick(float u, float v) {
		u = std::clamp(u, 0.0f, 1.0f);
		v = std::clamp(v, 0.0f, 1.0f);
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
		}
		m_Hovered = -1;
	}

	void PathInspectorPanel::inspect_point(const raytrail::raytracing::Ray& ray) {
		m_PointRay = ray;
		m_HasPoint = true;
		m_PointPending = false;
		m_Mode = Mode::Point;
		++m_PointId;
		m_Hovered = -1;
	}

	void PathInspectorPanel::clear() {
		m_HasPick = false;
		m_HasPoint = false;
		m_PointPending = false;
		m_Mode = Mode::Pixel;
		m_Picking = Pick::None;
		m_Record = PathRecord{};
		m_Samples.clear();
		m_Stats = SampleStats{};
		m_Steps.clear();
		m_RayStep.clear();
		m_Key = TraceKey{};
		m_Hovered = -1;
		const float speed = m_Playback.speed;
		m_Playback = PathPlayback{};
		m_Playback.speed = speed;
		m_Played = false;
	}

	void PathInspectorPanel::update_paths(raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		const int w = raytracer.get_width(), h = raytracer.get_height();

		// A point clicked in the view: the camera's ray through it, kept fixed
		// in the world from now on.
		if (m_PointPending && w > 0 && h > 0) {
			const PathProjector proj(camera, cam_transform, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
			inspect_point({ proj.eye, proj.direction({ m_PendingU * static_cast<float>(w), m_PendingV * static_cast<float>(h) }) });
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
		const auto trace = [&](int k) {
			return m_Mode == Mode::Pixel ? raytracer.inspect_pixel(camera, cam_transform, key.x, key.y, w, h, k)
				: raytracer.inspect_ray(m_PointRay, k);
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
		m_RayStep.assign(m_Record.vertices.size(), 0);
		for (int s = 0; s < static_cast<int>(m_Steps.size()); ++s)
			if (m_Steps[s].kind == PathStep::Kind::Ray) m_RayStep[m_Steps[s].vertex] = s;
		// Playing on, another pixel, point or sample plays from its start.
		if (new_path && m_Playback.playing()) m_Playback.restart();
	}

	void PathInspectorPanel::on_imgui_render(raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		// Before the window: the viewport draws the paths even while this tab is hidden.
		update_paths(raytracer, camera, cam_transform);
		const int steps = static_cast<int>(m_Steps.size());
		m_Playback.update(ImGui::GetIO().DeltaTime, steps);
		const bool point = m_Mode == Mode::Point;

		// Open as a tab next to the Raytracer Settings the first time.
		if (ImGuiWindow* settings = ImGui::FindWindowByName("Raytracer Settings"); settings && settings->DockId)
			ImGui::SetNextWindowDockID(settings->DockId, ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Path Inspector")) {
			ImGui::End();
			return;
		}

		// Pick a pixel or a point: the next click in the view does.
		const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
		const bool picking_pixel = m_Picking == Pick::Pixel, picking_point = m_Picking == Pick::Point;
		if (ui::button(picking_pixel ? ICON_FA_CROSSHAIRS "  Click a pixel" : ICON_FA_CROSSHAIRS "  Pick a pixel",
			picking_pixel ? ui::Kind::Primary : ui::Kind::Secondary, ImVec2(std::max(1.0f, half), 0.0f)))
			m_Picking = picking_pixel ? Pick::None : Pick::Pixel;
		ui::tooltip(picking_pixel ? "Clicks in the view trace a pixel. Click here to go back to click-to-focus."
			: "Clicks in the view will trace a pixel's paths, each sample through its own spot of the pixel.");
		ImGui::SameLine();
		if (ui::button(picking_point ? ICON_FA_LOCATION_DOT "  Click a point" : ICON_FA_LOCATION_DOT "  Pick a point",
			picking_point ? ui::Kind::Primary : ui::Kind::Secondary, ImVec2(-FLT_MIN, 0.0f)))
			m_Picking = picking_point ? Pick::None : Pick::Point;
		ui::tooltip(picking_point ? "Clicks in the view pick the point under the mouse. Click here to go back to click-to-focus."
			: "Clicks in the view will pick a point of the world: the paths that leave it show the shape of its lobe, "
			"and their mean is the light it sends back, estimated by Monte Carlo.");

		if (m_Record.empty()) {
			ui::empty_state(ICON_FA_ROUTE, "No path yet",
				"Pick a pixel to see how the path tracer made it: every ray, what each surface did, the lights it "
				"checked and what each step added. Or pick a point to see the paths that leave it.");
			ImGui::End();
			return;
		}
		if (point && m_Record.vertices[0].hit == PathVertex::Hit::Sky) {
			ui::empty_state(ICON_FA_LOCATION_DOT, "No surface there",
				"The ray through that spot leaves the scene. Pick a point on a surface.");
			ImGui::End();
			return;
		}

		// The playback's keys, while this panel or the view has the focus (not
		// while flying the camera, nor typing).
		if ((ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || view_focused())
			&& !ImGui::GetIO().WantTextInput && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
			if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { m_Playback.prev(steps); m_Played = true; }
			if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { m_Playback.next(steps); m_Played = true; }
			if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) { m_Playback.toggle(steps); m_Played = true; }
			if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) { m_Playback.first(steps); m_Played = true; }
			if (ImGui::IsKeyPressed(ImGuiKey_End, false)) { m_Playback.last(); m_Played = false; }
		}

		ImGui::Spacing();
		ImGui::AlignTextToFramePadding();
		if (point) ImGui::Text("Point on %s", entity_name(m_Record.vertices[0].entity).c_str());
		else ImGui::Text("Pixel %d, %d", m_Record.x, m_Record.y);
		ImGui::SameLine();
		ui::dim_text("sample");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetFrameHeight() * 4.0f);
		if (ImGui::InputInt("##sample", &m_Sample)) m_Sample = std::max(0, m_Sample);
		ui::tooltip(point ? "Each sample leaves the point in its own random direction; step through them."
			: "Each sample of a pixel takes its own random path; step through them.");

		if (ui::begin_properties("##path_summary")) {
			ui::property("Sample value", "What this path brings back: the sum of what each vertex adds.");
			swatch("##value", m_Record.clamped, raytracer.exposure);
			ImGui::SameLine();
			ImGui::TextUnformatted(rgb(m_Record.radiance).c_str());
			if (m_Record.clamped.x != m_Record.radiance.x || m_Record.clamped.y != m_Record.radiance.y
				|| m_Record.clamped.z != m_Record.radiance.z) {
				ui::property("After the clamp", "Firefly clamp (Raytracer Settings): a sample brighter than this is scaled down.");
				ImGui::TextUnformatted(rgb(m_Record.clamped).c_str());
			}
			ui::property("Vertices");
			ImGui::Text("%d", static_cast<int>(m_Record.vertices.size()));
			ui::end_properties();
		}

		ImGui::Spacing();
		if (ui::section_header("##StepByStep", ICON_FA_LIST_OL, "Step by Step")) {
			draw_playback();
			ImGui::Spacing();
		}
		if (ui::section_header("##Samples", ICON_FA_LAYER_GROUP, "Samples")) {
			draw_samples(raytracer);
			ImGui::Spacing();
		}
		if (ui::section_header("##Vertices", ICON_FA_ROUTE, "Vertices")) {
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
			ImGui::TextColored(ui::col::text_dim, "Rays: white the first (from the camera, or to the point), orange diffuse, "
				"blue specular, green through glass; shadow rays yellow when they reach the light, red when blocked. "
				"Faint: the other samples' paths. At a point, a dot on each sample's first bounce, all as far from it, "
				"draws its lobe, and the violet line is the surface's normal.");
			ImGui::PopTextWrapPos();
		}
		ImGui::End();
	}

	void PathInspectorPanel::draw_playback() {
		const int steps = static_cast<int>(m_Steps.size());
		const float b = ImGui::GetFrameHeight();
		const float gap = 2.0f * ui::ui_scale();
		const bool point = m_Mode == Mode::Point;

		if (ui::icon_button(ICON_FA_BACKWARD_FAST, false, b)) { m_Playback.first(steps); m_Played = true; }
		ui::tooltip(point ? "First step: the ray to the point" : "First step: the camera ray", "Home");
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_BACKWARD_STEP, false, b)) { m_Playback.prev(steps); m_Played = true; }
		ui::tooltip("One step back", "Left");
		ImGui::SameLine(0.0f, gap);
		const bool playing = m_Playback.playing();
		if (ui::icon_button(playing ? ICON_FA_PAUSE : ICON_FA_PLAY, playing, b)) { m_Playback.toggle(steps); m_Played = true; }
		ui::tooltip(playing ? "Pause" : point ? "Play the path: the ray to the point, then each bounce and its shadow rays"
			: "Play the path: the camera ray, then each bounce and its shadow rays", "Space");
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_FORWARD_STEP, false, b)) { m_Playback.next(steps); m_Played = true; }
		ui::tooltip("One step on", "Right");
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_FORWARD_FAST, false, b)) { m_Playback.last(); m_Played = false; }
		ui::tooltip("The whole path", "End");

		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		const bool overview = m_Playback.at_end(steps) && !m_Played;
		if (overview) ImGui::TextColored(ui::col::text_dim, "%d step%s", steps, steps == 1 ? "" : "s");
		else ImGui::Text("Step %d of %d", std::max(1, m_Playback.current(steps) + 1), steps);

		ImGui::SameLine();
		if (ImGui::GetContentRegionAvail().x < 60.0f * ui::ui_scale()) ImGui::NewLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::SliderFloat("##speed", &m_Playback.speed, 0.25f, 4.0f, "%.2gx", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		ui::tooltip("Playback speed, in steps per second.");

		// What the step on screen does, or what there is to play.
		std::string caption;
		if (overview) {
			int shadows = 0;
			for (const PathVertex& v : m_Record.vertices) shadows += static_cast<int>(v.shadows.size());
			const int rays = static_cast<int>(m_Record.vertices.size());
			char buf[320];
			std::snprintf(buf, sizeof(buf), "%d ray%s and %d shadow ray%s. Play the path, or step through it, to see the "
				"tracer take them in order: %s, then each bounce and the shadow rays it sends to the lights.",
				rays, rays == 1 ? "" : "s", shadows, shadows == 1 ? "" : "s", point ? "the ray to the point" : "the camera ray");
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
			if (st.vertex == 0) std::snprintf(ray, sizeof(ray), "%s", m_Mode == Mode::Point ? "The ray to the point" : "Camera ray");
			else std::snprintf(ray, sizeof(ray), "Bounce %d, %s", st.vertex, bounce_name(m_Record.vertices[st.vertex - 1].next));
			switch (v.hit) {
			case PathVertex::Hit::Sky:
				if (st.vertex == 0) std::snprintf(buf, sizeof(buf), "%s: it hits nothing, so the pixel shows the sky.", ray);
				else std::snprintf(buf, sizeof(buf), "%s: it leaves the scene, and the sky adds its light.", ray);
				break;
			case PathVertex::Hit::Emitter:
				if (v.counted) std::snprintf(buf, sizeof(buf), "%s: lands on the light %s, which adds its glow.", ray, name.c_str());
				else std::snprintf(buf, sizeof(buf), "%s: lands on the light %s, already counted: the vertex before "
					"took its light by sampling it.", ray, name.c_str());
				break;
			case PathVertex::Hit::Glass:
				std::snprintf(buf, sizeof(buf), "%s: lands on %s (glass), %.2f away.", ray, name.c_str(), v.distance);
				break;
			default:
				std::snprintf(buf, sizeof(buf), "%s: lands on %s, %.2f away.", ray, name.c_str(), v.distance);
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
			add(reach, "1 reaches its light", "reach their lights");
			add(glass, "1 gets through glass", "get through glass");
			add(blocked, "1 is blocked", "are blocked");
			const int n = static_cast<int>(v.shadows.size());
			std::snprintf(buf, sizeof(buf), "At %s the tracer samples the lights with %d shadow ray%s: %s.",
				name.c_str(), n, n == 1 ? "" : "s", parts.c_str());
		}
		std::string caption = buf;
		if (step + 1 == static_cast<int>(m_Steps.size())) caption += " " + ending(m_Record);
		return caption;
	}

	void PathInspectorPanel::draw_samples(const raytrail::systems::RaytracerSystem& raytracer) {
		const bool point = m_Mode == Mode::Point;
		if (ui::begin_properties("##samples")) {
			ui::property("Show", point
				? "Draws the paths of the point's first samples, faint: each leaves the point in a direction drawn from "
				"its lobe, and a dot on each, all as far from the point, draws the lobe's shape. While a path plays "
				"back, they follow it one bounce at a time."
				: "Draws the paths of the pixel's first samples over the image, faint, to show how they spread: where "
				"the camera rays land inside the pixel, and how each surface scatters the bounces. While a path plays "
				"back, they follow it one bounce at a time.");
			ImGui::Checkbox("##show_samples", &m_ShowSamples);
			ImGui::SameLine();
			ImGui::BeginDisabled(!m_ShowSamples);
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::SliderInt("##sample_count", &m_SampleCount, 4, 128, "%d paths", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
			ImGui::EndDisabled();
			ui::tooltip(point ? "How many samples to take at the point." : "How many of the pixel's samples to draw: its "
				"first ones, as a fresh accumulation takes them.");

			if (m_ShowSamples && !m_Samples.empty()) {
				char label[32];
				std::snprintf(label, sizeof(label), "Mean of %d", static_cast<int>(m_Samples.size()));
				ui::property(label, point
					? "The Monte Carlo estimate of the light the point sends back along its ray: the average of what its "
					"samples bring back (after the firefly clamp)."
					: "The average of these samples, after the firefly clamp. The image is the average of each pixel's "
					"samples, so the pixel converges to this as it accumulates.");
				swatch("##mean", m_Stats.mean, raytracer.exposure);
				ImGui::SameLine();
				ImGui::TextUnformatted(rgb(m_Stats.mean).c_str());

				ui::property("Error", "How far the mean may still be off, in luminance: one sample strays about sigma from "
					"it, so the mean of N strays about sigma / sqrt(N), its standard error. Four times the samples halve it.");
				ImGui::Text("\xC2\xB1 %.4f", m_Stats.std_error);
				ImGui::SameLine();
				ImGui::TextColored(ui::col::text_dim, " one sample \xC2\xB1 %.4f", m_Stats.sigma);

				if (point) {
					ui::property("Direct", "The light the point's own light samples add (next event estimation), plus the "
						"ambient fill. Only the soft shadows' random spots on the lights make it vary.");
					swatch("##direct", m_Direct, raytracer.exposure);
					ImGui::SameLine();
					ImGui::TextUnformatted(rgb(m_Direct).c_str());
					ui::property("Indirect", "The light the bounces bring back from the rest of the scene: where the noise "
						"comes from, since each sample bounces somewhere else.");
					swatch("##indirect", m_Indirect, raytracer.exposure);
					ImGui::SameLine();
					ImGui::TextUnformatted(rgb(m_Indirect).c_str());
					ui::property("Lobe", "How the surface draws its bounce directions under the current settings: the "
						"diffuse lobe by the cosine, the specular one through GGX's visible normals, each about as often "
						"as it reflects light.");
					ImGui::TextWrapped("%s", lobe_text(m_Record.vertices[0], raytracer).c_str());
				}
			}
			ui::end_properties();
		}
		if (m_ShowSamples && m_Stats.running.size() > 1) {
			ui::dim_text("The mean, sample after sample");
			draw_convergence(m_Stats);
		}
	}

	void PathInspectorPanel::draw_vertex(const PathVertex& v, int index, bool last, const ImVec4& title_colour) {
		std::string title;
		switch (v.hit) {
		case PathVertex::Hit::Sky: title = "Sky"; break;
		case PathVertex::Hit::Emitter: title = "Emitter: " + entity_name(v.entity); break;
		case PathVertex::Hit::Glass: title = "Glass: " + entity_name(v.entity); break;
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
				ui::property("Surface");
				swatch("##base", v.base_color, 1.0f);
				ImGui::SameLine();
				ImGui::Text("rough %.2f  metal %.2f%s", v.roughness, v.metallic, v.transmission > 0.0f ? "  glass" : "");
				ui::property("Distance", "How far the ray travelled to get here.");
				ImGui::Text("%.3f", v.distance);
			}
			ui::property("Path weight", "What the path carries here: the product of the weights of the bounces before.");
			ImGui::TextUnformatted(rgb(v.throughput).c_str());

			switch (v.hit) {
			case PathVertex::Hit::Sky:
				ui::property("Sky light", "The sky's radiance in the ray's direction.");
				break;
			case PathVertex::Hit::Emitter:
				ui::property("Emitted", v.counted ? "The emitter's radiance, seen directly or in a reflection."
					: "Not counted: the vertex before already took this emitter's light by sampling it.");
				break;
			case PathVertex::Hit::Glass:
				ui::property("Light here", "Glass adds no light of its own: it only passes the path on.");
				break;
			default:
				ui::property("Light here", "Direct light from the lights it sampled, plus the ambient fill.");
				break;
			}
			ImGui::TextUnformatted(v.hit == PathVertex::Hit::Emitter && !v.counted ? "already counted" : rgb(v.emitted).c_str());
			ui::property("Adds to pixel", "Path weight x light here.");
			ImGui::TextUnformatted(rgb(added).c_str());

			// How the path went on, or why it stopped.
			ui::property("Then");
			char then[160] = "";
			switch (v.next) {
			case PathVertex::Next::Diffuse:
				std::snprintf(then, sizeof(then), "diffuse bounce (chance %.0f%%), pdf %.3f", (1.0f - v.p_spec) * 100.0f, v.pdf);
				break;
			case PathVertex::Next::Specular:
				std::snprintf(then, sizeof(then), "specular bounce, GGX (chance %.0f%%), pdf %.3f", v.p_spec * 100.0f, v.pdf);
				break;
			case PathVertex::Next::Mirror: std::snprintf(then, sizeof(then), "mirror reflection (GI off)"); break;
			case PathVertex::Next::Reflect: std::snprintf(then, sizeof(then), "reflection off the glass"); break;
			case PathVertex::Next::Refract: std::snprintf(then, sizeof(then), "refraction into the glass"); break;
			default:
				if (v.hit == PathVertex::Hit::Sky) std::snprintf(then, sizeof(then), "the path left the scene");
				else if (v.hit == PathVertex::Hit::Emitter) std::snprintf(then, sizeof(then), "the path ends on the light");
				else std::snprintf(then, sizeof(then), "no bounce: %s", no_bounce(v));
				break;
			}
			ImGui::TextWrapped("%s", then);
			if (v.next != PathVertex::Next::None) {
				ui::property("Bounce weight", "f x cos / pdf: how much of the light found further along this surface passes on.");
				ImGui::TextUnformatted(rgb(v.weight).c_str());
				if (v.roulette_stop) {
					ui::property("Roulette", "Russian roulette: a path that carries little light is stopped at random, "
						"and the survivors are weighted up so the average stays right.");
					ImGui::TextUnformatted("stopped the path here");
				} else if (v.survival < 1.0f) {
					ui::property("Roulette", "Russian roulette: the chance the path survived, and its weight was divided by it.");
					ImGui::Text("survived (chance %.0f%%)", v.survival * 100.0f);
				} else if (last) {
					ui::property("Max Bounces", "The next ray would have gone past Max Bounces (Raytracer Settings).");
					ImGui::TextUnformatted("the path stops here");
				}
			}
			ui::end_properties();
		}

		if (!v.shadows.empty()) {
			ui::dim_text("Lights sampled (shadow rays)");
			if (ui::begin_properties("##lights")) {
				for (size_t k = 0; k < v.shadows.size(); ++k) {
					const ShadowSample& s = v.shadows[k];
					char name[64];
					std::snprintf(name, sizeof(name), "%s %d", light_name(s.light), s.index + 1);
					ui::property(name);
					const float vis = std::max({ s.visibility.x, s.visibility.y, s.visibility.z });
					if (vis <= 0.0f) ImGui::TextColored(ui::col::danger, "blocked");
					else ImGui::Text("%s  +%s", vis < 0.999f ? "through glass" : "reaches it", rgb(s.radiance).c_str());
				}
				ui::end_properties();
			}
		}

		// Any surface of a path can be looked at as a point: the light it sends
		// back along the ray that reached it, sample by sample.
		const bool surface = v.hit == PathVertex::Hit::Surface || v.hit == PathVertex::Hit::Glass;
		if (surface && !(m_Mode == Mode::Point && index == 0)) {
			if (ui::button(ICON_FA_LOCATION_DOT "  Inspect this point", ui::Kind::Ghost))
				inspect_point({ v.ray_origin, v.ray_direction });
			ui::tooltip("See the paths that leave this point along this ray: the shape of its lobe, and the Monte Carlo "
				"estimate of the light it sends back that way.");
		}
		ImGui::TreePop();
		if (header_hovered) m_Hovered = index;
	}

	float PathInspectorPanel::depth_reveal(int vertex) const {
		const int steps = static_cast<int>(m_Steps.size());
		if (m_Playback.at_end(steps)) return 1.0f;
		if (vertex < static_cast<int>(m_RayStep.size())) return m_Playback.reveal(m_RayStep[vertex], steps);
		return 0.0f; // deeper than the path playing: shown at its end
	}

	void PathInspectorPanel::draw_overlay(ImDrawList* dl, ImVec2 origin, ImVec2 size,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) const {
		if (m_Record.empty() || size.x <= 0.0f || size.y <= 0.0f) return;
		const bool point = m_Mode == Mode::Point;
		if (point && m_Record.vertices[0].hit == PathVertex::Hit::Sky) return;
		const PathProjector proj(camera, cam_transform, { origin.x, origin.y }, { size.x, size.y });
		const float scale = ui::ui_scale();
		dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);

		const int steps = static_cast<int>(m_Steps.size());
		const bool playing_back = !m_Playback.at_end(steps);
		const int current = m_Playback.current(steps);
		// The vertex the playback is on, drawn bold like one hovered in the list.
		const int on_vertex = playing_back && current >= 0 ? m_Steps[current].vertex : -1;

		// The first samples, faint and thin, under the path, as deep as the
		// playback has gone: one bounce of every sample at a time. A point's
		// samples share their first ray, drawn with the path.
		if (m_ShowSamples && !m_Samples.empty()) {
			const int alpha = std::clamp(static_cast<int>(600.0f / std::sqrt(static_cast<float>(m_Samples.size()))), 40, 150);
			for (const PathRecord& r : m_Samples) {
				for (size_t i = point ? 1 : 0; i < r.vertices.size(); ++i) {
					const float reveal = depth_reveal(static_cast<int>(i));
					if (reveal <= 0.0f) break;
					const PathVertex& v = r.vertices[i];
					const bool open = v.hit == PathVertex::Hit::Sky;
					draw_ray(dl, proj, v.ray_origin, ray_end(v), open, reveal, with_alpha(arriving_colour(r, i), alpha), 1.0f * scale);
					if (!open && reveal >= 1.0f && proj.depth(v.position) >= PathProjector::kNear)
						dl->AddCircleFilled(im(proj.screen(v.position)), 1.75f * scale, with_alpha(IM_COL32(255, 255, 255, 255), alpha));
				}
			}
		}

		if (point) {
			// The point's normal, and its lobe: a dot on each sample's first
			// bounce, all as far from the point (a share of its distance from
			// the eye, so it keeps its size on screen as the camera moves).
			const PathVertex& p = m_Record.vertices[0];
			const float reach = 0.15f * std::max(1e-3f, Vector3Distance(proj.eye, p.position));
			Vector2 a, b;
			if (proj.segment(p.position, Vector3Add(p.position, Vector3Scale(p.normal, reach * 0.7f)), a, b)) {
				dl->AddLine(im(a), im(b), kNormal, 1.5f * scale);
				dl->AddText(ImVec2(b.x + 4.0f * scale, b.y - 8.0f * scale), kNormal, "n");
			}
			if (m_ShowSamples && depth_reveal(1) >= 1.0f) {
				for (const PathRecord& r : m_Samples) {
					if (r.vertices.size() < 2) continue;
					const Vector3 q = Vector3Add(p.position, Vector3Scale(r.vertices[1].ray_direction, reach));
					if (proj.depth(q) < PathProjector::kNear) continue;
					dl->AddCircleFilled(im(proj.screen(q)), 2.25f * scale, with_alpha(ray_colour(r.vertices[0].next), 210));
				}
			}
		} else {
			// The picked pixel.
			const ImVec2 px(origin.x + m_U * size.x, origin.y + m_V * size.y);
			dl->AddRect(ImVec2(px.x - 5.0f * scale, px.y - 5.0f * scale), ImVec2(px.x + 5.0f * scale, px.y + 5.0f * scale),
				IM_COL32(255, 255, 255, 230), 0.0f, 0, 1.5f * scale);
		}

		// Shadow rays first, so the path is drawn over them. Each step shows
		// less than the one before, so the first one hidden ends the walk.
		for (int s = 0; s < steps; ++s) {
			const float reveal = m_Playback.reveal(s, steps);
			if (reveal <= 0.0f) break;
			if (m_Steps[s].kind != PathStep::Kind::Shadows) continue;
			const int i = m_Steps[s].vertex;
			const bool hot = i == m_Hovered || i == on_vertex;
			for (const ShadowSample& sh : m_Record.vertices[i].shadows) {
				const bool open = !(sh.length < 1e30f);
				const Vector3 end = Vector3Add(sh.origin, Vector3Scale(sh.direction, open ? kOpenRayLength : sh.length));
				draw_ray(dl, proj, sh.origin, end, open, reveal, shadow_colour(sh), (hot ? 2.5f : 1.25f) * scale);
			}
		}

		// The rays of the path: the first (from the camera, or to the point),
		// then each bounce.
		for (int s = 0; s < steps; ++s) {
			const float reveal = m_Playback.reveal(s, steps);
			if (reveal <= 0.0f) break;
			if (m_Steps[s].kind != PathStep::Kind::Ray) continue;
			const int i = m_Steps[s].vertex;
			const PathVertex& v = m_Record.vertices[i];
			const bool hot = i == m_Hovered || i == on_vertex;
			draw_ray(dl, proj, v.ray_origin, ray_end(v), v.hit == PathVertex::Hit::Sky, reveal,
				arriving_colour(m_Record, static_cast<size_t>(i)), (hot ? 4.0f : 2.0f) * scale);
		}

		// The vertices the path has reached, numbered.
		for (size_t i = 0; i < m_Record.vertices.size(); ++i) {
			if (m_Playback.reveal(m_RayStep[i], steps) < 1.0f) break;
			const PathVertex& v = m_Record.vertices[i];
			if (v.hit == PathVertex::Hit::Sky || proj.depth(v.position) < PathProjector::kNear) continue;
			const ImVec2 p = im(proj.screen(v.position));
			const bool hot = static_cast<int>(i) == m_Hovered || static_cast<int>(i) == on_vertex;
			dl->AddCircleFilled(p, (hot ? 6.0f : 4.5f) * scale, IM_COL32(20, 20, 24, 230));
			dl->AddCircle(p, (hot ? 6.0f : 4.5f) * scale, IM_COL32(255, 255, 255, 255), 0, 1.5f * scale);
			char num[16];
			std::snprintf(num, sizeof(num), "%d", static_cast<int>(i) + 1);
			const ImVec2 at(p.x + 7.0f * scale, p.y - 16.0f * scale);
			const ImVec2 ts = ImGui::CalcTextSize(num);
			dl->AddRectFilled(ImVec2(at.x - 2.0f, at.y - 1.0f), ImVec2(at.x + ts.x + 2.0f, at.y + ts.y + 1.0f), IM_COL32(20, 20, 24, 200), 3.0f);
			dl->AddText(at, IM_COL32(255, 255, 255, 255), num);
		}
		dl->PopClipRect();
	}

} // namespace editor
