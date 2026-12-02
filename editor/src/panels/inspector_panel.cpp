#include "editor/panels/inspector_panel.hpp"
#include "editor/core/entity_commands.hpp"
#include "editor/ui/entity_icon.hpp"
#include "editor/ui/toast.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <raytrail/core/engine.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/physics_components.hpp>
#include <raytrail/ecs/audio_components.hpp>
#include <raytrail/ecs/script_component.hpp>
#include <raytrail/assets/assets.hpp>
#include <raytrail/audio/audio.hpp>
#include <raytrail/core/logger.hpp>
#include <raytrail/render/color.hpp>
#include <imgui.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <filesystem>

namespace editor {

	namespace {

		// --- Color conversion between raytrail::Color (0-255) and ImGui's float[4] (0-1) ---
		inline void color_to_floats(const raytrail::Color& c, float out[4]) {
			out[0] = c.r / 255.0f;
			out[1] = c.g / 255.0f;
			out[2] = c.b / 255.0f;
			out[3] = c.a / 255.0f;
		}

		inline raytrail::Color color_from_floats(const float in[4]) {
			return raytrail::Color{
				static_cast<std::uint8_t>(in[0] * 255.0f),
				static_cast<std::uint8_t>(in[1] * 255.0f),
				static_cast<std::uint8_t>(in[2] * 255.0f),
				static_cast<std::uint8_t>(in[3] * 255.0f)
			};
		}

		std::string file_name(const std::string& path) {
			return std::filesystem::path(path).filename().string();
		}

		// =================================================================
		// COMPONENT CLIPBOARD — Copy / Paste Values in a component's menu
		// =================================================================

		struct ComponentClipboard {
			std::string meta;    // registry name ("" = empty)
			std::string label;   // for menus and notices
			raytrail::ecs::json data;  // the component, as the registry saves it
			// Transform pastes position, rotation and scale only: replacing the
			// whole component would drop its hierarchy links.
			raytrail::components::TransformComponent transform;
		};
		ComponentClipboard s_Clipboard;

		// The selection while the Inspector draws: paste targets.
		const std::vector<raytrail::entity::entity_id>* s_Selection = nullptr;

		// A paste a menu asked for, run once the panel has drawn: replacing a
		// component mid-draw would move the storage the widgets below still
		// point into.
		struct PendingPaste {
			std::vector<raytrail::entity::entity_id> targets;
			bool only_missing = false; // add where absent, leave the rest
		};
		std::optional<PendingPaste> s_PendingPaste;

		// Every selected entity when `entity` is part of a multi-selection,
		// otherwise just `entity`.
		std::vector<raytrail::entity::entity_id> paste_targets(raytrail::Entity entity) {
			auto& reg = raytrail::get_registry();
			const auto id = entity.get_id();
			if (s_Selection && s_Selection->size() > 1 &&
				std::find(s_Selection->begin(), s_Selection->end(), id) != s_Selection->end()) {
				std::vector<raytrail::entity::entity_id> targets;
				for (auto e : *s_Selection)
					if (reg.is_alive(e)) targets.push_back(e);
				return targets;
			}
			return { id };
		}

		void copy_component(raytrail::Entity entity, const char* meta_name, const char* label) {
			auto& reg = raytrail::get_registry();
			const auto* meta = raytrail::ecs::find(meta_name);
			if (!meta || !meta->has(reg, entity.get_id())) return;
			s_Clipboard.meta = meta_name;
			s_Clipboard.label = label;
			s_Clipboard.data = meta->save(reg, entity.get_id());
			if (auto* t = entity.try_get_component<raytrail::components::TransformComponent>()) s_Clipboard.transform = *t;
			ui::toast(ui::ToastKind::Info, fmt(tr("Copied %s"), tr(label)));
		}

		// One undo step for all targets: added where missing, replaced where
		// present (unless `only_missing`).
		void run_pending_paste(editor::CommandHistory& history) {
			if (!s_PendingPaste) return;
			const PendingPaste request = std::move(*s_PendingPaste);
			s_PendingPaste.reset();

			auto& reg = raytrail::get_registry();
			const auto* meta = raytrail::ecs::find(s_Clipboard.meta);
			if (!meta) return;

			auto batch = std::make_unique<editor::BatchCommand>();
			for (auto id : request.targets) {
				if (!reg.is_alive(id)) continue;
				if (request.only_missing && meta->has(reg, id)) continue;
				if (s_Clipboard.meta == "Transform") {
					auto* t = reg.try_get_component<raytrail::components::TransformComponent>(id);
					if (!t) continue;
					raytrail::components::TransformComponent after = *t;
					after.position = s_Clipboard.transform.position;
					after.rotation = s_Clipboard.transform.rotation;
					after.rotation_quat = s_Clipboard.transform.rotation_quat;
					after.scale = s_Clipboard.transform.scale;
					batch->add(std::make_unique<editor::ModifyComponentCommand<raytrail::components::TransformComponent>>(
						reg.get_entity(id), *t, after));
				} else {
					batch->add(std::make_unique<editor::ReplaceComponentCommand>(reg, id, s_Clipboard.meta, s_Clipboard.data));
				}
			}
			if (batch->empty()) return;
			const size_t n = batch->size();
			history.AddCommand(std::move(batch));
			const char* what = tr(s_Clipboard.label.c_str());
			ui::toast(ui::ToastKind::Success, n == 1 ? fmt(tr("Pasted %s"), what) : fmt(tr("Pasted %s to %d entities"), what, static_cast<int>(n)));
		}

