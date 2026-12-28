#include "editor/panels/trail_view_panel.hpp"
#include "editor/panels/path_inspector_panel.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <raytrail/core/engine.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/input/input.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/systems/camera_system.hpp>
#include <raytrail/systems/raytracer_system.hpp>

#include <rlImGui.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {

	namespace {

		constexpr float kFov = 45.0f; // the Trail View's vertical field of view, in degrees
		constexpr const char* kFontPath = "assets/fonts/Roboto-Regular.ttf";
		// The scene's exposure here, as a part of the image's: it is the paths'
		// backdrop, and at the image's own, a white floor in the light hides the
		// camera's ray and its image's frame, which are white too.
		constexpr float kSceneExposure = 0.3f;
		// The view's own light, at its camera, where the scene's is weaker
		// (render_world's view_light): the light of what glows, a room's only
		// light at times, doesn't reach the real-time views, and without this
		// the room and what is in it would be black.
		constexpr float kViewLight = 0.2f;

		// How far in front of the render camera its image plane is drawn: a
		// quarter of the way to the path's first vertex (shown yet or not), so
		// the pyramid stays a size that fits the scene.
		float plane_distance(const PathOverlay& overlay, const Vector3& eye) {
			const float to_first = overlay.vertices.empty() ? 4.0f : Vector3Distance(eye, overlay.vertices.front());
			return std::clamp(0.25f * to_first, 0.25f, 5.0f);
		}

		// The overlay's lines in 3D, `alpha` of their opacity, `width_scale`
		// times their width. Thin ones are lines; thicker ones are thin cones
		// whose radius grows with the depth, so they keep their width on screen
		// as lines over the image do.
		void draw_lines(const PathProjector& proj, const PathOverlay& overlay, float alpha, float height, float width_scale) {
			const float pixel = 2.0f * std::tan(kFov * 0.5f * DEG2RAD) / std::max(1.0f, height); // a pixel's size at depth 1
			for (const PathOverlay::Line& l : overlay.lines) {
				Vector3 a = l.a, b = l.b;
				if (!proj.clip(a, b)) continue;
				::Color c = l.colour;
				c.a = static_cast<unsigned char>(static_cast<float>(c.a) * alpha);
				const float width = l.width * width_scale;
				// A glow writes no depth, or it would hide the ray drawn inside it.
				if (l.halo) {
					rlDrawRenderBatchActive();
					rlDisableDepthMask();
				}
				if (width <= 1.25f) {
					DrawLine3D(a, b, c);
				} else {
					const float k = 0.5f * width * pixel;
					DrawCylinderEx(a, b, k * std::max(proj.depth(a), PathProjector::kNear),
						k * std::max(proj.depth(b), PathProjector::kNear), 6, c);
				}
				if (l.halo) {
					rlDrawRenderBatchActive();
					rlEnableDepthMask();
				}
			}
		}

		// The render camera: its eye, the pyramid out to the image plane, its
		// image on the plane (see-through) and the picked pixel on it.
		void draw_render_camera(raytrail::systems::RaytracerSystem& raytracer, const raytrail::components::CameraComponent& camera,
			const raytrail::components::TransformComponent& cam_transform, const PathOverlay& overlay) {
			const int iw = raytracer.get_width(), ih = raytracer.get_height();
			if (iw < 1 || ih < 1) return;
			const float w = static_cast<float>(iw), h = static_cast<float>(ih);
			const PathProjector rp(camera, cam_transform, { 0.0f, 0.0f }, { w, h });
			const float d = plane_distance(overlay, rp.eye);
			const Vector3 tl = rp.plane_point({ 0.0f, 0.0f }, d), tr = rp.plane_point({ w, 0.0f }, d);
			const Vector3 br = rp.plane_point({ w, h }, d), bl = rp.plane_point({ 0.0f, h }, d);

			const ::Color edge = { 235, 235, 245, 220 };
			DrawSphere(rp.eye, 0.035f * d, edge);
			for (const Vector3& corner : { tl, tr, br, bl }) DrawLine3D(rp.eye, corner, edge);
			DrawLine3D(tl, tr, edge);
			DrawLine3D(tr, br, edge);
			DrawLine3D(br, bl, edge);
			DrawLine3D(bl, tl, edge);

			// The path-traced image on the plane, a little see-through. Its
			// first row is the top of the image.
			if (const Texture2D* image = raytracer.get_texture(); image && image->id != 0) {
				rlDrawRenderBatchActive();
				rlDisableBackfaceCulling();
				rlSetTexture(image->id);
				rlBegin(RL_QUADS);
				rlColor4ub(255, 255, 255, 215);
				rlTexCoord2f(0.0f, 0.0f); rlVertex3f(tl.x, tl.y, tl.z);
				rlTexCoord2f(0.0f, 1.0f); rlVertex3f(bl.x, bl.y, bl.z);
				rlTexCoord2f(1.0f, 1.0f); rlVertex3f(br.x, br.y, br.z);
				rlTexCoord2f(1.0f, 0.0f); rlVertex3f(tr.x, tr.y, tr.z);
				rlEnd();
				rlSetTexture(0);
				rlDrawRenderBatchActive();
				rlEnableBackfaceCulling();
			}

			// The picked pixel, just in front of the image, and a frame around it
			// (a pixel alone is hard to see from afar).
			if (overlay.pixel) {
				const float x = std::min(std::floor(overlay.uv.x * w), w - 1.0f), y = std::min(std::floor(overlay.uv.y * h), h - 1.0f);
				const float front = d * 0.997f;
				const auto square = [&](float x0, float y0, float x1, float y1, ::Color c) {
					const Vector3 a = rp.plane_point({ x0, y0 }, front), b = rp.plane_point({ x1, y0 }, front);
					const Vector3 e = rp.plane_point({ x1, y1 }, front), f = rp.plane_point({ x0, y1 }, front);
					DrawLine3D(a, b, c);
					DrawLine3D(b, e, c);
					DrawLine3D(e, f, c);
					DrawLine3D(f, a, c);
				};
				const float r = std::max(3.0f, 0.012f * w);
				square(x, y, x + 1.0f, y + 1.0f, { 255, 255, 255, 255 });
				square(x + 0.5f - r, y + 0.5f - r, x + 0.5f + r, y + 0.5f + r, { 255, 255, 255, 200 });
			}
		}

		// `text` in lines no wider than `width`, broken where three spaces part
		// the things it lists.
		std::string in_lines(const std::string& text, float width) {
			static constexpr const char* kBetween = "   ";
			std::string lines, line;
			for (size_t at = 0; at < text.size();) {
				const size_t end = std::min(text.find(kBetween, at), text.size());
				const std::string part = text.substr(at, end - at);
				const std::string longer = line.empty() ? part : line + kBetween + part;
				if (line.empty() || ImGui::CalcTextSize(longer.c_str()).x <= width) {
					line = longer;
				} else {
					lines += line + "\n";
					line = part;
				}
				at = end + 3;
			}
			return lines + line;
		}

		// The overlay's 2D parts drawn into an exported frame (the window draws
		// them with ImGui over its image): dots, labels and the numbered vertices,
		// `s` times their size on screen.
		void draw_overlay_2d(const PathProjector& proj, const PathOverlay& o, const Font& font, float s, const Vector3* camera_eye) {
			const float text = 15.0f * s;
			for (const PathOverlay::Dot& d : o.dots)
				if (proj.depth(d.p) >= PathProjector::kNear) DrawCircleV(proj.screen(d.p), d.radius * s, d.colour);
			for (const PathOverlay::Label& l : o.labels) {
				if (proj.depth(l.p) < PathProjector::kNear) continue;
				const Vector2 at = proj.screen(l.p);
				DrawTextEx(font, tr(l.text), { at.x + 8.0f * s, at.y + 3.0f * s }, text, 0.0f, l.colour); // clear of a number at the same point
			}
			for (const PathOverlay::Marker& m : o.markers) {
				if (proj.depth(m.p) < PathProjector::kNear) continue;
				const Vector2 p = proj.screen(m.p);
				const float r = (m.hot ? 6.0f : 4.5f) * s;
				if (m.glow > 0) DrawCircleV(p, r + 5.0f * s, with_alpha(path_colours::glow, m.glow));
				DrawCircleV(p, r, { 20, 20, 24, 230 });
				DrawRing(p, r - 0.75f * s, r + 0.75f * s, 0.0f, 360.0f, 24, { 255, 255, 255, 255 });
				char num[16];
				std::snprintf(num, sizeof(num), "%d", m.number);
				const Vector2 size = MeasureTextEx(font, num, text, 0.0f);
				const Vector2 at = { p.x + 7.0f * s, p.y - 16.0f * s };
				DrawRectangleRounded({ at.x - 2.0f * s, at.y - 1.0f * s, size.x + 4.0f * s, size.y + 2.0f * s }, 0.3f, 4, { 20, 20, 24, 200 });
				DrawTextEx(font, num, at, text, 0.0f, { 255, 255, 255, 255 });
			}
			if (camera_eye && proj.depth(*camera_eye) >= PathProjector::kNear) {
				const Vector2 at = proj.screen(*camera_eye);
				DrawTextEx(font, tr("camera"), { at.x + 6.0f * s, at.y + 2.0f * s }, text, 0.0f, { 228, 228, 234, 255 });
			}
		}

	}

	void TrailViewPanel::observer(raytrail::components::CameraComponent& camera, raytrail::components::TransformComponent& transform) const {
		transform.position = m_Orbit.eye();
		camera.target = m_Orbit.target;
		camera.up = { 0.0f, 1.0f, 0.0f };
		camera.fov = kFov;
		camera.projection = 0;
	}

	void TrailViewPanel::set_orbit(const OrbitCamera& orbit) {
		m_Orbit = orbit;
		// Driven by the animation from now on: no framing it on the next pick.
		m_Framed = true;
		m_UserMoved = true;
	}

	// The keys and the ray take turns: one moves the camera at a time.
	void TrailViewPanel::set_on_keys(bool on) {
		m_OnKeys = on;
		if (on) m_Follow = false;
	}

	void TrailViewPanel::set_following(bool on) {
		m_Follow = on;
		if (on) m_OnKeys = false;
	}

	void TrailViewPanel::take_camera() {
		m_UserMoved = true;
		m_Follow = false;
		m_OnKeys = false;
	}

	void TrailViewPanel::request_frame() {
		m_FrameRequest = true;
		m_UserMoved = false;
		m_Follow = false;
		m_OnKeys = false;
	}

	// The Scene View's own fly camera (raytrail::camera) moves a stand-in for
	// this one: at its eye, looking at its target. Flying, the eye moves and
	// the target goes with it, as far in front as it was; orbiting, the eye
	// goes round the target, which stays.
	void TrailViewPanel::fly(const raytrail::components::CameraComponent& like, bool orbit, float dt) {
		using raytrail::input::axis_value;
		const bool turns = axis_value("LookX") != 0.0f || axis_value("LookY") != 0.0f;
		const bool moves = !orbit && (axis_value("MoveX") != 0.0f || axis_value("MoveY") != 0.0f || axis_value("MoveZ") != 0.0f);
		if (!turns && !moves) return; // held still, it stays on its keys or the ray it follows

		raytrail::components::CameraComponent cam = like;
		raytrail::components::TransformComponent t;
		t.position = m_Orbit.eye();
		t.rotation = fly_rotation(m_Orbit);
		if (orbit) raytrail::camera::orbit_editor_camera(t, cam, m_Orbit.target, dt);
		else raytrail::camera::update_editor_camera(t, cam, dt);
		const OrbitCamera flown = orbit_from_fly(t.position, t.rotation, m_Orbit.distance);

		take_camera();
		m_Orbit.yaw = flown.yaw;
		m_Orbit.pitch = flown.pitch;
		if (!orbit) m_Orbit.target = flown.target;
	}

	void TrailViewPanel::frame(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, float aspect) {
		const PathOverlay& overlay = inspector.overlay();
		const Vector3 e = cam_transform.world_position();
		const Vector3 fwd = Vector3Normalize(Vector3Subtract({ camera.target.x, camera.target.y, camera.target.z }, e));

		// From the side of the render camera, a little above and behind it:
		// where its rays run across the view instead of into it.
		Vector3 right = Vector3CrossProduct(fwd, { 0.0f, 1.0f, 0.0f });
		right = Vector3Length(right) > 1e-4f ? Vector3Normalize(right) : Vector3{ 1.0f, 0.0f, 0.0f };
		const Vector3 dir = Vector3Normalize(Vector3Add(Vector3Add(Vector3Scale(right, 0.85f), { 0.0f, 0.55f, 0.0f }),
			Vector3Scale(fwd, -0.35f)));
		m_Orbit = framing_orbit(framed_points(e, fwd, overlay.vertices, overlay.lights), std::atan2(dir.x, dir.z),
			std::asin(std::clamp(dir.y, -0.99f, 0.99f)), kFov, aspect);
		m_Framed = true;
		m_FrameRequest = false;
		m_FramedPick = overlay.pick;
		m_FramedAspect = aspect;
	}

	void TrailViewPanel::update_camera(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, float aspect, float dt) {
		const PathOverlay& overlay = inspector.overlay();
		const bool stale = overlay.pick != m_FramedPick || std::abs(aspect - m_FramedAspect) > 0.01f * m_FramedAspect;
		if (m_FrameRequest || !m_Framed || (stale && !m_UserMoved && !m_Follow))
			frame(inspector, camera, cam_transform, aspect);
		// Following: onto the ray the playback is on, eased so cuts between
		// rays turn into moves; or, while a BVH walk plays, onto the box it is
		// in (from where the camera looks: a zoom in as the boxes shrink). A
		// view narrower than it is high sees it from as much further back.
		const float back = std::max(1.0f, 1.0f / aspect);
		if (m_Follow && overlay.boxed) {
			OrbitCamera want = m_Orbit;
			want.target = overlay.box_centre;
			want.distance = std::clamp(back * 1.2f * overlay.box_radius / std::sin(kFov * 0.5f * DEG2RAD), 0.3f, 500.0f);
			m_Orbit = blend_orbit(m_Orbit, want, 1.0f - std::exp(-3.0f * std::max(0.0f, dt)));
		} else if (m_Follow && overlay.focused) {
			OrbitCamera want = follow_camera(overlay.focus_from, overlay.focus_to);
			want.distance *= back;
			m_Orbit = blend_orbit(m_Orbit, want, 1.0f - std::exp(-3.0f * std::max(0.0f, dt)));
		}
	}

	void TrailViewPanel::draw(RenderTexture2D& target, int w, int h, float line_scale, bool overlay_2d, const PathInspectorPanel& inspector,
		raytrail::systems::RaytracerSystem& raytracer, const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform) {
		const PathOverlay& overlay = inspector.overlay();
		raytrail::components::CameraComponent view;
		raytrail::components::TransformComponent view_t;
		observer(view, view_t);

		// The scene, rasterized with its shadows (the shadow pass binds its own
		// framebuffer, so it goes before the view's).
		raytrail::render::render_shadows(m_Orbit.target);
		BeginTextureMode(target);
		raytrail::render::clear_world(raytrail::Color{ 22, 22, 26, 255 });
		raytrail::render::render_world(&view_t, &view, raytracer.exposure * kSceneExposure, kViewLight);

		Camera3D cam{};
		cam.position = view_t.position;
		cam.target = view.target;
		cam.up = view.up;
		cam.fovy = kFov;
		cam.projection = CAMERA_PERSPECTIVE;
		const PathProjector proj(view, view_t, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
		BeginMode3D(cam);

		// The lights the shadow rays aim at (not those switched off).
		auto& reg = raytrail::get_registry();
		for (auto [e, light, t] : reg.view<raytrail::components::LightComponent, raytrail::components::TransformComponent>()) {
			(void)e;
			if (!light.enabled) continue;
			DrawSphereWires(t.world_position(), 0.15f, 6, 8, ::Color{ light.color.r, light.color.g, light.color.b, 255 });
		}

		// The paths: faintly through the scene, then fully where nothing is in front.
		if (m_XRay) {
			rlDrawRenderBatchActive();
			rlDisableDepthTest();
			draw_lines(proj, overlay, 0.3f, static_cast<float>(h), line_scale);
			rlDrawRenderBatchActive();
			rlEnableDepthTest();
		}
		draw_lines(proj, overlay, 1.0f, static_cast<float>(h), line_scale);

		// The render camera last: its image is see-through.
		if (m_ShowCamera) draw_render_camera(raytracer, camera, cam_transform, overlay);
		EndMode3D();

		if (overlay_2d) {
			if (!m_FontLoaded) {
				// ASCII and Latin-1 (accents, ñ, ¿, ¡): the labels in every language the editor has.
				int codepoints[224];
				for (int i = 0; i < 224; ++i) codepoints[i] = 32 + i;
				m_Font = FileExists(kFontPath) ? LoadFontEx(kFontPath, 48, codepoints, 224) : GetFontDefault();
				m_FontLoaded = true;
			}
			const Vector3 eye = cam_transform.world_position();
			draw_overlay_2d(proj, overlay, m_Font, line_scale, m_ShowCamera ? &eye : nullptr);
		}
		raytrail::render::make_opaque(w, h);
		EndTextureMode();
	}

	void TrailViewPanel::render(const PathInspectorPanel& inspector, raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		const int w = static_cast<int>(m_Size.x), h = static_cast<int>(m_Size.y);
		if (w < 4 || h < 4) return;
		if (m_Texture.id == 0 || m_Texture.texture.width != w || m_Texture.texture.height != h) {
			if (m_Texture.id != 0) UnloadRenderTexture(m_Texture);
			m_Texture = LoadRenderTexture(w, h);
		}
		update_camera(inspector, camera, cam_transform, static_cast<float>(w) / static_cast<float>(h), GetFrameTime());
		draw(m_Texture, w, h, ui::ui_scale(), false, inspector, raytracer, camera, cam_transform);
	}

	bool TrailViewPanel::export_frame(const PathInspectorPanel& inspector, raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform,
		int width, int height, float dt, const std::string& path) {
		const int w = std::max(4, width), h = std::max(4, height);
		if (m_ExportTexture.id == 0 || m_ExportTexture.texture.width != w || m_ExportTexture.texture.height != h) {
			if (m_ExportTexture.id != 0) UnloadRenderTexture(m_ExportTexture);
			m_ExportTexture = LoadRenderTexture(w, h);
		}
		update_camera(inspector, camera, cam_transform, static_cast<float>(w) / static_cast<float>(h), dt);
		// Lines and labels keep the size they have in a 720-line window.
		draw(m_ExportTexture, w, h, static_cast<float>(h) / 720.0f, true, inspector, raytracer, camera, cam_transform);

		Image image = LoadImageFromTexture(m_ExportTexture.texture);
		ImageFlipVertical(&image); // render textures are stored upside down
		const bool ok = ExportImage(image, path.c_str());
		UnloadImage(image);
		return ok;
	}

	void TrailViewPanel::on_imgui_render(PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, bool has_keys, bool& open) {
		const float s = ui::ui_scale();
		const ImGuiViewport* vp = ImGui::GetMainViewport();
		ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.42f, vp->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.1f), ImGuiCond_FirstUseEver);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool visible = ImGui::Begin(window_title("Trail View"), &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleVar();
		// For the editor: the right button pressed over the window flies this
		// camera, and F frames it when it's under the mouse or selected.
		m_Hovered = visible && ImGui::IsWindowHovered();
		m_Focused = visible && ImGui::IsWindowFocused();
		if (!visible) {
			m_Size = { 0.0f, 0.0f }; // nothing to render while hidden
			ImGui::End();
			return;
		}

		const ImVec2 p0 = ImGui::GetCursorScreenPos();
		const ImVec2 avail = ImGui::GetContentRegionAvail();
		m_Size = { std::floor(avail.x), std::floor(avail.y) };
		if (avail.x < 4.0f || avail.y < 4.0f) {
			ImGui::End();
			return;
		}
		const ImVec2 p1(p0.x + avail.x, p0.y + avail.y);

		// Last frame's image, at this frame's size (render textures are upside down).
		if (m_Texture.id != 0) {
			rlImGuiImageRect(&m_Texture.texture, static_cast<int>(avail.x), static_cast<int>(avail.y),
				Rectangle{ 0.0f, 0.0f, static_cast<float>(m_Texture.texture.width), -static_cast<float>(m_Texture.texture.height) });
		}

		// The mouse: drag to orbit, middle-drag to pan, the wheel to zoom (the
		// right button flies it, as in the Scene View: the editor sees to that,
		// with ImGui blind to the mouse meanwhile). Moving the camera by hand
		// takes it: off the ray it followed and off its keys, while the
		// animation plays on. A click that doesn't drag selects the ray under
		// it (below, once the view's projection is known).
		ImGui::SetCursorScreenPos(p0);
		ImGui::SetNextItemAllowOverlap(); // the toolbar's buttons sit over it
		ImGui::InvisibleButton("##view", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
		const ImGuiIO& io = ImGui::GetIO();
		const bool view_hovered = ImGui::IsItemHovered(), view_active = ImGui::IsItemActive();
		const bool clicked = ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)
			&& io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < io.MouseDragThreshold * io.MouseDragThreshold;
		// Past the drag threshold, so that a click leaves the camera where it is.
		const bool orbiting = view_active && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
		const bool panning = view_active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle);
		if ((orbiting || panning) && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
			take_camera();
			if (orbiting) {
				m_Orbit.yaw -= io.MouseDelta.x * 0.006f;
				m_Orbit.pitch = std::clamp(m_Orbit.pitch + io.MouseDelta.y * 0.006f, -OrbitCamera::kMaxPitch, OrbitCamera::kMaxPitch);
			} else {
				const float pixel = 2.0f * m_Orbit.distance * std::tan(kFov * 0.5f * DEG2RAD) / avail.y;
				const Vector3 f = Vector3Normalize(Vector3Subtract(m_Orbit.target, m_Orbit.eye()));
				const Vector3 r = Vector3Normalize(Vector3CrossProduct(f, { 0.0f, 1.0f, 0.0f }));
				const Vector3 u = Vector3CrossProduct(r, f);
				m_Orbit.target = Vector3Add(m_Orbit.target, Vector3Add(Vector3Scale(r, -io.MouseDelta.x * pixel), Vector3Scale(u, io.MouseDelta.y * pixel)));
			}
		}
		if (ImGui::IsItemHovered() && io.MouseWheel != 0.0f) {
			m_Orbit.distance = std::clamp(m_Orbit.distance * std::pow(0.88f, io.MouseWheel), 0.2f, 500.0f);
			take_camera();
		}

		// The numbered vertices, dots and labels over the image.
		raytrail::components::CameraComponent view;
		raytrail::components::TransformComponent view_t;
		observer(view, view_t);
		const PathProjector proj(view, view_t, { p0.x, p0.y }, { avail.x, avail.y });
		// The rays under the mouse: hovering one lights it up, a click selects it.
		if (clicked) inspector.select_ray(proj, { io.MousePos.x, io.MousePos.y });
		else if (view_hovered && !view_active) inspector.hover_ray(proj, { io.MousePos.x, io.MousePos.y });
		ImDrawList* dl = ImGui::GetWindowDrawList();
		dl->PushClipRect(p0, p1, true);
		const PathOverlay& overlay = inspector.overlay();
		PathInspectorPanel::draw_projected(dl, proj, overlay, false);
		if (m_ShowCamera) {
			const Vector3 e = cam_transform.world_position();
			if (proj.depth(e) >= PathProjector::kNear) {
				const Vector2 at = proj.screen(e);
				dl->AddText(ImVec2(at.x + 6.0f * s, at.y + 2.0f * s), ImGui::GetColorU32(ui::col::text), tr("camera"));
			}
		}
		if (overlay.empty()) {
			const char* hint = tr("Pick a pixel or a point in the Path Inspector to see its paths here.");
			const float wrap = std::max(1.0f, avail.x - 32.0f * s);
			const ImVec2 ts = ImGui::CalcTextSize(hint, nullptr, false, wrap);
			dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p0.x + (avail.x - ts.x) * 0.5f, p0.y + (avail.y - ts.y) * 0.5f),
				ImGui::GetColorU32(ui::col::text_dim), hint, nullptr, wrap);
		}
		const bool keyed = has_keys && m_OnKeys;
		// The help, in as many lines as a narrow panel makes of it.
		const float help_width = std::max(1.0f, avail.x - 16.0f * s);
		const std::string help = in_lines(keyed ? tr("On its keys (the timeline's Trail View track): move it to take the camera")
			: m_Follow ? tr("Following the ray the playback is on: move it to take the camera back")
			: tr("Drag: orbit   Right button + WASD, Q/E: fly   Middle-drag: pan   Wheel: zoom"), help_width);
		const ImVec2 help_size = ImGui::CalcTextSize(help.c_str(), nullptr, false, help_width);
		const ImVec2 help_at(p0.x + 8.0f * s, p1.y - help_size.y - 8.0f * s);
		dl->AddRectFilled(ImVec2(help_at.x - 4.0f * s, help_at.y - 2.0f * s), ImVec2(help_at.x + help_size.x + 4.0f * s, help_at.y + help_size.y + 2.0f * s),
			ImGui::GetColorU32(ui::col::alpha(ui::col::chrome, 0.75f)), 3.0f * s);
		dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), help_at, ImGui::GetColorU32(ui::col::text_dim), help.c_str(), nullptr, help_width);
		dl->PopClipRect();

		// The toolbar, over the image's corner: who moves the camera (Frame,
		// Follow, its keys), then what the view shows.
		const float b = ImGui::GetFrameHeight();
		const float gap = 2.0f * s;
		const ImVec2 t0(p0.x + 6.0f * s, p0.y + 6.0f * s);
		dl->AddRectFilled(ImVec2(t0.x - 3.0f * s, t0.y - 3.0f * s), ImVec2(t0.x + 5.0f * b + 4.0f * gap + 3.0f * s, t0.y + b + 3.0f * s),
			ImGui::GetColorU32(ui::col::alpha(ui::col::chrome, 0.8f)), 4.0f * s);
		ImGui::SetCursorScreenPos(t0);
		if (ui::icon_button(ICON_FA_EXPAND, false, b)) request_frame();
		ui::tooltip(tr("Frame the paths and the render camera, and frame new picks again (F)"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_LOCATION_ARROW, m_Follow, b)) set_following(!m_Follow);
		ui::tooltip(m_Follow ? tr("Stop following the ray")
			: tr("Follow the ray: while a path plays back, the camera goes along with the ray on screen, bounce after bounce; "
			"while a BVH walk plays, it closes in on the box the walk is in"));
		ImGui::SameLine(0.0f, gap);
		ImGui::BeginDisabled(!has_keys);
		if (ui::icon_button(ICON_FA_KEY, keyed, b)) set_on_keys(!m_OnKeys);
		ImGui::EndDisabled();
		ui::tooltip(!has_keys ? tr("Its keys: key the Trail View track on the timeline to move this camera with the animation")
			: keyed ? tr("On its keys: the timeline's Trail View track moves the camera (moving it by hand takes it off them)")
			: tr("Put the camera back on its keys (the timeline's Trail View track)"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_GHOST, m_XRay, b)) m_XRay = !m_XRay;
		ui::tooltip(tr("X-ray: the paths faintly through the scene, where it hides them"));
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_CAMERA, m_ShowCamera, b)) m_ShowCamera = !m_ShowCamera;
		ui::tooltip(tr("The render camera: its eye, its pyramid and its image"));

		ImGui::End();
	}

	void TrailViewPanel::shutdown() {
		if (m_Texture.id != 0) UnloadRenderTexture(m_Texture);
		if (m_ExportTexture.id != 0) UnloadRenderTexture(m_ExportTexture);
		m_Texture = RenderTexture2D{};
		m_ExportTexture = RenderTexture2D{};
		if (m_FontLoaded && m_Font.texture.id != GetFontDefault().texture.id) UnloadFont(m_Font);
		m_FontLoaded = false;
	}

} // namespace editor
