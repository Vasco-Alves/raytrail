#include "raytrail/scripting/script_manager.hpp"
#include <iostream>
#include <optional>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include "raytrail/core/engine.hpp"
#include "raytrail/core/logger.hpp"
#include "raytrail/core/events.hpp"
#include "raytrail/core/time.hpp"
#include "raytrail/ecs/components.hpp"
#include "raytrail/ecs/audio_components.hpp"
#include "raytrail/ecs/component_registry.hpp"
#include "raytrail/scene/scene_manager.hpp"
#include "raytrail/systems/physics_system.hpp"
#include "raytrail/input/input.hpp"
#include <raytrail/ecs/ecs.hpp>

namespace raytrail::scripting {

	namespace {
		// Global Lua brain
		std::unique_ptr<sol::state> s_State = nullptr;
	}

	void init() {
		if (s_State)
			return;

		s_State = std::make_unique<sol::state>();
		// Deliberately sandboxed: no io/os/debug. `table` is essential for any
		// non-trivial gameplay code (inventories, lists of spawned entities, ...).
		s_State->open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);

		s_State->set_function("print", [](sol::variadic_args va) {
			std::string output = "";
			for (auto v : va) {
				try {
					output += v.as<std::string>() + " ";
				} catch (...) {
					output += "[Object] ";
				}
			}

			// Broadcast the message to whoever is listening
			raytrail::logger::info("[LUA] " + output);
			});