		// RAII collapsible component section: a neutral header with an icon, a
		// trash button and a menu (the "..." button or a right-click: Copy,
		// Paste Values, Remove). The destructor always balances the ID stack,
		// so removing a component mid-draw can't leave it unbalanced.
		class ComponentSection {
		public:
			// `meta` is the component's registry name (copy, paste, ImGui id); `label`,
			// its name in English, shown in the language (tr).
			ComponentSection(raytrail::Entity entity, const char* meta, const char* icon, const char* label, bool removable = true) {
				ImGui::PushID(meta);
				m_Opened = ui::section_header("##Header", icon, tr(label));
				const ImVec2 hmin = ImGui::GetItemRectMin();
				const ImVec2 hmax = ImGui::GetItemRectMax();
				const bool right_clicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);

				int slot = 0;
				if (removable) m_Remove = ui::header_button(ICON_FA_TRASH_CAN, tr("Remove component"), true, hmin, hmax, slot++);
				if (ui::header_button(ICON_FA_ELLIPSIS_VERTICAL, tr("Copy, paste"), false, hmin, hmax, slot) || right_clicked)
					ImGui::OpenPopup("##ComponentMenu");

				if (ImGui::BeginPopup("##ComponentMenu")) {
					if (ImGui::MenuItem((std::string(ICON_FA_COPY "  ") + fmt(tr("Copy %s"), tr(label))).c_str()))
						copy_component(entity, meta, label);

					const auto targets = paste_targets(entity);
					const std::string paste = targets.size() > 1
						? std::string(ICON_FA_PASTE "  ") + fmt(tr("Paste Values to %d Entities"), static_cast<int>(targets.size()))
						: std::string(tr(ICON_FA_PASTE, "Paste Values"));
					if (ImGui::MenuItem(paste.c_str(), nullptr, false, s_Clipboard.meta == meta))
						s_PendingPaste = PendingPaste{ targets, false };

					if (removable) {
						ImGui::Separator();
						ImGui::PushStyleColor(ImGuiCol_Text, ui::col::danger);
						if (ImGui::MenuItem(tr(ICON_FA_TRASH_CAN, "Remove Component"))) m_Remove = true;
						ImGui::PopStyleColor();
					}
					ImGui::EndPopup();
				}
			}

			~ComponentSection() {
				if (body_visible()) ImGui::Dummy(ImVec2(0.0f, 2.0f));
				ImGui::PopID();
			}

			ComponentSection(const ComponentSection&) = delete;
			ComponentSection& operator=(const ComponentSection&) = delete;

			bool remove_clicked() const { return m_Remove; }
			// True when the section's body should be drawn (open and not being removed).
			bool body_visible() const { return m_Opened && !m_Remove; }

		private:
			bool m_Opened = false;
			bool m_Remove = false;
		};

		// Drag-widget speed: hold Alt for 10x finer control. (ImGui also supports
		// Ctrl+Click on any drag/slider to type an exact value.)
		inline float fine(float v_speed) {
			return ImGui::GetIO().KeyAlt ? v_speed * 0.1f : v_speed;
		}

		// Removes a component through the undo history. The command snapshots the
		// component (asset paths included), so Ctrl+Z restores it intact, and the
		// registry releases any native handle the component owns.
		void remove_via_history(raytrail::Entity entity, const char* meta_name, editor::CommandHistory& history) {
			history.AddCommand(std::make_unique<editor::RemoveComponentCommand>(
				raytrail::get_registry(), entity.get_id(), meta_name));
		}

		// Records an Undo command when an edit on the preceding widget completes.
		// Call immediately after the widget. One shared snapshot per component type
		// is sufficient: only a single widget can be active at any moment.
		template <typename T>
		void track_edit(raytrail::Entity entity, T* comp, editor::CommandHistory& history) {
			static T s_start{};
			if (ImGui::IsItemActivated()) s_start = *comp;
			if (ImGui::IsItemDeactivatedAfterEdit()) {
				history.AddCommand(std::make_unique<editor::ModifyComponentCommand<T>>(entity, s_start, *comp));
			}
		}

		// Same, for a widget made of several items (vector fields, checkbox rows).
		template <typename T>
		void track_edit(raytrail::Entity entity, T* comp, editor::CommandHistory& history, const ui::EditResult& edit) {
			static T s_start{};
			if (edit.activated) s_start = *comp;
			if (edit.deactivated_after_edit) {
				history.AddCommand(std::make_unique<editor::ModifyComponentCommand<T>>(entity, s_start, *comp));
			}
		}

		// Checkbox that reports its activation/edit into `edit` (for rows of them).
		bool tracked_checkbox(const char* label, bool* v, ui::EditResult& edit) {
			bool changed = ImGui::Checkbox(label, v);
			edit.changed |= changed;
			edit.activated |= ImGui::IsItemActivated();
			edit.deactivated_after_edit |= ImGui::IsItemDeactivatedAfterEdit();
			return changed;
		}

		// =================================================================
		// HEADER: entity icon + name
		// =================================================================

