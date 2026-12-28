#include "raytrail/render/renderer.hpp"

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../assets/assets_internal.hpp"
#include "raytrail/core/engine.hpp"
#include "raytrail/ecs/components.hpp"
#include "raytrail/core/file_system.hpp"
#include "raytrail/core/logger.hpp"
#include "raytrail/render/bvh.hpp" // a model's bounds, cached with its BVH
#include "raytrail/render/environment_map.hpp"
#include "raytrail/render/raytracing_math.hpp" // the path tracer's colours and BRDF table, which the lighting shares
#include "raytrail/render/sky_light.hpp"
#include "raytrail/scene/environment.hpp"
#include <raytrail/ecs/ecs.hpp>

namespace raytrail::render {

	static Shader s_LightingShader;
	static Shader s_DepthShader;  // shadow-map pass: positions only
	static Shader s_ShownShader;  // how a surface is drawn, in place of its light (Shown)
	static Shader s_DefaultShader;
	static bool s_LightingEnabled = true;
	static int s_ViewPosLoc;
	static int s_UnlitLoc;
	static int s_ModelLiftLoc;
	static int s_ShownLoc, s_ShownPixelsLoc, s_ShownSpreadLoc;

	// Point Lights
#define MAX_LIGHTS 8
	static int s_LightCountLoc;
	static int s_LightPosLoc[MAX_LIGHTS];
	static int s_LightIrradianceLoc[MAX_LIGHTS];

	// Directional Light
	static int s_DirLightDirLoc;
	static int s_DirLightIrradianceLoc;
	static int s_HasDirLightLoc;

	// The sky's light (the ambient term): its irradiance in spherical harmonics
	// (sky_light.hpp), the turn into its frame, and the ambient fill.
	static int s_SkyShLoc = -1;
	static int s_SkyTurnLoc = -1;
	static int s_SkyFillLoc = -1;
	static int s_SkyFillUpLoc = -1;

	// The tone curve's exposure, and the BRDF's table (its specular lobe's albedo).
	static int s_ExposureLoc = -1;
	static int s_ViewLightLoc = -1;
	static int s_SpecularLutLoc = -1;
	static unsigned int s_SpecularLut = 0;

	// Directional-light shadow map. Extent and resolution come from the
	// DirectionalLightComponent (per-light, artist-tunable in the inspector);
	// the depth target is (re)created lazily whenever the resolution changes.
	static RenderTexture2D s_ShadowMap = { 0 };
	static int s_ShadowMapRes = 0; // current depth-target size (0 = not created)
	static Matrix s_LightVP = { 0 };
	static bool s_ShadowsReady = false; // render_shadows produced a map this frame
	static float s_ModelLift = 0.0f; // how far from its surface a model looks the map up (lighting.fs)
	static bool s_SunOn = false; // render_world found a sun this frame
	static int s_ShadowMapLoc;
	static int s_LightVPLoc;
	static int s_ShadowsEnabledLoc;
	static int s_ShadowMapResLoc;

	// Unit primitives, uploaded to the GPU once by init(). The immediate-mode
	// DrawSphere/DrawCube they replace regenerated every vertex (a 16x16 sphere is
	// over 8000 sin/cos calls) and transformed it on the CPU, in both the shadow and
	// the main pass, every frame.
	static Mesh s_CubeMesh = { 0 };
	static Mesh s_SphereMesh = { 0 };
	static Mesh s_PlaneMesh = { 0 };
	static Material s_PrimitiveMaterial = { 0 }; // default texture, white: the colour is per instance

	// The sky pass (draw_sky): its program (sky.vs/.fs), which draws one triangle
	// over the target from an empty vertex array, and its uniforms.
	static Shader s_SkyShader;
	static bool s_SkyReady = false;
	static unsigned int s_SkyVao = 0;
	struct SkyLocs {
		int cam_fwd = -1, cam_right = -1, cam_up = -1, fov_scale = -1, aspect = -1;
		int horizon = -1, zenith = -1, intensity = -1, exposure = -1;
		int map = -1, has_map = -1, map_turn = -1;
	};
	static SkyLocs s_SkyLoc;
	// The sky's map for the views: the one the environment last named (read once,
	// tried once if it can't be), shared with the path tracer, its texture for
	// the sky pass, and its light for the lighting (its sun, its harmonics).
	static std::string s_SkyMapPath;
	static std::shared_ptr<const EnvironmentMap> s_SkyMap;
	static unsigned int s_SkyMapTexture = 0;
	static MapLight s_SkyLight;
	static void release_sky_map() {
		if (s_SkyMapTexture != 0) rlUnloadTexture(s_SkyMapTexture);
		s_SkyMapTexture = 0;
		s_SkyMap.reset();
		s_SkyMapPath.clear();
		s_SkyLight = {};
	}
	// Takes up the map the environment names, when the name changes: whichever
	// of the sky pass, the shadow pass and the lighting asks first.
	static void sync_sky_map(const raytrail::scene::Environment& env) {
		if (env.map == s_SkyMapPath) return;
		release_sky_map();
		s_SkyMapPath = env.map;
		if (!env.map.empty()) s_SkyMap = load_environment_map(env.map);
		if (!s_SkyMap) return;
		s_SkyMapTexture = create_environment_texture(*s_SkyMap);
		s_SkyLight = map_light(*s_SkyMap);
		if (s_SkyLight.sun.found) {
			const Vector3 d = s_SkyLight.sun.direction;
			raytrail::logger::info(TextFormat("The sky's sun lights the real-time views: %.1f deg up, %.1f deg round unturned (%d texels)",
				std::asin(std::clamp(d.y, -1.0f, 1.0f)) * RAD2DEG, std::atan2(d.x, -d.z) * RAD2DEG, s_SkyLight.sun.texels));
		}
	}

	inline static ::Color to_ray(raytrail::Color c) { return ::Color{ c.r, c.g, c.b, c.a }; }

	// ==================================================================
	// Instanced drawing
	// ==================================================================
	// Every object is drawn as an instance of its mesh. Per pass, the visible
	// objects' world matrices and materials go into one buffer, uploaded once,
	// and each mesh (the three unit primitives, each mesh of each model) is one
	// draw call however many objects use it. Drawn one at a time, every object
	// cost a draw call and a handful of uniform uploads.

	// One object's per-instance attributes, as lighting.vs and depth.vs read them.
	struct InstanceData {
		float transform[16]; // world matrix, column-major (a GLSL mat4)
		float color[4];      // shape colour / model tint, 0..1
		float albedo[4];     // MaterialComponent albedo, 0..1
		float material[4];   // roughness, metallic, emission power, has a material (0/1)
	};

	// Attribute locations, fixed in the shaders (layout qualifiers) above the
	// ones raylib binds for mesh data.
	constexpr unsigned int kAttrTransform = 9;
	constexpr unsigned int kAttrColor = 13;
	constexpr unsigned int kAttrAlbedo = 14;
	constexpr unsigned int kAttrMaterial = 15;

