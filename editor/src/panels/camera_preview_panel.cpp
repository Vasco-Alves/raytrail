#include "editor/panels/camera_preview_panel.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <raytrail/core/engine.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/scene/environment.hpp>

#include <rlImGui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace editor {

	namespace {

		using raytrail::components::CameraComponent;
		using raytrail::components::TransformComponent;

		bool is_camera(raytrail::Entity e) {
			return e.is_valid() && e.has_component<CameraComponent>() && e.has_component<TransformComponent>();
		}

		// The camera Play looks through: the first active one, as the editor's Play
		// view and the game runtime pick it.
		raytrail::Entity play_camera() {
			auto& reg = raytrail::get_registry();
			for (auto [e, cam] : reg.view<CameraComponent>()) {
				if (cam.active && reg.try_get_component<TransformComponent>(e)) return reg.get_entity(e);
			}
			return {};
		}

		bool scene_has_camera() {
			for (auto [e, cam] : raytrail::get_registry().view<CameraComponent>()) {
				(void)e;
				(void)cam;
				return true;
			}
			return false;
		}

		std::string name_of(raytrail::Entity e) {
			if (auto* tag = e.try_get_component<raytrail::components::TagComponent>()) return tag->name;
			return tr("Camera");
		}

	}

	raytrail::Entity CameraPreviewPanel::shown(raytrail::Entity selected) {
		if (is_camera(m_Pinned)) return m_Pinned;
		m_Pinned = {}; // a pinned camera that is gone
		if (is_camera(selected)) return selected;
		// Docked, or held by the mouse, the window stays: it shows what Play would.
		if (m_Docked || m_Held) return play_camera();
		return {};
	}

	void CameraPreviewPanel::render(raytrail::Entity selected, int aspect_w, int aspect_h, float exposure) {
		raytrail::Entity camera = shown(selected);
		if (!camera.is_valid() || m_Size.x < 4.0f || m_Size.y < 4.0f) return;

		// The game's aspect ratio, as large as the window allows.
		const float aspect = static_cast<float>(std::max(1, aspect_w)) / static_cast<float>(std::max(1, aspect_h));
		int w = static_cast<int>(m_Size.x);
		int h = static_cast<int>(std::floor(m_Size.x / aspect));
		if (h > static_cast<int>(m_Size.y)) {
			h = static_cast<int>(m_Size.y);
			w = static_cast<int>(std::floor(m_Size.y * aspect));
		}
		if (w < 4 || h < 4) return;
		if (m_Texture.id == 0 || m_Texture.texture.width != w || m_Texture.texture.height != h) {
			if (m_Texture.id != 0) UnloadRenderTexture(m_Texture);
			m_Texture = LoadRenderTexture(w, h);
		}

		// As the game's raster view draws it (game/src/main.cpp): the shadow pass
		// first, since it binds its own framebuffer, then the sky and the world.
		const TransformComponent& t = camera.get_component<TransformComponent>();
		const CameraComponent& cam = camera.get_component<CameraComponent>();
		raytrail::render::render_shadows({ t.position.x, t.position.y, t.position.z });
		BeginTextureMode(m_Texture);
		raytrail::render::clear_world(raytrail::Color{ 30, 30, 30, 255 });
		raytrail::render::draw_sky(raytrail::scene::environment(raytrail::get_registry()), t, cam, exposure);
		raytrail::render::render_world(&t, &cam, exposure);
		raytrail::render::make_opaque(w, h);
		EndTextureMode();
	}

	void CameraPreviewPanel::on_imgui_render(raytrail::Entity selected, bool& open) {
		raytrail::Entity camera = shown(selected);
		// Floating, the window shows while there is a camera to show.
		if (!camera.is_valid() && !m_Docked && !m_Held) {
			m_Size = { 0.0f, 0.0f };
			return;
		}

		const float s = ui::ui_scale();
		const ImGuiViewport* vp = ImGui::GetMainViewport();
		// The first time, a 16:9 window in the Scene View's lower right corner.
		const float first_w = vp->WorkSize.x * 0.22f;
		ImGui::SetNextWindowSize(ImVec2(first_w, first_w * 9.0f / 16.0f + 2.0f * ImGui::GetFrameHeightWithSpacing()), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.82f, vp->WorkPos.y + vp->WorkSize.y * 0.72f),
			ImGuiCond_FirstUseEver, ImVec2(1.0f, 1.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool visible = ImGui::Begin(window_title("Camera Preview"), &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleVar();
		m_Docked = ImGui::IsWindowDocked();
		m_Held = visible && ImGui::IsWindowFocused() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
		if (!visible) {
			m_Size = { 0.0f, 0.0f };
			ImGui::End();
			return;
		}
		if (!camera.is_valid()) {
			if (!scene_has_camera())
				ui::empty_state(ICON_FA_VIDEO, tr("No camera"), tr("Add a Camera component to an entity to see what it sees."));
			else
				ui::empty_state(ICON_FA_VIDEO, tr("No active camera"), tr("Play has none to look through. Select a camera to see what it sees."));
			m_Size = { 0.0f, 0.0f };
			ImGui::End();
			return;
		}

		// The header: the pin, the camera, and whether Play looks through it.
		const float pad = 6.0f * s;
		ImGui::SetCursorPos(ImVec2(pad, ImGui::GetCursorPosY() + pad)); // below the title bar or tab
		const bool pinned = m_Pinned.is_valid();
		if (ui::icon_button(ICON_FA_THUMBTACK, pinned, ImGui::GetFrameHeight())) m_Pinned = pinned ? raytrail::Entity{} : camera;
		ui::tooltip(pinned ? tr("Unpin: show the selected camera") : tr("Pin: keep showing this camera, whatever is selected"));
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::Text(ICON_FA_VIDEO "  %s", name_of(camera).c_str());
		ImGui::SameLine(0.0f, 12.0f * s);
		const raytrail::Entity play = play_camera();
		if (camera == play) {
			ImGui::TextColored(ui::col::success, "%s", tr("Play looks through it"));
		} else if (!camera.get_component<CameraComponent>().active) {
			ImGui::TextColored(ui::col::text_dim, "%s", tr("Inactive: Play doesn't use it"));
		} else {
			ImGui::TextColored(ui::col::warning, tr(ICON_FA_TRIANGLE_EXCLAMATION, "Play uses %s, active before it"), name_of(play).c_str());
		}

		// The image, as large as fits, with bars where the window's aspect differs.
		ImGui::SetCursorPos(ImVec2(0.0f, ImGui::GetCursorPosY() + pad * 0.5f));
		const ImVec2 p0 = ImGui::GetCursorScreenPos();
		const ImVec2 avail = ImGui::GetContentRegionAvail();
		m_Size = { std::floor(avail.x), std::floor(avail.y) };
		if (avail.x < 4.0f || avail.y < 4.0f) {
			ImGui::End();
			return;
		}
		ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + avail.x, p0.y + avail.y), IM_COL32(0, 0, 0, 255));
		if (m_Texture.id != 0) {
			// Last frame's image (render textures are upside down).
			const float tw = static_cast<float>(m_Texture.texture.width), th = static_cast<float>(m_Texture.texture.height);
			const float k = std::min(avail.x / tw, avail.y / th);
			const ImVec2 size(std::floor(tw * k), std::floor(th * k));
			ImGui::SetCursorScreenPos(ImVec2(p0.x + std::floor((avail.x - size.x) * 0.5f), p0.y + std::floor((avail.y - size.y) * 0.5f)));
			rlImGuiImageRect(&m_Texture.texture, static_cast<int>(size.x), static_cast<int>(size.y), Rectangle{ 0.0f, 0.0f, tw, -th });
		}
		ImGui::End();
	}

	void CameraPreviewPanel::shutdown() {
		if (m_Texture.id != 0) UnloadRenderTexture(m_Texture);
		m_Texture = RenderTexture2D{};
	}

} // namespace editor
