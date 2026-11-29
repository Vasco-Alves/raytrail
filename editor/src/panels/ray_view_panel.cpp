#include "editor/panels/ray_view_panel.hpp"
#include "editor/panels/path_inspector_panel.hpp"
#include "editor/ui/ui.hpp"

#include <raytrail/core/engine.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/systems/raytracer_system.hpp>

#include <rlImGui.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>

namespace editor {

	namespace {

		constexpr float kFov = 45.0f; // the 3D view's vertical field of view, in degrees

		// How far in front of the render camera its image plane is drawn: a
		// quarter of the way to the path's first vertex (shown yet or not), so
		// the pyramid stays a size that fits the scene.
		float plane_distance(const PathOverlay& overlay, const Vector3& eye) {
			const float to_first = overlay.vertices.empty() ? 4.0f : Vector3Distance(eye, overlay.vertices.front());
			return std::clamp(0.25f * to_first, 0.25f, 5.0f);
		}

		// The overlay's lines in 3D, `alpha` of their opacity. Thin ones are
		// lines; thicker ones are thin cones whose radius grows with the depth,
		// so they keep their width on screen as lines over the image do.
		void draw_lines(const PathProjector& proj, const PathOverlay& overlay, float alpha, float height) {
			const float pixel = 2.0f * std::tan(kFov * 0.5f * DEG2RAD) / std::max(1.0f, height); // a pixel's size at depth 1
			const float scale = ui::ui_scale();
			for (const PathOverlay::Line& l : overlay.lines) {
				Vector3 a = l.a, b = l.b;
				if (!proj.clip(a, b)) continue;
				::Color c = l.colour;
				c.a = static_cast<unsigned char>(static_cast<float>(c.a) * alpha);
				if (l.width <= 1.25f) {
					DrawLine3D(a, b, c);
				} else {
					const float k = 0.5f * l.width * scale * pixel;
					DrawCylinderEx(a, b, k * std::max(proj.depth(a), PathProjector::kNear),
						k * std::max(proj.depth(b), PathProjector::kNear), 6, c);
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

	}

	Vector3 RayViewPanel::eye() const {
		const float cp = std::cos(m_Pitch);
		return Vector3Add(m_Target, Vector3Scale({ cp * std::sin(m_Yaw), std::sin(m_Pitch), cp * std::cos(m_Yaw) }, m_Distance));
	}

	void RayViewPanel::observer(raytrail::components::CameraComponent& camera, raytrail::components::TransformComponent& transform) const {
		transform.position = eye();
		camera.target = m_Target;
		camera.up = { 0.0f, 1.0f, 0.0f };
		camera.fov = kFov;
		camera.projection = 0;
	}

	void RayViewPanel::frame(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform) {
		const PathOverlay& overlay = inspector.overlay();
		const Vector3 e = cam_transform.world_position();
		const Vector3 fwd = Vector3Normalize(Vector3Subtract({ camera.target.x, camera.target.y, camera.target.z }, e));
		Vector3 lo = e, hi = e;
		const auto grow = [&](const Vector3& p) {
			lo = Vector3Min(lo, p);
			hi = Vector3Max(hi, p);
		};
		for (const Vector3& v : overlay.vertices) grow(v);
		if (overlay.vertices.empty()) grow(Vector3Add(e, Vector3Scale(fwd, 5.0f)));
		m_Target = Vector3Scale(Vector3Add(lo, hi), 0.5f);
		const float radius = std::max(0.5f, 0.5f * Vector3Distance(lo, hi));
		m_Distance = 0.9f * radius / std::sin(kFov * 0.5f * DEG2RAD);

		// From the side of the render camera, a little above and behind it:
		// where its rays run across the view instead of into it.
		Vector3 right = Vector3CrossProduct(fwd, { 0.0f, 1.0f, 0.0f });
		right = Vector3Length(right) > 1e-4f ? Vector3Normalize(right) : Vector3{ 1.0f, 0.0f, 0.0f };
		const Vector3 dir = Vector3Normalize(Vector3Add(Vector3Add(Vector3Scale(right, 0.85f), { 0.0f, 0.55f, 0.0f }),
			Vector3Scale(fwd, -0.35f)));
		m_Pitch = std::asin(std::clamp(dir.y, -0.99f, 0.99f));
		m_Yaw = std::atan2(dir.x, dir.z);
		m_Framed = true;
		m_FrameRequest = false;
		m_FramedCount = overlay.vertices.size();
		m_FramedFirst = overlay.vertices.empty() ? Vector3{} : overlay.vertices.front();
	}

	void RayViewPanel::render(const PathInspectorPanel& inspector, raytrail::systems::RaytracerSystem& raytracer,
		const raytrail::components::CameraComponent& camera, const raytrail::components::TransformComponent& cam_transform) {
		const int w = static_cast<int>(m_Size.x), h = static_cast<int>(m_Size.y);
		if (w < 4 || h < 4) return;
		if (m_Texture.id == 0 || m_Texture.texture.width != w || m_Texture.texture.height != h) {
			if (m_Texture.id != 0) UnloadRenderTexture(m_Texture);
			m_Texture = LoadRenderTexture(w, h);
		}
		const PathOverlay& overlay = inspector.overlay();
		const bool new_path = !overlay.vertices.empty() && (overlay.vertices.size() != m_FramedCount
			|| !Vector3Equals(overlay.vertices.front(), m_FramedFirst));
		if (m_FrameRequest || !m_Framed || (new_path && !m_UserMoved)) frame(inspector, camera, cam_transform);

		raytrail::components::CameraComponent view;
		raytrail::components::TransformComponent view_t;
		observer(view, view_t);

		// The scene, rasterized with its shadows (the shadow pass binds its own
		// framebuffer, so it goes before the view's).
		raytrail::render::render_shadows(m_Target);
		BeginTextureMode(m_Texture);
		raytrail::render::clear_world(raytrail::Color{ 22, 22, 26, 255 });
		raytrail::render::render_world(&view_t, &view);

		Camera3D cam{};
		cam.position = view_t.position;
		cam.target = view.target;
		cam.up = view.up;
		cam.fovy = kFov;
		cam.projection = CAMERA_PERSPECTIVE;
		const PathProjector proj(view, view_t, { 0.0f, 0.0f }, { static_cast<float>(w), static_cast<float>(h) });
		BeginMode3D(cam);

		// The lights the shadow rays aim at.
		auto& reg = raytrail::get_registry();
		for (auto [e, light, t] : reg.view<raytrail::components::LightComponent, raytrail::components::TransformComponent>()) {
			(void)e;
			DrawSphereWires(t.world_position(), 0.15f, 6, 8, ::Color{ light.color.r, light.color.g, light.color.b, 255 });
		}

		// The paths: faintly through the scene, then fully where nothing is in front.
		if (m_XRay) {
			rlDrawRenderBatchActive();
			rlDisableDepthTest();
			draw_lines(proj, overlay, 0.3f, static_cast<float>(h));
			rlDrawRenderBatchActive();
			rlEnableDepthTest();
		}
		draw_lines(proj, overlay, 1.0f, static_cast<float>(h));

		// The render camera last: its image is see-through.
		if (m_ShowCamera) draw_render_camera(raytracer, camera, cam_transform, overlay);
		EndMode3D();
		EndTextureMode();
	}

	void RayViewPanel::on_imgui_render(const PathInspectorPanel& inspector, const raytrail::components::CameraComponent& camera,
		const raytrail::components::TransformComponent& cam_transform, bool& open) {
		const float s = ui::ui_scale();
		const ImGuiViewport* vp = ImGui::GetMainViewport();
		ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.42f, vp->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.1f), ImGuiCond_FirstUseEver);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool visible = ImGui::Begin("3D View", &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleVar();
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

		// The mouse: drag to orbit, right- or middle-drag to pan, the wheel to zoom.
		ImGui::SetCursorScreenPos(p0);
		ImGui::SetNextItemAllowOverlap(); // the toolbar's buttons sit over it
		ImGui::InvisibleButton("##view", avail,
			ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
		const ImGuiIO& io = ImGui::GetIO();
		if (ImGui::IsItemActive()) {
			if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) m_UserMoved = true;
			if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
				m_Yaw -= io.MouseDelta.x * 0.006f;
				m_Pitch = std::clamp(m_Pitch + io.MouseDelta.y * 0.006f, -1.5f, 1.5f);
			} else if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
				const float pixel = 2.0f * m_Distance * std::tan(kFov * 0.5f * DEG2RAD) / avail.y;
				const Vector3 f = Vector3Normalize(Vector3Subtract(m_Target, eye()));
				const Vector3 r = Vector3Normalize(Vector3CrossProduct(f, { 0.0f, 1.0f, 0.0f }));
				const Vector3 u = Vector3CrossProduct(r, f);
				m_Target = Vector3Add(m_Target, Vector3Add(Vector3Scale(r, -io.MouseDelta.x * pixel), Vector3Scale(u, io.MouseDelta.y * pixel)));
			}
		}
		if (ImGui::IsItemHovered() && io.MouseWheel != 0.0f) {
			m_Distance = std::clamp(m_Distance * std::pow(0.88f, io.MouseWheel), 0.2f, 500.0f);
			m_UserMoved = true;
		}