	// Which sides of its triangles a batch draws. What is open, a plane or some models, shows
	// both. What is closed shows its front, and drawing the rest would cost time for nothing,
	// unless the viewer is in it: its inside is then a batch of its own, as the sun doesn't
	// get in there.
	enum Sides { kFront, kBoth, kInside };

	// One draw call: `count` instances of `mesh` from `first` in s_Instances.
	struct Batch {
		const Mesh* mesh;
		const Material* material; // its diffuse map and colour (a model's); primitives use the default
		int first;
		int count;
		bool mirrored; // a negative scale makes mirror images of them
		Sides sides;
		bool model;    // not a unit primitive
	};

	struct ModelInstance {
		std::uint32_t handle;
		bool mirrored; // this and the next, its Batch's
		Sides sides;
		InstanceData data;
	};

	struct Wire { Matrix transform; ::Color color; bool cube; };

	static std::vector<InstanceData> s_Instances;
	static std::vector<Batch> s_Batches;
	static std::vector<InstanceData> s_ShapeInstances[3][2][3]; // by Shape3DComponent::Type, mirrored or not, and Sides
	static std::vector<ModelInstance> s_ModelInstances;
	static std::vector<Wire> s_Wires;
	static unsigned int s_InstanceVbo = 0;
	static int s_TrianglesDrawn = 0; // by the last render_world

#if defined(_WIN32)
#define RAYTRAIL_GL_APIENTRY __stdcall
#else
#define RAYTRAIL_GL_APIENTRY
#endif
	constexpr unsigned int kGlArrayBuffer = 0x8892;
	constexpr unsigned int kGlStreamDraw = 0x88E0;
	constexpr unsigned int kGlClockwise = 0x0900;
	constexpr unsigned int kGlCounterClockwise = 0x0901;
	constexpr unsigned int kGlLess = 0x0201;
	constexpr unsigned int kGlLessOrEqual = 0x0203;

	// Uploads s_Instances. glBufferData hands the driver fresh storage each time,
	// so a pass never waits for the previous one's draws to finish reading the
	// buffer (rlgl only wraps glBufferSubData, which can).
	static void upload_instances() {
		using BufferDataFn = void (RAYTRAIL_GL_APIENTRY*)(unsigned int, std::ptrdiff_t, const void*, unsigned int);
		static const BufferDataFn buffer_data = reinterpret_cast<BufferDataFn>(rlGetProcAddress("glBufferData"));

		const int bytes = static_cast<int>(s_Instances.size() * sizeof(InstanceData));
		rlDisableVertexArray(); // the upload must not touch any mesh's vertex array
		if (s_InstanceVbo == 0 || !buffer_data) {
			if (s_InstanceVbo != 0) rlUnloadVertexBuffer(s_InstanceVbo);
			s_InstanceVbo = rlLoadVertexBuffer(s_Instances.data(), bytes, true);
		} else {
			rlEnableVertexBuffer(s_InstanceVbo);
			buffer_data(kGlArrayBuffer, bytes, s_Instances.data(), kGlStreamDraw);
		}
		rlDisableVertexBuffer();
	}

	// Which way round a triangle's corners go on the image when its front shows (rlgl
	// has no call for it): counter-clockwise, but for a mirror image's.
	static void set_front_face(unsigned int way) {
		using FrontFaceFn = void (RAYTRAIL_GL_APIENTRY*)(unsigned int);
		static const FrontFaceFn front_face = reinterpret_cast<FrontFaceFn>(rlGetProcAddress("glFrontFace"));
		if (front_face) front_face(way);
	}

	// How a pixel's depth has to be to draw over the one that's there (rlgl has no call
	// for it): less or equal, but for an inside's.
	static void set_depth_test(unsigned int how) {
		using DepthFuncFn = void (RAYTRAIL_GL_APIENTRY*)(unsigned int);
		static const DepthFuncFn depth_func = reinterpret_cast<DepthFuncFn>(rlGetProcAddress("glDepthFunc"));
		if (depth_func) depth_func(how);
	}

	// The six planes of a view-projection's clip volume (Gribb & Hartmann), to
	// skip objects whose bounding box lies wholly outside it.
	struct Frustum {
		Vector4 planes[6];
		Vector3 near_lo, near_hi; // the box round what the image takes of the near plane

		static Frustum from(const Matrix& vp) {
			// raylib stores element (row r, column c) in m[c * 4 + r].
			const Vector4 r0 = { vp.m0, vp.m4, vp.m8, vp.m12 };
			const Vector4 r1 = { vp.m1, vp.m5, vp.m9, vp.m13 };
			const Vector4 r2 = { vp.m2, vp.m6, vp.m10, vp.m14 };
			const Vector4 r3 = { vp.m3, vp.m7, vp.m11, vp.m15 };
			const auto add = [](Vector4 a, Vector4 b) { return Vector4{ a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w }; };
			const auto sub = [](Vector4 a, Vector4 b) { return Vector4{ a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w }; };
			Frustum f{ { add(r3, r0), sub(r3, r0), add(r3, r1), sub(r3, r1), add(r3, r2), sub(r3, r2) }, {}, {} };

			// The image's corners on the near plane, back in the world.
			const Matrix back = MatrixInvert(vp);
			for (int i = 0; i < 4; ++i) {
				const Quaternion q = QuaternionTransform({ (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, -1.0f, 1.0f }, back);
				const Vector3 corner = { q.x / q.w, q.y / q.w, q.z / q.w };
				f.near_lo = i == 0 ? corner : Vector3Min(f.near_lo, corner);
				f.near_hi = i == 0 ? corner : Vector3Max(f.near_hi, corner);
			}
			return f;
		}

		// False only when the box (centre, half extents) is wholly behind a plane.
		bool may_see(const Vector3& c, const Vector3& h) const {
			for (const Vector4& p : planes) {
				const float r = std::abs(p.x) * h.x + std::abs(p.y) * h.y + std::abs(p.z) * h.z;
				if (p.x * c.x + p.y * c.y + p.z * c.z + p.w < -r) return false;
			}
			return true;
		}

		// Whether the near plane may cut the box somewhere in the image: the viewer is in it,
		// or nearly, and what's in the box can show its inside.
		bool may_cut(const Vector3& c, const Vector3& h) const {
			return c.x - h.x <= near_hi.x && c.x + h.x >= near_lo.x
				&& c.y - h.y <= near_hi.y && c.y + h.y >= near_lo.y
				&& c.z - h.z <= near_hi.z && c.z + h.z >= near_lo.z;
		}
	};

