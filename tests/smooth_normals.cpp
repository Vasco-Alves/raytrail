// Headless tests for a model's smooth normals in the path tracer
// (raytracing_math.hpp): a normal packed in 32 bits comes back as it was; a triangle
// keeps its vertices' normals, or its own where they make no sense; where a ray meets
// a coarse ball, the normal that light sees is the round ball's, whatever its scale,
// from outside and from inside, and always in the ray's sight; the rays that leave the
// ball start high enough not to end on it when that normal does see their light; a
// model with flat faces, or without normals, looks the way it's made; any model looks
// the same whatever units its file counts in; and which models are closed, those that
// the real-time views can draw from one side alone. No window, no GPU (raster_check
// compares the shaders with this).

#include <raytrail/ecs/components.hpp>
#include <raytrail/render/bvh.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <random>
#include <vector>

using namespace raytrail::components;
using namespace raytrail::raytracing;

namespace {

	int s_failures = 0;

	void check(bool ok, const char* what) {
		if (!ok) {
			std::printf("[smooth_normals] FAILED: %s\n", what);
			s_failures++;
		}
	}

	std::mt19937 s_rng{ 7 };
	float pick(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(s_rng); }

	Vector3 pick_direction() {
		for (;;) {
			const Vector3 v = { pick(-1.0f, 1.0f), pick(-1.0f, 1.0f), pick(-1.0f, 1.0f) };
			const float l = Vector3Length(v);
			if (l > 0.05f && l < 1.0f) return Vector3Scale(v, 1.0f / l);
		}
	}

	// The angle between two directions, in degrees: by the length of their
	// difference, which tells small ones apart (a cosine near 1 doesn't).
	float apart(const Vector3& a, const Vector3& b) {
		return 2.0f * std::asin(std::min(0.5f * Vector3Distance(Vector3Normalize(a), Vector3Normalize(b)), 1.0f)) * RAD2DEG;
	}

	Vector3 inverse(const Vector3& d) {
		return { 1.0f / (std::abs(d.x) > 1e-8f ? d.x : 1e-8f), 1.0f / (std::abs(d.y) > 1e-8f ? d.y : 1e-8f),
			1.0f / (std::abs(d.z) > 1e-8f ? d.z : 1e-8f) };
	}

	// A mesh as a file gives it: three vertices per triangle, with or without normals.
	struct Shape {
		std::vector<float> vertices, normals;
		TriangleBVH bvh;

		void add(const Vector3& p) { vertices.insert(vertices.end(), { p.x, p.y, p.z }); }
		void add_normal(const Vector3& n) { normals.insert(normals.end(), { n.x, n.y, n.z }); }

		const TriangleBVH& build() {
			::Mesh mesh{};
			mesh.vertexCount = static_cast<int>(vertices.size() / 3);
			mesh.triangleCount = mesh.vertexCount / 3;
			mesh.vertices = vertices.data();
			mesh.normals = normals.empty() ? nullptr : normals.data();
			::Model model{};
			model.transform = MatrixIdentity();
			model.meshCount = 1;
			model.meshes = &mesh;
			bvh.build_from_model(model);
			return bvh;
		}
	};