		// The numbered vertices, dots and labels over the image.
		raytrail::components::CameraComponent view;
		raytrail::components::TransformComponent view_t;
		observer(view, view_t);
		const PathProjector proj(view, view_t, { p0.x, p0.y }, { avail.x, avail.y });
		ImDrawList* dl = ImGui::GetWindowDrawList();
		dl->PushClipRect(p0, p1, true);
		const PathOverlay& overlay = inspector.overlay();
		PathInspectorPanel::draw_projected(dl, proj, overlay, false);
		if (m_ShowCamera) {
			const Vector3 e = cam_transform.world_position();
			if (proj.depth(e) >= PathProjector::kNear) {
				const Vector2 at = proj.screen(e);
				dl->AddText(ImVec2(at.x + 6.0f * s, at.y + 2.0f * s), ImGui::GetColorU32(ui::col::text), "camera");
			}
		}
		if (overlay.empty()) {
			const char* hint = "Pick a pixel or a point in the Path Inspector to see its paths here.";
			const ImVec2 ts = ImGui::CalcTextSize(hint);
			dl->AddText(ImVec2(p0.x + (avail.x - ts.x) * 0.5f, p0.y + avail.y * 0.5f), ImGui::GetColorU32(ui::col::text_dim), hint);
		}
		const char* help = "Drag: orbit   Right-drag: pan   Wheel: zoom";
		const ImVec2 help_size = ImGui::CalcTextSize(help);
		const ImVec2 help_at(p0.x + 8.0f * s, p1.y - help_size.y - 8.0f * s);
		dl->AddRectFilled(ImVec2(help_at.x - 4.0f * s, help_at.y - 2.0f * s), ImVec2(help_at.x + help_size.x + 4.0f * s, help_at.y + help_size.y + 2.0f * s),
			ImGui::GetColorU32(ui::col::alpha(ui::col::chrome, 0.75f)), 3.0f * s);
		dl->AddText(help_at, ImGui::GetColorU32(ui::col::text_dim), help);
		dl->PopClipRect();

