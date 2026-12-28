// Headless tests for the BVH walk (raytracing/bvh_walk.hpp): recorded as the
// tracer's own query runs, a walk must find what the query finds and count the
// work the BVH Cost view counts, node for node; its events must be the stack
// the query keeps (every node taken off it was put on it, below its parent, the
// nearer child on top); the nearest hit so far must only come nearer, passing
// over the boxes beyond it; and inside a model, the model's own walk must find
// its triangle. Shadow rays walk as the tracer looks for blockers: any opaque
// hit, within the range their light sample recorded. Then the editor's view
// of a walk (editor/panels/bvh_walk_view.hpp): its steps take every event in
// order, an inner node with its two children; its tally ends on the walk's
// count; and every step draws the ray and something to look at. And both
// trees stay within the depth the GPU's stack allows, whatever they hold. No
// window, no GPU.

#include "editor/panels/bvh_walk_view.hpp"

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/bvh.hpp>
#include <raytrail/render/bvh_walk.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

using namespace raytrail::components;
using raytrail::raytracing::BVH;
using raytrail::raytracing::BvhCost;
using raytrail::raytracing::BvhWalk;
using raytrail::raytracing::TriangleBVH;
using raytrail::systems::RaytracerSystem;
using Kind = BvhWalk::Event::Kind;

namespace {

	int s_failures = 0;

	void check(bool ok, const char* what) {
		if (!ok) {
			std::printf("[bvh_walk] FAILED: %s\n", what);
			s_failures++;
		}
	}

	raytrail::entity::entity_id add_shape(raytrail::Registry& reg, Shape3DComponent::Type type, Vector3 position, Vector3 scale,
		raytrail::Color color, float transmission = 0.0f) {
		auto e = reg.create_entity();
		TransformComponent t;
		t.position = position;
		t.scale = scale;
		e.add_component(t);
		Shape3DComponent shape;
		shape.type = type;
		shape.color = color;
		e.add_component(shape);
		MaterialComponent m;
		m.albedo = color;
		m.transmission = transmission;
		m.ior = 1.5f;
		e.add_component(m);
		return e.get_id();
	}

	Vector3 inverse(const Vector3& d) {
		return { 1.0f / (std::abs(d.x) > 1e-8f ? d.x : 1e-8f), 1.0f / (std::abs(d.y) > 1e-8f ? d.y : 1e-8f),
			1.0f / (std::abs(d.z) > 1e-8f ? d.z : 1e-8f) };
	}