		bind_engine();
	}

	void shutdown() {
		s_State.reset();
	}

	void bind_engine() {
		if (!s_State) return;

		// ===================================================================
		// 1. MATH BINDINGS
		// ===================================================================
		s_State->new_usertype<Vector3>("Vector3",
			sol::constructors<Vector3(), Vector3(float, float, float)>(),
			sol::call_constructor, sol::constructors<Vector3(), Vector3(float, float, float)>(),
			"x", &Vector3::x,
			"y", &Vector3::y,
			"z", &Vector3::z,

			sol::meta_function::addition, [](const Vector3& a, const Vector3& b) { return Vector3Add(a, b); },
			sol::meta_function::subtraction, [](const Vector3& a, const Vector3& b) { return Vector3Subtract(a, b); },
			sol::meta_function::multiplication, sol::overload(
				[](const Vector3& v, float s) { return Vector3Scale(v, s); },
				[](float s, const Vector3& v) { return Vector3Scale(v, s); }),
			sol::meta_function::division, [](const Vector3& v, float s) { return Vector3Scale(v, 1.0f / s); },
			sol::meta_function::unary_minus, [](const Vector3& v) { return Vector3Negate(v); },
			sol::meta_function::equal_to, [](const Vector3& a, const Vector3& b) { return Vector3Equals(a, b) != 0; },
			sol::meta_function::to_string, [](const Vector3& v) {
				char buf[64];
				std::snprintf(buf, sizeof(buf), "(%.3f, %.3f, %.3f)", v.x, v.y, v.z);
				return std::string(buf);
			},

			"length", [](const Vector3& v) { return Vector3Length(v); },
			"length_sq", [](const Vector3& v) { return Vector3LengthSqr(v); },
			"normalized", [](const Vector3& v) { return Vector3Normalize(v); },
			"dot", [](const Vector3& a, const Vector3& b) { return Vector3DotProduct(a, b); },
			"cross", [](const Vector3& a, const Vector3& b) { return Vector3CrossProduct(a, b); },
			"distance", [](const Vector3& a, const Vector3& b) { return Vector3Distance(a, b); },
			"lerp", [](const Vector3& a, const Vector3& b, float t) { return Vector3Lerp(a, b, t); }
		);

		s_State->new_usertype<raytrail::Color>("Color",
			sol::constructors<raytrail::Color(), raytrail::Color(std::uint8_t, std::uint8_t, std::uint8_t), raytrail::Color(std::uint8_t, std::uint8_t, std::uint8_t, std::uint8_t)>(),
			sol::call_constructor, sol::constructors<raytrail::Color(), raytrail::Color(std::uint8_t, std::uint8_t, std::uint8_t), raytrail::Color(std::uint8_t, std::uint8_t, std::uint8_t, std::uint8_t)>(),
			"r", &raytrail::Color::r,
			"g", &raytrail::Color::g,
			"b", &raytrail::Color::b,
			"a", &raytrail::Color::a
		);

		// ===================================================================
		// 2. COMPONENT BINDINGS
		// ===================================================================
		s_State->new_usertype<raytrail::components::TransformComponent>("TransformComponent",
			// Allow Lua to create new Transforms
			sol::constructors<raytrail::components::TransformComponent()>(),

			// Map the C++ Vector3 structs to Lua
			"position", &raytrail::components::TransformComponent::position,
			"rotation", &raytrail::components::TransformComponent::rotation,
			"scale", &raytrail::components::TransformComponent::scale
		);

		s_State->new_usertype<raytrail::components::MaterialComponent>("MaterialComponent",
			sol::no_constructor,
			"albedo", &raytrail::components::MaterialComponent::albedo,
			"roughness", &raytrail::components::MaterialComponent::roughness,
			"metallic", &raytrail::components::MaterialComponent::metallic,
			"emission_power", &raytrail::components::MaterialComponent::emission_power,
			"transmission", &raytrail::components::MaterialComponent::transmission,
			"ior", &raytrail::components::MaterialComponent::ior,
			"tint_strength", &raytrail::components::MaterialComponent::tint_strength
		);

		s_State->new_usertype<raytrail::components::LightComponent>("LightComponent",
			sol::no_constructor,
			"color", &raytrail::components::LightComponent::color,
			"intensity", &raytrail::components::LightComponent::intensity,
			"radius", &raytrail::components::LightComponent::radius,
			"enabled", &raytrail::components::LightComponent::enabled
		);

		s_State->new_usertype<raytrail::components::DirectionalLightComponent>("DirectionalLightComponent",
			sol::no_constructor,
			"color", &raytrail::components::DirectionalLightComponent::color,
			"intensity", &raytrail::components::DirectionalLightComponent::intensity,
			"angular_radius", &raytrail::components::DirectionalLightComponent::angular_radius,
			"enabled", &raytrail::components::DirectionalLightComponent::enabled
		);

		s_State->new_usertype<raytrail::components::CameraComponent>("CameraComponent",
			sol::no_constructor,
			"target", &raytrail::components::CameraComponent::target,
			"up", &raytrail::components::CameraComponent::up,
			"fov", &raytrail::components::CameraComponent::fov,
			"active", &raytrail::components::CameraComponent::active
		);

		// ===================================================================
		// 3. ENTITY BINDINGS
		// ===================================================================
		s_State->new_usertype<raytrail::Entity>("Entity",
			sol::no_constructor,
			"is_valid", &raytrail::Entity::is_valid,
			"destroy", &raytrail::Entity::destroy,
			"get_id", &raytrail::Entity::get_id,

			"get_name", [](raytrail::Entity& e) -> std::string {
				if (!e.is_valid()) return "";
				auto* tag = e.try_get_component<raytrail::components::TagComponent>();
				return tag ? tag->name : "";
			},

			"set_name", [](raytrail::Entity& e, const std::string& name) {
				if (!e.is_valid()) return;
				if (auto* tag = e.try_get_component<raytrail::components::TagComponent>()) tag->name = name;
				else e.add_component<raytrail::components::TagComponent>({ name });
			},

			// --- component access (nil when the component is missing) ---

			"get_transform", [](raytrail::Entity& e) -> raytrail::components::TransformComponent* {
				// Dead entities answer nil — that's the documented contract (scripts
				// hold handles across frames and check them), not an error worth
				// logging at frame rate.
				if (!e.is_valid()) return nullptr;
				return e.try_get_component<raytrail::components::TransformComponent>();
			},

			"get_material", [](raytrail::Entity& e) -> raytrail::components::MaterialComponent* {
				if (!e.is_valid()) return nullptr;
				return e.try_get_component<raytrail::components::MaterialComponent>();
			},

			"get_light", [](raytrail::Entity& e) -> raytrail::components::LightComponent* {
				if (!e.is_valid()) return nullptr;
				return e.try_get_component<raytrail::components::LightComponent>();
			},

			"get_directional_light", [](raytrail::Entity& e) -> raytrail::components::DirectionalLightComponent* {
				if (!e.is_valid()) return nullptr;
				return e.try_get_component<raytrail::components::DirectionalLightComponent>();
			},

			"get_camera", [](raytrail::Entity& e) -> raytrail::components::CameraComponent* {
				if (!e.is_valid()) return nullptr;
				return e.try_get_component<raytrail::components::CameraComponent>();
			},

			// First-person look: aims the entity's Camera from yaw/pitch (degrees)
			// using the entity's own position as the eye — the same convention as
			// the editor fly-camera, so a player entity with a Camera becomes an FPS
			// camera in one call per frame. Pitch is clamped to avoid flipping over
			// the poles. No-op without both a Transform and a Camera.
			"set_look", [](raytrail::Entity& ent, float yaw_deg, float pitch_deg) {
				if (!ent.is_valid()) return;
				auto* t = ent.try_get_component<raytrail::components::TransformComponent>();
				auto* c = ent.try_get_component<raytrail::components::CameraComponent>();
				if (!t || !c) return;
				pitch_deg = std::clamp(pitch_deg, -89.9f, 89.9f);
				float yaw = yaw_deg * DEG2RAD;
				float pitch = pitch_deg * DEG2RAD;
				float cp = std::cos(pitch);
				// World-space eye: when the camera is a child (parented at eye
				// height to a moving player) its `position` is the local offset, so
				// aim from the world position the renderer will actually use.
				Vector3 eye = t->world_position();
				// Place the target far down the view ray, not one unit ahead. The
				// eye read here is one frame stale (this runs before physics moves
				// the body), while the renderer uses the up-to-date eye; with a
				// near target that mismatch tilts the view a few degrees while
				// moving and snaps straight on stop. A distant target makes the
				// sub-frame eye shift angularly negligible — no "bump".
				const float kFar = 1000.0f;
				c->target = {
					eye.x + std::sin(yaw) * cp * kFar,
					eye.y + std::sin(pitch) * kFar,
					eye.z + std::cos(yaw) * cp * kFar
				};
			},

			// --- physics (all no-ops unless the simulation is running and the
			//     entity has a RigidBody + collider) ---

			"set_velocity", [](raytrail::Entity& ent, float x, float y, float z) {
				if (!ent.is_valid()) return;
				raytrail::physics::set_linear_velocity(ent.get_id(), x, y, z);
			},

			"set_local_velocity", [](raytrail::Entity& ent, float x, float y, float z) {
				if (!ent.is_valid()) return;
				raytrail::physics::set_local_linear_velocity(ent.get_id(), x, y, z);
			},

			"get_velocity", [](raytrail::Entity& ent) -> Vector3 {
				if (!ent.is_valid()) return { 0.0f, 0.0f, 0.0f };
				return raytrail::physics::get_linear_velocity(ent.get_id());
			},

			"apply_impulse", [](raytrail::Entity& ent, float x, float y, float z) {
				if (!ent.is_valid()) return;
				raytrail::physics::apply_impulse(ent.get_id(), x, y, z);
			},

			"set_angular_velocity", [](raytrail::Entity& ent, float x, float y, float z) {
				if (!ent.is_valid()) return;
				raytrail::physics::set_angular_velocity(ent.get_id(), x, y, z);
			},

			// Moves the transform AND the Jolt body (when one exists), so a
			// physics entity doesn't snap back on the next simulation step.
			"teleport", [](raytrail::Entity& ent, float x, float y, float z) {
				if (!ent.is_valid()) return;
				if (auto* t = ent.try_get_component<raytrail::components::TransformComponent>()) {
					t->position = { x, y, z };
					t->is_dirty = true;
				}
				raytrail::physics::teleport_body(ent.get_id(), x, y, z);
			},

			"add_offset", [](raytrail::Entity& ent, float x, float y, float z) {
				if (!ent.is_valid()) return;
				auto* t = ent.try_get_component<raytrail::components::TransformComponent>();
				if (t) {
					t->position.x += x;
					t->position.y += y;
					t->position.z += z;
				}
			},

			// --- audio (consumed by the audio system the same frame) ---

			"play_sound", [](raytrail::Entity& ent) {
				if (!ent.is_valid()) return;
				auto* audio = ent.try_get_component<raytrail::components::AudioSourceComponent>();
				if (audio) {
					audio->trigger_play = true;
				}
			},

			"play_music", [](raytrail::Entity& ent) {
				if (!ent.is_valid()) return;
				if (auto* m = ent.try_get_component<raytrail::components::BackgroundMusicComponent>()) m->trigger_play = true;
			},

			"stop_music", [](raytrail::Entity& ent) {
				if (!ent.is_valid()) return;
				if (auto* m = ent.try_get_component<raytrail::components::BackgroundMusicComponent>()) m->trigger_stop = true;
			},

			"pause_music", [](raytrail::Entity& ent) {
				if (!ent.is_valid()) return;
				if (auto* m = ent.try_get_component<raytrail::components::BackgroundMusicComponent>()) m->trigger_pause = true;
			},

			"resume_music", [](raytrail::Entity& ent) {
				if (!ent.is_valid()) return;
				if (auto* m = ent.try_get_component<raytrail::components::BackgroundMusicComponent>()) m->trigger_resume = true;
			}
		);

		// ===================================================================
		// 4. SCENE BINDINGS
		// ===================================================================
		sol::table scene_table = s_State->create_named_table("Scene");

		// First alive entity whose Tag matches, or nil.
		scene_table.set_function("find", [](const std::string& name) -> std::optional<raytrail::Entity> {
			auto& reg = raytrail::get_registry();
			for (auto [e, tag] : reg.view<raytrail::components::TagComponent>()) {
				if (tag.name == name && reg.is_alive(e))
					return reg.get_entity(e);
			}
			return std::nullopt;
		});

		// Every alive entity whose Tag matches, as an array-style table.
		scene_table.set_function("find_all", [](const std::string& name) {
			auto& reg = raytrail::get_registry();
			sol::table result = s_State->create_table();
			int n = 1;
			for (auto [e, tag] : reg.view<raytrail::components::TagComponent>()) {
				if (tag.name == name && reg.is_alive(e))
					result[n++] = reg.get_entity(e);
			}
			return result;
		});

		// A fresh empty entity (Tag + Transform), like the editor's Create Entity.
		scene_table.set_function("create", [](const std::string& name) -> raytrail::Entity {
			auto& reg = raytrail::get_registry();
			auto e = reg.create_entity();
			reg.add_component<raytrail::components::TagComponent>(e.get_id(), { name });
			reg.add_component<raytrail::components::TransformComponent>(e.get_id(), {});
			return e;
		});

		// Clones an existing entity — the poor man's prefab: keep a template
		// entity in the scene and spawn copies of it. The clone joins the
		// source's parent but never adopts its children (same rule as the
		// editor's Duplicate), and becomes physical immediately when the
		// simulation is running.
		scene_table.set_function("spawn", [](raytrail::Entity& src) -> std::optional<raytrail::Entity> {
			if (!src.is_valid()) {
				raytrail::logger::error("Scene.spawn: the source entity is invalid");
				return std::nullopt;
			}
			auto& reg = raytrail::get_registry();
			auto clone = reg.create_entity();
			raytrail::ecs::clone_entity(reg, src.get_id(), clone.get_id());

			if (auto* t = reg.try_get_component<raytrail::components::TransformComponent>(clone.get_id())) {
				t->children.clear();
				if (t->parent != raytrail::entity::null) {
					if (auto* p = reg.try_get_component<raytrail::components::TransformComponent>(t->parent))
						p->add_child(clone.get_id());
					else
						t->parent = raytrail::entity::null;
				}
				t->is_dirty = true;
			}

			raytrail::physics::add_body(reg, clone.get_id());
			return clone;
		});

		// Deferred scene switch: applied by the engine at the end of the frame.
		scene_table.set_function("load", [](const std::string& path) {
			raytrail::scene_manager::request_load(path);
		});

		// ===================================================================
		// 5. PHYSICS BINDINGS
		// ===================================================================
		sol::table physics_table = s_State->create_named_table("Physics");

		// Closest hit as a table {entity, point, normal, distance}, or nil.
		// Only sees physics bodies (RigidBody + collider), and only in play mode.
		physics_table.set_function("raycast",
			[](const Vector3& origin, const Vector3& direction, sol::optional<float> max_distance) -> sol::object {
				raytrail::physics::RaycastHit hit = raytrail::physics::raycast(origin, direction, max_distance.value_or(1000.0f));
				if (!hit.hit) return sol::make_object(*s_State, sol::lua_nil);

				sol::table t = s_State->create_table();
				t["entity"] = raytrail::get_registry().get_entity(hit.entity);
				t["point"] = hit.point;
				t["normal"] = hit.normal;
				t["distance"] = hit.distance;
				return sol::make_object(*s_State, t);
			});

		// ===================================================================
		// 6. INPUT BINDINGS
		// ===================================================================
		sol::table input_table = s_State->create_named_table("Input");

		input_table.set_function("action_down", &raytrail::input::action_down);
		input_table.set_function("action_pressed", &raytrail::input::action_pressed);
		input_table.set_function("action_released", &raytrail::input::action_released);
		input_table.set_function("axis_value", &raytrail::input::axis_value);

		// Cursor capture for mouse-look. lock_cursor hides + centers the cursor so
		// the mouse delta (LookX/LookY) keeps flowing without the pointer leaving
		// the window — call it when an FPS starts, unlock_cursor for menus/pause.
		// (The editor force-unlocks on Stop, so a locked cursor can't get stranded.)
		input_table.set_function("lock_cursor", &raytrail::input::lock_cursor);
		input_table.set_function("unlock_cursor", &raytrail::input::unlock_cursor);

		// ===================================================================
		// 7. ENGINE BINDINGS
		// ===================================================================
		sol::table engine_table = s_State->create_named_table("Engine");

		// Ends the game session. What that means is the front-end's call:
		// the game runtime closes, the editor stops play mode.
		engine_table.set_function("quit", []() {
			raytrail::get_event_bus().publish<raytrail::events::QuitRequestedEvent>();
		});

		// Seconds since the application started.
		engine_table.set_function("time", []() {
			return raytrail::time::elapsed();
		});

		engine_table.set_function("warn", [](const std::string& msg) { raytrail::logger::warn("[LUA] " + msg); });
		engine_table.set_function("error", [](const std::string& msg) { raytrail::logger::error("[LUA] " + msg); });
	}

	sol::state& get_state() {
		if (!s_State) {
			raytrail::logger::error("scripting::get_state() called before init() — aborting");
			std::abort();
		}
		return *s_State;
	}

} // namespace raytrail::scripting