	// World-space half extents of a box with these local half extents, centred
	// on the local origin, under the matrix's linear part.
	static Vector3 world_half(const Matrix& m, const Vector3& h) {
		return {
			std::abs(m.m0) * h.x + std::abs(m.m4) * h.y + std::abs(m.m8) * h.z,
			std::abs(m.m1) * h.x + std::abs(m.m5) * h.y + std::abs(m.m9) * h.z,
			std::abs(m.m2) * h.x + std::abs(m.m6) * h.y + std::abs(m.m10) * h.z };
	}

	static void put_color(float* out, raytrail::Color c) {
		out[0] = c.r / 255.0f; out[1] = c.g / 255.0f; out[2] = c.b / 255.0f; out[3] = c.a / 255.0f;
	}

	static InstanceData make_instance(raytrail::Registry& reg, raytrail::entity::entity_id e, const Matrix& world,
		raytrail::Color color, bool with_material) {
		InstanceData d{};
		const float16 f = MatrixToFloatV(world); // column-major
		std::copy(f.v, f.v + 16, d.transform);
		if (!with_material) return d; // depth pass: positions only
		put_color(d.color, color);
		if (const auto* mat = reg.try_get_component<raytrail::components::MaterialComponent>(e)) {
			put_color(d.albedo, mat->albedo);
			d.material[0] = mat->roughness;
			d.material[1] = mat->metallic;
			d.material[2] = mat->emission_power;
			d.material[3] = 1.0f;
		}
		return d;
	}

	// The path tracer shows what's behind glass, and the views draw it opaque: only its
	// front, so that from behind it, or from within, they show the same as the tracer.
	static bool is_glass(raytrail::Registry& reg, raytrail::entity::entity_id e) {
		const auto* mat = reg.try_get_component<raytrail::components::MaterialComponent>(e);
		return mat && mat->transmission > 0.0f && mat->emission_power <= 0.0f; // (what glows is no glass)
	}

	// Gathers the objects `view` may see into s_Instances and s_Batches, and the
	// wireframes into s_Wires. The shadow pass needs no materials.
	static void collect(raytrail::Registry& reg, const Frustum& view, bool with_material) {
		s_Instances.clear();
		s_Batches.clear();
		s_Wires.clear();
		s_ModelInstances.clear();
		for (auto& type : s_ShapeInstances) for (auto& way : type) for (auto& v : way) v.clear();
		const auto mirrored = [](const Matrix& m) { return MatrixDeterminant(m) < 0.0f; };
		// Calls `add` with the sides that an object shows, as the path tracer sees it. `inside`:
		// it's closed, but the near plane may cut it.
		const auto show = [&](raytrail::entity::entity_id e, bool open, bool inside, const auto& add) {
			const bool back = (open || inside) && !is_glass(reg, e);
			add(open && back ? kBoth : kFront);
			if (!open && back) add(kInside);
		};

		using Shape = raytrail::components::Shape3DComponent;
		for (auto [e, shape, t] : reg.view<Shape, raytrail::components::TransformComponent>()) {
			const Matrix& m = t.model_matrix;
			const Vector3 centre = { m.m12, m.m13, m.m14 };
			Vector3 half;
			switch (shape.type) {
			case Shape::Sphere: // exact for the ellipsoid
				half = { std::sqrt(m.m0 * m.m0 + m.m4 * m.m4 + m.m8 * m.m8),
						 std::sqrt(m.m1 * m.m1 + m.m5 * m.m5 + m.m9 * m.m9),
						 std::sqrt(m.m2 * m.m2 + m.m6 * m.m6 + m.m10 * m.m10) };
				break;
			case Shape::Plane: half = world_half(m, { 1.0f, 0.0f, 1.0f }); break;
			default:           half = world_half(m, { 1.0f, 1.0f, 1.0f }); break;
			}
			if (!view.may_see(centre, half)) continue;

			if (shape.wireframe && shape.type != Shape::Plane) {
				s_Wires.push_back({ m, to_ray(shape.color), shape.type == Shape::Cube });
				continue;
			}
			const InstanceData data = make_instance(reg, e, m, shape.color, with_material);
			show(e, shape.type == Shape::Plane, view.may_cut(centre, half), [&](Sides sides) {
				s_ShapeInstances[shape.type][mirrored(m)][sides].push_back(data);
			});
		}

		for (auto [e, mc, t] : reg.view<raytrail::components::Model3DComponent, raytrail::components::TransformComponent>()) {
			const ::Model* model = raytrail::assets::internal_get_model(mc.model);
			if (!model || model->meshCount == 0) continue;
			// Culled by the model's bounds, cached with its BVH (model space, after
			// the model's own transform, as drawn).
			bool open = true, inside = false;
			if (const auto* blas = raytrail::assets::internal_get_model_bvh(mc.model); blas && blas->local_bounds.valid()) {
				const auto& b = blas->local_bounds;
				const Vector3 lc = Vector3Scale(Vector3Add(b.min, b.max), 0.5f);
				const Vector3 lh = Vector3Scale(Vector3Subtract(b.max, b.min), 0.5f);
				const Vector3 centre = Vector3Transform(lc, t.model_matrix), half = world_half(t.model_matrix, lh);
				if (!view.may_see(centre, half)) continue;
				open = !blas->closed;
				inside = view.may_cut(centre, half);
			}
			// As DrawModel draws it: the model's own transform, then the entity's.
			const Matrix world = MatrixMultiply(model->transform, t.model_matrix);
			const InstanceData data = make_instance(reg, e, world, mc.tint, with_material);
			show(e, open, inside, [&](Sides sides) { s_ModelInstances.push_back({ mc.model.handle, mirrored(world), sides, data }); });
		}

		const Mesh* unit[3] = { &s_CubeMesh, &s_SphereMesh, &s_PlaneMesh };
		for (int k = 0; k < 3; ++k) {
			for (const bool mirror : { false, true }) {
				for (const Sides sides : { kFront, kBoth, kInside }) {
					const auto& some = s_ShapeInstances[k][mirror][sides];
					if (some.empty()) continue;
					s_Batches.push_back({ unit[k], &s_PrimitiveMaterial, static_cast<int>(s_Instances.size()),
						static_cast<int>(some.size()), mirror, sides, false });
					s_Instances.insert(s_Instances.end(), some.begin(), some.end());
				}
			}
		}

		// A model's instances side by side, those drawn alike, and drawn once per mesh of
		// the model.
		const auto kind = [](const ModelInstance& i) { return std::tuple(i.handle, i.mirrored, i.sides); };
		std::stable_sort(s_ModelInstances.begin(), s_ModelInstances.end(),
			[&](const auto& a, const auto& b) { return kind(a) < kind(b); });
		for (std::size_t i = 0; i < s_ModelInstances.size();) {
			const ModelInstance& one = s_ModelInstances[i];
			std::size_t j = i;
			while (j < s_ModelInstances.size() && kind(s_ModelInstances[j]) == kind(one)) ++j;
			const ::Model* model = raytrail::assets::internal_get_model(raytrail::assets::ModelId{ one.handle });
			const int first = static_cast<int>(s_Instances.size());
			for (std::size_t k = i; k < j; ++k) s_Instances.push_back(s_ModelInstances[k].data);
			for (int mesh = 0; mesh < model->meshCount; ++mesh) {
				const int mi = model->meshMaterial ? model->meshMaterial[mesh] : 0;
				const Material* material = (model->materials && mi < model->materialCount) ? &model->materials[mi] : &s_PrimitiveMaterial;
				s_Batches.push_back({ &model->meshes[mesh], material, first, static_cast<int>(j - i), one.mirrored, one.sides, true });
			}
			i = j;
		}
	}

