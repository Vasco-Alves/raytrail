#include "raytrail/systems/script_system.hpp"

#include <iostream>
#include <filesystem>
#include <unordered_map>
#include <vector>

#include "raytrail/core/engine.hpp"
#include "raytrail/ecs/script_component.hpp"
#include "raytrail/scripting/script_manager.hpp"
#include "raytrail/systems/physics_system.hpp"
#include "raytrail/core/vfs.hpp"
#include "raytrail/core/logger.hpp"
#include <raytrail/ecs/ecs.hpp>

namespace raytrail::systems {

	static float s_FileCheckTimer = 0.0f;

	// Reused across frames to snapshot the script entities before updating them
	// (see script_update) without re-allocating every frame.
	static std::vector<raytrail::entity::entity_id> s_script_entities;

	// (Re)captures the script's callable surface from its environment — shared by
	// first-time initialization and hot-reload so they can't drift apart.
	static void cache_script_functions(raytrail::components::ScriptInstance& script) {
		script.update_fn = script.env["update"];
		script.on_collision_enter_fn = script.env["on_collision_enter"];
		script.on_collision_exit_fn = script.env["on_collision_exit"];
		script.runtime_error_logged = false; // a fresh (re)load gets a fresh report
	}

	// Logs a script's runtime error once; repeats are suppressed until the file
	// is edited (hot-reload resets the flag) so a broken update() doesn't flood
	// the console at frame rate.
	static void report_runtime_error(raytrail::components::ScriptInstance& script, const char* where, const sol::error& err) {
		if (script.runtime_error_logged) return;
		script.runtime_error_logged = true;
		raytrail::logger::error("Runtime Error in " + script.path + " (" + where + "):\n" + err.what()
			+ "\n(further errors from this script are suppressed until it is edited)");
	}

	void script_update(float dt) {
		auto& reg = raytrail::get_registry();
		sol::state& lua = raytrail::scripting::get_state();

		s_FileCheckTimer += dt;
		bool should_check_files = false;
		if (s_FileCheckTimer >= 0.5f) {
			should_check_files = true;
			s_FileCheckTimer = 0.0f;
		}

		// Only allocate the map if checking files this frame
		std::unordered_map<std::string, std::filesystem::file_time_type> cached_timestamps;

		// Snapshot the script entities up front: a script's start()/update() can
		// spawn or destroy entities, which mutates (and may reallocate) the
		// ScriptComponent pool mid-iteration. Iterating ids off a snapshot keeps
		// us off invalidated storage; entities created this frame run next frame.
		s_script_entities.clear();
		for (auto [e, sc] : reg.view<raytrail::components::ScriptComponent>()) {
			(void)sc;
			s_script_entities.push_back(e);
		}

		for (raytrail::entity::entity_id e : s_script_entities) {
			auto* script_comp = reg.try_get_component<raytrail::components::ScriptComponent>(e);
			if (!script_comp) continue;

			for (auto& script : script_comp->scripts) {

				// ==========================================
				// 1. FIRST-TIME INITIALIZATION
				// ==========================================
				if (!script.started) {
					std::string physical_path = raytrail::vfs::resolve(script.path);

					// ONLY hit the hard drive if we are initializing it for the first time
					if (!std::filesystem::exists(physical_path)) continue;

					script.env = sol::environment(lua, sol::create, lua.globals());

					try {
						lua.script_file(physical_path, script.env);

						sol::protected_function start_fn = script.env["start"];
						if (start_fn.valid()) {
							start_fn(reg.get_entity(e));
						}

						cache_script_functions(script);
						script.last_modified = std::filesystem::last_write_time(physical_path);

					} catch (const sol::error& err) {
						raytrail::logger::error("Failed to load " + script.path + ":\n" + err.what());
					}
					script.started = true;
				}

				// ==========================================
				// 2. HOT-RELOAD LOGIC
				// ==========================================
				if (script.started && should_check_files) {

					std::string physical_path = raytrail::vfs::resolve(script.path);

					// ONLY hit the hard drive if the 0.5s timer told us to check for updates
					if (!std::filesystem::exists(physical_path)) continue;

					std::filesystem::file_time_type current_time;

					if (cached_timestamps.find(physical_path) != cached_timestamps.end()) {
						current_time = cached_timestamps[physical_path];
					} else {
						current_time = std::filesystem::last_write_time(physical_path);
						cached_timestamps[physical_path] = current_time;
					}

					if (current_time > script.last_modified) {
						raytrail::logger::info("Hot-Reloading: " + script.path);

						try {
							lua.script_file(physical_path, script.env);
							cache_script_functions(script);
							script.last_modified = current_time;
						} catch (const sol::error& err) {
							raytrail::logger::error("Syntax Error in " + script.path + ":\n" + err.what());
							script.last_modified = current_time;
						}
					}
				}

				// ==========================================
				// 3. THE ACTUAL UPDATE LOOP
				// ==========================================
				// Notice how this loop does ZERO string comparisons and ZERO disk reads!
				if (script.started && script.update_fn.valid()) {
					auto result = script.update_fn(reg.get_entity(e), dt);

					if (!result.valid()) {
						sol::error err = result;
						report_runtime_error(script, "update", err);
					}
				}
			}
		}
	}

	// Calls one side of a contact event: every script on `self_id` that defines
	// the matching callback gets (self, other). The other entity may already be
	// dead (a body removal reports its last contacts one step later) — its handle
	// is passed anyway and simply answers is_valid() == false.
	static void dispatch_collision_side(raytrail::Registry& reg,
		raytrail::entity::entity_id self_id, raytrail::entity::entity_id other_id, bool entered) {
		if (!reg.is_alive(self_id)) return;
		auto* sc = reg.try_get_component<raytrail::components::ScriptComponent>(self_id);
		if (!sc) return;

		raytrail::Entity self = reg.get_entity(self_id);
		raytrail::Entity other = reg.get_entity(other_id);

		for (auto& script : sc->scripts) {
			if (!script.started) continue;
			auto& fn = entered ? script.on_collision_enter_fn : script.on_collision_exit_fn;
			if (!fn.valid()) continue;

			auto result = fn(self, other);
			if (!result.valid()) {
				sol::error err = result;
				report_runtime_error(script, entered ? "on_collision_enter" : "on_collision_exit", err);
			}
		}
	}

	void script_dispatch_collisions() {
		std::vector<raytrail::physics::ContactEvent> events = raytrail::physics::consume_contact_events();
		if (events.empty()) return;

		auto& reg = raytrail::get_registry();
		for (const auto& ev : events) {
			dispatch_collision_side(reg, ev.a, ev.b, ev.entered);
			dispatch_collision_side(reg, ev.b, ev.a, ev.entered);
		}
	}
}