		void draw_header(raytrail::Entity entity, editor::CommandHistory& command_history) {
			const ui::EntityIcon icon = ui::entity_icon(raytrail::get_registry(), entity.get_id());
			const float h = ImGui::GetFrameHeight();

			// Icon tile.
			const ImVec2 p = ImGui::GetCursorScreenPos();
			ImDrawList* dl = ImGui::GetWindowDrawList();
			dl->AddRectFilled(p, ImVec2(p.x + h, p.y + h), ImGui::GetColorU32(ui::col::raised), ImGui::GetStyle().FrameRounding);
			const ImVec2 ts = ImGui::CalcTextSize(icon.glyph);
			dl->AddText(ImVec2(p.x + (h - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), ImGui::GetColorU32(icon.color), icon.glyph);
			ImGui::Dummy(ImVec2(h, h));
			ImGui::SameLine();

			auto* tag = entity.try_get_component<raytrail::components::TagComponent>();
			if (tag) {
				char buffer[256];
				snprintf(buffer, sizeof(buffer), "%s", tag->name.c_str());
				ImGui::SetNextItemWidth(-FLT_MIN);
				if (ImGui::InputTextWithHint("##Tag", tr("Name"), buffer, sizeof(buffer))) {
					tag->name = std::string(buffer);
				}
				track_edit(entity, tag, command_history);
			} else {
				ImGui::AlignTextToFramePadding();
				ImGui::TextColored(ui::col::text_dim, tr("Entity %u"), (unsigned)entity.get_id());
			}
			ImGui::Spacing();
		}

		// =================================================================
		// PER-COMPONENT PANELS
		// =================================================================

		void draw_transform(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* transform = entity.try_get_component<raytrail::components::TransformComponent>();
			if (!transform) return;

			// Every entity has a transform, so it has no remove button.
			ComponentSection section(entity, "Transform", ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT, N_("Transform"), /*removable*/ false);
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Position"));
				track_edit(entity, transform, command_history, ui::drag_float3("##Position", &transform->position.x, fine(0.1f)));
				ui::property(tr("Rotation"), tr("Degrees around X, Y and Z."));
				track_edit(entity, transform, command_history, ui::drag_float3("##Rotation", &transform->rotation.x, fine(1.0f), 0.0f, 0.0f, "%.1f"));
				ui::property(tr("Scale"));
				track_edit(entity, transform, command_history, ui::drag_float3("##Scale", &transform->scale.x, fine(0.1f)));
				ui::end_properties();
			}
		}

