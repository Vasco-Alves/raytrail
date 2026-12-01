#pragma once

// Animation system, Stage 2: a camera track + any number of entity tracks.
//
// A keyframe is a snapshot at a point in time; frames BETWEEN keyframes are
// interpolated, so keyframes are authored anchors, not discrete steps.
//
// Entity tracks animate whole components, captured and re-applied through the
// engine component registry (raytrail::ecs). A key stores the component's scene-JSON
// snapshot; evaluation lerps every numeric field between the surrounding keys
// and loads the blended snapshot back onto the entity. That makes any
// *data-only* component animatable with zero per-component code (asset-backed
// components like Model/Audio would re-acquire handles every frame, so the
// panel restricts tracks to a safe whitelist).
//
// Entities are referenced by id in memory and by Tag name in the sidecar file
// (ids are not stable across scene loads); tracks re-resolve by name on load.
//
// Four more tracks drive the path inspector (Render mode): the Trail View's
// camera, how far the inspected path has played back, how many of its
// samples show, and how far a ray's BVH walk has played back. Another the raytracer's Light by bounce view, for the image
// building up bounce by bounce. And the animation has a speed: 0.5 plays,
// previews and renders it in twice the time.

#include "editor/panels/path_view.hpp"

#include <raylib.h>
#include <nlohmann/json.hpp>
#include <raytrail/ecs/ecs.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/component_registry.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace editor {

	// =========================================================================
	// CAMERA TRACK
	// =========================================================================
	struct CameraKeyframe {
		float time = 0.0f;              // seconds on the timeline
		Vector3 position{ 0.0f, 5.0f, 10.0f };
		Vector3 target{ 0.0f, 0.0f, 0.0f };
		float fov = 45.0f;
		// Render settings that animate well (brightness ramps, focus pulls).
		float exposure = 0.6f;
		float aperture = 0.0f;
		float focus_distance = 10.0f;
		int easing = 1;                 // 0 = linear, 1 = smooth (ease in/out)
	};

	// Pushes an evaluated camera keyframe onto the live camera + raytracer.
	inline void apply_keyframe(const CameraKeyframe& k,
		raytrail::components::TransformComponent& cam_transform,
		raytrail::components::CameraComponent& camera,
		raytrail::systems::RaytracerSystem& raytracer) {
		cam_transform.position = k.position;
		camera.target = k.target;
		camera.fov = k.fov;
		raytracer.exposure = k.exposure;
		raytracer.aperture = k.aperture;
		raytracer.focus_distance = k.focus_distance;
	}

	// =========================================================================
	// ENVIRONMENT TRACK — the scene's sky + ambient over time (sunsets, sky
	// ramps, ambient fades). Captured from the scene's environment (Raytracer
	// Settings > Environment), exactly like camera keys capture the live camera,
	// and applied back onto it, as entity tracks are onto their components.
	// =========================================================================
	struct EnvironmentKeyframe {
		float time = 0.0f;
		int easing = 1;            // 0 = linear, 1 = smooth (ease in/out)
		float ambient_strength = 0.03f;
		Vector3 sky_horizon{ 1.0f, 1.0f, 1.0f };
		Vector3 sky_zenith{ 0.5f, 0.7f, 1.0f };
		float sky_intensity = 1.0f;
		float sky_rotation = 0.0f; // degrees, the map's turn (a sky turning over time; any number of turns)
	};

	// The key's sky, with the rest of `env` as it is (its map, if it has one).
	inline raytrail::scene::Environment keyed_environment(const EnvironmentKeyframe& k, raytrail::scene::Environment env) {
		env.ambient = k.ambient_strength;
		env.horizon = k.sky_horizon;
		env.zenith = k.sky_zenith;
		env.intensity = k.sky_intensity;
		env.rotation = k.sky_rotation;
		return env;
	}

	// Puts the key's sky on the scene's environment (as an animation does, not an
	// edit: the scene isn't marked changed, as entity tracks don't mark it).
	inline void apply_environment(const EnvironmentKeyframe& k, raytrail::Registry& reg) {
		raytrail::scene::set_environment(reg, keyed_environment(k, raytrail::scene::environment(reg)));
	}

	// =========================================================================
	// LIGHT BY BOUNCE TRACK — the raytracer's Light by bounce view over time:
	// the image building up bounce by bounce. Its keys put the View on Light
	// by bounce. Between two keys the bounce blends, so the next bounce fades
	// in (or a bounce shown alone fades into the next); whether one bounce
	// shows alone holds from a key to the next.
	// =========================================================================
	struct LightBounceKeyframe {
		float time = 0.0f;
		int easing = 1;
		float bounce = 1.0f;   // up to this bounce, or this bounce alone
		bool only = false;
	};

	inline void apply_light_bounce(const LightBounceKeyframe& k, raytrail::systems::RaytracerSystem& raytracer) {
		raytracer.debug_view = raytrail::systems::DebugView::LightByBounce;
		raytracer.light_bounce = k.bounce;
		raytracer.light_bounce_only = k.only;
	}

	// =========================================================================
	// PATH INSPECTOR TRACKS: captured from the live panels, as camera keys are
	// from the live camera.
	// =========================================================================
	struct TrailCameraKeyframe {  // the Trail View's orbit camera
		float time = 0.0f;
		int easing = 1;
		OrbitCamera camera;
	};
	struct PlaybackKeyframe {     // how much of the inspected path shows
		float time = 0.0f;
		int easing = 1;
		float progress = 1.0f;    // 0: nothing yet, 1: the whole path
	};
	struct SamplesKeyframe {      // how many of its samples are drawn, faint
		float time = 0.0f;
		int easing = 1;
		float count = 32.0f;      // blended between keys, rounded when applied
	};

	// The keys around time t, and how far from the first to the second
	// (eased into the second), clamped to the track's ends. False for an
	// empty track. For any key type with `time` and `easing`.
	template <class Key>
	bool bracket(const std::vector<Key>& keys, float t, const Key*& a, const Key*& b, float& u) {
		if (keys.empty()) return false;
		u = 0.0f;
		if (keys.size() == 1 || t <= keys.front().time) { a = b = &keys.front(); return true; }
		if (t >= keys.back().time) { a = b = &keys.back(); return true; }
		size_t i = 1;
		while (i < keys.size() && keys[i].time < t) ++i;
		a = &keys[i - 1];
		b = &keys[i];
		const float span = b->time - a->time;
		u = span > 1e-6f ? (t - a->time) / span : 1.0f;
		if (b->easing == 1) u = u * u * (3.0f - 2.0f * u); // smoothstep into b
		return true;
	}

	template <class Key>
	void sort_by_time(std::vector<Key>& keys) {
		std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
	}

	// =========================================================================
	// JSON INTERPOLATION — numbers lerp, objects recurse, everything else
	// holds the earlier key's value until the next key takes over.
	// =========================================================================
	inline nlohmann::json lerp_json(const nlohmann::json& a, const nlohmann::json& b, float u) {
		if (a.is_number() && b.is_number()) {
			double x = a.get<double>();
			double y = b.get<double>();
			return x + (y - x) * (double)u;
		}
		if (a.is_object() && b.is_object()) {
			nlohmann::json out = a;
			for (auto& [key, val] : out.items()) {
				if (b.contains(key)) out[key] = lerp_json(val, b[key], u);
			}
			return out;
		}
		return (u < 0.5f) ? a : b;
	}

	// =========================================================================
	// ENTITY TRACK — one animated component on one entity
	// =========================================================================
	struct EntityKey {
		float time = 0.0f;
		int easing = 1;            // 0 = linear, 1 = smooth (ease in/out)
		nlohmann::json value;      // component snapshot (raytrail::ecs save format)
	};

	struct EntityTrack {
		raytrail::entity::entity_id entity = raytrail::entity::null; // live id (session only)
		std::string entity_name;   // Tag name — used by the sidecar + display
		std::string component;     // registry meta name, e.g. "Material"
		std::vector<EntityKey> keys;

		void sort_keys() {
			std::stable_sort(keys.begin(), keys.end(),
				[](const EntityKey& a, const EntityKey& b) { return a.time < b.time; });
		}

		// Blended component snapshot at time t, clamped to the track's ends.
		nlohmann::json evaluate(float t) const {
			if (keys.empty()) return nlohmann::json::object();
			if (keys.size() == 1 || t <= keys.front().time) return keys.front().value;
			if (t >= keys.back().time) return keys.back().value;

			size_t i = 1;
			while (i < keys.size() && keys[i].time < t) ++i;
			const EntityKey& a = keys[i - 1];
			const EntityKey& b = keys[i];

			float span = b.time - a.time;
			float u = (span > 1e-6f) ? (t - a.time) / span : 1.0f;
			if (b.easing == 1) u = u * u * (3.0f - 2.0f * u); // smoothstep into b

			return lerp_json(a.value, b.value, u);
		}
	};

	// =========================================================================
	// SCENE ANIMATION — the camera track plus all entity tracks
	// =========================================================================
	class SceneAnimation {
	public:
		std::vector<CameraKeyframe> keys; // camera track
		std::vector<EnvironmentKeyframe> env_keys; // environment (sky/ambient) track
		std::vector<EntityTrack> entity_tracks;
		std::vector<TrailCameraKeyframe> trail_keys;   // the Trail View's camera
		std::vector<PlaybackKeyframe> playback_keys;   // the inspected path's playback
		std::vector<SamplesKeyframe> samples_keys;     // its faint samples
		std::vector<PlaybackKeyframe> walk_keys;       // a ray's BVH walk, as far as it has played back
		std::vector<LightBounceKeyframe> light_keys;   // the Light by bounce view
		// How fast it plays, previews and renders: 2 in half the time, 0.5 in twice.
		float speed = 1.0f;

		bool empty() const {
			return keys.empty() && env_keys.empty() && entity_tracks.empty()
				&& trail_keys.empty() && playback_keys.empty() && samples_keys.empty() && light_keys.empty() && walk_keys.empty();
		}

		// The timeline's length, in timeline seconds.
		float duration() const {
			float d = keys.empty() ? 0.0f : keys.back().time;
			if (!env_keys.empty()) d = std::max(d, env_keys.back().time);
			for (const auto& tr : entity_tracks)
				if (!tr.keys.empty()) d = std::max(d, tr.keys.back().time);
			if (!trail_keys.empty()) d = std::max(d, trail_keys.back().time);
			if (!playback_keys.empty()) d = std::max(d, playback_keys.back().time);
			if (!samples_keys.empty()) d = std::max(d, samples_keys.back().time);
			if (!walk_keys.empty()) d = std::max(d, walk_keys.back().time);
			if (!light_keys.empty()) d = std::max(d, light_keys.back().time);
			return d;
		}
		// How long it lasts when played, at its speed.
		float play_duration() const { return duration() / std::max(speed, 1e-3f); }

		// Something actually moves: at least one track with two or more keys.
		bool is_renderable() const {
			if (duration() <= 0.0f) return false;
			if (keys.size() >= 2 || env_keys.size() >= 2) return true;
			if (trail_keys.size() >= 2 || playback_keys.size() >= 2 || samples_keys.size() >= 2 || walk_keys.size() >= 2) return true;
			if (light_keys.size() >= 2) return true;
			for (const auto& tr : entity_tracks)
				if (tr.keys.size() >= 2) return true;
			return false;
		}

		// The inspector tracks at time t, clamped to their ends (callers check
		// that the track has keys).
		OrbitCamera evaluate_trail(float t) const {
			const TrailCameraKeyframe* a = nullptr;
			const TrailCameraKeyframe* b = nullptr;
			float u = 0.0f;
			return bracket(trail_keys, t, a, b, u) ? blend_orbit(a->camera, b->camera, u) : OrbitCamera{};
		}
		float evaluate_playback(float t) const {
			const PlaybackKeyframe* a = nullptr;
			const PlaybackKeyframe* b = nullptr;
			float u = 0.0f;
			return bracket(playback_keys, t, a, b, u) ? std::lerp(a->progress, b->progress, u) : 1.0f;
		}
		float evaluate_samples(float t) const {
			const SamplesKeyframe* a = nullptr;
			const SamplesKeyframe* b = nullptr;
			float u = 0.0f;
			return bracket(samples_keys, t, a, b, u) ? std::lerp(a->count, b->count, u) : 32.0f;
		}
		float evaluate_walk(float t) const {
			const PlaybackKeyframe* a = nullptr;
			const PlaybackKeyframe* b = nullptr;
			float u = 0.0f;
			return bracket(walk_keys, t, a, b, u) ? std::lerp(a->progress, b->progress, u) : 1.0f;
		}
		// The Light by bounce view at time t (callers check that the track has keys).
		LightBounceKeyframe evaluate_light(float t) const {
			const LightBounceKeyframe* a = nullptr;
			const LightBounceKeyframe* b = nullptr;
			float u = 0.0f;
			if (!bracket(light_keys, t, a, b, u)) return {};
			LightBounceKeyframe k = *a;
			k.time = t;
			k.bounce = std::lerp(a->bounce, b->bounce, u);
			k.only = u >= 1.0f ? b->only : a->only;
			return k;
		}

		void sort_keys() {
			std::stable_sort(keys.begin(), keys.end(),
				[](const CameraKeyframe& a, const CameraKeyframe& b) { return a.time < b.time; });
		}

		void sort_env_keys() {
			std::stable_sort(env_keys.begin(), env_keys.end(),
				[](const EnvironmentKeyframe& a, const EnvironmentKeyframe& b) { return a.time < b.time; });
		}

		// Blended environment at time t, clamped to the track's ends.
		EnvironmentKeyframe evaluate_env(float t) const {
			if (env_keys.empty()) return {};
			if (env_keys.size() == 1 || t <= env_keys.front().time) return env_keys.front();
			if (t >= env_keys.back().time) return env_keys.back();

			size_t i = 1;
			while (i < env_keys.size() && env_keys[i].time < t) ++i;
			const EnvironmentKeyframe& a = env_keys[i - 1];
			const EnvironmentKeyframe& b = env_keys[i];

			float span = b.time - a.time;
			float u = (span > 1e-6f) ? (t - a.time) / span : 1.0f;
			if (b.easing == 1) u = u * u * (3.0f - 2.0f * u);

			auto lerp3 = [](const Vector3& x, const Vector3& y, float s) {
				return Vector3{ x.x + (y.x - x.x) * s, x.y + (y.y - x.y) * s, x.z + (y.z - x.z) * s };
				};

			EnvironmentKeyframe out;
			out.time = t;
			out.easing = b.easing;
			out.ambient_strength = std::lerp(a.ambient_strength, b.ambient_strength, u);
			out.sky_horizon = lerp3(a.sky_horizon, b.sky_horizon, u);
			out.sky_zenith = lerp3(a.sky_zenith, b.sky_zenith, u);
			out.sky_intensity = std::lerp(a.sky_intensity, b.sky_intensity, u);
			out.sky_rotation = std::lerp(a.sky_rotation, b.sky_rotation, u);
			return out;
		}

		// Blended camera state at time t, clamped to the track's ends.
		CameraKeyframe evaluate(float t) const {
			if (keys.empty()) return {};
			if (keys.size() == 1 || t <= keys.front().time) return keys.front();
			if (t >= keys.back().time) return keys.back();

			size_t i = 1;
			while (i < keys.size() && keys[i].time < t) ++i;
			const CameraKeyframe& a = keys[i - 1];
			const CameraKeyframe& b = keys[i];

			float span = b.time - a.time;
			float u = (span > 1e-6f) ? (t - a.time) / span : 1.0f;
			if (b.easing == 1) u = u * u * (3.0f - 2.0f * u); // smoothstep into b

			auto lerp3 = [](const Vector3& x, const Vector3& y, float s) {
				return Vector3{ x.x + (y.x - x.x) * s, x.y + (y.y - x.y) * s, x.z + (y.z - x.z) * s };
				};

			CameraKeyframe out;
			out.time = t;
			out.position = lerp3(a.position, b.position, u);
			out.target = lerp3(a.target, b.target, u);
			out.fov = std::lerp(a.fov, b.fov, u);
			out.exposure = std::lerp(a.exposure, b.exposure, u);
			out.aperture = std::lerp(a.aperture, b.aperture, u);
			out.focus_distance = std::lerp(a.focus_distance, b.focus_distance, u);
			out.easing = b.easing;
			return out;
		}

		// ------------------------------------------------------------------
		// Sidecar serialization
		// ------------------------------------------------------------------
		nlohmann::json to_json() const {
			nlohmann::json cam = nlohmann::json::array();
			for (const auto& k : keys) {
				cam.push_back({
					{"time", k.time},
					{"px", k.position.x}, {"py", k.position.y}, {"pz", k.position.z},
					{"tx", k.target.x},   {"ty", k.target.y},   {"tz", k.target.z},
					{"fov", k.fov},
					{"exposure", k.exposure},
					{"aperture", k.aperture},
					{"focus_distance", k.focus_distance},
					{"easing", k.easing}
					});
			}

			nlohmann::json env = nlohmann::json::array();
			for (const auto& k : env_keys) {
				env.push_back({
					{"time", k.time}, {"easing", k.easing},
					{"ambient", k.ambient_strength},
					{"hx", k.sky_horizon.x}, {"hy", k.sky_horizon.y}, {"hz", k.sky_horizon.z},
					{"zx", k.sky_zenith.x},  {"zy", k.sky_zenith.y},  {"zz", k.sky_zenith.z},
					{"intensity", k.sky_intensity},
					{"rotation", k.sky_rotation}
					});
			}

			nlohmann::json tracks = nlohmann::json::array();
			for (const auto& tr : entity_tracks) {
				nlohmann::json track_keys = nlohmann::json::array();
				for (const auto& k : tr.keys) {
					track_keys.push_back({ {"time", k.time}, {"easing", k.easing}, {"value", k.value} });
				}
				tracks.push_back({
					{"entity", tr.entity_name},
					{"component", tr.component},
					{"keys", track_keys}
					});
			}

			nlohmann::json trail = nlohmann::json::array();
			for (const auto& k : trail_keys) {
				trail.push_back({
					{"time", k.time}, {"easing", k.easing},
					{"tx", k.camera.target.x}, {"ty", k.camera.target.y}, {"tz", k.camera.target.z},
					{"yaw", k.camera.yaw}, {"pitch", k.camera.pitch}, {"distance", k.camera.distance}
					});
			}
			nlohmann::json playback = nlohmann::json::array();
			for (const auto& k : playback_keys)
				playback.push_back({ {"time", k.time}, {"easing", k.easing}, {"progress", k.progress} });
			nlohmann::json samples = nlohmann::json::array();
			for (const auto& k : samples_keys)
				samples.push_back({ {"time", k.time}, {"easing", k.easing}, {"count", k.count} });
			nlohmann::json walk = nlohmann::json::array();
			for (const auto& k : walk_keys)
				walk.push_back({ {"time", k.time}, {"easing", k.easing}, {"progress", k.progress} });
			nlohmann::json light = nlohmann::json::array();
			for (const auto& k : light_keys)
				light.push_back({ {"time", k.time}, {"easing", k.easing}, {"bounce", k.bounce}, {"only", k.only} });

			return nlohmann::json{ {"camera_track", cam}, {"environment_track", env}, {"entity_tracks", tracks},
				{"trail_track", trail}, {"playback_track", playback}, {"samples_track", samples}, {"walk_track", walk},
				{"light_track", light}, {"speed", speed} };
		}

		void from_json(const nlohmann::json& j) {
			keys.clear();
			env_keys.clear();
			entity_tracks.clear();
			trail_keys.clear();
			playback_keys.clear();
			samples_keys.clear();
			walk_keys.clear();
			light_keys.clear();
			speed = std::clamp(j.value("speed", 1.0f), 0.05f, 20.0f);

			if (j.contains("trail_track")) {
				for (const auto& e : j["trail_track"]) {
					TrailCameraKeyframe k;
					k.time = e.value("time", 0.0f);
					k.easing = e.value("easing", 1);
					k.camera.target = { e.value("tx", 0.0f), e.value("ty", 0.0f), e.value("tz", 0.0f) };
					k.camera.yaw = e.value("yaw", 0.8f);
					k.camera.pitch = e.value("pitch", 0.5f);
					k.camera.distance = e.value("distance", 12.0f);
					trail_keys.push_back(k);
				}
				sort_by_time(trail_keys);
			}
			if (j.contains("playback_track")) {
				for (const auto& e : j["playback_track"]) {
					PlaybackKeyframe k;
					k.time = e.value("time", 0.0f);
					k.easing = e.value("easing", 1);
					k.progress = e.value("progress", 1.0f);
					playback_keys.push_back(k);
				}
				sort_by_time(playback_keys);
			}
			if (j.contains("samples_track")) {
				for (const auto& e : j["samples_track"]) {
					SamplesKeyframe k;
					k.time = e.value("time", 0.0f);
					k.easing = e.value("easing", 1);
					k.count = e.value("count", 32.0f);
					samples_keys.push_back(k);
				}
				sort_by_time(samples_keys);
			}
			if (j.contains("walk_track")) {
				for (const auto& e : j["walk_track"]) {
					PlaybackKeyframe k;
					k.time = e.value("time", 0.0f);
					k.easing = e.value("easing", 1);
					k.progress = e.value("progress", 1.0f);
					walk_keys.push_back(k);
				}
				sort_by_time(walk_keys);
			}
			if (j.contains("light_track")) {
				for (const auto& e : j["light_track"]) {
					LightBounceKeyframe k;
					k.time = e.value("time", 0.0f);
					k.easing = e.value("easing", 1);
					k.bounce = e.value("bounce", 1.0f);
					k.only = e.value("only", false);
					light_keys.push_back(k);
				}
				sort_by_time(light_keys);
			}

			if (j.contains("camera_track")) {
				for (const auto& e : j["camera_track"]) {
					CameraKeyframe k;
					k.time = e.value("time", 0.0f);
					k.position = { e.value("px", 0.0f), e.value("py", 5.0f), e.value("pz", 10.0f) };
					k.target = { e.value("tx", 0.0f), e.value("ty", 0.0f), e.value("tz", 0.0f) };
					k.fov = e.value("fov", 45.0f);
					k.exposure = e.value("exposure", 0.6f);
					k.aperture = e.value("aperture", 0.0f);
					k.focus_distance = e.value("focus_distance", 10.0f);
					k.easing = e.value("easing", 1);
					keys.push_back(k);
				}
				sort_keys();
			}

			if (j.contains("environment_track")) {
				for (const auto& e : j["environment_track"]) {
					EnvironmentKeyframe k;
					k.time = e.value("time", 0.0f);
					k.easing = e.value("easing", 1);
					k.ambient_strength = e.value("ambient", 0.03f);
					k.sky_horizon = { e.value("hx", 1.0f), e.value("hy", 1.0f), e.value("hz", 1.0f) };
					k.sky_zenith = { e.value("zx", 0.5f), e.value("zy", 0.7f), e.value("zz", 1.0f) };
					k.sky_intensity = e.value("intensity", 1.0f);
					k.sky_rotation = e.value("rotation", 0.0f);
					env_keys.push_back(k);
				}
				sort_env_keys();
			}

			if (j.contains("entity_tracks")) {
				for (const auto& e : j["entity_tracks"]) {
					EntityTrack tr;
					tr.entity_name = e.value("entity", "");
					tr.component = e.value("component", "");
					if (e.contains("keys")) {
						for (const auto& ke : e["keys"]) {
							EntityKey k;
							k.time = ke.value("time", 0.0f);
							k.easing = ke.value("easing", 1);
							if (ke.contains("value")) k.value = ke["value"];
							tr.keys.push_back(k);
						}
					}
					tr.sort_keys();
					entity_tracks.push_back(std::move(tr));
				}
			}
		}

		// Re-binds tracks to live entities by Tag name (ids change every scene
		// load). Unresolved tracks are kept but inert, with a console warning.
		void resolve_entities(raytrail::Registry& reg) {
			for (auto& tr : entity_tracks) {
				tr.entity = raytrail::entity::null;
				for (auto [e, tag] : reg.view<raytrail::components::TagComponent>()) {
					if (tag.name == tr.entity_name && reg.is_alive(e)) {
						tr.entity = e;
						break;
					}
				}
				if (tr.entity == raytrail::entity::null) {
					raytrail::logger::warn("Animation track for '" + tr.entity_name + "' (" + tr.component
						+ ") found no entity with that name — the track is inactive.");
				}
			}
		}
	};

	// Applies every entity track at time t. Transform keeps its live hierarchy
	// links: the registry load replaces the whole component, and Transform's
	// loader only reads the local TRS — parent/children must survive the swap.
	inline void apply_entity_tracks(const SceneAnimation& anim, float t, raytrail::Registry& reg) {
		for (const auto& tr : anim.entity_tracks) {
			if (tr.keys.empty() || tr.entity == raytrail::entity::null || !reg.is_alive(tr.entity)) continue;
			const auto* meta = raytrail::ecs::find(tr.component);
			if (!meta) continue;

			nlohmann::json blended = tr.evaluate(t);

			if (tr.component == "Transform") {
				auto* tc = reg.try_get_component<raytrail::components::TransformComponent>(tr.entity);
				auto parent = tc ? tc->parent : raytrail::entity::null;
				auto children = tc ? tc->children : std::vector<raytrail::entity::entity_id>{};
				meta->load(reg, tr.entity, blended);
				if (auto* nt = reg.try_get_component<raytrail::components::TransformComponent>(tr.entity)) {
					nt->parent = parent;
					nt->children = children;
				}
			} else {
				meta->load(reg, tr.entity, blended);
			}
		}
	}

} // namespace editor