	static void instance_attribute(unsigned int location, int offset) {
		rlEnableVertexAttribute(location);
		rlSetVertexAttribute(location, 4, RL_FLOAT, false, static_cast<int>(sizeof(InstanceData)), offset);
		rlSetVertexAttributeDivisor(location, 1);
	}

	// Draws one batch with the program already bound. The per-instance arrays
	// are attached to the mesh's vertex array for the draw and detached after it,
	// so raylib's own draws of the mesh see it as they left it.
	static void draw_batch(const Batch& b, bool with_material) {
		if (!rlEnableVertexArray(b.mesh->vaoId)) return; // every mesh here was uploaded with one
		rlEnableVertexBuffer(s_InstanceVbo);
		const int base = b.first * static_cast<int>(sizeof(InstanceData));
		for (unsigned int c = 0; c < 4; ++c)
			instance_attribute(kAttrTransform + c, base + static_cast<int>(offsetof(InstanceData, transform) + c * 4 * sizeof(float)));
		if (with_material) {
			instance_attribute(kAttrColor, base + static_cast<int>(offsetof(InstanceData, color)));
			instance_attribute(kAttrAlbedo, base + static_cast<int>(offsetof(InstanceData, albedo)));
			instance_attribute(kAttrMaterial, base + static_cast<int>(offsetof(InstanceData, material)));
		}

		if (b.mirrored) set_front_face(kGlClockwise);
		if (b.sides == kBoth) rlDisableBackfaceCulling();
		if (b.sides == kInside) {
			rlSetCullFace(RL_CULL_FACE_FRONT);
			set_depth_test(kGlLess); // along its edges it's as deep as its front, which wins
		}
		if (b.mesh->indices) rlDrawVertexArrayElementsInstanced(0, b.mesh->triangleCount * 3, 0, b.count);
		else rlDrawVertexArrayInstanced(0, b.mesh->vertexCount, b.count);
		if (b.sides == kInside) {
			rlSetCullFace(RL_CULL_FACE_BACK);
			set_depth_test(kGlLessOrEqual);
		}
		if (b.sides == kBoth) rlEnableBackfaceCulling();
		if (b.mirrored) set_front_face(kGlCounterClockwise);

		for (unsigned int c = 0; c < 4; ++c) rlDisableVertexAttribute(kAttrTransform + c);
		if (with_material) {
			rlDisableVertexAttribute(kAttrColor);
			rlDisableVertexAttribute(kAttrAlbedo);
			rlDisableVertexAttribute(kAttrMaterial);
		}
		rlDisableVertexArray();
		rlDisableVertexBuffer();
	}

	// Wireframes are a debug view, drawn unlit in their flat colour on rlgl's
	// immediate batch (default shader; planes never had one).
	static void draw_wires() {
		for (const Wire& w : s_Wires) {
			rlPushMatrix();
			Matrix gl = MatrixTranspose(w.transform);
			rlMultMatrixf((float*)&gl);
			if (w.cube) DrawCubeWires({ 0, 0, 0 }, 2.0f, 2.0f, 2.0f, w.color);
			else DrawSphereWires({ 0, 0, 0 }, 1.0f, 16, 16, w.color);
			rlPopMatrix();
		}
		rlDrawRenderBatchActive();
	}

	// Draws every Shape3D primitive and Model3D mesh that `view_proj` may see, with one
	// program: the lighting one shades them; the shadow pass's and the one that shows how
	// they are drawn take their positions only.
	static void draw_geometry(raytrail::Registry& reg, const Matrix& view_proj, const Shader& program) {
		const bool lit = program.id == s_LightingShader.id;
		rlDrawRenderBatchActive(); // whatever rlgl has batched draws first
		collect(reg, Frustum::from(view_proj), lit);

		if (!s_Instances.empty()) {
			upload_instances();
			if (lit) {
				rlEnableShader(s_LightingShader.id);
				rlSetUniformMatrix(s_LightingShader.locs[SHADER_LOC_MATRIX_MVP], view_proj);
				const int unlit = s_LightingEnabled ? 0 : 1;
				rlSetUniform(s_UnlitLoc, &unlit, SHADER_UNIFORM_INT, 1);
				const int slot = 0;
				rlSetUniform(s_LightingShader.locs[SHADER_LOC_MAP_DIFFUSE], &slot, SHADER_UNIFORM_INT, 1);
				rlActiveTextureSlot(0);
				for (const Batch& b : s_Batches) {
					// A model's material colour and diffuse map (the tint is per
					// instance); white and the default texture for primitives.
					const MaterialMap& map = b.material->maps[MATERIAL_MAP_DIFFUSE];
					const float diffuse[4] = { map.color.r / 255.0f, map.color.g / 255.0f, map.color.b / 255.0f, map.color.a / 255.0f };
					rlSetUniform(s_LightingShader.locs[SHADER_LOC_COLOR_DIFFUSE], diffuse, SHADER_UNIFORM_VEC4, 1);
					rlEnableTexture(map.texture.id != 0 ? map.texture.id : rlGetTextureIdDefault());
					const float lift = b.model ? s_ModelLift : 0.0f;
					rlSetUniform(s_ModelLiftLoc, &lift, SHADER_UNIFORM_FLOAT, 1);
					// The sun doesn't get into what is closed. The map alone would let some in
					// along the edges, where a wall is no thicker than its margin.
					const int sun = s_SunOn && !(b.sides == kInside && s_ShadowsReady) ? 1 : 0;
					rlSetUniform(s_HasDirLightLoc, &sun, SHADER_UNIFORM_INT, 1);
					draw_batch(b, true);
				}
				rlDisableTexture();
			} else {
				rlEnableShader(program.id);
				rlSetUniformMatrix(program.locs[SHADER_LOC_MATRIX_MVP], view_proj);
				for (const Batch& b : s_Batches) draw_batch(b, false);
			}
			rlDisableShader();
		}

		draw_wires();
	}

