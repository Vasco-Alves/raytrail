// Headless round-trip test for scene serialization — no window or audio device.
//
// Builds a scene with one entity carrying (almost) every persisted component plus
// a parent/child hierarchy, then verifies that:
//   * save -> load -> save produces identical JSON (serialize/deserialize is stable),
//   * key values and the parent/child links survive the round trip, and
//   * the scene's environment (its sky) goes to the file and comes back, a file
//     without one (saved before it existed) loads with the default sky, and the
//     entity that keeps it stays out of the scene's entities.
//
// Asset-backed components (Model/AudioSource/BackgroundMusic) are included with
// empty paths so their load path never touches the GPU/audio device.

#include <raytrail/ecs/ecs.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/physics_components.hpp>
#include <raytrail/ecs/audio_components.hpp>
#include <raytrail/ecs/script_component.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <iostream>
#include <string>

using namespace raytrail::components;

static int g_failures = 0;

#define CHECK(cond)                                                            \
	do {                                                                       \
		if (!(cond)) {                                                         \
			std::cerr << "  FAIL: " << #cond << "  (line " << __LINE__ << ")\n"; \
			++g_failures;                                                      \
		}                                                                      \
	} while (0)

static nlohmann::ordered_json read_json(const std::string& path) {
	std::ifstream f(path);
	nlohmann::ordered_json j;
	f >> j;
	return j;
}

static raytrail::entity::entity_id find_by_tag(raytrail::Registry& r, const std::string& name) {
	for (auto [e, tag] : r.view<TagComponent>())
		if (tag.name == name) return e;
	return raytrail::entity::null;
}