	// A sphere of radius 1 made of triangles (stacks x slices), for a model
	// whose BVH has some depth to walk.
	std::vector<float> sphere_triangles(int stacks, int slices) {
		std::vector<float> v;
		const auto point = [](int i, int j, int stacks, int slices) {
			const float theta = PI * static_cast<float>(i) / static_cast<float>(stacks);
			const float phi = 2.0f * PI * static_cast<float>(j) / static_cast<float>(slices);
			return Vector3{ std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
		};
		const auto push = [&](const Vector3& p) { v.push_back(p.x); v.push_back(p.y); v.push_back(p.z); };
		for (int i = 0; i < stacks; ++i) {
			for (int j = 0; j < slices; ++j) {
				const Vector3 a = point(i, j, stacks, slices), b = point(i + 1, j, stacks, slices);
				const Vector3 c = point(i + 1, j + 1, stacks, slices), d = point(i, j + 1, stacks, slices);
				if (i > 0) { push(a); push(b); push(d); }
				if (i + 1 < stacks) { push(b); push(c); push(d); }
			}
		}
		return v;
	}

	// What a walk must be, whatever the ray: its events are the query's stack,
	// its counts its work, and its nearest hit only comes nearer.
	struct Shape {
		bool ok = true;
		const char* why = "";
		int farther = 0; // shapes hit, but beyond the best hit so far
		void fail(const char* w) {
			if (ok) why = w;
			ok = false;
		}
	};
	Shape check_shape(const BvhWalk& walk) {
		Shape s;
		// Every node taken off a stack was put on it (or is a root), and is
		// taken off once.
		std::map<std::pair<int, uint64_t>, int> waiting; // (level, model/node) -> pushes not taken off yet
		int model_level = -1;                            // the Test event of the model being walked
		int enters = 0, tests = 0;
		float best = walk.max_t;
		// A model's walk compares distances in the model's units: allow for rounding.
		const auto before = [](float a, float b) { return a < b - 1e-4f * std::max(1.0f, std::abs(b)); };
		for (size_t i = 0; i < walk.events.size(); ++i) {
			const BvhWalk::Event& e = walk.events[i];
			const uint64_t key = (static_cast<uint64_t>(e.model ? e.prim : 0xFFFFFFFFu) << 32) | e.index;
			const int level = e.model ? model_level : -1;
			if (walk.query == BvhWalk::Query::Nearest && !e.model && e.best > best)
				s.fail("the best hit so far never goes farther");
			switch (e.kind) {
			case Kind::Push:
				++waiting[{ level, key }];
				if (e.parent < 0 || walk.events[static_cast<size_t>(e.parent)].kind != Kind::Enter) s.fail("a child's parent is an Enter");
				else if (walk.events[static_cast<size_t>(e.parent)].depth + 1 != e.depth) s.fail("a child is one deeper than its parent");
				break;
			case Kind::Cull:
				if (e.t != FLT_MAX && before(e.t, e.best)) s.fail("a culled box is missed or beyond the best hit");
				break;
			case Kind::Enter:
			case Kind::Skip: {
				const bool root = e.depth == 0;
				if (!root) {
					auto it = waiting.find({ level, key });
					if (it == waiting.end() || it->second == 0) s.fail("a node taken off the stack was put on it");
					else --it->second;
				}
				if (e.kind == Kind::Enter) {
					++enters;
					if (e.t == FLT_MAX || before(e.best, e.t)) s.fail("an entered box is crossed nearer than the best hit");
				} else if (e.t != FLT_MAX && before(e.t, e.best)) {
					s.fail("a skipped box is missed or beyond the best hit");
				}
				break;
			}
			case Kind::Test:
				if (e.shape == BvhWalk::Shape::Model) {
					model_level = static_cast<int>(i);
				} else {
					++tests;
					if (e.hit && !(e.t < e.best)) s.fail("a hit is nearer than the best so far");
					// A shape that fails its test is missed, or met beyond the best hit (or the light).
					if (!e.hit && e.t != FLT_MAX && e.t < e.best) s.fail("a failed test is a miss, or a hit beyond the best");
					if (!e.hit && e.t != FLT_MAX) ++s.farther;
					if (e.hit && walk.query == BvhWalk::Query::Nearest) best = e.t;
				}
				if (e.parent < 0 || walk.events[static_cast<size_t>(e.parent)].kind != Kind::Enter
					|| walk.events[static_cast<size_t>(e.parent)].count == 0) s.fail("a shape is tested in a leaf");
				break;
			case Kind::Result:
				if (e.hit && walk.query == BvhWalk::Query::Nearest) {
					if (!(e.t < e.best)) s.fail("a model's hit is nearer than the best so far");
					best = e.t;
				}
				model_level = -1;
				break;
			case Kind::Triangle:
				++tests;
				if (!e.model || model_level < 0) s.fail("a triangle is tested inside a model");
				if (e.hit && before(e.best, e.t)) s.fail("a triangle's hit is nearer than the best so far");
				break;
			}
		}
		if (enters != walk.cost.nodes) s.fail("the walk enters as many nodes as it counts");
		if (tests != walk.cost.primitives) s.fail("the walk tests as many shapes and triangles as it counts");
		return s;
	}

}

int main() {
	std::printf("[bvh_walk] running...\n");

	// --- The scene: a floor to the horizon, a glass cube, a grid of balls, and a "model" ---
	raytrail::Registry reg;
	const auto floor = add_shape(reg, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 1000.0f, 1.0f, 1000.0f }, raytrail::Color{ 200, 60, 40 });
	const auto glass = add_shape(reg, Shape3DComponent::Cube, { 0.0f, 1.0f, 3.0f }, { 0.8f, 0.8f, 0.8f }, raytrail::Color{ 230, 230, 230 }, 1.0f);
	for (int i = 0; i < 6; ++i)
		for (int j = 0; j < 6; ++j)
			add_shape(reg, Shape3DComponent::Sphere, { i - 2.5f, 0.3f, -j * 1.0f }, { 0.3f, 0.3f, 0.3f }, raytrail::Color{ 40, 120, 220 });
	// A cube whose primitive the test turns into a model: a triangle sphere
	// that fits in it, with a BVH of its own.
	const auto model = add_shape(reg, Shape3DComponent::Cube, { 3.0f, 1.2f, 1.0f }, { 1.0f, 1.2f, 1.0f }, raytrail::Color{ 90, 200, 90 });
	raytrail::systems::transform_update(reg);

