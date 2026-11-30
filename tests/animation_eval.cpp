// Headless unit tests for the animation evaluator: keyframe interpolation,
// easing, clamping, JSON lerping, the environment track, the path
// inspector's and the Light by bounce track. Pure math — no window, no GPU,
// no audio device.

#include "editor/core/scene_animation.hpp"

#include <cmath>
#include <cstdio>

namespace {

	int s_failures = 0;

	void check(bool ok, const char* what) {
		if (!ok) {
			printf("[animation_eval] FAILED: %s\n", what);
			s_failures++;
		}
	}

	bool near(float a, float b, float eps = 1e-4f) { return std::abs(a - b) < eps; }

	editor::CameraKeyframe cam_key(float t, float x, float fov, int easing) {
		editor::CameraKeyframe k;
		k.time = t;
		k.position = { x, 0.0f, 0.0f };
		k.fov = fov;
		k.easing = easing;
		return k;
	}

	void test_camera_track() {
		editor::SceneAnimation anim;
		anim.keys.push_back(cam_key(0.0f, 0.0f, 40.0f, 0));   // linear into nothing
		anim.keys.push_back(cam_key(2.0f, 10.0f, 60.0f, 0));  // linear into this key
		anim.sort_keys();

		check(near(anim.duration(), 2.0f), "camera duration is the last key time");

		auto mid = anim.evaluate(1.0f);
		check(near(mid.position.x, 5.0f), "linear midpoint position");
		check(near(mid.fov, 50.0f), "linear midpoint fov");

		auto quarter = anim.evaluate(0.5f);
		check(near(quarter.position.x, 2.5f), "linear quarter position");

		check(near(anim.evaluate(-5.0f).position.x, 0.0f), "clamped before the first key");
		check(near(anim.evaluate(99.0f).position.x, 10.0f), "clamped after the last key");

		// Smooth easing: identical at the midpoint, slower near the ends.
		anim.keys[1].easing = 1;
		check(near(anim.evaluate(1.0f).position.x, 5.0f), "smoothstep(0.5) == 0.5");
		float s = anim.evaluate(0.5f).position.x; // smoothstep(0.25) = 0.15625
		check(near(s, 1.5625f), "smoothstep eases in (slower start)");

		editor::SceneAnimation single;
		single.keys.push_back(cam_key(1.0f, 7.0f, 45.0f, 0));
		check(near(single.evaluate(0.0f).position.x, 7.0f), "single key holds everywhere (before)");
		check(near(single.evaluate(5.0f).position.x, 7.0f), "single key holds everywhere (after)");
	}

	void test_lerp_json() {
		using nlohmann::json;

		json a = { {"v", 0.0}, {"i", 100}, {"s", "hello"}, {"nested", { {"x", 2.0} }} };
		json b = { {"v", 10.0}, {"i", 200}, {"s", "world"}, {"nested", { {"x", 4.0} }} };

		json mid = editor::lerp_json(a, b, 0.5f);
		check(near((float)mid["v"].get<double>(), 5.0f), "numbers lerp");
		check(near((float)mid["i"].get<double>(), 150.0f), "integers lerp as numbers");
		check(near((float)mid["nested"]["x"].get<double>(), 3.0f), "nested objects recurse");

		check(editor::lerp_json(a, b, 0.25f)["s"] == "hello", "strings hold the earlier key (u < 0.5)");
		check(editor::lerp_json(a, b, 0.75f)["s"] == "world", "strings switch to the later key (u >= 0.5)");

		// A key missing from `b` keeps a's value untouched.
		json a2 = { {"only_a", 1.0}, {"both", 0.0} };
		json b2 = { {"both", 2.0} };
		json m2 = editor::lerp_json(a2, b2, 0.5f);
		check(near((float)m2["only_a"].get<double>(), 1.0f), "keys missing in b keep a's value");
		check(near((float)m2["both"].get<double>(), 1.0f), "shared keys lerp");
	}

	void test_entity_track() {
		editor::EntityTrack tr;
		tr.component = "Material";

		editor::EntityKey k0;
		k0.time = 0.0f;
		k0.easing = 0;
		k0.value = { {"emission_power", 0.0}, {"roughness", 1.0} };
		editor::EntityKey k1;
		k1.time = 4.0f;
		k1.easing = 0;
		k1.value = { {"emission_power", 8.0}, {"roughness", 0.0} };
		tr.keys.push_back(k0);
		tr.keys.push_back(k1);
		tr.sort_keys();

		auto mid = tr.evaluate(2.0f);
		check(near((float)mid["emission_power"].get<double>(), 4.0f), "entity snapshot lerps emission");
		check(near((float)mid["roughness"].get<double>(), 0.5f), "entity snapshot lerps roughness");
		check(near((float)tr.evaluate(99.0f)["emission_power"].get<double>(), 8.0f), "entity track clamps at the end");
	}