		// The toolbar, over the image's corner.
		const float b = ImGui::GetFrameHeight();
		const float gap = 2.0f * s;
		const ImVec2 t0(p0.x + 6.0f * s, p0.y + 6.0f * s);
		dl->AddRectFilled(ImVec2(t0.x - 3.0f * s, t0.y - 3.0f * s), ImVec2(t0.x + 3.0f * b + 2.0f * gap + 3.0f * s, t0.y + b + 3.0f * s),
			ImGui::GetColorU32(ui::col::alpha(ui::col::chrome, 0.8f)), 4.0f * s);
		ImGui::SetCursorScreenPos(t0);
		if (ui::icon_button(ICON_FA_EXPAND, false, b)) {
			m_FrameRequest = true;
			m_UserMoved = false;
		}
		ui::tooltip("Frame the paths and the render camera (and follow new paths again)");
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_GHOST, m_XRay, b)) m_XRay = !m_XRay;
		ui::tooltip("X-ray: the paths faintly through the scene, where it hides them");
		ImGui::SameLine(0.0f, gap);
		if (ui::icon_button(ICON_FA_CAMERA, m_ShowCamera, b)) m_ShowCamera = !m_ShowCamera;
		ui::tooltip("The render camera: its eye, its pyramid and its image");

		ImGui::End();
	}

	void RayViewPanel::shutdown() {
		if (m_Texture.id != 0) UnloadRenderTexture(m_Texture);
		m_Texture = RenderTexture2D{};
	}

} // namespace editor