	// A ball of radius 1 with few faces: 12 around, 8 from pole to pole. Its true
	// normal at a point is the point itself. (Or one with more faces, or of another radius.)
	enum class Normals { True, None, AllUp };
	Shape ball(Normals normals, bool wound_inwards = false, int around = 12, int down = 8, float radius = 1.0f) {
		Shape s;
		const auto at = [&](int i, int j) {
			const float theta = PI * static_cast<float>(i) / static_cast<float>(down), phi = 2.0f * PI * static_cast<float>(j % around) / static_cast<float>(around);
			return Vector3{ std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
		};
		const auto triangle = [&](const Vector3& a, const Vector3& b, const Vector3& c) {
			for (const Vector3& p : { a, wound_inwards ? c : b, wound_inwards ? b : c }) {
				s.add(Vector3Scale(p, radius));
				if (normals == Normals::True) s.add_normal(p);
				if (normals == Normals::AllUp) s.add_normal({ 0.0f, 1.0f, 0.0f });
			}
		};
		for (int i = 0; i < down; ++i) {
			for (int j = 0; j < around; ++j) {
				if (i > 0) triangle(at(i, j), at(i, j + 1), at(i + 1, j));
				if (i + 1 < down) triangle(at(i, j + 1), at(i + 1, j + 1), at(i + 1, j));
			}
		}
		return s;
	}

	// A scene with the model alone, moved, turned and scaled: a cube whose
	// primitive is made the model (as in bvh_walk.cpp: assets need a window).
	struct Placed {
		BVH bvh;
		Matrix to_world{}, to_local{};

		Placed(const TriangleBVH& model, Vector3 scale, Vector3 rotation = {}, Vector3 position = {}) {
			raytrail::Registry reg;
			auto e = reg.create_entity();
			TransformComponent t;
			t.position = position;
			t.rotation = rotation;
			t.scale = scale;
			e.add_component(t);
			Shape3DComponent cube;
			cube.type = Shape3DComponent::Cube;
			e.add_component(cube);
			raytrail::systems::transform_update(reg);
			bvh.build(reg);
			bvh.m_prims[0].kind = BVH::Prim::Kind::Model;
			bvh.m_prims[0].blas = &model;
			to_world = bvh.m_prims[0].world;
			to_local = bvh.m_prims[0].inv_world;
			// The cube's box, if the model is larger.
			const AABB& own = model.local_bounds;
			for (const float x : { own.min.x, own.max.x })
				for (const float y : { own.min.y, own.max.y })
					for (const float z : { own.min.z, own.max.z }) bvh.m_nodes[0].bounds.grow(Vector3Transform({ x, y, z }, to_world));
		}

		std::optional<HitPayload> meet(const Vector3& from, const Vector3& dir) const {
			return bvh.traverse(from, dir, inverse(dir), FLT_MAX);
		}

		// The model's own direction, or normal, in the world.
		Vector3 direction(const Vector3& d) const {
			return Vector3Subtract(Vector3Transform(d, to_world), Vector3Transform({ 0.0f, 0.0f, 0.0f }, to_world));
		}
		Vector3 normal(const Vector3& n) const {
			const Matrix& m = to_local;
			return Vector3Normalize({ n.x * m.m0 + n.y * m.m1 + n.z * m.m2, n.x * m.m4 + n.y * m.m5 + n.z * m.m6,
				n.x * m.m8 + n.y * m.m9 + n.z * m.m10 });
		}
	};

	// What rays from everywhere find on a ball, from outside or from inside.
	struct Found {
		int   rays = 0, turned = 0;      // hits; those whose normal was turned into sight
		float off = 0.0f;                // the most the light's normal is off the round ball's, in degrees
		float flat = 0.0f;               // ... and the triangle's own
		bool  sides = true;              // each normal on the ray's side, each hit's face the right one
		bool  raised = true;             // the leaving rays start over the triangle, or on it from inside
		int   seen = 0, blocked = 0;     // lights that normal sees; those the ball itself hides
	};
	Found look(const Placed& model, bool inside) {
		Found f;
		for (int i = 0; i < 4000; ++i) {
			// From somewhere to somewhere, in the ball's own space: past its edge too.
			const Vector3 from = Vector3Scale(pick_direction(), inside ? pick(0.0f, 0.8f) : 3.0f);
			const Vector3 to = inside ? Vector3Scale(pick_direction(), 3.0f) : Vector3Scale(pick_direction(), pick(0.0f, 1.0f));
			const Vector3 dir = Vector3Normalize(model.direction(Vector3Subtract(to, from)));
			const auto hit = model.meet(Vector3Transform(from, model.to_world), dir);
			if (!hit) continue;
			++f.rays;
			const Vector3 p = Vector3Transform(hit->hit_point, model.to_local);
			const Vector3 round = Vector3Scale(model.normal(Vector3Normalize(p)), inside ? -1.0f : 1.0f);
			if (hit->front_face == inside || Vector3DotProduct(hit->normal, dir) > 0.0f || Vector3DotProduct(hit->own_normal, dir) >= 0.0f)
				f.sides = false;
			f.flat = std::max(f.flat, apart(hit->own_normal, round));
			if (Vector3DotProduct(round, dir) > -2e-3f) {
				++f.turned; // it faces away from the ray, or nearly
				continue;
			}
			f.off = std::max(f.off, apart(hit->normal, round));
			const Vector3 up = hit->leave({ Vector3Transform(from, model.to_world), dir });
			if (inside ? hit->rise != 0.0f : !(hit->rise >= 0.0f)) f.raised = false;
			// Lights all round: from up there, the ball hides none that normal sees.
			for (int k = 0; !inside && k < 8; ++k) {
				const Vector3 light = pick_direction();
				if (Vector3DotProduct(light, hit->normal) <= 0.0f) continue;
				++f.seen;
				if (model.meet(up, light)) ++f.blocked;
			}
		}
		return f;
	}

}

int main() {
	std::printf("[smooth_normals] running...\n");

	// --- A normal in 32 bits ---
	{
		float worst = 0.0f;
		for (int i = 0; i < 100000; ++i) {
			const Vector3 n = pick_direction();
			worst = std::max(worst, apart(n, unpack_normal(pack_normal(n))));
		}
		std::printf("[smooth_normals] packed: %.4f degrees off at most\n", worst);
		check(worst < 0.01f, "a packed normal comes back less than a hundredth of a degree off");
		bool axes = true;
		for (const Vector3& n : { Vector3{ 1, 0, 0 }, Vector3{ -1, 0, 0 }, Vector3{ 0, 1, 0 }, Vector3{ 0, -1, 0 }, Vector3{ 0, 0, 1 }, Vector3{ 0, 0, -1 } })
			if (Vector3Distance(unpack_normal(pack_normal(n)), n) != 0.0f) axes = false;
		check(axes, "the axes come back exactly");
		// By any length: only the direction is kept.
		check(apart(unpack_normal(pack_normal({ 3.0f, -4.0f, 12.0f })), { 3.0f, -4.0f, 12.0f }) < 0.01f, "a normal needn't be of length 1");
	}

	// --- A triangle keeps the normals its file gives it, where they make sense ---
	{
		const Vector3 own = { 0.0f, 0.0f, 1.0f };
		const Vector3 a = Vector3Normalize({ -0.3f, -0.2f, 1.0f }), b = Vector3Normalize({ 0.4f, -0.1f, 1.0f }), c = Vector3Normalize({ 0.0f, 0.5f, 1.0f });
		const auto with = [&](const Vector3& n0, const Vector3& n1, const Vector3& n2) {
			Triangle t{ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } };
			const Vector3 n[3] = { n0, n1, n2 };
			t.set_normals(n);
			return t;
		};
		const auto is = [](const Triangle& t, const Vector3& n0, const Vector3& n1, const Vector3& n2) {
			return apart(unpack_normal(t.n0), n0) < 0.01f && apart(unpack_normal(t.n1), n1) < 0.01f && apart(unpack_normal(t.n2), n2) < 0.01f;
		};
		const auto back = [](const Vector3& n) { return Vector3Scale(n, -1.0f); };
		const float nan = std::numeric_limits<float>::quiet_NaN();
		Triangle bare{ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } };
		bare.set_normals(nullptr);
		check(is(bare, own, own, own), "without normals, a triangle's are its own");
		check(is(with(a, b, c), a, b, c), "a triangle keeps its vertices' normals");
		check(is(with(Vector3Scale(a, 5.0f), b, Vector3Scale(c, 0.1f)), a, b, c), "of any length");
		check(is(with(back(a), back(b), back(c)), a, b, c), "wound the other way round, they are turned to its side");
		check(is(with(a, { 0.0f, 0.0f, 0.0f }, { nan, 0.0f, 1.0f }), a, own, own), "no direction, or no number: its own");
		check(is(with(a, back(b), c), a, own, c), "one against the other two: its own");
		check(is(with({ 0, 1, 0 }, { 0, 1, 0 }, { 0, 1, 0 }), own, own, own), "all straight up, as raylib gives a file without them: its own");
	}

	// --- A coarse ball is lit as a round one ---
	const Shape made = [] { Shape s = ball(Normals::True); s.build(); return s; }();
	{
		const Placed places[] = {
			{ made.bvh, { 1.0f, 1.0f, 1.0f } },
			{ made.bvh, { 1.5f, 0.7f, 1.0f }, { 20.0f, 50.0f, -35.0f }, { 3.0f, -1.0f, 2.0f } },
			{ made.bvh, { -0.8f, 0.8f, 0.8f }, { 0.0f, 30.0f, 0.0f }, { 0.0f, 4.0f, 0.0f } },
		};
		const char* const names[] = { "as it is", "squashed and turned", "mirrored" };
		for (int i = 0; i < 3; ++i) {
			for (const bool inside : { false, true }) {
				const Found f = look(places[i], inside);
				std::printf("[smooth_normals] %s, from %s: %d rays, %.3f degrees off the round ball's (the triangles' own, %.1f), %d turned into sight, "
					"%d lights seen, %d of them hidden\n", names[i], inside ? "inside" : "outside", f.rays, f.off, f.flat, f.turned, f.seen, f.blocked);
				check(f.rays > 2000 && f.sides, "every hit's normals face the ray, and its side is the right one");
				check(f.off < 0.05f && f.flat > 10.0f, "the normal light sees is the round ball's");
				check(inside || f.turned > 0, "along its edge, where that one faces away, it's turned into sight");
				check(f.raised, "rays leave from over the triangle where the ball bulges, and from the triangle on its other side");
				check(inside || (f.seen > 5000 && f.blocked == 0), "the ball hides no light from a point whose normal sees it");
			}
		}
		// Where those rays start: on the round ball, not on the triangles inside it.
		float start = 0.0f, inside_it = 0.0f;
		for (int i = 0; i < 4000; ++i) {
			const Vector3 from = Vector3Scale(pick_direction(), 3.0f);
			const Vector3 dir = Vector3Normalize(Vector3Subtract(Vector3Scale(pick_direction(), 0.9f), from));
			const auto hit = places[0].meet(from, dir);
			if (!hit) continue;
			const Vector3 up = Vector3Add(hit->hit_point, Vector3Scale(hit->own_normal, hit->rise));
			start = std::max(start, std::abs(Vector3Length(up) - 1.0f));
			inside_it = std::max(inside_it, 1.0f - Vector3Length(hit->hit_point));
		}
		std::printf("[smooth_normals] rays start %.4f off the round ball at most, from triangles as deep as %.4f in it\n", start, inside_it);
		check(start < 0.005f && inside_it > 0.05f, "rays start on the round ball");
	}

	// --- Flat triangles stay flat ---
	{
		Shape plain = ball(Normals::None), up = ball(Normals::AllUp), inwards = ball(Normals::True, true);
		plain.build();
		up.build();
		inwards.build();
		const Placed smooth(made.bvh, { 1.0f, 1.0f, 1.0f }), bare(plain.bvh, { 1.0f, 1.0f, 1.0f }), raylibs(up.bvh, { 1.0f, 1.0f, 1.0f }),
			turned(inwards.bvh, { 1.0f, 1.0f, 1.0f });
		float flat = 0.0f, lifted = 0.0f, same = 0.0f;
		bool faces = true;
		for (int i = 0; i < 2000; ++i) {
			const Vector3 from = Vector3Scale(pick_direction(), 3.0f);
			const Vector3 dir = Vector3Normalize(Vector3Subtract(Vector3Scale(pick_direction(), 0.9f), from));
			for (const Placed* p : { &bare, &raylibs }) {
				const auto hit = p->meet(from, dir);
				if (!hit || Vector3DotProduct(hit->own_normal, dir) > -0.01f) continue;
				flat = std::max(flat, apart(hit->normal, hit->own_normal));
				lifted = std::max(lifted, hit->rise);
			}
			// Wound the other way, its triangles look inwards and its normals still
			// tell what is out: it's lit the same, but a ray from outside meets its back.
			const auto a = smooth.meet(from, dir), b = turned.meet(from, dir);
			if (!a || !b) continue;
			same = std::max(same, apart(a->normal, b->normal));
			if (!a->front_face || b->front_face) faces = false;
		}
		check(flat < 0.01f && lifted < 1e-4f, "without normals, a ball looks like its triangles, and rays leave from them");
		check(same < 0.05f && faces, "wound the other way round, a ball is lit the same");
	}

	// --- A model in units of its own ---
	// The same ball from files that count in others, from a million times larger to a million
	// times smaller, and as big in the scene. As the units are powers of two, not even the
	// rounding is another: any ray must find the same, to the last bit.
	{
		const Vector3 scale = { 1.5f, 0.7f, 1.0f }, turn = { 20.0f, 50.0f, -35.0f }, at = { 3.0f, -1.0f, 2.0f };
		const auto in_units = [](float unit) { Shape s = ball(Normals::True, false, 64, 32, 1.0f / unit); s.build(); return s; };
		const Shape plain = in_units(1.0f);
		const Placed as_it_is(plain.bvh, scale, turn, at);
		for (const int power : { -20, -10, -4, 4, 10, 20 }) {
			const float unit = std::ldexp(1.0f, power);
			const Shape other = in_units(unit);
			const Placed model(other.bvh, Vector3Scale(scale, unit), turn, at);
			int hits = 0, lost = 0, other_place = 0, other_start = 0;
			for (int i = 0; i < 6000; ++i) {
				// From outside, past its edge too, and from inside.
				const bool inside = i % 3 == 0;
				const Vector3 from = Vector3Scale(pick_direction(), inside ? pick(0.0f, 0.8f) : pick(1.2f, 30.0f));
				const Vector3 dir = Vector3Normalize(as_it_is.direction(Vector3Subtract(Vector3Scale(pick_direction(), pick(0.5f, 1.1f)), from)));
				const Vector3 eye = Vector3Transform(from, as_it_is.to_world);
				const auto a = as_it_is.meet(eye, dir), b = model.meet(eye, dir);
				if (a) ++hits;
				if (a.has_value() != b.has_value()) ++lost;
				if (!a || !b) continue;
				const auto same = [](const Vector3& p, const Vector3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
				if (a->hit_distance != b->hit_distance || a->front_face != b->front_face || !same(a->normal, b->normal) || !same(a->own_normal, b->own_normal))
					++other_place;
				if (a->lift != b->lift || a->rise != b->rise) ++other_start;
			}
			std::printf("[smooth_normals] in units %g times as large: of %d hits, %d not the same or none, %d elsewhere, and %d whose rays leave from elsewhere\n",
				unit, hits, lost, other_place, other_start);
			check(hits > 5000 && lost == 0 && other_place == 0, "a model looks the same whatever its units");
			check(other_start == 0, "and the rays that leave it start at the same place");
		}
	}

	// --- Which models are closed, their triangles' backs never seen from outside ---
	{
		const auto closed = [](std::initializer_list<Shape> pieces) {
			Shape all;
			float x = 0.0f;
			for (const Shape& piece : pieces) {
				for (size_t i = 0; i < piece.vertices.size(); i += 3)
					all.add({ piece.vertices[i] + x, piece.vertices[i + 1], piece.vertices[i + 2] });
				x += 3.0f; // side by side
			}
			return all.build().closed;
		};
		const Shape whole = ball(Normals::None), inwards = ball(Normals::None, true);
		Shape open = whole, sheet;
		open.vertices.resize(open.vertices.size() - 9);
		for (const Vector3& p : { Vector3{ 0, 0, 0 }, Vector3{ 1, 0, 0 }, Vector3{ 0, 1, 0 } }) sheet.add(p);
		check(closed({ whole }) && closed({ whole, whole }), "a ball is closed, and so are two");
		check(!closed({ open }) && !closed({ whole, open }), "without one of its triangles, it isn't");
		check(!closed({ sheet }) && !closed({ whole, sheet }), "nor is a triangle alone, or next to a ball");
		check(!closed({ inwards }) && !closed({ whole, inwards }), "nor a ball wound inwards, whose backs are outside");
	}

	// --- In sight ---
	{
		bool seen = true, kept = true, unit = true;
		for (int i = 0; i < 20000; ++i) {
			const Vector3 n = pick_direction(), d = pick_direction();
			const Vector3 s = in_sight(n, d);
			if (Vector3DotProduct(s, d) > 0.0f) seen = false;
			if (Vector3DotProduct(n, d) < -1e-3f && Vector3Distance(s, n) != 0.0f) kept = false;
			if (std::abs(Vector3Length(s) - 1.0f) > 1e-5f) unit = false;
		}
		check(seen && unit, "a normal turned into sight faces the ray");
		check(kept, "one already in sight stays as it is");
	}

	if (s_failures == 0) std::printf("[smooth_normals] all tests passed\n");
	else std::printf("[smooth_normals] %d test(s) FAILED\n", s_failures);
	return s_failures == 0 ? 0 : 1;
}
