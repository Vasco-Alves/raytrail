#include "raytrail/scene/environment.hpp"

#include <raytrail/ecs/ecs.hpp>

#include <nlohmann/json.hpp>

namespace raytrail::scene {

	Vector3 sky_radiance(const Environment& env, const Vector3& dir) {
		// Height from -1 (straight down) to 1 (straight up), as 0 to 1: the
		// horizon colour fades into the zenith's all the way up.
		const float t = 0.5f * (dir.y + 1.0f);
		return {
			((1.0f - t) * env.horizon.x + t * env.zenith.x) * env.intensity,
			((1.0f - t) * env.horizon.y + t * env.zenith.y) * env.intensity,
			((1.0f - t) * env.horizon.z + t * env.zenith.z) * env.intensity
		};
	}

	const Environment& environment(Registry& reg) {
		for (auto [e, env] : reg.view<Environment>()) {
			(void)e;
			return env;
		}
		static const Environment kDefault{};
		return kDefault;
	}

	raytrail::Entity environment_entity(Registry& reg) {
		for (auto [e, env] : reg.view<Environment>()) {
			(void)env;
			return reg.get_entity(e);
		}
		raytrail::Entity e = reg.create_entity();
		e.add_component(Environment{});
		return e;
	}

	Environment& edit_environment(Registry& reg) {
		return environment_entity(reg).get_component<Environment>();
	}

	void set_environment(Registry& reg, const Environment& env) {
		bool kept = false;
		for (auto [e, current] : reg.view<Environment>()) {
			(void)e;
			kept = true;
			break;
		}
		if (!kept && env == Environment{}) return;
		edit_environment(reg) = env;
	}

	namespace {
		nlohmann::ordered_json vec3(const Vector3& v) { return nlohmann::ordered_json::array({ v.x, v.y, v.z }); }

		// Three numbers, or `fallback` when they aren't there (or aren't numbers).
		Vector3 read_vec3(const nlohmann::ordered_json& j, const char* key, const Vector3& fallback) {
			const auto it = j.find(key);
			if (it == j.end() || !it->is_array() || it->size() != 3) return fallback;
			for (const auto& n : *it) if (!n.is_number()) return fallback;
			return { (*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>() };
		}

		float read_float(const nlohmann::ordered_json& j, const char* key, float fallback) {
			const auto it = j.find(key);
			return it != j.end() && it->is_number() ? it->get<float>() : fallback;
		}
	}

	nlohmann::ordered_json environment_to_json(const Environment& env) {
		nlohmann::ordered_json j;
		j["horizon"] = vec3(env.horizon);
		j["zenith"] = vec3(env.zenith);
		j["map"] = env.map;
		j["rotation"] = env.rotation;
		j["intensity"] = env.intensity;
		j["ambient"] = env.ambient;
		return j;
	}

	Environment environment_from_json(const nlohmann::ordered_json& j) {
		Environment env;
		if (!j.is_object()) return env;
		env.horizon = read_vec3(j, "horizon", env.horizon);
		env.zenith = read_vec3(j, "zenith", env.zenith);
		if (const auto it = j.find("map"); it != j.end() && it->is_string()) env.map = it->get<std::string>();
		env.rotation = read_float(j, "rotation", env.rotation);
		env.intensity = read_float(j, "intensity", env.intensity);
		env.ambient = read_float(j, "ambient", env.ambient);
		return env;
	}

} // namespace raytrail::scene