int main() {
	const std::string path_a = "rt_scene_a.json";
	const std::string path_b = "rt_scene_b.json";

	std::cout << "[scene_roundtrip] running...\n";

	// --- Build a source scene: one fully-loaded entity + a child ---
	raytrail::Registry reg;

	auto parent = reg.create_entity();
	parent.add_component(TagComponent{ "Parent" });
	{
		TransformComponent t;
		t.position = { 1.5f, -2.0f, 3.25f };
		t.rotation = { 10.f, 20.f, 30.f };
		t.scale = { 2.f, 3.f, 4.f };
		parent.add_component(t);
	}
	parent.add_component(Shape3DComponent{ Shape3DComponent::Sphere, raytrail::Color{ 10, 20, 30, 255 }, true });
	parent.add_component(MaterialComponent{ raytrail::Color{ 200, 100, 50, 128 }, 0.3f, 0.8f, 1.25f, 0.4f, 1.7f });
	parent.add_component(Model3DComponent{});       // empty handle -> no asset load
	parent.add_component(LightComponent{ raytrail::Color{ 255, 128, 0, 255 }, 2.5f, 0.1f, /*enabled*/ false });
	parent.add_component(DirectionalLightComponent{ raytrail::Color{ 100, 110, 120, 255 }, 0.75f, 1.0f,
		/*cast_shadows*/ false, /*shadow_extent*/ 25.0f, /*shadow_resolution*/ 1024, /*enabled*/ false });
	parent.add_component(CameraComponent{});
	parent.add_component(RigidBodyComponent{ RigidBodyType::Dynamic, 3.0f, 0.5f, 0.7f, /*is_trigger*/ true,
		/*freeze_rot_x*/ true, /*freeze_rot_y*/ false, /*freeze_rot_z*/ true });
	parent.add_component(BoxColliderComponent{ { 1.5f, 2.5f, 3.5f }, false });
	parent.add_component(SphereColliderComponent{ 2.25f, false });
	parent.add_component(AudioListenerComponent{ true });
	{
		AudioSourceComponent a;     // empty filepath -> no device load
		a.volume = 0.42f; a.pitch = 1.3f; a.spatial = false; a.max_distance = 12.0f;
		parent.add_component(a);
	}
	{
		BackgroundMusicComponent b; // empty filepath -> no device load
		b.volume = 0.6f; b.loop = false;
		parent.add_component(b);
	}
	{
		ScriptComponent sc;
		sc.scripts.push_back({ "scripts/test.lua" });
		parent.add_component(sc);
	}

	auto child = reg.create_entity();
	child.add_component(TagComponent{ "Child" });
	{
		TransformComponent t;
		t.position = { 5.f, 0.f, 0.f };
		t.parent = parent.get_id();
		child.add_component(t);
	}
	parent.get_component<TransformComponent>().children.push_back(child.get_id());

	// --- save -> load -> save, then diff ---
	CHECK(raytrail::scene_manager::save(reg, path_a));

	raytrail::Registry reg2;
	CHECK(raytrail::scene_manager::load(reg2, path_a));
	CHECK(raytrail::scene_manager::save(reg2, path_b));

	nlohmann::ordered_json a = read_json(path_a);
	nlohmann::ordered_json b = read_json(path_b);
	CHECK(a == b);                       // serialize/deserialize is stable
	CHECK(a["entities"].size() == 2);

	// --- value + hierarchy spot checks after load ---
	auto p = find_by_tag(reg2, "Parent");
	auto c = find_by_tag(reg2, "Child");
	CHECK(p != raytrail::entity::null);
	CHECK(c != raytrail::entity::null);

	auto* pt = reg2.try_get_component<TransformComponent>(p);
	auto* ct = reg2.try_get_component<TransformComponent>(c);
	CHECK(pt && std::fabs(pt->position.x - 1.5f) < 1e-4f);
	CHECK(pt && std::fabs(pt->scale.z - 4.0f) < 1e-4f);
	CHECK(ct && std::fabs(ct->position.x - 5.0f) < 1e-4f);

	// hierarchy survived the id remap
	CHECK(ct && ct->parent == p);
	CHECK(pt && pt->children.size() == 1 && pt->children[0] == c);

	// a few component values survived
	auto* mat = reg2.try_get_component<MaterialComponent>(p);
	CHECK(mat && mat->albedo.a == 128);
	CHECK(mat && std::fabs(mat->metallic - 0.8f) < 1e-4f);

	auto* rb = reg2.try_get_component<RigidBodyComponent>(p);
	CHECK(rb && rb->type == RigidBodyType::Dynamic && std::fabs(rb->mass - 3.0f) < 1e-4f);
	CHECK(rb && rb->is_trigger);
	CHECK(rb && rb->freeze_rot_x && !rb->freeze_rot_y && rb->freeze_rot_z);

	auto* dl = reg2.try_get_component<DirectionalLightComponent>(p);
	CHECK(dl && !dl->cast_shadows);
	CHECK(dl && std::fabs(dl->shadow_extent - 25.0f) < 1e-4f && dl->shadow_resolution == 1024);

	// Lights switched off stay off; a scene saved before lights had a switch
	// loads them on.
	auto* pl = reg2.try_get_component<LightComponent>(p);
	CHECK(pl && !pl->enabled && std::fabs(pl->intensity - 2.5f) < 1e-4f);
	CHECK(dl && !dl->enabled);
	{
		nlohmann::ordered_json before = a;
		for (auto& je : before["entities"]) {
			auto& comps = je["components"];
			if (comps.contains("Light")) comps["Light"].erase("enabled");
			if (comps.contains("DirectionalLight")) comps["DirectionalLight"].erase("enabled");
		}
		const std::string path_e = "rt_scene_e.json";
		{
			std::ofstream f(path_e);
			f << before.dump(4);
		}
		raytrail::Registry reg4;
		CHECK(raytrail::scene_manager::load(reg4, path_e));
		const auto q = find_by_tag(reg4, "Parent");
		auto* ql = reg4.try_get_component<LightComponent>(q);
		auto* qd = reg4.try_get_component<DirectionalLightComponent>(q);
		CHECK(ql && ql->enabled);
		CHECK(qd && qd->enabled);
	}

	auto* scr = reg2.try_get_component<ScriptComponent>(p);
	CHECK(scr && scr->scripts.size() == 1 && scr->scripts[0].path == "scripts/test.lua");

	// --- The environment (the sky) goes with the scene ---
	{
		using raytrail::scene::Environment;
		// A scene without one has the default, and saving writes it out.
		CHECK(raytrail::scene::environment(reg) == Environment{});
		CHECK(a.contains("environment") && raytrail::scene::environment_from_json(a["environment"]) == Environment{});

		Environment sunset;
		sunset.horizon = { 1.0f, 0.55f, 0.25f };
		sunset.zenith = { 0.15f, 0.2f, 0.45f };
		sunset.intensity = 1.75f;
		sunset.ambient = 0.125f;
		sunset.map = "game://environments/sunset.hdr";
		sunset.rotation = 42.5f;
		raytrail::scene::set_environment(reg, sunset);
		CHECK(raytrail::scene::environment(reg) == sunset);

		const std::string path_c = "rt_scene_c.json", path_d = "rt_scene_d.json";
		CHECK(raytrail::scene_manager::save(reg, path_c));
		raytrail::Registry reg3;
		CHECK(raytrail::scene_manager::load(reg3, path_c));
		CHECK(raytrail::scene::environment(reg3) == sunset); // the sky came back as it was
		CHECK(raytrail::scene_manager::save(reg3, path_d));
		CHECK(read_json(path_c) == read_json(path_d));        // and saves the same again

		// It keeps no Transform: the scene's entities are still the two, with their ids.
		int with_transform = 0;
		for (auto [e, t] : reg3.view<TransformComponent>()) { (void)e; (void)t; ++with_transform; }
		CHECK(with_transform == 2);
		CHECK(read_json(path_d)["entities"].size() == 2);
		CHECK(find_by_tag(reg3, "Parent") != raytrail::entity::null && find_by_tag(reg3, "Parent") == p);

		// A scene saved before the environment existed (no block) loads with the
		// default sky, and so does a block missing some of it.
		nlohmann::ordered_json old = read_json(path_c);
		old.erase("environment");
		{
			std::ofstream f(path_d);
			f << old.dump(4);
		}
		CHECK(raytrail::scene_manager::load(reg3, path_d));
		CHECK(raytrail::scene::environment(reg3) == Environment{});
		nlohmann::ordered_json partial = read_json(path_c);
		partial["environment"].erase("zenith");
		partial["environment"]["horizon"] = "not three numbers";
		{
			std::ofstream f(path_d);
			f << partial.dump(4);
		}
		CHECK(raytrail::scene_manager::load(reg3, path_d));
		const Environment& kept = raytrail::scene::environment(reg3);
		CHECK(kept.horizon == Environment{}.horizon && kept.zenith == Environment{}.zenith);
		CHECK(kept.map == "game://environments/sunset.hdr" && std::fabs(kept.rotation - 42.5f) < 1e-6f);
		CHECK(std::fabs(kept.intensity - 1.75f) < 1e-6f && std::fabs(kept.ambient - 0.125f) < 1e-6f);

		// Emptying the scene empties its sky too.
		reg3.clear();
		CHECK(raytrail::scene::environment(reg3) == Environment{});
	}

	if (g_failures == 0) {
		std::cout << "[scene_roundtrip] PASSED\n";
		return 0;
	}
	std::cerr << "[scene_roundtrip] FAILED (" << g_failures << " check(s))\n";
	return 1;
}