	void test_environment_track() {
		editor::SceneAnimation anim;

		editor::EnvironmentKeyframe e0;
		e0.time = 0.0f;
		e0.easing = 0;
		e0.sky_intensity = 1.0f;
		e0.sky_zenith = { 0.5f, 0.7f, 1.0f };
		editor::EnvironmentKeyframe e1;
		e1.time = 2.0f;
		e1.easing = 0;
		e1.sky_intensity = 0.0f;
		e1.sky_zenith = { 1.0f, 0.3f, 0.0f };
		anim.env_keys.push_back(e0);
		anim.env_keys.push_back(e1);
		anim.sort_env_keys();

		auto mid = anim.evaluate_env(1.0f);
		check(near(mid.sky_intensity, 0.5f), "environment intensity lerps");
		check(near(mid.sky_zenith.x, 0.75f), "environment colors lerp");

		check(near(anim.duration(), 2.0f), "duration includes the environment track");
		check(anim.is_renderable(), "two environment keys are renderable");
	}

	// The path inspector's tracks (the Trail View's camera, the playback, the
	// samples) and the animation's speed.
	void test_inspector_tracks() {
		editor::SceneAnimation anim;
		editor::PlaybackKeyframe p0, p1;
		p0.time = 1.0f; p0.progress = 0.0f; p0.easing = 0;
		p1.time = 3.0f; p1.progress = 1.0f; p1.easing = 0;
		anim.playback_keys = { p1, p0 };
		editor::sort_by_time(anim.playback_keys);
		check(near(anim.playback_keys[0].time, 1.0f), "inspector keys sort by time");
		check(near(anim.duration(), 3.0f), "the inspector tracks count in the duration");
		check(anim.is_renderable(), "two playback keys are renderable");
		check(near(anim.evaluate_playback(2.0f), 0.5f) && near(anim.evaluate_playback(0.0f), 0.0f)
			&& near(anim.evaluate_playback(9.0f), 1.0f), "the playback blends, clamped to its keys");

		editor::SamplesKeyframe s0, s1;
		s0.time = 0.0f; s0.count = 4.0f; s0.easing = 0;
		s1.time = 4.0f; s1.count = 128.0f; s1.easing = 1;
		anim.samples_keys = { s0, s1 };
		check(near(anim.evaluate_samples(2.0f), 66.0f), "the samples blend (smoothstep at the middle is the middle)");
		check(near(anim.duration(), 4.0f), "the longest track sets the duration");

		// The Trail View's camera: the yaw the short way round, the distance by ratio.
		editor::TrailCameraKeyframe c0, c1;
		c0.time = 0.0f; c0.easing = 0;
		c0.camera.yaw = 170.0f * DEG2RAD; c0.camera.distance = 1.0f; c0.camera.target = { 0.0f, 0.0f, 0.0f };
		c1.time = 2.0f; c1.easing = 0;
		c1.camera.yaw = -170.0f * DEG2RAD; c1.camera.distance = 100.0f; c1.camera.target = { 4.0f, 0.0f, 0.0f };
		anim.trail_keys = { c0, c1 };
		const editor::OrbitCamera mid = anim.evaluate_trail(1.0f);
		check(near(std::abs(editor::angle_delta(mid.yaw, PI)), 0.0f, 1e-3f), "the yaw turns the short way round (through 180, not 0)");
		check(near(mid.distance, 10.0f, 1e-3f), "the distance blends by ratio (1 to 100 passes 10)");
		check(near(mid.target.x, 2.0f), "the target moves along a line");

		// The speed: 0.5 plays it in twice the time.
		anim.speed = 0.5f;
		check(near(anim.play_duration(), 8.0f), "at half speed the animation lasts twice as long");

		// Saved and read back.
		editor::SceneAnimation back;
		back.from_json(anim.to_json());
		check(back.playback_keys.size() == 2 && back.samples_keys.size() == 2 && back.trail_keys.size() == 2,
			"the inspector tracks are saved");
		check(near(back.speed, 0.5f), "and the speed");
		check(near(back.trail_keys[1].camera.distance, 100.0f) && near(back.trail_keys[1].camera.yaw, c1.camera.yaw)
			&& near(back.trail_keys[1].camera.target.x, 4.0f), "with their values");
		check(near(back.evaluate_samples(2.0f), 66.0f) && back.samples_keys[1].easing == 1, "and their easing");

		// The BVH walk's playback: blends like the path's, and is saved.
		anim.walk_keys = { p0, p1 };
		check(near(anim.evaluate_walk(2.0f), 0.5f) && near(anim.evaluate_walk(9.0f), 1.0f), "the BVH walk blends, clamped to its keys");
		editor::SceneAnimation walked;
		walked.from_json(anim.to_json());
		check(walked.walk_keys.size() == 2 && near(walked.evaluate_walk(2.0f), 0.5f), "the BVH walk's track is saved");
		editor::SceneAnimation old;
		old.from_json(nlohmann::json{ {"camera_track", nlohmann::json::array()} });
		check(old.trail_keys.empty() && old.walk_keys.empty() && near(old.speed, 1.0f), "an older file reads with no inspector tracks, at speed 1");
	}