	std::vector<float> sphere = sphere_triangles(12, 24);
	::Mesh mesh{};
	mesh.vertexCount = static_cast<int>(sphere.size() / 3);
	mesh.triangleCount = mesh.vertexCount / 3;
	mesh.vertices = sphere.data();
	::Model rl_model{};
	rl_model.transform = MatrixIdentity();
	rl_model.meshCount = 1;
	rl_model.meshes = &mesh;
	TriangleBVH sphere_bvh;
	sphere_bvh.build_from_model(rl_model);
	check(sphere_bvh.m_nodes.size() > 15, "the model's BVH has some depth to walk");

	BVH bvh;
	bvh.build(reg);
	bool patched = false;
	for (BVH::Prim& p : bvh.m_prims) {
		if (p.entity != model) continue;
		p.kind = BVH::Prim::Kind::Model;
		p.blas = &sphere_bvh;
		patched = true;
	}
	check(patched, "the model's primitive is there");

	// --- Nearest hit: what the query finds, and the work the BVH Cost view counts ---
	{
		const Vector3 eye = { 0.5f, 2.5f, 9.0f };
		int rays = 0, hits = 0, models = 0, skips = 0, culls = 0, farther = 0;
		bool same = true, counted = true, shaped = true, model_hits = true;
		const char* why = "";
		for (int y = 0; y < 30; ++y) {
			for (int x = 0; x < 48; ++x) {
				const Vector3 dir = Vector3Normalize({ (x - 23.5f) / 30.0f, -0.15f - (y - 14.5f) / 30.0f, -1.0f });
				BvhCost cost;
				const auto found = bvh.traverse(eye, dir, inverse(dir), FLT_MAX, cost);
				const BvhWalk walk = raytrail::raytracing::record_bvh_walk(bvh, eye, dir, FLT_MAX, BvhWalk::Query::Nearest);
				++rays;
				if (found.has_value() != walk.hit || (found && (found->entity != walk.entity || found->hit_distance != walk.t))) same = false;
				if (cost.nodes != walk.cost.nodes || cost.primitives != walk.cost.primitives) counted = false;
				const Shape s = check_shape(walk);
				if (!s.ok && shaped) { shaped = false; why = s.why; }
				farther += s.farther;
				if (found) ++hits;
				bool into_model = false;
				for (const BvhWalk::Event& e : walk.events) {
					if (e.kind == Kind::Result) into_model = true;
					if (e.kind == Kind::Skip && e.depth > 0) ++skips;
					if (e.kind == Kind::Cull) ++culls;
				}
				if (into_model) ++models;
				// A ray that ends on the model ends on one of its triangles,
				// on the sphere they make (radius 1 through the model's scale).
				if (found && found->entity == model) {
					const BvhWalk::Event* last = nullptr;
					for (const BvhWalk::Event& e : walk.events)
						if (e.kind == Kind::Triangle && e.hit) last = &e;
					if (!last || std::abs(last->t - walk.t) > 1e-3f) model_hits = false;
				}
			}
		}
		std::printf("[bvh_walk] %d rays, %d hits, %d into the model, %d boxes skipped, %d left out, %d shapes hit beyond the best\n",
			rays, hits, models, skips, culls, farther);
		check(same, "a walk finds what the query finds, as far");
		check(counted, "a walk counts the nodes and tests the BVH Cost view counts");
		if (!shaped) std::printf("[bvh_walk] the first broken rule: %s\n", why);
		check(shaped, "a walk's events are the query's stack, and its nearest hit only comes nearer");
		check(hits > rays / 2 && models > 10, "the rays hit the scene, and some go into the model");
		check(skips > 0 && culls > 0, "some boxes are passed over and some left out");
		check(model_hits, "a ray that ends on the model ends on its nearest triangle");
	}