		void draw_shape3d(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* shape = entity.try_get_component<raytrail::components::Shape3DComponent>();
			if (!shape) return;

			ComponentSection section(entity, "MeshRenderer", ICON_FA_SHAPES, N_("Shape 3D"));
			if (section.remove_clicked()) { remove_via_history(entity, "MeshRenderer", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Primitive"));
				const char* types[] = { tr("Cube"), tr("Sphere"), tr("Plane") };
				int current_type = static_cast<int>(shape->type);
				if (ImGui::Combo("##Primitive", &current_type, types, 3)) {
					shape->type = static_cast<raytrail::components::Shape3DComponent::Type>(current_type);
				}
				track_edit(entity, shape, command_history);

				ui::property(tr("Color"));
				float color[4];
				color_to_floats(shape->color, color);
				if (ImGui::ColorEdit4("##Color", color)) shape->color = color_from_floats(color);
				track_edit(entity, shape, command_history);

				ui::property(tr("Wireframe"));
				ImGui::Checkbox("##Wireframe", &shape->wireframe);
				track_edit(entity, shape, command_history);
				ui::end_properties();
			}
		}

		void draw_material(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* mat = entity.try_get_component<raytrail::components::MaterialComponent>();
			if (!mat) return;

			ComponentSection section(entity, "Material", ICON_FA_PALETTE, N_("Material"));
			if (section.remove_clicked()) { remove_via_history(entity, "Material", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Albedo"), tr("Base color (and the tint of glass)."));
				float color[4];
				color_to_floats(mat->albedo, color);
				if (ImGui::ColorEdit4("##Albedo", color)) mat->albedo = color_from_floats(color);
				track_edit(entity, mat, command_history);

				ui::property(tr("Roughness"), tr("0 = perfect mirror, 1 = matte."));
				ImGui::SliderFloat("##Roughness", &mat->roughness, 0.0f, 1.0f);
				track_edit(entity, mat, command_history);

				ui::property(tr("Metallic"), tr("0 = plastic, wood, stone; 1 = metal."));
				ImGui::SliderFloat("##Metallic", &mat->metallic, 0.0f, 1.0f);
				track_edit(entity, mat, command_history);

				ui::property(tr("Emission"), tr("Makes the surface glow and light the scene (path tracer)."));
				ImGui::DragFloat("##Emission", &mat->emission_power, fine(0.1f), 0.0f, 100.0f);
				track_edit(entity, mat, command_history);

				ui::property(tr("Transmission"), tr("0 = opaque, 1 = fully transparent glass."));
				ImGui::SliderFloat("##Transmission", &mat->transmission, 0.0f, 1.0f);
				track_edit(entity, mat, command_history);

				ui::property(tr("IOR"), tr("Index of refraction: 1.0 air, 1.33 water, 1.5 glass, 2.4 diamond."));
				ImGui::DragFloat("##IOR", &mat->ior, fine(0.01f), 1.0f, 3.0f, "%.2f");
				track_edit(entity, mat, command_history);

				// How strongly the glass interior absorbs toward the albedo:
				// 0 = always clear, 1 = physical Beer–Lambert, higher = denser tint.
				ui::property(tr("Tint Strength"), tr("How strongly glass absorbs toward its albedo:\n0 = always clear, 1 = physical, higher = denser tint."));
				ImGui::SliderFloat("##TintStrength", &mat->tint_strength, 0.0f, 10.0f, "%.2f");
				track_edit(entity, mat, command_history);
				ui::end_properties();
			}
		}

		void draw_model3d(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* modelComp = entity.try_get_component<raytrail::components::Model3DComponent>();
			if (!modelComp) return;

			ComponentSection section(entity, "Model", ICON_FA_CUBES, N_("3D Model"));
			if (section.remove_clicked()) { remove_via_history(entity, "Model", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Model"), tr("Drop a .obj or .glb from the Content Browser to swap it."));
				const std::string uri = raytrail::assets::model_uri(modelComp->model);
				const bool empty = uri.empty();
				ui::asset_slot("##Model", ICON_FA_CUBES, empty ? tr("None (drop a .obj / .glb)") : file_name(uri).c_str(), empty);
				if (!empty) ui::tooltip(uri.c_str());

				if (ImGui::BeginDragDropTarget()) {
					if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
						const char* dropped_path = (const char*)payload->Data;
						std::filesystem::path fp = dropped_path;
						if (fp.extension() == ".glb" || fp.extension() == ".obj") {
							if (modelComp->model.handle != 0) raytrail::assets::release(modelComp->model);
							modelComp->model = raytrail::assets::load_model(dropped_path);
							raytrail::logger::info(std::string("Successfully swapped model to: ") + dropped_path);
						} else {
							raytrail::logger::warn("You can only drop .obj or .glb files onto a Model3DComponent.");
						}
					}
					ImGui::EndDragDropTarget();
				}
				ui::end_properties();
			}
		}

		void draw_light(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* light = entity.try_get_component<raytrail::components::LightComponent>();
			if (!light) return;

			ComponentSection section(entity, "Light", ICON_FA_LIGHTBULB, N_("Light"));
			if (section.remove_clicked()) { remove_via_history(entity, "Light", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Enabled"), tr("Off, the light lights nothing, in the path tracer and in the real-time views,\nand casts no shadow. It stays in the scene, to switch back on."));
				ImGui::Checkbox("##Enabled", &light->enabled);
				track_edit(entity, light, command_history);

				ui::property(tr("Color"));
				float color[4];
				color_to_floats(light->color, color);
				if (ImGui::ColorEdit3("##Color", color)) light->color = color_from_floats(color);
				track_edit(entity, light, command_history);

				ui::property(tr("Intensity"));
				ImGui::DragFloat("##Intensity", &light->intensity, fine(0.1f), 0.0f, 100.0f);
				track_edit(entity, light, command_history);

				ui::property(tr("Radius"), tr("Size of the light: larger = softer shadows."));
				ImGui::DragFloat("##Radius", &light->radius, fine(0.01f), 0.0f, 20.0f);
				track_edit(entity, light, command_history);
				ui::end_properties();
			}
		}

		void draw_directional_light(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* light = entity.try_get_component<raytrail::components::DirectionalLightComponent>();
			if (!light) return;

			ComponentSection section(entity, "DirectionalLight", ICON_FA_SUN, N_("Directional Light"));
			if (section.remove_clicked()) { remove_via_history(entity, "DirectionalLight", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Enabled"), tr("Off, the light lights nothing, in the path tracer and in the real-time views,\nand casts no shadow. It stays in the scene, to switch back on."));
				ImGui::Checkbox("##Enabled", &light->enabled);
				track_edit(entity, light, command_history);

				ui::property(tr("Color"));
				float color[4];
				color_to_floats(light->color, color);
				if (ImGui::ColorEdit3("##Color", color)) light->color = color_from_floats(color);
				track_edit(entity, light, command_history);

				ui::property(tr("Intensity"));
				ImGui::DragFloat("##Intensity", &light->intensity, fine(0.1f), 0.0f, 100.0f);
				track_edit(entity, light, command_history);

				ui::property(tr("Angular Radius"), tr("Apparent size of the light in degrees: larger = softer shadows."));
				ImGui::DragFloat("##AngularRadius", &light->angular_radius, fine(0.05f), 0.0f, 30.0f, tr("%.2f deg"));
				track_edit(entity, light, command_history);

				ui::property(tr("Cast Shadows"), tr("Real-time shadow map in the viewport and exported games.\nThe path tracer computes its own shadows regardless."));
				ImGui::Checkbox("##CastShadows", &light->cast_shadows);
				track_edit(entity, light, command_history);

				if (light->cast_shadows) {
					ui::property(tr("Shadow Extent"), tr("World-unit width of the shadowed area around the camera.\nSmaller = sharper shadows that end closer; larger = softer but reach further."));
					ImGui::DragFloat("##ShadowExtent", &light->shadow_extent, fine(1.0f), 5.0f, 500.0f);
					track_edit(entity, light, command_history);

					ui::property(tr("Shadow Resolution"));
					const char* resolutions[] = { "512", "1024", "2048", "4096" };
					const int res_values[] = { 512, 1024, 2048, 4096 };
					int res_index = 2; // default 2048
					for (int i = 0; i < 4; i++)
						if (light->shadow_resolution == res_values[i]) { res_index = i; break; }
					if (ImGui::Combo("##ShadowResolution", &res_index, resolutions, 4))
						light->shadow_resolution = res_values[res_index];
					track_edit(entity, light, command_history);
				}
				ui::end_properties();
			}
		}

		void draw_camera(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* cam = entity.try_get_component<raytrail::components::CameraComponent>();
			if (!cam) return;

			ComponentSection section(entity, "Camera", ICON_FA_VIDEO, N_("Camera"));
			if (section.remove_clicked()) { remove_via_history(entity, "Camera", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Active"), tr("The primary camera: Play views the scene through it."));
				ImGui::Checkbox("##Active", &cam->active);
				track_edit(entity, cam, command_history);

				ui::property(tr("Projection"));
				const char* projections[] = { tr("Perspective"), tr("Orthographic") };
				int proj = cam->projection;
				if (ImGui::Combo("##Projection", &proj, projections, 2)) cam->projection = proj;
				track_edit(entity, cam, command_history);

				ui::property(tr("Field of View"));
				ImGui::DragFloat("##FieldOfView", &cam->fov, fine(0.5f), 1.0f, 179.0f, tr("%.1f deg"));
				track_edit(entity, cam, command_history);

				ui::property(tr("Look-at Target"));
				track_edit(entity, cam, command_history, ui::drag_float3("##Target", &cam->target.x, fine(0.1f)));

				ui::property(tr("Up"));
				track_edit(entity, cam, command_history, ui::drag_float3("##Up", &cam->up.x, fine(0.05f)));
				ui::end_properties();
			}
		}

		void draw_rigidbody(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* rb = entity.try_get_component<raytrail::components::RigidBodyComponent>();
			if (!rb) return;

			ComponentSection section(entity, "RigidBody", ICON_FA_WEIGHT_HANGING, N_("Rigid Body"));
			if (section.remove_clicked()) { remove_via_history(entity, "RigidBody", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Body Type"), tr("Static: never moves. Dynamic: simulated.\nKinematic: moved by scripts, pushes dynamic bodies."));
				const char* body_types[] = { tr("Static"), tr("Dynamic"), tr("Kinematic") };
				int current_type = static_cast<int>(rb->type);
				if (ImGui::Combo("##BodyType", &current_type, body_types, 3)) {
					rb->type = static_cast<raytrail::components::RigidBodyType>(current_type);
				}
				track_edit(entity, rb, command_history);

				if (rb->type == raytrail::components::RigidBodyType::Dynamic) {
					ui::property(tr("Mass"));
					ImGui::DragFloat("##Mass", &rb->mass, fine(0.1f), 0.001f, 1000.0f);
					track_edit(entity, rb, command_history);
				}

				ui::property(tr("Bounciness"));
				ImGui::DragFloat("##Bounciness", &rb->bounciness, fine(0.05f), 0.0f, 1.0f);
				track_edit(entity, rb, command_history);

				ui::property(tr("Friction"));
				ImGui::DragFloat("##Friction", &rb->friction, fine(0.05f), 0.0f, 10.0f);
				track_edit(entity, rb, command_history);

				ui::property(tr("Is Trigger"), tr("Overlaps fire script collision callbacks but don't physically collide\n(pickups, damage zones, level exits)."));
				ImGui::Checkbox("##IsTrigger", &rb->is_trigger);
				track_edit(entity, rb, command_history);

				// Per-axis rotation lock. For an upright character, freeze X and Z
				// so it can't tip over while walking.
				ui::property(tr("Freeze Rotation"), tr("Locks rotation about each world axis (Dynamic bodies).\nFreeze X and Z to keep a character upright while it walks."));
				ui::EditResult freeze;
				tracked_checkbox("X##FreezeX", &rb->freeze_rot_x, freeze);
				ImGui::SameLine();
				tracked_checkbox("Y##FreezeY", &rb->freeze_rot_y, freeze);
				ImGui::SameLine();
				tracked_checkbox("Z##FreezeZ", &rb->freeze_rot_z, freeze);
				track_edit(entity, rb, command_history, freeze);
				ui::end_properties();
			}
		}

		void draw_box_collider(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* col = entity.try_get_component<raytrail::components::BoxColliderComponent>();
			if (!col) return;

			ComponentSection section(entity, "BoxCollider", ICON_FA_BOX, N_("Box Collider"));
			if (section.remove_clicked()) { remove_via_history(entity, "BoxCollider", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Half Extents"), tr("Half the box's size along X, Y and Z."));
				track_edit(entity, col, command_history, ui::drag_float3("##HalfExtents", &col->half_extents.x, fine(0.1f), 0.01f, 100.0f));

				ui::property(tr("Show Wireframe"), tr("Draw the collider in the viewport."));
				ImGui::Checkbox("##ShowDebug", &col->show_debug);
				track_edit(entity, col, command_history);
				ui::end_properties();
			}
		}

		void draw_sphere_collider(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* col = entity.try_get_component<raytrail::components::SphereColliderComponent>();
			if (!col) return;

			ComponentSection section(entity, "SphereCollider", ICON_FA_GLOBE, N_("Sphere Collider"));
			if (section.remove_clicked()) { remove_via_history(entity, "SphereCollider", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Radius"));
				ImGui::DragFloat("##Radius", &col->radius, fine(0.1f), 0.01f, 100.0f);
				track_edit(entity, col, command_history);

				ui::property(tr("Show Wireframe"), tr("Draw the collider in the viewport."));
				ImGui::Checkbox("##ShowDebug", &col->show_debug);
				track_edit(entity, col, command_history);
				ui::end_properties();
			}
		}

		// Accepts a dropped .wav/.ogg/.mp3 path from the Content Browser.
		bool accept_audio_drop(std::string& out_path) {
			bool accepted = false;
			if (ImGui::BeginDragDropTarget()) {
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
					const char* dropped_path = (const char*)payload->Data;
					std::filesystem::path fp = dropped_path;
					if (fp.extension() == ".wav" || fp.extension() == ".ogg" || fp.extension() == ".mp3") {
						out_path = dropped_path;
						accepted = true;
					}
				}
				ImGui::EndDragDropTarget();
			}
			return accepted;
		}

		void draw_audio_source(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* audio = entity.try_get_component<raytrail::components::AudioSourceComponent>();
			if (!audio) return;

			ComponentSection section(entity, "AudioSource", ICON_FA_VOLUME_HIGH, N_("Audio Source"));
			if (section.remove_clicked()) { remove_via_history(entity, "AudioSource", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Clip"), tr("Drop a .wav, .ogg or .mp3 from the Content Browser."));
				const bool empty = audio->filepath.empty();
				ui::asset_slot("##Clip", ICON_FA_FILE_AUDIO, empty ? tr("None (drop a sound)") : file_name(audio->filepath).c_str(), empty);
				std::string dropped;
				if (accept_audio_drop(dropped)) {
					if (audio->clip.handle != 0) raytrail::audio::release(audio->clip);
					audio->filepath = dropped;
					audio->clip = raytrail::audio::load(dropped.c_str());
				}

				ui::property(tr("Volume"));
				ImGui::DragFloat("##Volume", &audio->volume, fine(0.05f), 0.0f, 10.0f);
				track_edit(entity, audio, command_history);

				ui::property(tr("Pitch"));
				ImGui::DragFloat("##Pitch", &audio->pitch, fine(0.05f), 0.1f, 3.0f);
				track_edit(entity, audio, command_history);

				ui::property(tr("Play on Awake"));
				ImGui::Checkbox("##PlayOnAwake", &audio->play_on_awake);
				track_edit(entity, audio, command_history);

				ui::property(tr("3D Spatial"), tr("Volume and panning follow the distance and direction to the listener."));
				ImGui::Checkbox("##Spatial", &audio->spatial);
				track_edit(entity, audio, command_history);

				if (audio->spatial) {
					ui::property(tr("Max Distance"));
					ImGui::DragFloat("##MaxDistance", &audio->max_distance, fine(1.0f), 0.1f, 1000.0f);
					track_edit(entity, audio, command_history);
				}

				ui::property(tr("Preview"));
				if (ui::button(tr(ICON_FA_PLAY, "Test Play"), ui::Kind::Secondary, ImVec2(-FLT_MIN, 0.0f))) {
					audio->trigger_play = true;
				}
				ui::end_properties();
			}
		}

		void draw_audio_listener(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* listener = entity.try_get_component<raytrail::components::AudioListenerComponent>();
			if (!listener) return;

			ComponentSection section(entity, "AudioListener", ICON_FA_HEADPHONES, N_("Audio Listener"));
			if (section.remove_clicked()) { remove_via_history(entity, "AudioListener", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Active"), tr("3D sounds are heard from this entity's position."));
				ImGui::Checkbox("##Active", &listener->active);
				track_edit(entity, listener, command_history);
				ui::end_properties();
			}
		}

		void draw_background_music(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* bgm = entity.try_get_component<raytrail::components::BackgroundMusicComponent>();
			if (!bgm) return;

			ComponentSection section(entity, "BackgroundMusic", ICON_FA_MUSIC, N_("Background Music"));
			if (section.remove_clicked()) { remove_via_history(entity, "BackgroundMusic", command_history); return; }
			if (!section.body_visible()) return;

			if (ui::begin_properties("##Props")) {
				ui::property(tr("Track"), tr("Drop a .wav, .ogg or .mp3 from the Content Browser."));
				const bool empty = bgm->filepath.empty();
				ui::asset_slot("##Track", ICON_FA_FILE_AUDIO, empty ? tr("None (drop a track)") : file_name(bgm->filepath).c_str(), empty);
				std::string dropped;
				if (accept_audio_drop(dropped)) {
					if (bgm->stream.handle != 0) raytrail::audio::release(bgm->stream);
					bgm->filepath = dropped;
					bgm->stream = raytrail::audio::load_music(dropped.c_str());
				}

				ui::property(tr("Volume"));
				ImGui::DragFloat("##Volume", &bgm->volume, fine(0.05f), 0.0f, 10.0f);
				track_edit(entity, bgm, command_history);

				ui::property(tr("Loop"));
				ImGui::Checkbox("##Loop", &bgm->loop);
				track_edit(entity, bgm, command_history);

				ui::property(tr("Play on Awake"));
				ImGui::Checkbox("##PlayOnAwake", &bgm->play_on_awake);
				track_edit(entity, bgm, command_history);

				ui::property(tr("Preview"));
				const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.0f) / 4.0f;
				if (ui::button(ICON_FA_PLAY "##Play", ui::Kind::Secondary, ImVec2(w, 0.0f))) bgm->trigger_play = true;
				ui::tooltip(tr("Play"));
				ImGui::SameLine();
				if (ui::button(ICON_FA_PAUSE "##Pause", ui::Kind::Secondary, ImVec2(w, 0.0f))) bgm->trigger_pause = true;
				ui::tooltip(tr("Pause"));
				ImGui::SameLine();
				if (ui::button(ICON_FA_FORWARD "##Resume", ui::Kind::Secondary, ImVec2(w, 0.0f))) bgm->trigger_resume = true;
				ui::tooltip(tr("Resume"));
				ImGui::SameLine();
				if (ui::button(ICON_FA_STOP "##Stop", ui::Kind::Secondary, ImVec2(w, 0.0f))) bgm->trigger_stop = true;
				ui::tooltip(tr("Stop"));
				ui::end_properties();
			}
		}

		void draw_script(raytrail::Entity entity, editor::CommandHistory& command_history) {
			auto* script_comp = entity.try_get_component<raytrail::components::ScriptComponent>();

			// Script attach/detach goes through the undo history as a whole-
			// component snapshot; the registry re-creates instances from paths.
			auto current_paths = [&]() {
				std::vector<std::string> p;
				if (auto* sc = entity.try_get_component<raytrail::components::ScriptComponent>())
					for (const auto& inst : sc->scripts) p.push_back(inst.path);
				return p;
				};
			auto commit_scripts = [&](const std::vector<std::string>& paths) {
				raytrail::ecs::json state = nullptr;
				if (!paths.empty()) {
					raytrail::ecs::json arr = raytrail::ecs::json::array();
					for (const auto& p : paths) arr.push_back({ {"path", p} });
					state = raytrail::ecs::json{ {"scripts", arr} };
				}
				command_history.AddCommand(std::make_unique<editor::ReplaceComponentCommand>(
					raytrail::get_registry(), entity.get_id(), "Script", std::move(state)));
				};

			if (script_comp) {
				// Scripts are detached one by one below, not as a whole component.
				ComponentSection section(entity, "Script", ICON_FA_CODE, N_("Lua Scripts"), /*removable*/ false);
				if (section.body_visible()) {
					size_t script_to_delete = (size_t)-1;
					const float button_size = ImGui::GetFrameHeight();

					for (size_t i = 0; i < script_comp->scripts.size(); ++i) {
						ImGui::PushID((int)i);
						const std::string& path = script_comp->scripts[i].path;
						const float right_x = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - button_size;
						ImGui::AlignTextToFramePadding();
						ImGui::TextColored(ui::col::success, ICON_FA_FILE_CODE);
						ImGui::SameLine();
						ImGui::TextUnformatted(file_name(path).c_str());
						ui::tooltip(path.c_str());
						ImGui::SameLine(right_x);
						if (ui::icon_button(ICON_FA_TRASH_CAN, false, button_size)) script_to_delete = i;
						ui::tooltip(tr("Detach script"));
						ImGui::PopID();
					}

					if (script_to_delete != (size_t)-1) {
						auto paths = current_paths();
						if (script_to_delete < paths.size()) {
							paths.erase(paths.begin() + script_to_delete);
							commit_scripts(paths); // empty list removes the component
						}
						script_comp = entity.try_get_component<raytrail::components::ScriptComponent>();
					}
				}
			}

			ImGui::Spacing();
			ui::drop_zone("##ScriptDrop", ICON_FA_FILE_CODE, tr("Drop a .lua script here"), "CONTENT_BROWSER_ITEM");
			if (ImGui::BeginDragDropTarget()) {
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
					const char* dropped_path = (const char*)payload->Data;
					std::string path_str(dropped_path);

					if (path_str.find(".lua") != std::string::npos) {
						auto paths = current_paths();
						bool already_attached = std::find(paths.begin(), paths.end(), path_str) != paths.end();
						if (!already_attached) {
							paths.push_back(path_str);
							commit_scripts(paths);
						}
					}
				}
				ImGui::EndDragDropTarget();
			}
		}

		// =================================================================
		// COMPONENT TABLE — single source of truth for the per-component panels
		// (driven by on_imgui_render) and the Add-Component menu.
		// =================================================================

		template <typename T> bool insp_has(raytrail::Entity e) { return e.has_component<T>(); }

		enum class AddGroup { Rendering, Physics, Audio };

		struct InspectorComponent {
			const char* label;                                   // Add-menu text
			const char* icon;                                    // Add-menu icon
			AddGroup group;                                      // Add-menu sections
			bool (*has)(raytrail::Entity);
			void (*draw)(raytrail::Entity, editor::CommandHistory&);   // nullptr => addable but no panel yet
			const char* meta_name;                               // raytrail::ecs registry key (drives undoable add)
		};

		const std::vector<InspectorComponent>& inspector_components() {
			using namespace raytrail::components;
			static const std::vector<InspectorComponent> table = {
				{ N_("3D Primitive Shape"), ICON_FA_SHAPES,         AddGroup::Rendering, insp_has<Shape3DComponent>,          draw_shape3d,           "MeshRenderer" },
				{ N_("3D Model"),           ICON_FA_CUBES,          AddGroup::Rendering, insp_has<Model3DComponent>,          draw_model3d,           "Model" },
				{ N_("Material"),           ICON_FA_PALETTE,        AddGroup::Rendering, insp_has<MaterialComponent>,         draw_material,          "Material" },
				{ N_("Camera"),             ICON_FA_VIDEO,          AddGroup::Rendering, insp_has<CameraComponent>,           draw_camera,            "Camera" },
				{ N_("Light"),              ICON_FA_LIGHTBULB,      AddGroup::Rendering, insp_has<LightComponent>,            draw_light,             "Light" },
				{ N_("Directional Light"),  ICON_FA_SUN,            AddGroup::Rendering, insp_has<DirectionalLightComponent>, draw_directional_light, "DirectionalLight" },
				{ N_("Rigid Body"),         ICON_FA_WEIGHT_HANGING, AddGroup::Physics,   insp_has<RigidBodyComponent>,        draw_rigidbody,         "RigidBody" },
				{ N_("Box Collider"),       ICON_FA_BOX,            AddGroup::Physics,   insp_has<BoxColliderComponent>,      draw_box_collider,      "BoxCollider" },
				{ N_("Sphere Collider"),    ICON_FA_GLOBE,          AddGroup::Physics,   insp_has<SphereColliderComponent>,   draw_sphere_collider,   "SphereCollider" },
				{ N_("Audio Source"),       ICON_FA_VOLUME_HIGH,    AddGroup::Audio,     insp_has<AudioSourceComponent>,      draw_audio_source,      "AudioSource" },
				{ N_("Audio Listener"),     ICON_FA_HEADPHONES,     AddGroup::Audio,     insp_has<AudioListenerComponent>,    draw_audio_listener,    "AudioListener" },
				{ N_("Background Music"),   ICON_FA_MUSIC,          AddGroup::Audio,     insp_has<BackgroundMusicComponent>,  draw_background_music,  "BackgroundMusic" },
			};
			return table;
		}

		const char* group_name(AddGroup group) {
			switch (group) {
			case AddGroup::Physics: return tr("Physics");
			case AddGroup::Audio:   return tr("Audio");
			default:                return tr("Rendering");
			}
		}

		void draw_add_component_menu(raytrail::Entity entity, editor::CommandHistory& command_history) {
			ImGui::Spacing();
			if (ui::button(tr(ICON_FA_PLUS, "Add Component"), ui::Kind::Primary, ImVec2(-FLT_MIN, ImGui::GetFrameHeight() + 6.0f))) {
				ImGui::OpenPopup("AddComponentPopup");
			}

			if (ImGui::BeginPopup("AddComponentPopup")) {
				// A copied component (other than Transform, which every entity
				// has) can go onto the entities that don't have it yet.
				if (!s_Clipboard.meta.empty() && s_Clipboard.meta != "Transform") {
					auto& reg = raytrail::get_registry();
					const auto* meta = raytrail::ecs::find(s_Clipboard.meta);
					std::vector<raytrail::entity::entity_id> missing;
					for (auto id : paste_targets(entity))
						if (meta && !meta->has(reg, id)) missing.push_back(id);

					ImGui::SeparatorText(tr("Clipboard"));
					const char* what = tr(s_Clipboard.label.c_str());
					const std::string paste = std::string(ICON_FA_PASTE "  ") + (missing.size() > 1
						? fmt(tr("Paste %s to %d Entities"), what, static_cast<int>(missing.size())) : fmt(tr("Paste %s"), what));
					if (ImGui::MenuItem(paste.c_str(), nullptr, false, !missing.empty()))
						s_PendingPaste = PendingPaste{ missing, true };
				}

				bool first = true;
				AddGroup prev = AddGroup::Rendering;
				for (const auto& c : inspector_components()) {
					if (first || c.group != prev) ImGui::SeparatorText(group_name(c.group));
					first = false;
					prev = c.group;

					// Components the entity already has stay listed, greyed out,
					// so the menu always shows the full set.
					char label[96];
					snprintf(label, sizeof(label), "%s  %s", c.icon, tr(c.label));
					const bool present = c.has(entity);
					if (ImGui::MenuItem(label, nullptr, false, !present)) {
						command_history.AddCommand(std::make_unique<editor::AddComponentCommand>(
							raytrail::get_registry(), entity.get_id(), c.meta_name));
					}
				}
				ImGui::EndPopup();
			}
		}

	} // namespace

	void InspectorPanel::on_imgui_render(raytrail::Entity selected_entity, const std::vector<raytrail::entity::entity_id>& selection,
		editor::CommandHistory& command_history) {
		ImGui::Begin(window_title("Inspector"));
		s_Selection = &selection;

		if (selected_entity.is_valid()) {
			// The header, Transform and Scripts are special (no remove button /
			// bespoke UI), so they're drawn explicitly; everything else comes
			// from the table.
			draw_header(selected_entity, command_history);

			// With several selected, the fields edit the active entity only.
			int selected_count = 0;
			for (auto e : selection)
				if (raytrail::get_registry().is_alive(e)) ++selected_count;
			if (selected_count > 1) {
				ImGui::TextColored(ui::col::text_dim, tr(ICON_FA_LAYER_GROUP, "%d selected"), selected_count);
				ImGui::SameLine();
				ImGui::TextColored(ui::col::text_faint, "%s", tr("- the fields edit this one"));
				ui::tooltip(tr("Delete, Duplicate, the gizmo and Paste Values (in a component's menu) "
					"apply to every selected entity; the fields below edit this one."));
				ImGui::Spacing();
			}

			draw_transform(selected_entity, command_history);

			for (const auto& c : inspector_components()) {
				if (c.draw) c.draw(selected_entity, command_history);
			}

			draw_script(selected_entity, command_history);
			draw_add_component_menu(selected_entity, command_history);
		} else {
			ui::empty_state(ICON_FA_ARROW_POINTER, tr("Nothing selected"),
				tr("Select an entity in the Scene Hierarchy, or click one in the viewport, to edit its properties."));
		}

		ImGui::End();
		s_Selection = nullptr;
		run_pending_paste(command_history); // after the widgets: see PendingPaste
	}

}