	// The Light by bounce track: the bounce blends (the next one fades in),
	// "this one only" holds from a key to the next, and a key puts the View
	// on Light by bounce, with the bounces the raytracer then adds.
	void test_light_track() {
		editor::SceneAnimation anim;
		editor::LightBounceKeyframe l0, l1, l2;
		l0.time = 0.0f; l0.bounce = 0.0f; l0.easing = 0;
		l1.time = 2.0f; l1.bounce = 2.0f; l1.easing = 0;
		l2.time = 3.0f; l2.bounce = 2.0f; l2.only = true; l2.easing = 1;
		anim.light_keys = { l2, l0, l1 };
		editor::sort_by_time(anim.light_keys);
		check(near(anim.duration(), 3.0f) && anim.is_renderable(), "the Light by bounce track counts in the duration, and animates");
		const editor::LightBounceKeyframe quarter = anim.evaluate_light(1.25f);
		check(near(quarter.bounce, 1.25f) && !quarter.only, "the bounce blends between keys: bounce 2 a quarter in");
		check(!anim.evaluate_light(2.5f).only && anim.evaluate_light(3.0f).only && anim.evaluate_light(9.0f).only,
			"this one only holds until the key that changes it");
		check(near(anim.evaluate_light(-1.0f).bounce, 0.0f), "clamped before the first key");

		raytrail::systems::RaytracerSystem rt;
		rt.max_bounces = 3;
		editor::apply_light_bounce(quarter, rt);
		check(rt.debug_view == raytrail::systems::DebugView::LightByBounce, "a key puts the View on Light by bounce");
		const auto up_to = rt.shown_bounces();
		check(up_to.first == 0 && up_to.last == 2 && near(up_to.weight(0), 1.0f) && near(up_to.weight(1), 1.0f)
			&& near(up_to.weight(2), 0.25f) && near(up_to.weight(3), 0.0f), "up to 1.25: bounces 0 and 1, and a quarter of bounce 2");
		rt.light_bounce_only = true;
		const auto alone = rt.shown_bounces();
		check(alone.first == 1 && alone.last == 2 && near(alone.weight(0), 0.0f) && near(alone.weight(1), 0.75f)
			&& near(alone.weight(2), 0.25f), "1.25 alone: three quarters of bounce 1 and a quarter of bounce 2");
		rt.light_bounce_only = false;
		rt.light_bounce = 1.9996f;
		const auto whole = rt.shown_bounces();
		check(whole.last == 2 && near(whole.weight(2), 1.0f), "a bounce that close to whole is whole");
		rt.light_bounce = 7.0f;
		check(rt.shown_bounces().last == 3, "no further than Max Bounces");
		rt.debug_view = raytrail::systems::DebugView::Image;
		const auto image = rt.shown_bounces();
		check(image.first == 0 && image.last == 3 && near(image.weight(0), 1.0f) && near(image.weight(3), 1.0f),
			"the image: every bounce, whole");

		editor::SceneAnimation back;
		back.from_json(anim.to_json());
		check(back.light_keys.size() == 3 && near(back.light_keys[1].bounce, 2.0f) && back.light_keys[2].only
			&& back.light_keys[2].easing == 1, "the Light by bounce track is saved");
		editor::SceneAnimation old;
		old.from_json(nlohmann::json{ {"camera_track", nlohmann::json::array()} });
		check(old.light_keys.empty(), "an older file reads with no Light by bounce track");
	}

} // namespace

int main() {
	printf("[animation_eval] running...\n");

	test_camera_track();
	test_lerp_json();
	test_entity_track();
	test_environment_track();
	test_inspector_tracks();
	test_light_track();

	if (s_failures == 0) {
		printf("[animation_eval] PASSED\n");
		return 0;
	}
	printf("[animation_eval] %d check(s) FAILED\n", s_failures);
	return 1;
}