	// --- A leaf tests its shapes in turn: a hit beyond the best one is no better ---
	{
		// Three balls in a row, the nearest first: one leaf holds them all.
		raytrail::Registry row;
		const auto front = add_shape(row, Shape3DComponent::Sphere, { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, raytrail::Color{ 200, 200, 200 });
		add_shape(row, Shape3DComponent::Sphere, { 0.0f, 0.0f, -3.0f }, { 0.5f, 0.5f, 0.5f }, raytrail::Color{ 200, 200, 200 });
		add_shape(row, Shape3DComponent::Sphere, { 0.0f, 0.0f, -6.0f }, { 0.5f, 0.5f, 0.5f }, raytrail::Color{ 200, 200, 200 });
		raytrail::systems::transform_update(row);
		BVH leaf;
		leaf.build(row);
		const BvhWalk walk = raytrail::raytracing::record_bvh_walk(leaf, { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, FLT_MAX, BvhWalk::Query::Nearest);
		std::vector<const BvhWalk::Event*> tests;
		for (const BvhWalk::Event& e : walk.events)
			if (e.kind == Kind::Test) tests.push_back(&e);
		check(walk.events.size() == 4 && walk.events[0].kind == Kind::Enter && walk.events[0].count == 3,
			"three shapes in one leaf: the walk enters it and tests them");
		// Each test meets its ball where it is, 4.5, 7.5 or 10.5 away, and is a
		// hit when that beats the best so far; otherwise a hit beyond it.
		int beyond = 0;
		bool met = true, rule = true;
		float best = FLT_MAX;
		for (const BvhWalk::Event* e : tests) {
			const float z = e->frame.m14;
			if (std::abs(e->t - (5.0f - z - 0.5f)) > 1e-4f) met = false;
			if (e->hit != (e->t < best)) rule = false;
			if (e->hit) best = e->t;
			else ++beyond;
		}
		check(tests.size() == 3 && met, "each test meets its ball where it is, hit or not");
		check(rule, "a test is a hit when it beats the best so far");
		check(beyond == 2, "tested nearest first, the other two balls are hits beyond the best");
		check(walk.hit && walk.entity == front && std::abs(walk.t - 4.5f) < 1e-4f, "the walk ends on the nearest ball");
		const Shape shape = check_shape(walk);
		check(shape.ok, "a walk through one leaf keeps the rules");
	}

	// --- A walk keeps what it shows: the root's box, the order of the stack ---
	{
		const Vector3 eye = { 0.0f, 1.0f, 9.0f };
		const Vector3 dir = Vector3Normalize(Vector3Subtract({ 0.0f, 1.0f, 3.0f }, eye)); // at the glass cube
		const BvhWalk walk = raytrail::raytracing::record_bvh_walk(bvh, eye, dir, FLT_MAX, BvhWalk::Query::Nearest);
		check(!walk.events.empty() && walk.events[0].kind == Kind::Enter && walk.events[0].depth == 0 && walk.events[0].parent == -1,
			"a walk starts by entering the root");
		const raytrail::raytracing::AABB& root = bvh.m_nodes[0].bounds;
		check(!walk.events.empty() && Vector3Equals(walk.events[0].lo, root.min) && Vector3Equals(walk.events[0].hi, root.max),
			"the root's box is the scene's");
		check(walk.hit && walk.entity == glass, "the ray at the glass cube finds it first");
		// After an inner node, the nearer of two children crossed is the next taken off the stack.
		bool ordered = true;
		for (size_t i = 0; i + 2 < walk.events.size(); ++i) {
			const BvhWalk::Event& e = walk.events[i];
			if (e.kind != Kind::Enter || e.count != 0) continue;
			const BvhWalk::Event& l = walk.events[i + 1];
			const BvhWalk::Event& r = walk.events[i + 2];
			if (l.kind != Kind::Push || r.kind != Kind::Push || i + 3 >= walk.events.size()) continue;
			const uint32_t nearer = l.t <= r.t ? l.index : r.index;
			const BvhWalk::Event& next = walk.events[i + 3];
			if ((next.kind == Kind::Enter || next.kind == Kind::Skip) && next.index != nearer) ordered = false;
		}
		check(ordered, "of two children crossed, the nearer is visited first");
		check(walk.scene_hi.x - walk.scene_lo.x < 20.0f && walk.scene_lo.y > -5.0f, "the scene's box leaves out a floor that runs to the horizon");
	}

	// --- A plane is part of the scene when it isn't far bigger than the rest: a view
	// draws a table top whole, and a floor to the horizon only by the scene ---
	{
		raytrail::Registry room;
		const auto ground = add_shape(room, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 1000.0f, 1.0f, 1000.0f }, raytrail::Color{ 200, 200, 200 });
		const auto top = add_shape(room, Shape3DComponent::Plane, { 3.0f, 1.0f, 0.0f }, { 1.6f, 1.0f, 1.0f }, raytrail::Color{ 200, 120, 60 });
		add_shape(room, Shape3DComponent::Sphere, { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, raytrail::Color{ 40, 120, 220 });
		raytrail::systems::transform_update(room);
		BVH tree;
		tree.build(room);
		// Down through the table top's middle, and past its side to the ground.
		for (const auto& [x, hit] : { std::pair{ 3.0f, top }, std::pair{ 4.7f, ground } }) {
			const Vector3 from = { x, 4.0f, 0.1f }, down = { 0.0f, -1.0f, 0.0f };
			const BvhWalk walk = raytrail::raytracing::record_bvh_walk(tree, from, down, FLT_MAX, BvhWalk::Query::Nearest);
			check(walk.hit && walk.entity == hit, hit == top ? "a ray down onto the table top ends there" : "one past its side goes on to the ground");
			check(std::abs(walk.scene_lo.x + 1.0f) < 1e-3f && std::abs(walk.scene_hi.x - 4.6f) < 1e-3f, "the scene's box holds the table top, and not the ground");
			editor::PathPlayback playback;
			const std::vector<editor::WalkStep> steps = editor::walk_steps(walk);
			const int n = static_cast<int>(steps.size());
			playback.seek(static_cast<float>(n), n);
			editor::WalkOverlayInput in;
			in.walk = &walk;
			in.steps = &steps;
			in.playback = &playback;
			// What it found, drawn: the table top by its own four corners, the ground by the scene's.
			float widest = 0.0f, corners = 0.0f;
			for (const auto& l : editor::build_walk_overlay(in).lines) {
				widest = std::max(widest, std::abs(l.a.x - l.b.x));
				for (const float z : { -1.0f, 1.0f })
					if (Vector3Distance(l.a, { 4.6f, 1.0f, z }) < 1e-3f) corners += 1.0f;
			}
			check(widest < 20.0f && (hit != top || corners == 2.0f), hit == top ? "a table top's outline is its own" : "a floor's outline is cut down to the scene");
		}
	}

	// --- Trees only as deep as the GPU's stack allows, whatever they hold ---
	{
		// Boxes without area make the deepest trees, the builder splitting them
		// off one at a time: triangles squashed onto a line, and shapes scaled
		// down to nothing in a row. What is worth hitting is still found.
		const auto depth_of = [](const auto& nodes, size_t& held) {
			int deepest = 0;
			held = 0;
			std::vector<std::pair<uint32_t, int>> todo{ { 0u, 0 } };
			while (!todo.empty()) {
				const auto [i, depth] = todo.back();
				todo.pop_back();
				deepest = std::max(deepest, depth);
				if (nodes[i].is_leaf()) held += nodes[i].triangle_count;
				else for (uint32_t child : { nodes[i].left_child, nodes[i].left_child + 1 }) todo.push_back({ child, depth + 1 });
			}
			return deepest;
		};
		size_t held = 0;

		std::vector<float> flat;
		for (int i = 0; i < 100; ++i)
			for (float x : { 0.0f, 0.05f, 0.02f }) flat.insert(flat.end(), { 0.1f * i + x, 0.0f, 0.0f });
		flat.insert(flat.end(), { -20.0f, -20.0f, -1.0f, 20.0f, -20.0f, -1.0f, 0.0f, 20.0f, -1.0f });
		::Mesh flat_mesh{};
		flat_mesh.vertexCount = static_cast<int>(flat.size() / 3);
		flat_mesh.triangleCount = flat_mesh.vertexCount / 3;
		flat_mesh.vertices = flat.data();
		::Model flat_model{};
		flat_model.transform = MatrixIdentity();
		flat_model.meshCount = 1;
		flat_model.meshes = &flat_mesh;
		TriangleBVH deep;
		deep.build_from_model(flat_model);
		check(depth_of(deep.m_nodes, held) == raytrail::raytracing::MODEL_BVH_MAX_DEPTH && held == 101,
			"a model's tree stops at its depth, every triangle in a leaf");
		float t = 0.0f;
		uint32_t which = 0;
		check(deep.intersect({ 1.0f, 1.0f, 4.0f }, { 0.0f, 0.0f, -1.0f }, t, which) && std::abs(t - 5.0f) < 1e-4f && which == 100,
			"and a ray finds the triangle behind them");

		raytrail::Registry row;
		for (int i = 0; i < 100; ++i)
			add_shape(row, Shape3DComponent::Sphere, { 0.1f * i, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, raytrail::Color{ 200, 200, 200 });
		const auto ball = add_shape(row, Shape3DComponent::Sphere, { 1.0f, 1.0f, -1.0f }, { 0.5f, 0.5f, 0.5f }, raytrail::Color{ 200, 200, 200 });
		raytrail::systems::transform_update(row);
		BVH tree;
		tree.build(row);
		check(depth_of(tree.m_nodes, held) == raytrail::raytracing::SCENE_BVH_MAX_DEPTH && held == 101,
			"the scene's tree stops at its depth, every shape in a leaf");
		const Vector3 down = { 0.0f, 0.0f, -1.0f };
		const auto found = tree.traverse({ 1.0f, 1.0f, 4.0f }, down, inverse(down), FLT_MAX);
		check(found && found->entity == ball && std::abs(found->hit_distance - 4.5f) < 1e-4f, "and a ray finds the ball among them");
	}

	// --- Any hit: shadow rays stop at the first opaque surface, and go past glass ---
	{
		const Vector3 light = { 0.0f, 8.0f, 0.0f };
		int blocked = 0, open = 0, through_glass = 0;
		bool same = true, shaped = true, stops = true;
		const char* why = "";
		// Across the floor, and under the glass cube, in its shadow.
		std::vector<Vector3> points;
		for (int i = 0; i < 400; ++i) points.push_back({ -3.0f + 0.015f * i, 0.05f, -5.5f + 0.022f * i });
		for (int i = 0; i < 10; ++i)
			for (int j = 0; j < 10; ++j) points.push_back({ -0.5f + 0.1f * i, 0.05f, 2.5f + 0.2f * j });
		for (const Vector3& from : points) {
			const Vector3 to_light = Vector3Subtract(light, from);
			const float range = Vector3Length(to_light);
			const Vector3 dir = Vector3Scale(to_light, 1.0f / range);
			bool glass_seen = false;
			const bool occluded = bvh.occluded(from, dir, inverse(dir), range, glass_seen);
			const BvhWalk walk = raytrail::raytracing::record_bvh_walk(bvh, from, dir, range, BvhWalk::Query::Any);
			if (walk.hit != occluded || walk.glass != glass_seen) same = false;
			const Shape s = check_shape(walk);
			if (!s.ok && shaped) { shaped = false; why = s.why; }
			// A blocked walk ends on the opaque test that blocked it.
			if (walk.hit) {
				const BvhWalk::Event& last = walk.events.back();
				if (!((last.kind == Kind::Test || last.kind == Kind::Result) && last.hit && !last.glass && last.entity == walk.entity)) stops = false;
			}
			(walk.hit ? blocked : open)++;
			if (walk.glass) ++through_glass;
		}
		std::printf("[bvh_walk] shadow rays: %d blocked, %d reach the light, %d through glass\n", blocked, open, through_glass);
		check(same, "an any-hit walk finds what the occlusion query finds, glass too");
		if (!shaped) std::printf("[bvh_walk] the first broken rule: %s\n", why);
		check(shaped, "an any-hit walk's events are the query's stack");
		check(stops, "an any-hit walk stops at the opaque surface that blocks it");
		check(blocked > 0 && open > 0 && through_glass > 0, "some shadow rays are blocked, some reach the light, some through glass");
	}

	// --- The editor's view of a walk: its steps, its tally, what each step draws ---
	{
		const Vector3 eye = { 0.5f, 2.5f, 9.0f };
		bool covered = true, children = true, tallied = true, drawn = true, ended = true, framed = true, inside = true;
		int walks = 0, steps_seen = 0;
		for (int k = 0; k < 40; ++k) {
			// Rays across the scene, at the model now and then; every fifth a shadow ray.
			const bool shadow = k % 5 == 4;
			const Vector3 from = shadow ? Vector3{ -2.0f + 0.1f * k, 0.05f, -4.0f + 0.15f * k } : eye;
			const Vector3 to = shadow ? Vector3{ 0.0f, 8.0f, 0.0f } : Vector3{ -3.0f + 0.17f * k, 0.3f + 0.02f * k, 1.0f - 0.15f * k };
			const Vector3 dir = Vector3Normalize(Vector3Subtract(to, from));
			const float range = shadow ? Vector3Distance(from, to) : FLT_MAX;
			const BvhWalk walk = raytrail::raytracing::record_bvh_walk(bvh, from, dir, range, shadow ? BvhWalk::Query::Any : BvhWalk::Query::Nearest);
			++walks;
			const std::vector<editor::WalkStep> steps = editor::walk_steps(walk);
			const int n = static_cast<int>(steps.size());
			// The steps take the events in order, each once, and end on the walk's end.
			int next = 0;
			for (int s = 0; s + 1 < n; ++s) {
				if (steps[s].event != next || steps[s].last <= next) covered = false;
				next = steps[s].last;
				const BvhWalk::Event& e = walk.events[static_cast<size_t>(steps[s].event)];
				// An inner node shows its two children; nothing else brings any along.
				const int brought = steps[s].last - steps[s].event - 1;
				if (e.kind == Kind::Enter && e.count == 0 && brought != 2) children = false;
				if (!(e.kind == Kind::Enter) && brought != 0) children = false;
				if (e.kind == Kind::Enter && e.count > 0 && !e.model && brought != 0) children = false;
			}
			if (n < 1 || steps.back().event != -1 || steps.back().last != static_cast<int>(walk.events.size()) || next != static_cast<int>(walk.events.size()))
				covered = false;
			// The tally ends on the walk's count, with nothing left on the stack but what an any-hit walk left behind.
			const editor::WalkTally tally = editor::walk_tally(walk, static_cast<int>(walk.events.size()));
			if (tally.nodes != walk.cost.nodes || tally.tests != walk.cost.primitives) tallied = false;
			if (walk.query == BvhWalk::Query::Nearest && tally.stacked != 0) tallied = false;
			// Every step draws the ray and something more, and says where to look.
			editor::PathPlayback playback;
			for (int s = 0; s < n; ++s) {
				playback.seek(static_cast<float>(s + 1), n);
				editor::WalkOverlayInput in;
				in.walk = &walk;
				in.steps = &steps;
				in.playback = &playback;
				const editor::PathOverlay o = editor::build_walk_overlay(in);
				++steps_seen;
				if (o.lines.size() < 2) drawn = false;
				if (!o.boxed || !(o.box_radius > 0.0f) || !std::isfinite(o.box_centre.x)) framed = false;
				// The scene's boxes are drawn inside the region around the scene, and so is its floor's outline.
				// (The ray runs on 200 units at most, past its last box.)
				for (const auto& l : o.lines)
					for (const Vector3& q : { l.a, l.b })
						if (Vector3Distance(q, walk.origin) > 300.0f) inside = false;
				// At the end: the hit, with a dot where the walk found it.
				if (s + 1 == n && walk.hit) {
					const Vector3 at = Vector3Add(walk.origin, Vector3Scale(walk.direction, walk.t));
					if (o.dots.empty() || Vector3Distance(o.dots.back().p, at) > 1e-3f * std::max(1.0f, walk.t)) ended = false;
				}
			}
		}
		std::printf("[bvh_walk] %d walks played back, %d steps drawn\n", walks, steps_seen);
		check(covered, "a walk's steps take its events in order, each once, and end on its end");
		check(children, "an inner node's step shows its two children; no other step brings events along, but a model's leaf");
		check(tallied, "a walk's tally ends on its count, its stack empty");
		check(drawn && framed, "every step draws the ray and more, and says where to look");
		check(inside, "a floor to the horizon, and the boxes that hold it, are cut down to the scene");
		check(ended, "the end of a walk that hits marks the hit");
	}

	// --- Through the tracer: a pixel's walk costs what the BVH Cost view shows ---
	{
		raytrail::Registry scene;
		add_shape(scene, Shape3DComponent::Plane, { 0.0f, 0.0f, 0.0f }, { 20.0f, 1.0f, 20.0f }, raytrail::Color{ 200, 200, 200 });
		for (int i = 0; i < 5; ++i)
			add_shape(scene, Shape3DComponent::Sphere, { i - 2.0f, 0.5f, 0.0f }, { 0.5f, 0.5f, 0.5f }, raytrail::Color{ 40, 120, 220 });
		auto lamp = scene.create_entity();
		TransformComponent lt;
		lt.position = { 1.0f, 6.0f, 3.0f };
		lamp.add_component(lt);
		LightComponent l;
		l.intensity = 10.0f;
		l.radius = 0.0f;
		lamp.add_component(l);
		raytrail::systems::transform_update(scene);

		RaytracerSystem rt;
		rt.max_bounces = 2;
		rt.prepare_cpu_scene(scene);
		CameraComponent camera;
		camera.target = { 0.0f, 0.5f, 0.0f };
		camera.fov = 50.0f;
		TransformComponent eye;
		eye.position = { 0.0f, 2.0f, 6.0f };
		const int w = 48, h = 27;
		bool costs = true, found = true, shadows = true;
		int shadow_rays = 0;
		for (int y = 0; y < h; y += 3) {
			for (int x = 0; x < w; x += 3) {
				const auto probe = rt.probe_pixel(camera, eye, x, y, w, h, 0);
				const auto path = rt.inspect_pixel(camera, eye, x, y, w, h, 0);
				if (path.empty()) continue;
				const auto& v = path.vertices[0];
				const BvhWalk walk = rt.walk_bvh({ v.ray_origin, v.ray_direction }, FLT_MAX, BvhWalk::Query::Nearest);
				if (walk.cost.nodes != probe.cost.nodes || walk.cost.primitives != probe.cost.primitives) costs = false;
				const bool sky = v.hit == raytrail::raytracing::PathVertex::Hit::Sky;
				if (walk.hit == sky || (!sky && walk.entity != v.entity)) found = false;
				// Its shadow rays, walked as the tracer looked for blockers: within their range.
				for (const auto& s : v.shadows) {
					++shadow_rays;
					const BvhWalk sw = rt.walk_bvh({ s.origin, s.direction }, s.range, BvhWalk::Query::Any);
					const bool dark = std::max({ s.visibility.x, s.visibility.y, s.visibility.z }) <= 0.0f;
					if (sw.hit != dark || s.range != s.length) shadows = false;
				}
			}
		}
		check(costs, "a camera ray's walk costs what probe_pixel counts (the BVH Cost view)");
		check(found, "a camera ray's walk finds the surface its path lands on");
		check(shadow_rays > 20 && shadows, "a point light's shadow ray, walked within its range, is blocked when its sample was");
	}

	if (s_failures == 0) std::printf("[bvh_walk] all tests passed\n");
	return s_failures == 0 ? 0 : 1;
}