	// A depth-texture-only framebuffer (regular RenderTextures use a non-sampleable
	// depth renderbuffer; shadow mapping needs to *read* the depth back in a shader).
	static RenderTexture2D load_depth_target(int width, int height) {
		RenderTexture2D target = { 0 };
		target.id = rlLoadFramebuffer();
		target.texture.width = width;
		target.texture.height = height;

		if (target.id == 0) {
			raytrail::logger::error("Shadow map: could not create a framebuffer - shadows disabled");
			return target;
		}

		rlEnableFramebuffer(target.id);
		target.depth.id = rlLoadTextureDepth(width, height, false);
		target.depth.width = width;
		target.depth.height = height;
		target.depth.mipmaps = 1;
		rlFramebufferAttach(target.id, target.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
		if (!rlFramebufferComplete(target.id))
			raytrail::logger::error("Shadow map: framebuffer incomplete - shadows disabled");
		rlDisableFramebuffer();
		return target;
	}

	void init() {
		// 1. Load the shaders: lighting for the main pass, depth for the shadow map,
		// and the one that shows how things are drawn
		std::string vsCode = raytrail::fs::read_text("engine://shaders/lighting.vs");
		std::string fsCode = raytrail::fs::read_text("engine://shaders/lighting.fs");
		s_LightingShader = LoadShaderFromMemory(vsCode.c_str(), fsCode.c_str());
		vsCode = raytrail::fs::read_text("engine://shaders/depth.vs");
		fsCode = raytrail::fs::read_text("engine://shaders/depth.fs");
		s_DepthShader = LoadShaderFromMemory(vsCode.c_str(), fsCode.c_str());
		fsCode = raytrail::fs::read_text("engine://shaders/shown.fs");
		s_ShownShader = LoadShaderFromMemory(vsCode.c_str(), fsCode.c_str());

		// 2. Cache Raylib's Default Shader
		s_DefaultShader.id = rlGetShaderIdDefault();
		s_DefaultShader.locs = rlGetShaderLocsDefault();

		// 3. Cache Uniforms
		s_ViewPosLoc = GetShaderLocation(s_LightingShader, "viewPos");
		s_UnlitLoc = GetShaderLocation(s_LightingShader, "unlit");
		s_ModelLiftLoc = GetShaderLocation(s_LightingShader, "modelLift");
		s_ShownLoc = GetShaderLocation(s_ShownShader, "shown");
		s_ShownPixelsLoc = GetShaderLocation(s_ShownShader, "pixels");
		s_ShownSpreadLoc = GetShaderLocation(s_ShownShader, "spread");

		s_LightCountLoc = GetShaderLocation(s_LightingShader, "lightCount");

		for (int i = 0; i < MAX_LIGHTS; i++) {
			s_LightPosLoc[i] = GetShaderLocation(s_LightingShader, TextFormat("lights[%i].position", i));
			s_LightIrradianceLoc[i] = GetShaderLocation(s_LightingShader, TextFormat("lights[%i].irradiance", i));
		}

		s_DirLightDirLoc = GetShaderLocation(s_LightingShader, "dirLightDir");
		s_DirLightIrradianceLoc = GetShaderLocation(s_LightingShader, "dirLightIrradiance");
		s_HasDirLightLoc = GetShaderLocation(s_LightingShader, "hasDirLight");
		s_SkyShLoc = GetShaderLocation(s_LightingShader, "sky_sh");
		s_SkyTurnLoc = GetShaderLocation(s_LightingShader, "sky_turn");
		s_SkyFillLoc = GetShaderLocation(s_LightingShader, "sky_fill");
		s_SkyFillUpLoc = GetShaderLocation(s_LightingShader, "sky_fill_up");
		s_ExposureLoc = GetShaderLocation(s_LightingShader, "exposure");
		s_ViewLightLoc = GetShaderLocation(s_LightingShader, "view_light");
		s_SpecularLutLoc = GetShaderLocation(s_LightingShader, "specular_albedo_lut");
		s_SpecularLut = raytrail::raytracing::create_specular_albedo_texture();

		// 4. Shadow Map (uniform locations only — the depth target is created
		// lazily by render_shadows at the light's configured resolution)
		s_ShadowMapLoc = GetShaderLocation(s_LightingShader, "shadowMap");
		s_LightVPLoc = GetShaderLocation(s_LightingShader, "lightVP");
		s_ShadowsEnabledLoc = GetShaderLocation(s_LightingShader, "shadowsEnabled");
		s_ShadowMapResLoc = GetShaderLocation(s_LightingShader, "shadowMapResolution");

		// 5. Unit primitives, with the extents the immediate-mode calls used
		// (2x2x2 cube, radius-1 sphere, 2x2 plane), so scene scales keep their meaning.
		// The sphere is 32x32 rather than the immediate-mode 16x16: at 16x16 this mesh
		// shows its silhouette as visible facets, and once it lives on the GPU the extra
		// vertices cost nothing measurable.
		s_CubeMesh = GenMeshCube(2.0f, 2.0f, 2.0f);
		s_SphereMesh = GenMeshSphere(1.0f, 32, 32);
		// Its true normals, which on a sphere of radius 1 are its vertices' own
		// positions. raylib averages the faces around each vertex, and as every
		// quad is split along the same diagonal they lean, up to a degree: metals'
		// highlights showed beside where the path tracer finds them.
		for (int i = 0; i < s_SphereMesh.vertexCount; ++i) {
			const float* p = s_SphereMesh.vertices + i * 3;
			const Vector3 n = Vector3Normalize({ p[0], p[1], p[2] });
			s_SphereMesh.normals[i * 3 + 0] = n.x;
			s_SphereMesh.normals[i * 3 + 1] = n.y;
			s_SphereMesh.normals[i * 3 + 2] = n.z;
		}
		UpdateMeshBuffer(s_SphereMesh, RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL, s_SphereMesh.normals,
			s_SphereMesh.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
		s_PlaneMesh = GenMeshPlane(2.0f, 2.0f, 1, 1);
		s_PrimitiveMaterial = LoadMaterialDefault();

		// 6. The sky pass. raylib hands back its default shader when one fails to
		// build: then there is no sky pass, and the views show their clear colour.
		vsCode = raytrail::fs::read_text("engine://shaders/sky.vs");
		fsCode = raytrail::fs::read_text("engine://shaders/sky.fs");
		s_SkyShader = LoadShaderFromMemory(vsCode.c_str(), fsCode.c_str());
		s_SkyVao = rlLoadVertexArray();
		s_SkyReady = s_SkyShader.id != 0 && s_SkyShader.id != rlGetShaderIdDefault() && s_SkyVao != 0;
		if (s_SkyReady) {
			s_SkyLoc.cam_fwd = GetShaderLocation(s_SkyShader, "cam_fwd");
			s_SkyLoc.cam_right = GetShaderLocation(s_SkyShader, "cam_right");
			s_SkyLoc.cam_up = GetShaderLocation(s_SkyShader, "cam_up");
			s_SkyLoc.fov_scale = GetShaderLocation(s_SkyShader, "fov_scale");
			s_SkyLoc.aspect = GetShaderLocation(s_SkyShader, "aspect");
			s_SkyLoc.horizon = GetShaderLocation(s_SkyShader, "sky_horizon");
			s_SkyLoc.zenith = GetShaderLocation(s_SkyShader, "sky_zenith");
			s_SkyLoc.intensity = GetShaderLocation(s_SkyShader, "sky_intensity");
			s_SkyLoc.exposure = GetShaderLocation(s_SkyShader, "exposure");
			s_SkyLoc.map = GetShaderLocation(s_SkyShader, "sky_map");
			s_SkyLoc.has_map = GetShaderLocation(s_SkyShader, "has_map");
			s_SkyLoc.map_turn = GetShaderLocation(s_SkyShader, "map_turn");
		} else {
			raytrail::logger::error("The sky's shader (sky.vs/.fs) didn't build: the views show no sky");
		}
	}

	void shutdown() {
		UnloadMesh(s_CubeMesh);
		UnloadMesh(s_SphereMesh);
		UnloadMesh(s_PlaneMesh);
		UnloadMaterial(s_PrimitiveMaterial); // raylib's default shader and texture: frees only the map array
		s_CubeMesh = s_SphereMesh = s_PlaneMesh = Mesh{};
		s_PrimitiveMaterial = Material{};
		if (s_InstanceVbo != 0) {
			rlUnloadVertexBuffer(s_InstanceVbo);
			s_InstanceVbo = 0;
		}

		UnloadShader(s_LightingShader);
		UnloadShader(s_DepthShader);
		UnloadShader(s_ShownShader);
		UnloadShader(s_SkyShader); // (not raylib's default: UnloadShader leaves that one)
		if (s_SkyVao != 0) rlUnloadVertexArray(s_SkyVao);
		s_SkyVao = 0;
		s_SkyReady = false;
		release_sky_map();
		if (s_SpecularLut != 0) rlUnloadTexture(s_SpecularLut);
		s_SpecularLut = 0;
		if (s_ShadowMap.id != 0) {
			rlUnloadTexture(s_ShadowMap.depth.id);
			rlUnloadFramebuffer(s_ShadowMap.id);
			s_ShadowMap = { 0 };
			s_ShadowMapRes = 0;
		}
	}

	void clear_world(raytrail::Color color) {
		ClearBackground(to_ray(color));
	}

	void draw_sky(const raytrail::scene::Environment& env, const raytrail::components::TransformComponent& view_t,
		const raytrail::components::CameraComponent& view_c, float exposure) {
		if (!s_SkyReady) return;
		rlDrawRenderBatchActive(); // whatever rlgl has batched goes under the sky

		// The camera as render_world's view sets it up (BeginMode3D's look-at and
		// its aspect, the bound target's), as the path tracer's basis.
		const Vector3 eye = view_t.world_position();
		const Vector3 target = { view_c.target.x, view_c.target.y, view_c.target.z };
		Vector3 fwd = Vector3Subtract(target, eye);
		if (Vector3Length(fwd) < 1e-6f) fwd = { 0.0f, 0.0f, -1.0f };
		fwd = Vector3Normalize(fwd);
		Vector3 right = Vector3CrossProduct(fwd, { view_c.up.x, view_c.up.y, view_c.up.z });
		if (Vector3Length(right) < 1e-6f) right = Vector3CrossProduct(fwd, { 1.0f, 0.0f, 0.0f });
		right = Vector3Normalize(right);
		const Vector3 up = Vector3CrossProduct(right, fwd);
		const float fov_scale = view_c.projection == CAMERA_ORTHOGRAPHIC ? 0.0f : std::tan(view_c.fov * 0.5f * DEG2RAD);
		const float aspect = static_cast<float>(std::max(1, rlGetFramebufferWidth())) / static_cast<float>(std::max(1, rlGetFramebufferHeight()));

		// The map the environment names: read (or taken from the path tracer,
		// which shares it) and made a texture when the name changes.
		sync_sky_map(env);
		const int has_map = s_SkyMapTexture != 0 ? 1 : 0;
		const float map_turn = env.rotation / 360.0f;
		const int map_unit = 1; // (unit 0 is rlgl's batch's)

		rlDisableDepthTest(); // (as it is outside BeginMode3D): the sky writes no depth
		rlEnableShader(s_SkyShader.id);
		rlActiveTextureSlot(map_unit);
		rlEnableTexture(has_map ? s_SkyMapTexture : rlGetTextureIdDefault());
		rlActiveTextureSlot(0);
		rlSetUniform(s_SkyLoc.map, &map_unit, RL_SHADER_UNIFORM_INT, 1);
		rlSetUniform(s_SkyLoc.has_map, &has_map, RL_SHADER_UNIFORM_INT, 1);
		rlSetUniform(s_SkyLoc.map_turn, &map_turn, RL_SHADER_UNIFORM_FLOAT, 1);
		rlSetUniform(s_SkyLoc.cam_fwd, &fwd, RL_SHADER_UNIFORM_VEC3, 1);
		rlSetUniform(s_SkyLoc.cam_right, &right, RL_SHADER_UNIFORM_VEC3, 1);
		rlSetUniform(s_SkyLoc.cam_up, &up, RL_SHADER_UNIFORM_VEC3, 1);
		rlSetUniform(s_SkyLoc.fov_scale, &fov_scale, RL_SHADER_UNIFORM_FLOAT, 1);
		rlSetUniform(s_SkyLoc.aspect, &aspect, RL_SHADER_UNIFORM_FLOAT, 1);
		rlSetUniform(s_SkyLoc.horizon, &env.horizon, RL_SHADER_UNIFORM_VEC3, 1);
		rlSetUniform(s_SkyLoc.zenith, &env.zenith, RL_SHADER_UNIFORM_VEC3, 1);
		rlSetUniform(s_SkyLoc.intensity, &env.intensity, RL_SHADER_UNIFORM_FLOAT, 1);
		rlSetUniform(s_SkyLoc.exposure, &exposure, RL_SHADER_UNIFORM_FLOAT, 1);
		if (rlEnableVertexArray(s_SkyVao)) {
			rlDrawVertexArray(0, 3);
			rlDisableVertexArray();
		}
		rlDisableShader();
		rlActiveTextureSlot(map_unit);
		rlDisableTexture();
		rlActiveTextureSlot(0);
	}

	void make_opaque(int width, int height) {
		rlDrawRenderBatchActive();
		rlColorMask(false, false, false, true);
		DrawRectangle(0, 0, width, height, { 0, 0, 0, 255 });
		rlDrawRenderBatchActive();
		rlColorMask(true, true, true, true);
	}

	// A light of the scene's on a surface facing it (a point light's, at distance
	// 1), in the path tracer's units: its linear colour times its intensity times
	// pi, so that a white matte surface there shows the first two as they are.
	static Vector3 light_irradiance(raytrail::Color color, float intensity) {
		return Vector3Scale(raytrail::raytracing::to_linear(color), intensity * PI);
	}

	// The real-time views' sun. render_world lights with it and render_shadows
	// draws its shadow map, so both ask find_sun.
	struct RasterSun {
		bool on = false;
		Vector3 direction{};    // unit, the way its light goes
		Vector3 irradiance{};   // its light on a surface facing it
		bool cast_shadows = true;
		float shadow_extent = 60.0f;
		int shadow_resolution = 2048;
	};

	// The first directional light that is on (one switched off lights nothing;
	// the first that is on lights nothing either without a Transform). With
	// none on, the sun of the sky's map (sky_light.hpp), turned with the sky and
	// shadowing as a new directional light does: the views then light the scene
	// as the path tracer does, by the sky alone. sync_sky_map first.
	static RasterSun find_sun(raytrail::Registry& reg, const raytrail::scene::Environment& env) {
		RasterSun sun;
		for (auto [e, dl] : reg.view<raytrail::components::DirectionalLightComponent>()) {
			if (!dl.enabled) continue;
			const auto* t = reg.try_get_component<raytrail::components::TransformComponent>(e);
			if (!t) return sun;
			// The way the entity faces, all its angles in (the path tracer's too).
			sun.on = true;
			sun.direction = t->world_forward();
			sun.irradiance = light_irradiance(dl.color, dl.intensity);
			sun.cast_shadows = dl.cast_shadows;
			sun.shadow_extent = dl.shadow_extent;
			sun.shadow_resolution = dl.shadow_resolution;
			return sun;
		}
		if (s_SkyMap && s_SkyLight.sun.found) {
			const raytrail::components::DirectionalLightComponent defaults{};
			const Vector3 toward = from_map_frame(s_SkyLight.sun.direction, env.rotation);
			sun.on = true;
			sun.direction = { -toward.x, -toward.y, -toward.z };
			sun.irradiance = Vector3Scale(s_SkyLight.sun.irradiance, env.intensity);
			sun.cast_shadows = defaults.cast_shadows;
			sun.shadow_extent = defaults.shadow_extent;
			sun.shadow_resolution = defaults.shadow_resolution;
		}
		return sun;
	}

	void render_shadows(Vector3 focus) {
		s_ShadowsReady = false;
		if (!s_LightingEnabled) return;

		auto& reg = raytrail::get_registry();

		// The same sun as render_world's.
		const raytrail::scene::Environment& env = raytrail::scene::environment(reg);
		sync_sky_map(env);
		const RasterSun sun = find_sun(reg, env);
		if (!sun.on || !sun.cast_shadows) return;

		// (Re)create the depth target at the light's configured resolution.
		const int res = std::clamp(sun.shadow_resolution, 256, 8192);
		if (s_ShadowMap.id == 0 || s_ShadowMapRes != res) {
			if (s_ShadowMap.id != 0) {
				rlUnloadTexture(s_ShadowMap.depth.id);
				rlUnloadFramebuffer(s_ShadowMap.id);
			}
			s_ShadowMap = load_depth_target(res, res);
			s_ShadowMapRes = res;
		}
		if (s_ShadowMap.id == 0) return;

		const float extent = std::max(sun.shadow_extent, 1.0f);
		const float texel = extent / static_cast<float>(res); // how long its side is in the world
		// As far as the 3x3 texels that a fragment looks at reach from the middle one's
		// centre, 1.5 x the root of 2, and a bit more.
		s_ModelLift = 2.2f * texel;

		const Vector3 dir = sun.direction;
		Vector3 up = (std::fabs(dir.y) > 0.99f) ? Vector3{ 0.0f, 0.0f, 1.0f } : Vector3{ 0.0f, 1.0f, 0.0f };

		// Snap the volume's center to whole shadow-map texels in light space, so
		// shadow edges don't shimmer while the camera (the focus) moves smoothly.
		Matrix light_basis = MatrixLookAt({ 0.0f, 0.0f, 0.0f }, dir, up);
		Vector3 f_ls = Vector3Transform(focus, light_basis);
		f_ls.x = std::floor(f_ls.x / texel) * texel;
		f_ls.y = std::floor(f_ls.y / texel) * texel;
		Vector3 center = Vector3Transform(f_ls, MatrixInvert(light_basis));

		Camera3D light_cam = { 0 };
		light_cam.position = Vector3Subtract(center, Vector3Scale(dir, extent * 2.0f));
		light_cam.target = center;
		light_cam.up = up;
		light_cam.fovy = extent; // for an ortho camera this is the volume height
		light_cam.projection = CAMERA_ORTHOGRAPHIC;

		// Generous depth range so tall casters above the focus still register.
		double saved_near = rlGetCullDistanceNear();
		double saved_far = rlGetCullDistanceFar();
		rlSetClipPlanes(0.05, extent * 6.0);

		BeginTextureMode(s_ShadowMap);
		ClearBackground(::Color{ 255, 255, 255, 255 }); // clears the depth attachment to 1.0
		BeginMode3D(light_cam);
		s_LightVP = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
		draw_geometry(reg, s_LightVP, s_DepthShader); // depth only, culled to the light's volume
		EndMode3D();
		EndTextureMode();

		rlSetClipPlanes(saved_near, saved_far);

		s_ShadowsReady = true;
	}

	void render_world(const raytrail::components::TransformComponent* override_transform, const raytrail::components::CameraComponent* override_cam,
		float exposure, float view_light, Shown shown) {
		auto& reg = raytrail::get_registry();

		Camera3D rayCam = { 0 };
		rayCam.position = { 10.0f, 10.0f, 10.0f };
		rayCam.target = { 0.0f, 0.0f, 0.0f };
		rayCam.up = { 0.0f, 1.0f, 0.0f };
		rayCam.fovy = 45.0f;
		rayCam.projection = CAMERA_PERSPECTIVE;

		// ==========================================
		// 1. WHICH CAMERA ARE WE USING?
		// ==========================================
		if (override_transform && override_cam) {
			rayCam.position = override_transform->world_position();
			rayCam.target = { override_cam->target.x, override_cam->target.y, override_cam->target.z };
			rayCam.up = { override_cam->up.x, override_cam->up.y, override_cam->up.z };
			rayCam.fovy = override_cam->fov;
			rayCam.projection = override_cam->projection;
		} else {
			for (auto [e, cam] : reg.view<raytrail::components::CameraComponent>()) {
				if (cam.active) {
					auto* t = reg.try_get_component<raytrail::components::TransformComponent>(e);
					if (t) {
						rayCam.position = t->world_position();
						rayCam.target = { cam.target.x, cam.target.y, cam.target.z };
						rayCam.up = { cam.up.x, cam.up.y, cam.up.z };
						rayCam.fovy = cam.fov;
						rayCam.projection = cam.projection;
						break;
					}
				}
			}
		}

		// ==========================================
		// 2. EXTRACT LIGHTS & INJECT UNIFORMS
		// ==========================================
		if (shown == Shown::Lit && s_LightingEnabled) {
			Vector3 viewPos = rayCam.position;
			SetShaderValue(s_LightingShader, s_ViewPosLoc, &viewPos, SHADER_UNIFORM_VEC3);
			SetShaderValue(s_LightingShader, s_ExposureLoc, &exposure, SHADER_UNIFORM_FLOAT);
			SetShaderValue(s_LightingShader, s_ViewLightLoc, &view_light, SHADER_UNIFORM_FLOAT);

			// --- A. Point Lights ---
			int active_lights = 0;
			for (auto [e, l, t] : reg.view<raytrail::components::LightComponent, raytrail::components::TransformComponent>()) {
				(void)e;
				if (!l.enabled) continue; // switched off: lights nothing
				if (active_lights >= MAX_LIGHTS) break;
				{
					Vector3 pos = t.world_position(); // a child light follows its parent
					const Vector3 irradiance = light_irradiance(l.color, l.intensity);
					SetShaderValue(s_LightingShader, s_LightPosLoc[active_lights], &pos, SHADER_UNIFORM_VEC3);
					SetShaderValue(s_LightingShader, s_LightIrradianceLoc[active_lights], &irradiance, SHADER_UNIFORM_VEC3);
					active_lights++;
				}
			}
			SetShaderValue(s_LightingShader, s_LightCountLoc, &active_lights, SHADER_UNIFORM_INT);

			// --- B. Directional Light: the scene's, or the sky's sun (find_sun) ---
			const raytrail::scene::Environment& env = raytrail::scene::environment(reg);
			sync_sky_map(env);
			const RasterSun sun = find_sun(reg, env);
			s_SunOn = sun.on; // draw_geometry tells the shader, for each batch
			if (sun.on) {
				SetShaderValue(s_LightingShader, s_DirLightDirLoc, &sun.direction, SHADER_UNIFORM_VEC3);
				SetShaderValue(s_LightingShader, s_DirLightIrradianceLoc, &sun.irradiance, SHADER_UNIFORM_VEC3);
			}

			// --- B2. The sky's light, the ambient term (sky_light.hpp): a map's
			// harmonics, never with its sun (the directional light above, or left out
			// while one of the scene's is on), turned with the sky; the gradient's
			// when there is no map or it can't be read (the sky pass shows the
			// gradient then too). And the ambient fill, as the path tracer adds it:
			// so much of the map's average, or of the gradient the way the surface
			// faces (halfway between its two colours, plus half their difference
			// times the height).
			SkyIrradiance sky_light;
			Vector2 sky_turn = { 1.0f, 0.0f };
			Vector3 fill, fill_up{};
			const float fill_k = env.ambient * env.intensity;
			if (s_SkyMap) {
				sky_light = s_SkyLight.sky.scaled(env.intensity);
				sky_turn = { std::cos(env.rotation * DEG2RAD), std::sin(env.rotation * DEG2RAD) };
				fill = Vector3Scale(s_SkyMap->average, fill_k);
			} else {
				sky_light = gradient_irradiance(env.horizon, env.zenith, env.intensity);
				fill = Vector3Scale(Vector3Add(env.horizon, env.zenith), 0.5f * fill_k);
				fill_up = Vector3Scale(Vector3Subtract(env.zenith, env.horizon), 0.5f * fill_k);
			}
			SetShaderValueV(s_LightingShader, s_SkyShLoc, sky_light.coefficients.data(), SHADER_UNIFORM_VEC3, 9);
			SetShaderValue(s_LightingShader, s_SkyTurnLoc, &sky_turn, SHADER_UNIFORM_VEC2);
			SetShaderValue(s_LightingShader, s_SkyFillLoc, &fill, SHADER_UNIFORM_VEC3);
			SetShaderValue(s_LightingShader, s_SkyFillUpLoc, &fill_up, SHADER_UNIFORM_VEC3);

			// --- C. Shadow map (rendered earlier this frame by render_shadows) ---
			int shadows_on = (s_ShadowsReady && sun.on) ? 1 : 0;
			SetShaderValue(s_LightingShader, s_ShadowsEnabledLoc, &shadows_on, SHADER_UNIFORM_INT);
			if (shadows_on) {
				SetShaderValueMatrix(s_LightingShader, s_LightVPLoc, s_LightVP);
				int res = s_ShadowMapRes;
				SetShaderValue(s_LightingShader, s_ShadowMapResLoc, &res, SHADER_UNIFORM_INT);
			}

			// The pass's own textures go on high slots: rlgl's batched draws only
			// ever touch slot 0, so the bindings survive the whole pass.
			const auto bind = [](int slot, unsigned int texture, int location) {
				rlActiveTextureSlot(slot);
				rlEnableTexture(texture);
				rlSetUniform(location, &slot, SHADER_UNIFORM_INT, 1);
			};
			rlEnableShader(s_LightingShader.id);
			if (shadows_on) bind(10, s_ShadowMap.depth.id, s_ShadowMapLoc);
			bind(11, s_SpecularLut, s_SpecularLutLoc);
			rlActiveTextureSlot(0);
		}

		// ==========================================
		// 3. RENDER SCENE
		// ==========================================
		BeginMode3D(rayCam);
		const Matrix projection = rlGetMatrixProjection();
		if (shown != Shown::Lit) {
			const int show = static_cast<int>(shown);
			const Vector2 pixels = { static_cast<float>(GetRenderWidth()), static_cast<float>(GetRenderHeight()) };
			const Vector2 spread = { 1.0f / projection.m0, 1.0f / projection.m5 };
			SetShaderValue(s_ShownShader, s_ShownLoc, &show, SHADER_UNIFORM_INT);
			SetShaderValue(s_ShownShader, s_ShownPixelsLoc, &pixels, SHADER_UNIFORM_VEC2);
			SetShaderValue(s_ShownShader, s_ShownSpreadLoc, &spread, SHADER_UNIFORM_VEC2);
		}
		draw_geometry(reg, MatrixMultiply(rlGetMatrixModelview(), projection), shown == Shown::Lit ? s_LightingShader : s_ShownShader);
		EndMode3D();
		s_TrianglesDrawn = 0;
		for (const Batch& b : s_Batches)
			if (b.sides != kInside) s_TrianglesDrawn += b.mesh->triangleCount * b.count; // (it's counted with its front)
	}

	int triangles_drawn() { return s_TrianglesDrawn; }

	bool is_lighting_enabled() { return s_LightingEnabled; }
	void set_lighting_enabled(bool enabled) { s_LightingEnabled = enabled; }

}
