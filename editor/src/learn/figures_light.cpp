// Light: the figures of the course's fourth part (learn/figures.hpp): a light seen
// past a ball or hidden by it, from a point and from a lamp with a width; the cosine
// that spreads sunlight; the square of the distance; the sky as a map of light, all
// round; a room's bounces, the colour a wall gives the light, and every bounce added
// up; and the light a point gathers from all round it, the rendering equation's sum.

#include "figure_canvas.hpp"
#include "editor/ui/ease.hpp"

#include <raytrail/render/environment_map.hpp>
#include <raytrail/render/sky_light.hpp>

#include <raylib.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace editor {

	using lessons::Figure;
	using Kind = lessons::Figure::Kind;
	using namespace fig;
	namespace render = raytrail::render;

	namespace {

		ImVec2 normalized(ImVec2 v) {
			const float l = length(v);
			return l > 1e-6f ? mul(v, 1.0f / l) : v;
		}
		// The direction `a` radians from straight up, turned toward +x: these figures
		// measure a direction from a surface's normal, which points up.
		ImVec2 from_up(float a) { return { std::sin(a), std::cos(a) }; }
		float degrees(float radians) { return radians * 180.0f / kPi; }
		float rounded(float v, float step = 0.01f) { return std::round(v / step) * step; }
		float luminance(const Vector3& v) { return 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z; }
		// Light as worked out, as the screen is given it: squeezed into 0 to 1, then
		// square-rooted, as the path tracer's image is (gamma).
		float shown(float light) {
			light = std::max(light, 0.0f);
			return std::sqrt(light / (1.0f + light));
		}
		ImVec4 shown(const ImVec4& light) { return ImVec4(shown(light.x), shown(light.y), shown(light.z), 1.0f); }
		ImVec4 times(const ImVec4& a, float k) { return ImVec4(a.x * k, a.y * k, a.z * k, a.w); }

		// Words on the figure, not in a formula: at a point, or centred on it.
		void words_at(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour) { c.dl->AddText(at, colour, text.c_str()); }
		void words_centred(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour) {
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			c.dl->AddText(ImVec2(at.x - size.x * 0.5f, at.y), colour, text.c_str());
		}
		// Words against the figure's right edge, at height y.
		void words_right(const FigureCanvas& c, float y, const std::string& text, ImU32 colour) {
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			c.dl->AddText(ImVec2(c.p1.x - 14.0f * c.s - size.x, y), colour, text.c_str());
		}
		// A share as a percentage: to a tenth below 10, whole above.
		std::string percent(float share) {
			const float p = share * 100.0f;
			return num(p < 10.0f ? rounded(p, 0.1f) : std::round(p)) + "%";
		}

		// The yellow of light arriving, and of a shadow ray that reaches its light (as the
		// Path Inspector draws it).
		constexpr ImVec4 kLight{ 1.0f, 0.84f, 0.35f, 1.0f };

		// Where the segment from a to b goes into a circle, as a share of the way along it
		// (its very ends left out); -1 when it doesn't. From inside, it is in at once.
		float segment_meets(ImVec2 a, ImVec2 b, ImVec2 centre, float r) {
			const ImVec2 d = sub(b, a);
			const float dd = dot(d, d);
			if (dd < 1e-12f) return -1.0f;
			const ImVec2 oc = sub(a, centre);
			const float half_b = dot(d, oc), cc = dot(oc, oc) - r * r;
			const float disc = half_b * half_b - dd * cc;
			if (disc < 0.0f) return -1.0f;
			const float sq = std::sqrt(disc);
			const float t1 = (-half_b - sq) / dd, t2 = (-half_b + sq) / dd;
			constexpr float kEnds = 1e-4f;
			if (t1 > kEnds && t1 < 1.0f - kEnds) return t1;
			if (t1 <= kEnds && t2 > kEnds) return kEnds; // it starts inside
			return -1.0f;
		}
		// Where a ray from o along the unit vector d meets a circle, ahead; FLT_MAX when it doesn't.
		float ray_circle(ImVec2 o, ImVec2 d, ImVec2 centre, float r) {
			const ImVec2 oc = sub(o, centre);
			const float b = dot(d, oc), cc = dot(oc, oc) - r * r;
			const float disc = b * b - cc;
			if (disc < 0.0f) return FLT_MAX;
			const float t = -b - std::sqrt(disc);
			return t > 1e-4f ? t : FLT_MAX;
		}

		// The surface a figure stands on: a line across, its inside hatched below it.
		void ground_line(const FigureCanvas& c, float y, float alpha = 1.0f) {
			const float s = c.s;
			const float ys = c.screen({ 0.0f, y }).y;
			c.dl->AddRectFilled(ImVec2(c.p0.x, ys), c.p1, rgba(col::text_faint, 0.14f * alpha));
			for (float x = c.p0.x - 20.0f * s; x < c.p1.x; x += 14.0f * s)
				c.dl->AddLine(ImVec2(x + 10.0f * s, ys + 1.0f * s), ImVec2(x, ys + 11.0f * s), rgba(col::text_faint, 0.6f * alpha), 1.0f * s);
			c.dl->AddLine(ImVec2(c.p0.x, ys), ImVec2(c.p1.x, ys), rgba(col::text_dim, alpha), 2.5f * s);
		}

		// A light that is a point: a bright dot, and its glow.
		void bulb(const FigureCanvas& c, ImVec2 at, float alpha = 1.0f) {
			const ImVec2 p = c.screen(at);
			for (int k = 3; k >= 1; --k)
				c.dl->AddCircleFilled(p, (6.0f + 6.0f * k) * c.s, rgba(kLight, 0.07f * alpha), 24);
			c.dl->AddCircleFilled(p, 6.5f * c.s, rgba(kLight, alpha), 20);
		}

		// ---- shadow ----
		constexpr float kFloor = -1.9f;              // the ground
		constexpr ImVec2 kBall{ 0.3f, -0.3f };       // the ball in the light's way, up off the ground
		constexpr float kBallR = 0.7f;
		constexpr float kLampHalf = 1.1f;            // "size": the lamp's half width
		constexpr int kLampSpots = 64;               // the spots of the lamp a point's share is counted over

		// The spot of the lamp at `s`, from -1 (its left end) to 1, the lamp centred at L.
		ImVec2 lamp_spot(ImVec2 L, float s) { return { L.x + s * kLampHalf, L.y }; }
		// The share of the lamp centred at L that a point P sees past the ball.
		float lamp_share(ImVec2 P, ImVec2 L) {
			int seen = 0;
			for (int i = 0; i < kLampSpots; ++i) {
				const float s = -1.0f + (2.0f * static_cast<float>(i) + 1.0f) / kLampSpots;
				if (segment_meets(P, lamp_spot(L, s), kBall, kBallR) < 0.0f) ++seen;
			}
			return static_cast<float>(seen) / kLampSpots;
		}
		// How far the shadow ray from P to L passes from the ball's edge (negative: through
		// it), and where along it it passes nearest the ball's centre (0 at P, 1 at L).
		float graze_gap(ImVec2 P, ImVec2 L, float& along) {
			const ImVec2 d = sub(L, P);
			along = std::clamp(dot(sub(kBall, P), d) / std::max(dot(d, d), 1e-6f), 0.0f, 1.0f);
			return length(sub(kBall, add(P, mul(d, along)))) - kBallR;
		}
		// Where the ball's shadow from a point light at L lies on the ground, x0 to x1.
		bool shadow_span(ImVec2 L, float lo, float hi, float& x0, float& x1) {
			const ImVec2 to = sub(kBall, L);
			const float dist = length(to);
			if (dist <= kBallR) return false;
			const float a = std::asin(kBallR / dist), base = std::atan2(to.y, to.x);
			float xs[2];
			for (int k = 0; k < 2; ++k) {
				const float ang = base + (k == 0 ? a : -a);
				const ImVec2 d{ std::cos(ang), std::sin(ang) };
				xs[k] = d.y < -1e-3f ? L.x + d.x * (kFloor - L.y) / d.y : (d.x < 0.0f ? lo : hi);
			}
			x0 = std::min(xs[0], xs[1]);
			x1 = std::max(xs[0], xs[1]);
			return true;
		}

		// ---- lambert ----
		constexpr float kSurfaceY = -1.4f;
		constexpr float kBeamW = 1.6f;    // the beam's width, across it
		constexpr float kSunReach = 3.3f; // how far from where the beam lands the sun is drawn
		constexpr float kMaxTilt = 1.22f; // the sun's tilt, at most (70 degrees: lower, the beam would start in the ground)

		// ---- falloff ----
		const V3 kBulbAt{ -3.0f, 0.0f, 0.0f };

		// ---- sky_map ----
		// The lesson's sky, the map the demo's scene has, shipped beside the editor.
		constexpr const char* kLessonSky = "engine://demo/environments/kloofendal_48d_partly_cloudy_puresky_1k.hdr";
		constexpr ImVec2 kGlobe{ -4.75f, -0.9f };
		constexpr float kGlobeR = 1.75f;
		constexpr float kMapX0 = -1.6f, kMapX1 = 7.2f, kMapTop = 1.8f, kMapBottom = -2.6f;
		// The directions a random "find" goal asks for: tidy unit vectors.
		const V3 kFinds[] = { { 0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f },
			{ 0.0f, 1.0f, 0.0f }, { 0.6f, 0.8f, 0.0f }, { 0.0f, 0.8f, -0.6f }, { -0.8f, 0.6f, 0.0f }, { 0.6f, 0.0f, -0.8f },
			{ 0.0f, -0.6f, 0.8f }, { -0.6f, 0.0f, -0.8f }, { 0.8f, -0.6f, 0.0f } };

		// The sky the figure shows: the map, read once, what it gives the raster views
		// (its sun), and a picture of it for the screen.
		struct SkyPicture {
			bool tried = false;
			std::shared_ptr<const render::EnvironmentMap> map;
			render::MapLight light;
			Texture2D texture{};
			float sun_share = 0.0f;   // the share of all the map's light in its sun
			float sun_degrees = 0.0f; // how wide its sun is, across
		};
		// A sky made up, for when the lesson's map can't be read: a gradient, the ground
		// below, and a small bright sun.
		std::shared_ptr<const render::EnvironmentMap> made_up_sky() {
			const int w = 128, h = 64;
			std::vector<Vector3> texels(static_cast<size_t>(w) * h);
			const Vector3 sun = render::EnvironmentMap::direction(0.62f, 0.27f, 0.0f);
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x) {
					const Vector3 d = render::EnvironmentMap::direction((x + 0.5f) / w, (y + 0.5f) / h, 0.0f);
					Vector3 L;
					if (d.y < 0.0f) {
						L = { 0.25f, 0.22f, 0.2f };
					} else {
						const float t = d.y;
						L = { 1.0f - 0.5f * t, 1.0f - 0.3f * t, 1.0f };
					}
					if (d.x * sun.x + d.y * sun.y + d.z * sun.z > 0.9995f) L = { 2500.0f, 2400.0f, 2200.0f };
					texels[static_cast<size_t>(y) * w + x] = L;
				}
			return render::make_environment_map(w, h, std::move(texels));
		}
		const SkyPicture& sky_picture() {
			static SkyPicture p;
			if (p.tried) return p;
			p.tried = true;
			p.map = render::load_environment_map(kLessonSky);
			if (!p.map || p.map->width < 2 || p.map->height < 2) p.map = made_up_sky();
			const render::EnvironmentMap& m = *p.map;
			p.light = render::map_light(m);
			// The sun's light against all the map's (its average over the whole sphere).
			const float all = luminance(m.average) * 4.0f * kPi;
			if (p.light.sun.found && all > 0.0f) {
				p.sun_share = luminance(p.light.sun.irradiance) / all;
				p.sun_degrees = degrees(2.0f * std::sqrt(p.light.sun.solid_angle / kPi));
			}
			// For the screen: as the path tracer's image shows light.
			std::vector<unsigned char> rgb(static_cast<size_t>(m.width) * m.height * 3);
			const auto byte = [](float v) { return static_cast<unsigned char>(std::clamp(std::lround(shown(v) * 255.0f), 0L, 255L)); };
			for (size_t i = 0; i < m.texels.size(); ++i) {
				rgb[3 * i + 0] = byte(m.texels[i].x);
				rgb[3 * i + 1] = byte(m.texels[i].y);
				rgb[3 * i + 2] = byte(m.texels[i].z);
			}
			Image image{ rgb.data(), m.width, m.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8 };
			p.texture = LoadTextureFromImage(image);
			if (p.texture.id != 0) {
				SetTextureFilter(p.texture, TEXTURE_FILTER_BILINEAR);
				SetTextureWrap(p.texture, TEXTURE_WRAP_REPEAT); // turned, it wraps round
			}
			return p;
		}
		// The globe of directions: the unit sphere seen from a view turned by yaw and pitch.
		View3 globe_view(const FigureCanvas& c, float yaw, float pitch) {
			View3 v = make_view(c, yaw, pitch, {}, 1.0f);
			v.centre = c.screen(kGlobe);
			v.scale = kGlobeR * c.scale;
			return v;
		}
		V3 to_v3(const Vector3& v) { return { v.x, v.y, v.z }; }
		Vector3 to_vector3(const V3& v) { return { v.x, v.y, v.z }; }
		// A curve on the globe, `point(t)` for t from 0 to 1: its near side solid, its far side faint.
		template <typename F>
		void globe_curve(const FigureCanvas& c, const View3& v, F point, ImU32 near_colour, ImU32 far_colour, float thickness = 1.5f) {
			constexpr int kSteps = 72;
			const V3 to_eye = v.fwd * -1.0f;
			V3 a = point(0.0f);
			for (int i = 1; i <= kSteps; ++i) {
				const V3 b = point(static_cast<float>(i) / kSteps);
				const bool near_side = dot3(a + b, to_eye) >= 0.0f;
				c.dl->AddLine(v.screen(a), v.screen(b), near_side ? near_colour : far_colour, (near_side ? thickness : 1.0f) * c.s);
				a = b;
			}
		}
		// A circle of the globe at polar angle `polar` (0: straight up).
		V3 on_parallel(float polar, float t) {
			const float az = t * 2.0f * kPi, s = std::sin(polar);
			return { s * std::sin(az), std::cos(polar), -s * std::cos(az) };
		}
		// The share of the whole sky between two polar angles.
		float band_share(float polar0, float polar1) { return (std::cos(polar0) - std::cos(polar1)) * 0.5f; }

		// ---- bounce ----
		constexpr float kRoom = 2.0f;            // the room: from -2 to 2 each way
		constexpr float kPanelHalf = 0.55f;      // the lamp in its ceiling
		constexpr float kPanelLight = 3.6f;      // the lamp's light: about 1 on the floor under it
		constexpr ImVec2 kRoomBall{ 0.8f, -1.4f };
		constexpr float kRoomBallR = 0.6f;
		constexpr ImVec4 kRedWall{ 0.78f, 0.16f, 0.14f, 1.0f }, kGreenWall{ 0.18f, 0.66f, 0.24f, 1.0f },
			kWhiteWall{ 0.85f, 0.85f, 0.83f, 1.0f };
		constexpr int kWallBits = 48;            // the bits each wall is shaded in

		struct RoomHit {
			bool hit = false;
			float t = FLT_MAX;
			ImVec2 at{}, n{};
			ImVec4 albedo{};
		};
		RoomHit room_trace(ImVec2 o, ImVec2 d) {
			RoomHit h;
			const auto take = [&](float t, ImVec2 n, const ImVec4& albedo) {
				if (t <= 1e-4f || t >= h.t) return;
				h.hit = true;
				h.t = t;
				h.at = add(o, mul(d, t));
				h.n = n;
				h.albedo = albedo;
			};
			if (d.x < -1e-6f) take((-kRoom - o.x) / d.x, { 1.0f, 0.0f }, kRedWall);
			if (d.x > 1e-6f) take((kRoom - o.x) / d.x, { -1.0f, 0.0f }, kGreenWall);
			if (d.y < -1e-6f) take((-kRoom - o.y) / d.y, { 0.0f, 1.0f }, kWhiteWall);
			if (d.y > 1e-6f) take((kRoom - o.y) / d.y, { 0.0f, -1.0f }, kWhiteWall);
			const float tb = ray_circle(o, d, kRoomBall, kRoomBallR);
			if (tb < h.t) {
				take(tb, { 0.0f, 0.0f }, kWhiteWall);
				h.n = normalized(sub(h.at, kRoomBall));
			}
			return h;
		}
		// The lamp's spot at `s`, from -1 to 1.
		ImVec2 panel_spot(float s) { return { s * kPanelHalf, kRoom }; }
		// The lamp's light straight on a point q of the room that faces n: each of its
		// spots that q sees past the ball, by the cosines at both ends, over the distance
		// (in a plane, light spreads along a line as it goes: 1 / r).
		float panel_light(ImVec2 q, ImVec2 n) {
			constexpr int kSpots = 24;
			float e = 0.0f;
			for (int i = 0; i < kSpots; ++i) {
				const ImVec2 spot = panel_spot(-1.0f + (2.0f * static_cast<float>(i) + 1.0f) / kSpots);
				const ImVec2 to = sub(spot, q);
				const float r = length(to);
				if (r < 1e-4f) continue;
				const ImVec2 w = mul(to, 1.0f / r);
				const float cos_q = dot(n, w), cos_lamp = w.y; // the lamp faces down: it lights what is below it
				if (cos_q <= 0.0f || cos_lamp <= 0.0f) continue;
				if (segment_meets(q, spot, kRoomBall, kRoomBallR) >= 0.0f) continue;
				e += cos_q * cos_lamp / r;
			}
			return kPanelLight * e * (2.0f * kPanelHalf / kSpots);
		}
		// The room's walls as bits, each with the lamp's light straight on it: worked out once.
		struct RoomBit {
			ImVec2 a, b;
			ImVec4 albedo;
			float light;
		};
		const std::vector<RoomBit>& room_bits() {
			static std::vector<RoomBit> bits;
			if (!bits.empty()) return bits;
			const auto wall = [&](ImVec2 from, ImVec2 to, ImVec2 n, const ImVec4& albedo) {
				for (int i = 0; i < kWallBits; ++i) {
					const ImVec2 a = add(from, mul(sub(to, from), static_cast<float>(i) / kWallBits));
					const ImVec2 b = add(from, mul(sub(to, from), static_cast<float>(i + 1) / kWallBits));
					bits.push_back({ a, b, albedo, panel_light(mul(add(a, b), 0.5f), n) });
				}
			};
			wall({ -kRoom, -kRoom }, { kRoom, -kRoom }, { 0.0f, 1.0f }, kWhiteWall);   // the floor
			wall({ -kRoom, kRoom }, { kRoom, kRoom }, { 0.0f, -1.0f }, kWhiteWall);    // the ceiling
			wall({ -kRoom, -kRoom }, { -kRoom, kRoom }, { 1.0f, 0.0f }, kRedWall);     // the red wall
			wall({ kRoom, -kRoom }, { kRoom, kRoom }, { -1.0f, 0.0f }, kGreenWall);    // the green one
			for (int i = 0; i < kWallBits; ++i) {                                       // the ball
				const float a0 = 2.0f * kPi * static_cast<float>(i) / kWallBits, a1 = 2.0f * kPi * static_cast<float>(i + 1) / kWallBits;
				const ImVec2 n = { std::cos((a0 + a1) * 0.5f), std::sin((a0 + a1) * 0.5f) };
				bits.push_back({ add(kRoomBall, mul({ std::cos(a0), std::sin(a0) }, kRoomBallR)),
					add(kRoomBall, mul({ std::cos(a1), std::sin(a1) }, kRoomBallR)), kWhiteWall,
					panel_light(add(kRoomBall, mul(n, kRoomBallR + 1e-3f)), n) });
			}
			return bits;
		}

		// ---- tint ----
		constexpr float kTintLight[3] = { 1.0f, 0.8f, 0.6f }; // a warm light
		constexpr float kBallAlbedo = 0.9f;                    // "second": a white ball

		// ---- hemisphere ----
		constexpr ImVec2 kHemP{ 0.0f, -2.0f };
		constexpr float kHemR = 3.3f;
		constexpr float kDimLight = 0.15f; // "light": the light from everywhere but the window
		constexpr float kLobe = 2.3f;      // "cosine": how far its curve reaches for light 1, straight up
		constexpr float kEdge = 1.55f;     // a window's edge, at most this far round from the normal
		// The box "recursion" sends a direction to, and the direction.
		constexpr float kBoxX0 = -2.4f, kBoxX1 = -1.5f, kBoxTop = -0.6f;
		const float kRecurse = -1.05f; // about 60 degrees to the left

	} // namespace

	// ====================================================================
	// RANDOM TARGETS
	// ====================================================================

	bool FigureView::pick_light_target() {
		const auto rnd = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(m_Rng); };
		const std::vector<float> old = m_Target;
		const auto pick = [&](auto make, auto fine) {
			for (int tries = 0; tries < 60; ++tries) {
				m_Target = make();
				if (m_Target != old && fine()) break;
			}
		};
		if (m_Goal == "share") {
			const float now = m_Handles.size() >= 2 ? lamp_share(m_Handles[0], m_Handles[1]) : 1.0f;
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(1, 3)) * 0.25f }; },
				[&] { return std::abs(m_Target[0] - now) > 0.1f; });
			return true;
		}
		if (m_Goal == "cosine") {
			const float now = std::cos(m_SunTilt);
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(4, 9)) / 10.0f }; }, // 0.4 is 66 degrees
				[&] { return std::abs(m_Target[0] - now) > 0.05f; });
			return true;
		}
		if (m_Goal == "spread") {
			const float now = m_Distance * m_Distance;
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(2, 4) * rnd(2, 4)) }; },
				[&] { const float r = std::sqrt(m_Target[0]); return r == std::round(r) && std::abs(m_Target[0] - now) > 0.5f; });
			return true;
		}
		if (m_Goal == "find") {
			const Vector3 now = render::EnvironmentMap::direction(m_SkyU, m_SkyV, 0.0f);
			pick([&] {
				const V3 d = kFinds[rnd(0, static_cast<int>(std::size(kFinds)) - 1)];
				return std::vector<float>{ d.x, d.y, d.z };
			}, [&] { return now.x * m_Target[0] + now.y * m_Target[1] + now.z * m_Target[2] < 0.95f; });
			return true;
		}
		if (m_Goal == "tint") {
			// A wall's colour on the sliders' steps, and the light it would send on.
			pick([&] {
				std::vector<float> t(3);
				for (int i = 0; i < 3; ++i) t[i] = rounded(kTintLight[i] * static_cast<float>(rnd(2, 18)) * 0.05f);
				return t;
			}, [&] {
				for (int i = 0; i < 3; ++i)
					if (std::abs(kTintLight[i] * m_Wall[i] - m_Target[i]) > 0.02f) return true;
				return false;
			});
			return true;
		}
		if (m_Goal == "total") {
			static const float totals[] = { 1.25f, 2.0f, 2.5f, 4.0f, 5.0f, 10.0f };
			const float now = 1.0f / std::max(1.0f - m_Albedo, 1e-3f);
			pick([&] { return std::vector<float>{ totals[rnd(0, static_cast<int>(std::size(totals)) - 1)] }; },
				[&] { return std::abs(m_Target[0] - now) > 0.1f; });
			return true;
		}
		if (m_Goal == "gather") {
			const float now = std::sin(std::max(m_Window[0], m_Window[1])) - std::sin(std::min(m_Window[0], m_Window[1]));
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(1, 6)) * 0.25f }; },
				[&] { return std::abs(m_Target[0] - now) > 0.1f; });
			return true;
		}
		return false;
	}

	// ====================================================================
	// SHADOW: is the light in sight?
	// ====================================================================

	void FigureView::draw_shadow(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool lamp = f.shows("size");
		const float ray = part("ray", f.shows("ray"));
		const float size = part("size", lamp);
		const float samples = part("samples", f.shows("samples"));
		const float search = part("search", f.shows("search"));
		const bool exercise = !m_Goal.empty();

		// P along the ground; the light where it is dragged (not while an exercise is
		// set: the exercise is P's), above the ball.
		drag_handles(c, 0.0f, exercise ? 1 : 2);
		ImVec2& P = m_Handles[0];
		ImVec2& L = m_Handles[1];
		P = { std::clamp(P.x, -5.6f, 5.6f), kFloor };
		L = { std::clamp(L.x, -5.0f, 5.0f), std::clamp(L.y, kBall.y + kBallR + 0.5f, 2.6f) }; // (its name over it, in the figure)
		const ImVec2 lo = c.lo(), hi = c.hi();

		// The bounces and the shadow rays drawn at random: one more every little while.
		const int mode = f.shows("search") ? 2 : f.shows("samples") ? 1 : 0;
		if (mode != m_CountsMode) {
			m_Bounces.clear();
			m_CountsMode = mode;
		}
		if (mode > 0) {
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += mode == 2 ? 0.04f : 0.07f;
				const float u = std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng);
				m_Bounces.push_back(mode == 2 ? std::asin(2.0f * u - 1.0f) : 2.0f * u - 1.0f); // a bounce's angle, or a spot of the lamp
				if (m_Bounces.size() > (mode == 2 ? 120u : 40u)) m_Bounces.erase(m_Bounces.begin());
			}
		}

		// The ground, and how much of the light reaches each bit of it: none in the ball's
		// shadow, some in a lamp's soft edge.
		ground_line(c, kFloor);
		float span0 = 0.0f, span1 = 0.0f;
		const bool span = !lamp && shadow_span(L, lo.x, hi.x, span0, span1);
		{
			const float band = 0.2f;
			for (float x = lo.x; x < hi.x; x += 0.05f) {
				const float share = lamp ? lamp_share({ x + 0.025f, kFloor }, L) : (span && x + 0.025f > span0 && x + 0.025f < span1 ? 0.0f : 1.0f);
				const ImVec4 lit = ImVec4(0.30f + 0.62f * share * kLight.x, 0.30f + 0.62f * share * kLight.y, 0.30f + 0.62f * share * kLight.z, 1.0f);
				c.dl->AddRectFilled(c.screen({ x, kFloor }), c.screen({ x + 0.05f, kFloor - band }), rgba(times(lit, 0.35f + 0.65f * share), 0.85f));
			}
		}
		// A point light's shadow: the lines from it that graze the ball, on to the ground.
		if (span && ray > 0.0f) {
			dashed(c, L, { span0, kFloor }, rgba(col::text_faint, 0.8f * ray));
			dashed(c, L, { span1, kFloor }, rgba(col::text_faint, 0.8f * ray));
		}

		// The ball.
		c.dl->AddCircleFilled(c.screen(kBall), kBallR * c.scale, rgba(col::text_faint, 0.9f), 64);
		c.dl->AddCircle(c.screen(kBall), kBallR * c.scale, rgba(col::text_dim, 1.0f), 64, 1.5f * s);

		const bool lit = segment_meets(P, L, kBall, kBallR) < 0.0f;
		// The shadow ray, from a point light.
		if (ray > 0.0f && !lamp) {
			const float t = segment_meets(P, L, kBall, kBallR);
			if (t < 0.0f) {
				c.dl->AddLine(c.screen(P), c.screen(L), rgba(kLight, ray), 2.5f * s);
			} else {
				const ImVec2 H = add(P, mul(sub(L, P), t));
				c.dl->AddLine(c.screen(P), c.screen(H), rgba(col::danger, ray), 2.5f * s);
				dashed(c, H, L, rgba(col::danger, 0.45f * ray));
				c.dl->AddCircleFilled(c.screen(H), 4.0f * s, rgba(col::danger, ray));
			}
			const std::string where = lit ? tr("in the light") : tr("in shadow");
			words_at(c, ImVec2(c.screen(P).x + 14.0f * s, c.screen(P).y + 6.0f * s), where, rgba(lit ? kLight : col::danger, ray));
		}

		// A lamp's spots, seen or hidden: evenly, or at random with their average.
		const float share = lamp ? lamp_share(P, L) : (lit ? 1.0f : 0.0f);
		if (size > 0.0f && mode == 0) {
			for (int i = 0; i < 16; ++i) {
				const ImVec2 spot = lamp_spot(L, -1.0f + (2.0f * i + 1.0f) / 16.0f);
				const float t = segment_meets(P, spot, kBall, kBallR);
				if (t < 0.0f) c.dl->AddLine(c.screen(P), c.screen(spot), rgba(kLight, 0.45f * size), 1.5f * s);
				else c.dl->AddLine(c.screen(P), c.screen(add(P, mul(sub(spot, P), t))), rgba(col::danger, 0.45f * size), 1.5f * s);
			}
		}
		if (samples > 0.0f && mode == 1) {
			int seen = 0;
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const ImVec2 spot = lamp_spot(L, m_Bounces[k]);
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				const float t = segment_meets(P, spot, kBall, kBallR);
				const float a = (0.12f + 0.7f * age * age) * samples;
				if (t < 0.0f) {
					++seen;
					c.dl->AddLine(c.screen(P), c.screen(spot), rgba(kLight, a), (k + 1 == m_Bounces.size() ? 2.5f : 1.5f) * s);
				} else {
					c.dl->AddLine(c.screen(P), c.screen(add(P, mul(sub(spot, P), t))), rgba(col::danger, a), (k + 1 == m_Bounces.size() ? 2.5f : 1.5f) * s);
				}
			}
			if (!m_Bounces.empty()) {
				const std::string avg = fmt(tr("%d of the last %d reach the lamp: %s"), seen, static_cast<int>(m_Bounces.size()),
					num(rounded(static_cast<float>(seen) / static_cast<float>(m_Bounces.size()))).c_str());
				words_right(c, c.p0.y + 12.0f * s, avg, rgba(col::text_dim, samples));
			}
		}
		// Bounces leaving P every way, as a matte surface sends them: the few that find the lamp.
		if (search > 0.0f && mode == 2) {
			int found = 0;
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const ImVec2 d = from_up(m_Bounces[k]);
				const float t_ball = ray_circle(P, d, kBall, kBallR);
				float t_lamp = FLT_MAX;
				if (d.y > 1e-4f) {
					const float t = (L.y - P.y) / d.y;
					if (std::abs(P.x + d.x * t - L.x) <= kLampHalf) t_lamp = t;
				}
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				if (t_lamp < t_ball) {
					++found;
					c.dl->AddLine(c.screen(P), c.screen(add(P, mul(d, t_lamp))), rgba(kLight, (0.35f + 0.65f * age) * search), 2.0f * s);
				} else {
					const float t = std::min(t_ball, 9.0f);
					c.dl->AddLine(c.screen(P), c.screen(add(P, mul(d, t))), rgba(col::info, (0.05f + 0.3f * age * age) * search), 1.0f * s);
				}
			}
			const std::string found_words = fmt(tr("%d of the last %d bounces found the lamp"), found, static_cast<int>(m_Bounces.size()));
			words_right(c, c.p0.y + 12.0f * s, found_words, rgba(col::text_dim, search));
		}

		// The light: a point, or a lamp as wide as it is.
		const float half = kLampHalf * ui::ease_in_out(size);
		if (half < 0.04f) {
			bulb(c, L);
		} else {
			const ImVec2 a = c.screen({ L.x - half, L.y + 0.07f }), b = c.screen({ L.x + half, L.y - 0.07f });
			for (int k = 3; k >= 1; --k) {
				const float g = 4.0f * static_cast<float>(k) * s;
				c.dl->AddRectFilled(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), rgba(kLight, 0.05f), (b.y - a.y) * 0.5f + g);
			}
			c.dl->AddRectFilled(a, b, rgba(kLight, 1.0f), (b.y - a.y) * 0.5f);
		}
		if (!exercise && m_Hot == 1) c.dl->AddCircle(c.screen(L), 15.0f * s, rgba(col::accent, 0.75f), 24, 1.5f * s);
		words_centred(c, ImVec2(c.screen(L).x, c.screen(L).y - 34.0f * s), lamp ? tr("lamp") : tr("light"), rgba(col::text_dim, 1.0f));

		// P, and how much of the lamp it sees.
		handle(c, P, rgba(col::warning, 1.0f), m_Hot == 0);
		label_at(c, P, -26.0f, 26.0f, "\\mathbf{P}", rgba(col::warning, 1.0f));
		if (size > 0.0f) {
			const std::string sees = fmt(tr("P sees %s of the lamp"), num(rounded(share)).c_str());
			words_at(c, ImVec2(c.p0.x + 14.0f * s, c.p0.y + 12.0f * s), sees, rgba(kLight, size));
		}

		// The exercises: P where its shadow ray grazes the ball; P where it sees so much of the lamp.
		if (m_Goal == "edge" && !lamp) {
			float along = 0.0f;
			const float gap = graze_gap(P, L, along);
			m_Exercise.solved = m_Touched && along > 0.02f && along < 0.98f && std::abs(gap) < 0.05f;
			m_FlashAt = P;
		}
		if (m_Goal == "share" && lamp && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && std::abs(share - m_Target[0]) < 0.05f;
			m_FlashAt = P;
		}
	}

	// ====================================================================
	// LAMBERT: sunlight spread over a tilted surface
	// ====================================================================

	void FigureView::draw_lambert(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const float spread = part("spread", f.shows("spread"));
		const float dot_p = part("dot", f.shows("dot"));
		const ImVec2 C{ 0.0f, kSurfaceY };

		// The sun, dragged round the point where the beam lands.
		{
			const ImVec2 sun_at = add(C, mul(from_up(m_SunTilt), kSunReach));
			const bool over = c.hovered && length(sub(c.mouse, c.screen(sun_at))) < 18.0f * s;
			if (c.pressed && !c.taken && over) {
				m_Drag = 0;
				c.taken = true;
			}
			if (m_Drag == 0 && c.active) {
				const ImVec2 w = sub(c.world(c.mouse), C);
				if (length(w) > 0.2f) m_SunTilt = std::clamp(std::atan2(w.x, w.y), -kMaxTilt, kMaxTilt);
				m_Touched = true;
			}
			if (over || m_Drag == 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		}
		const ImVec2 l = from_up(m_SunTilt);
		const ImVec2 across{ l.y, -l.x }; // across the beam
		const float cos_t = std::cos(m_SunTilt);

		ground_line(c, kSurfaceY);

		// The beam: parallel rays from the sun, as wide as w across, and the stretch of
		// ground they light, w / cos(theta) long.
		ImVec2 starts[7], ends[7];
		for (int i = 0; i < 7; ++i) {
			const float o = (static_cast<float>(i) / 6.0f - 0.5f) * kBeamW;
			starts[i] = add(add(C, mul(l, kSunReach - 0.5f)), mul(across, o));
			ends[i] = sub(starts[i], mul(l, (starts[i].y - kSurfaceY) / std::max(l.y, 1e-3f)));
		}
		{
			const ImVec2 quad[4] = { c.screen(starts[0]), c.screen(starts[6]), c.screen(ends[6]), c.screen(ends[0]) };
			c.dl->AddConvexPolyFilled(quad, 4, rgba(kLight, 0.07f));
		}
		for (int i = 0; i < 7; ++i)
			arrow(c, starts[i], ends[i], rgba(kLight, i == 0 || i == 6 ? 0.85f : 0.45f), i == 0 || i == 6 ? 2.0f : 1.5f);
		// The lit stretch, as bright as the light on each bit of it.
		c.dl->AddLine(c.screen(ends[0]), c.screen(ends[6]), rgba(times(kLight, 0.25f + 0.75f * cos_t), 1.0f), 7.0f * s);

		// The normal, and l, toward the sun.
		arrow(c, C, add(C, { 0.0f, 1.15f }), rgba(col::text, 0.9f), 2.5f);
		label_at(c, add(C, { 0.0f, 1.15f }), 8.0f, 2.0f, "\\mathbf{n}", rgba(col::text, 0.9f));
		arrow(c, C, add(C, mul(l, 1.15f)), rgba(kLight, 1.0f), 3.0f);

		// The sun.
		{
			const ImVec2 sun_at = add(C, mul(l, kSunReach));
			const ImVec2 p = c.screen(sun_at);
			for (int k = 0; k < 8; ++k) {
				const ImVec2 u = rotate({ 1.0f, 0.0f }, static_cast<float>(k) * kPi / 4.0f);
				c.dl->AddLine(ImVec2(p.x + u.x * 15.0f * s, p.y + u.y * 15.0f * s), ImVec2(p.x + u.x * 21.0f * s, p.y + u.y * 21.0f * s), rgba(kLight, 1.0f), 2.0f * s);
			}
			c.dl->AddCircleFilled(p, 11.0f * s, rgba(kLight, 1.0f), 24);
			if (m_Drag == 0 || (c.hovered && length(sub(c.mouse, p)) < 18.0f * s))
				c.dl->AddCircle(p, 26.0f * s, rgba(col::accent, 0.75f), 32, 1.5f * s);
			label_at(c, add(add(C, mul(l, 1.15f)), mul(across, 0.25f)), 6.0f, 6.0f, "\\mathbf{l}", rgba(kLight, 1.0f));
		}

		// The angle, the width across and the stretch along.
		if (spread > 0.0f) {
			angle_arc(c, C, { 0.0f, 1.0f }, l, 46.0f, rgba(col::warning, spread));
			label_at(c, add(C, mul(normalized(add(l, { 0.0f, 1.0f })), 1.55f)), 4.0f, 0.0f,
				"\\theta = " + num(std::round(degrees(std::abs(m_SunTilt)))) + "\xC2\xB0", rgba(col::warning, spread), spread, 0.9f);
			const ImVec2 mid = add(C, mul(l, 2.6f));
			const ImVec2 w0 = sub(mid, mul(across, kBeamW * 0.5f)), w1 = add(mid, mul(across, kBeamW * 0.5f));
			segment(c, w0, w1, rgba(col::text, spread), 2.0f);
			segment(c, sub(w0, mul(l, 0.12f)), add(w0, mul(l, 0.12f)), rgba(col::text, spread), 2.0f);
			segment(c, sub(w1, mul(l, 0.12f)), add(w1, mul(l, 0.12f)), rgba(col::text, spread), 2.0f);
			label_at(c, w1, 8.0f, 6.0f, "w = " + num(kBeamW), rgba(col::text, spread), spread, 0.9f);
			const float stretch = kBeamW / std::max(cos_t, 1e-3f);
			label_at(c, ends[0].x < ends[6].x ? ends[0] : ends[6], 0.0f, 40.0f,
				"\\frac{w}{\\cos\\theta} = " + num(rounded(stretch)), rgba(kLight, spread), spread, 0.9f);
		}
		if (dot_p > 0.0f) {
			corner_label(c, 0, "\\mathbf{n} \\cdot \\mathbf{l} = \\cos\\theta = " + num(rounded(cos_t)), rgba(col::text, dot_p), dot_p);
			corner_label(c, 1, "E = E_0 \\cos\\theta = " + num(rounded(cos_t)) + "\\, E_0", rgba(kLight, dot_p), dot_p);
		}

		if (m_Goal == "cosine" && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && std::abs(cos_t - m_Target[0]) < 0.01f;
			m_FlashAt = add(C, { 0.0f, 0.3f });
		}
	}

	// ====================================================================
	// FALLOFF: the same light over four times the area, twice as far
	// ====================================================================

	void FigureView::draw_falloff(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const float squares = part("squares", f.shows("squares"));
		const bool dist_on = f.shows("distance") || m_Goal == "spread";
		const float dist = part("distance", dist_on);
		if (dist_on) slider(c, 0, "d", m_Distance, 1.0f, 4.0f, 0.5f, rgba(col::accent_text, 1.0f));
		orbit(c);
		const View3 v = make_view(c, m_Yaw, m_Pitch, { -1.4f, 0.0f, 0.0f }, 5.4f);

		// A floor under it all, for the eye.
		const ImU32 grid_col = rgba(col::border, 0.6f);
		for (int i = -4; i <= 2; ++i)
			c.dl->AddLine(v.screen({ static_cast<float>(i), -2.3f, -2.5f }), v.screen({ static_cast<float>(i), -2.3f, 2.5f }), grid_col, 1.0f);
		for (int k = -2; k <= 2; ++k)
			c.dl->AddLine(v.screen({ -4.0f, -2.3f, static_cast<float>(k) }), v.screen({ 2.0f, -2.3f, static_cast<float>(k) }), grid_col, 1.0f);

		// A screen d away, d wide each way, cut into squares a unit wide: d squared of them,
		// each lit by 1 / d squared of the light.
		const auto screen_at = [&](float d, ImU32 edge, float alpha) {
			const float x = kBulbAt.x + d, h = d * 0.5f;
			const ImVec2 q[4] = { v.screen({ x, -h, -h }), v.screen({ x, h, -h }), v.screen({ x, h, h }), v.screen({ x, -h, h }) };
			c.dl->AddConvexPolyFilled(q, 4, rgba(kLight, 0.85f / (d * d) * alpha));
			for (float k = 1.0f; k < d - 1e-3f; k += 1.0f) {
				c.dl->AddLine(v.screen({ x, -h + k, -h }), v.screen({ x, -h + k, h }), rgba(col::text_dim, 0.6f * alpha), 1.0f * s);
				c.dl->AddLine(v.screen({ x, -h, -h + k }), v.screen({ x, h, -h + k }), rgba(col::text_dim, 0.6f * alpha), 1.0f * s);
			}
			for (int i = 0; i < 4; ++i) c.dl->AddLine(q[i], q[(i + 1) % 4], edge, 1.5f * s);
		};
		float farthest = 1.0f;
		if (squares > 0.0f) {
			for (const float d : { 3.0f, 2.0f }) {
				if (dist > 0.0f && std::abs(d - m_Distance) < 0.01f) continue; // the screen itself is there
				screen_at(d, rgba(col::text_dim, squares), squares);
				label(c, add(v.screen({ kBulbAt.x + d, -d * 0.5f, d * 0.5f }), ImVec2(-10.0f * s, 22.0f * s)),
					num(d * d) + "\\; " + tex_words("squares"), c.fs * 0.85f, rgba(col::text_dim, squares), squares);
			}
			farthest = 3.0f;
		}
		if (dist > 0.0f) {
			screen_at(m_Distance, rgba(col::accent_text, dist), dist);
			farthest = std::max(farthest, m_Distance);
			const float d2 = m_Distance * m_Distance;
			const std::string each = std::abs(d2 - std::round(d2)) < 1e-3f ? "\\frac{1}{" + num(d2) + "}" : num(rounded(1.0f / d2));
			label(c, add(v.screen({ kBulbAt.x + m_Distance, m_Distance * 0.5f, -m_Distance * 0.5f }), ImVec2(6.0f * s, -10.0f * s)),
				"d = " + num(m_Distance) + ": \\; " + num(d2) + "\\; " + tex_words("squares, each with") + "\\; " + each,
				c.fs * 0.9f, rgba(col::accent_text, dist), dist);
		}
		// The unit square, and the rays through its corners, on to the farthest screen.
		screen_at(1.0f, rgba(kLight, 1.0f), 1.0f);
		for (const float y : { -0.5f, 0.5f })
			for (const float z : { -0.5f, 0.5f })
				c.dl->AddLine(v.screen(kBulbAt), v.screen(kBulbAt + V3{ farthest, y * farthest, z * farthest }), rgba(kLight, 0.55f), 1.5f * s);
		label(c, add(v.screen({ kBulbAt.x + 1.0f, 0.5f, 0.5f }), ImVec2(-8.0f * s, -8.0f * s)), tex_words("1 away"), c.fs * 0.85f, rgba(kLight, 1.0f));
		{
			const ImVec2 p = v.screen(kBulbAt);
			for (int k = 3; k >= 1; --k) c.dl->AddCircleFilled(p, (6.0f + 6.0f * k) * s, rgba(kLight, 0.07f), 24);
			c.dl->AddCircleFilled(p, 6.5f * s, rgba(kLight, 1.0f), 20);
		}
		corner_label(c, 0, "E = \\frac{E_1}{d^2}", rgba(col::text, 1.0f));
		turn_hint(c);

		if (m_Goal == "spread" && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && std::abs(m_Distance * m_Distance - m_Target[0]) < 0.01f;
			m_FlashAt = c.world(v.screen({ kBulbAt.x + m_Distance, 0.0f, 0.0f }));
		}
	}

	// ====================================================================
	// SKY_MAP: the whole sky, unrolled into a map of directions
	// ====================================================================

	void FigureView::draw_sky_map(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const SkyPicture& sky = sky_picture();
		const bool find = m_Goal == "find";
		const bool dir_on = f.shows("direction") || find;
		const float dir_p = part("direction", dir_on);
		const float formula = part("formula", f.shows("formula"));
		const float sun_p = part("sun", f.shows("sun"));
		const float band = part("solid_angle", f.shows("solid_angle"));
		const float samp = part("samples", f.shows("samples"));
		const bool turn_on = f.shows("turn");
		const std::string turn_name = tex_words("turn");
		if (turn_on) slider(c, 0, turn_name.c_str(), m_SkyTurn, 0.0f, 360.0f, 5.0f, rgba(col::accent_text, 1.0f), "\xC2\xB0");

		// The map's corners on the screen, and a place on it.
		const ImVec2 m0 = c.screen({ kMapX0, kMapTop }), m1 = c.screen({ kMapX1, kMapBottom });
		const auto at_map = [&](float u, float v) { return ImVec2(m0.x + u * (m1.x - m0.x), m0.y + v * (m1.y - m0.y)); };
		// A direction's place on the map, as the world has it (the sky's turn left out: the
		// picture slides under it instead).
		const auto place = [](const Vector3& d) {
			Vector2 uv = render::EnvironmentMap::uv(d, 0.0f);
			uv.x -= std::floor(uv.x);
			return uv;
		};

		// A direction picked by dragging on the map; the globe turns where nothing else is.
		const bool over_map = c.hovered && c.mouse.x >= m0.x && c.mouse.x <= m1.x && c.mouse.y >= m0.y && c.mouse.y <= m1.y;
		if (dir_on && over_map && c.pressed && !c.taken) {
			m_Drag = 0;
			c.taken = true;
		}
		if (m_Drag == 0 && c.active) {
			m_SkyU = std::clamp((c.mouse.x - m0.x) / (m1.x - m0.x), 0.0f, 1.0f);
			m_SkyV = std::clamp((c.mouse.y - m0.y) / (m1.y - m0.y), 0.0f, 1.0f);
			m_Touched = true;
		}
		if ((dir_on && over_map) || m_Drag == 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		orbit(c);

		// The map: the sky's picture, slid across by the turn.
		const float turn01 = m_SkyTurn / 360.0f;
		if (sky.texture.id != 0) c.dl->AddImage(ImTextureID(sky.texture.id), m0, m1, ImVec2(turn01, 0.0f), ImVec2(1.0f + turn01, 1.0f));
		for (const float u : { 0.25f, 0.5f, 0.75f })
			c.dl->AddLine(at_map(u, 0.0f), at_map(u, 1.0f), rgba(col::text, 0.3f), 1.0f * s);
		c.dl->AddLine(at_map(0.0f, 0.5f), at_map(1.0f, 0.5f), rgba(col::text, 0.55f), 1.5f * s);
		for (const float v : { 0.25f, 0.75f }) c.dl->AddLine(at_map(0.0f, v), at_map(1.0f, v), rgba(col::text, 0.2f), 1.0f * s);
		c.dl->AddRect(m0, m1, rgba(col::text_faint, 1.0f), 0.0f, 0, 1.0f * s);
		// Which way each part of it looks.
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		{
			const char* across[] = { N_("behind"), N_("left"), N_("ahead"), N_("right"), N_("behind") };
			for (int i = 0; i < 5; ++i)
				words_centred(c, ImVec2(at_map(i * 0.25f, 0.0f).x, m0.y - ImGui::GetFontSize() - 4.0f * s), tr(across[i]), rgba(col::text_dim, 1.0f));
		}
		ImGui::PopFont();
		{
			const float small = c.fs * 0.8f;
			const ImU32 down_col = rgba(col::text, 0.85f);
			label(c, ImVec2(m0.x + 6.0f * s, m0.y + small + 4.0f * s), tex_words("up"), small, down_col);
			label(c, ImVec2(m0.x + 6.0f * s, (m0.y + m1.y) * 0.5f - 4.0f * s), tex_words("horizon"), small, down_col);
			label(c, ImVec2(m0.x + 6.0f * s, m1.y - 6.0f * s), tex_words("down"), small, down_col);
		}

		// How much of the sky a row covers: little near the top, most across the middle.
		if (band > 0.0f) {
			const struct { float v0, v1; } bands[] = { { 0.0f, 0.1f }, { 0.45f, 0.55f } };
			for (const auto& b : bands) {
				c.dl->AddRectFilled(at_map(0.0f, b.v0), at_map(1.0f, b.v1), rgba(col::accent, 0.28f * band));
				c.dl->AddRect(at_map(0.0f, b.v0), at_map(1.0f, b.v1), rgba(col::accent_text, band), 0.0f, 0, 1.5f * s);
				label(c, ImVec2(at_map(0.03f, b.v1).x, at_map(0.0f, b.v1).y + c.fs * 1.05f),
					percent(band_share(b.v0 * kPi, b.v1 * kPi)) + "\\; " + tex_words("of the sky"), c.fs * 0.85f, rgba(col::accent_text, band), band);
			}
		}

		// The globe of directions: its horizon and a meridian or two, the axes, and the sky's sun.
		const View3 v = globe_view(c, m_Yaw, m_Pitch);
		c.dl->AddCircleFilled(v.centre, v.scale, rgba(col::raised, 0.55f), 64);
		c.dl->AddCircle(v.centre, v.scale, rgba(col::text_faint, 1.0f), 64, 1.5f * s);
		globe_curve(c, v, [](float t) { return on_parallel(0.5f * kPi, t); }, rgba(col::text_dim, 1.0f), rgba(col::text_faint, 0.5f), 2.0f);
		for (const float az : { 0.0f, 0.5f * kPi })
			globe_curve(c, v, [az](float t) {
				const float polar = t * 2.0f * kPi;
				return V3{ std::sin(polar) * std::sin(az), std::cos(polar), -std::sin(polar) * std::cos(az) };
			}, rgba(col::text_faint, 0.8f), rgba(col::text_faint, 0.3f), 1.0f);
		const struct { V3 dir; ImVec4 colour; const char* name; } axes[] = {
			{ { 1.0f, 0.0f, 0.0f }, col::axis_x, "x" }, { { 0.0f, 1.0f, 0.0f }, col::axis_y, "y" }, { { 0.0f, 0.0f, 1.0f }, col::axis_z, "z" } };
		for (const auto& a : axes) {
			arrow_s(c, v.screen({}), v.screen(a.dir * 1.15f), rgba(a.colour, 0.75f), 1.5f);
			c.dl->AddText(add(v.screen(a.dir * 1.27f), ImVec2(-4.0f * s, -8.0f * s)), rgba(a.colour, 0.9f), a.name);
		}
		if (band > 0.0f)
			for (const float polar : { 0.1f * kPi, 0.45f * kPi, 0.55f * kPi })
				globe_curve(c, v, [polar](float t) { return on_parallel(polar, t); }, rgba(col::accent_text, band), rgba(col::accent_text, 0.3f * band), 2.0f);

		// The sun: where the map has it, and the share of all its light it holds.
		Vector3 sun_dir{};
		if (sky.light.sun.found) sun_dir = render::from_map_frame(sky.light.sun.direction, m_SkyTurn);
		if (sun_p > 0.0f && sky.light.sun.found) {
			const Vector2 su = place(sun_dir);
			c.dl->AddCircle(at_map(su.x, su.y), 11.0f * s, rgba(kLight, sun_p), 24, 2.5f * s);
			const V3 sd = to_v3(sun_dir);
			const bool near_side = dot3(sd, v.fwd * -1.0f) >= 0.0f;
			c.dl->AddCircleFilled(v.screen(sd), 6.0f * s, rgba(kLight, (near_side ? 1.0f : 0.35f) * sun_p), 16);
			// (Under the map, where the turn's slider is when it shows.)
			if (!turn_on) {
				const std::string sun_words = fmt(tr("the sun: %s of the sky's light, %s\xC2\xB0 across"), percent(sky.sun_share).c_str(),
					num(rounded(sky.sun_degrees, 0.1f)).c_str());
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				words_at(c, ImVec2(m0.x, m1.y + 6.0f * s), sun_words, rgba(kLight, sun_p));
				ImGui::PopFont();
			}
		}

		// Directions drawn as the sky's light comes, as the path tracer draws them for its
		// shadow rays: one more every little while.
		if (samp > 0.0f && sky.map) {
			if (std::abs(m_SkyDotsTurn - m_SkyTurn) > 1e-3f) {
				m_SkyDots.clear();
				m_SkyDotsTurn = m_SkyTurn;
			}
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += 0.025f;
				Vector3 d;
				float pdf = 0.0f;
				if (!sky.map->sample(m_SkySeed, m_SkyTurn, d, pdf)) break;
				const Vector2 uv = place(d);
				m_SkyDots.push_back({ uv.x, uv.y });
				if (m_SkyDots.size() > 240) m_SkyDots.erase(m_SkyDots.begin());
			}
			int at_sun = 0;
			for (size_t k = 0; k < m_SkyDots.size(); ++k) {
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_SkyDots.size());
				const ImVec2 p = at_map(m_SkyDots[k].x, m_SkyDots[k].y);
				c.dl->AddCircleFilled(p, 2.5f * s, rgba(col::accent_text, (0.25f + 0.75f * age) * samp), 8);
				if (sky.light.sun.found) {
					const Vector3 d = render::EnvironmentMap::direction(m_SkyDots[k].x, m_SkyDots[k].y, 0.0f);
					if (d.x * sun_dir.x + d.y * sun_dir.y + d.z * sun_dir.z > 0.9986f) ++at_sun; // within 3 degrees
				}
			}
			if (!m_SkyDots.empty() && !turn_on) {
				const std::string drawn = fmt(tr("%d of the last %d went to the sun"), at_sun, static_cast<int>(m_SkyDots.size()));
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				words_at(c, ImVec2(m0.x, m1.y + 6.0f * s + (sun_p > 0.0f ? ImGui::GetFontSize() * 1.2f : 0.0f)), drawn, rgba(col::accent_text, samp));
				ImGui::PopFont();
			}
		}

		// The direction, on the globe and on the map, with the sky's colour that way.
		const Vector3 d = render::EnvironmentMap::direction(m_SkyU, m_SkyV, 0.0f);
		if (find && m_Target.size() == 3) {
			const V3 t = normalize3({ m_Target[0], m_Target[1], m_Target[2] });
			arrow_s(c, v.screen({}), v.screen(t), rgba(col::warning, 1.0f), 2.5f);
			label(c, add(v.screen(t), ImVec2(8.0f * s, 4.0f * s)), "\\mathbf{t}", c.fs, rgba(col::warning, 1.0f));
		}
		if (dir_p > 0.0f) {
			const V3 dv = to_v3(d);
			arrow_s(c, v.screen({}), v.screen(dv), rgba(col::accent_text, dir_p), 2.5f);
			const Vector3 L = sky.map ? sky.map->radiance(d, m_SkyTurn) : Vector3{};
			const ImVec4 seen = shown(ImVec4(L.x, L.y, L.z, 1.0f));
			c.dl->AddCircleFilled(v.screen(dv), 6.0f * s, rgba(seen, dir_p), 16);
			c.dl->AddCircle(v.screen(dv), 6.5f * s, rgba(col::accent_text, dir_p), 16, 1.5f * s);
			label(c, add(v.screen(dv), ImVec2(10.0f * s, -6.0f * s)),
				"\\mathbf{d} = " + triple({ rounded(d.x), rounded(d.y), rounded(d.z) }), c.fs * 0.85f, rgba(col::accent_text, dir_p), dir_p);
			const ImVec2 mark = at_map(m_SkyU, m_SkyV);
			c.dl->AddCircle(mark, 8.0f * s, rgba(col::accent_text, dir_p), 20, 2.5f * s);
			c.dl->AddCircle(mark, 10.5f * s, rgba(col::chrome, 0.8f * dir_p), 20, 1.5f * s);
			label(c, ImVec2(mark.x + 14.0f * s, mark.y - 8.0f * s), "(u, v) = (" + num(rounded(m_SkyU)) + ", " + num(rounded(m_SkyV)) + ")",
				c.fs * 0.85f, rgba(col::accent_text, dir_p), dir_p);
		}
		// u and v worked out, from the direction (the turn added to u: the picture's place).
		if (formula > 0.0f) {
			float u_img = m_SkyU + turn01;
			u_img -= std::floor(u_img);
			std::string u_line = "u = \\frac{1}{2} + \\frac{\\text{atan2}(x, -z)}{2\\pi}";
			if (turn_on) u_line += " + \\frac{" + num(m_SkyTurn) + "\xC2\xB0}{360\xC2\xB0}";
			corner_label(c, 0, u_line + " = " + num(rounded(u_img)), rgba(col::text, formula), formula);
			corner_label(c, 2, "v = \\frac{\\arccos y}{\\pi} = " + num(rounded(m_SkyV)), rgba(col::text, formula), formula);
		}
		if (!find) turn_hint(c);

		if (find && m_Target.size() == 3) {
			const V3 t = normalize3({ m_Target[0], m_Target[1], m_Target[2] });
			m_Exercise.solved = m_Touched && d.x * t.x + d.y * t.y + d.z * t.z > 0.9986f; // within 3 degrees
			m_FlashAt = c.world(at_map(m_SkyU, m_SkyV));
		}
	}

	// ====================================================================
	// BOUNCE: a room lit by a lamp in its ceiling, straight and by bounces
	// ====================================================================

	void FigureView::draw_bounce(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float direct = part("direct", f.shows("direct"));
		const float path = part("path", f.shows("path"));
		const float colour = part("colour", f.shows("colour"));
		const bool bouncing = f.shows("path") || f.shows("colour");

		// P along the ceiling, either side of the lamp.
		drag_handles(c, 0.0f, 1);
		ImVec2& P = m_Handles[0];
		P = { std::clamp(P.x, -kRoom + 0.12f, kRoom - 0.12f), kRoom };
		if (std::abs(P.x) < kPanelHalf + 0.15f) P.x = P.x < 0.0f ? -(kPanelHalf + 0.15f) : kPanelHalf + 0.15f;
		if (m_GatherFrom.x != P.x || m_GatherFrom.y != P.y) {
			m_GatherFrom = P;
			m_Gathered = {};
			m_Gathers = 0;
		}

		// Bounces from P, as a matte ceiling sends them (down, as the cosine says), each with
		// a spot of the lamp for the shadow ray from where it lands.
		if (bouncing) {
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += f.shows("colour") ? 0.25f : 0.8f;
				std::uniform_real_distribution<float> u(0.0f, 1.0f);
				const float a = std::asin(2.0f * u(m_Rng) - 1.0f);
				const float spot = 2.0f * u(m_Rng) - 1.0f;
				m_Bounces.push_back(a);
				m_Spots.push_back(spot);
				if (m_Bounces.size() > 8) {
					m_Bounces.erase(m_Bounces.begin());
					m_Spots.erase(m_Spots.begin());
				}
				// What it brings back to P: the light on where it lands, times that
				// surface's colour.
				const RoomHit h = room_trace(P, { std::sin(a), -std::cos(a) });
				if (h.hit) {
					const float e = panel_light(h.at, h.n);
					m_Gathered = ImVec4(m_Gathered.x + h.albedo.x * e, m_Gathered.y + h.albedo.y * e, m_Gathered.z + h.albedo.z * e, 1.0f);
					++m_Gathers;
				}
			}
		}

		// The room: its walls in their colours, or as the lamp lights them straight.
		c.dl->AddRectFilled(c.screen({ -kRoom, kRoom }), c.screen({ kRoom, -kRoom }), rgba(col::raised, 0.45f));
		for (const RoomBit& b : room_bits()) {
			const ImVec4 flat = b.albedo;
			const ImVec4 lit = shown(times(b.albedo, b.light * 1.6f));
			const ImVec4 seen(flat.x + (lit.x - flat.x) * direct, flat.y + (lit.y - flat.y) * direct, flat.z + (lit.z - flat.z) * direct, 1.0f);
			c.dl->AddLine(c.screen(b.a), c.screen(b.b), rgba(seen, 1.0f), 6.0f * s);
		}
		// The lamp.
		{
			const ImVec2 a = c.screen({ -kPanelHalf, kRoom - 0.02f }), b = c.screen({ kPanelHalf, kRoom - 0.13f });
			for (int k = 3; k >= 1; --k)
				c.dl->AddRectFilled(ImVec2(a.x - 4.0f * k * s, a.y), ImVec2(b.x + 4.0f * k * s, b.y + 4.0f * k * s), rgba(kLight, 0.07f), 6.0f * s);
			c.dl->AddRectFilled(a, b, rgba(kLight, 1.0f), 2.0f * s);
			words_centred(c, ImVec2(c.screen({ 0.0f, kRoom }).x, c.screen({ 0.0f, kRoom }).y - fs - 8.0f * s), tr("lamp"), rgba(col::text_dim, 1.0f));
		}

		// The bounces: from P to where each lands, and from there a shadow ray to the lamp.
		if (path > 0.0f) {
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				const bool newest = k + 1 == m_Bounces.size();
				const RoomHit h = room_trace(P, { std::sin(m_Bounces[k]), -std::cos(m_Bounces[k]) });
				if (!h.hit) continue;
				c.dl->AddLine(c.screen(P), c.screen(h.at), rgba(col::text, (newest ? 0.95f : 0.12f + 0.3f * age) * path), (newest ? 2.5f : 1.5f) * s);
				c.dl->AddCircleFilled(c.screen(h.at), (newest ? 5.0f : 3.5f) * s, rgba(h.albedo, path), 16);
				if (k + 3 < m_Bounces.size()) continue; // shadow rays for the newest few
				const ImVec2 spot = panel_spot(m_Spots[k]);
				const ImVec2 w = normalized(sub(spot, h.at));
				const bool facing = dot(h.n, w) > 0.0f && w.y > 0.0f;
				const float t = segment_meets(h.at, spot, kRoomBall, kRoomBallR);
				const float a = (newest ? 1.0f : 0.4f) * path;
				if (facing && t < 0.0f) {
					c.dl->AddLine(c.screen(h.at), c.screen(spot), rgba(kLight, a), (newest ? 2.0f : 1.5f) * s);
				} else {
					const ImVec2 stop = facing && t >= 0.0f ? add(h.at, mul(sub(spot, h.at), t)) : add(h.at, mul(w, 0.35f));
					c.dl->AddLine(c.screen(h.at), c.screen(stop), rgba(col::danger, a), 1.5f * s);
				}
				if (newest) label_at(c, h.at, 8.0f, -10.0f, "\\mathbf{Q}", rgba(col::text, path), path);
			}
		}

		// What the bounces bring back to P: the newest, and all of them averaged.
		if (colour > 0.0f && m_Gathers > 0) {
			const float exposure = 1.6f;
			const ImVec4 mean = shown(times(ImVec4(m_Gathered.x / m_Gathers, m_Gathered.y / m_Gathers, m_Gathered.z / m_Gathers, 1.0f), exposure));
			const ImVec2 sw0 = c.screen({ -4.4f, 1.0f }), sw1 = c.screen({ -2.5f, -0.2f });
			c.dl->AddRectFilled(sw0, sw1, rgba(mean, colour), 6.0f * s);
			c.dl->AddRect(sw0, sw1, rgba(col::text_faint, colour), 6.0f * s, 0, 1.0f * s);
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			words_at(c, ImVec2(sw0.x, sw0.y - ImGui::GetFontSize() * 2.3f), tr("P's light, from its bounces:"), rgba(col::text_dim, colour));
			words_at(c, ImVec2(sw0.x, sw0.y - ImGui::GetFontSize() * 1.2f), fmt(tr("the average of %d"), m_Gathers), rgba(col::text_dim, colour));
			ImGui::PopFont();
		}

		handle(c, P, rgba(col::warning, 1.0f), m_Hot == 0);
		label_at(c, P, -8.0f, 30.0f, "\\mathbf{P}", rgba(col::warning, 1.0f));
	}

	// ====================================================================
	// TINT: the colour a surface gives the light it sends on
	// ====================================================================

	void FigureView::draw_tint(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float second = part("second", f.shows("second"));
		slider(c, 2, "r", m_Wall[0], 0.0f, 1.0f, 0.05f, rgba(col::axis_x, 1.0f));
		slider(c, 1, "g", m_Wall[1], 0.0f, 1.0f, 0.05f, rgba(col::axis_y, 1.0f));
		slider(c, 0, "b", m_Wall[2], 0.0f, 1.0f, 0.05f, rgba(col::axis_z, 1.0f));

		const ImVec4 light(kTintLight[0], kTintLight[1], kTintLight[2], 1.0f);
		const ImVec4 wall(m_Wall[0], m_Wall[1], m_Wall[2], 1.0f);
		const ImVec4 sent(light.x * wall.x, light.y * wall.y, light.z * wall.z, 1.0f);
		const ImVec4 twice(sent.x * kBallAlbedo, sent.y * kBallAlbedo, sent.z * kBallAlbedo, 1.0f);
		const auto rgb = [](const ImVec4& v) { return "(" + num(rounded(v.x)) + ", " + num(rounded(v.y)) + ", " + num(rounded(v.z)) + ")"; };

		// A swatch: a colour of light (as the screen shows it, square-rooted), what it is,
		// and its three numbers.
		const auto swatch = [&](float x, const ImVec4& colour, const char* what, const std::string& numbers, float alpha, bool light_like) {
			const ImVec2 a = c.screen({ x - 1.15f, 2.5f }), b = c.screen({ x + 1.15f, 1.0f });
			const ImVec4 on_screen = light_like ? ImVec4(std::sqrt(colour.x), std::sqrt(colour.y), std::sqrt(colour.z), 1.0f) : colour;
			c.dl->AddRectFilled(a, b, rgba(on_screen, alpha), 6.0f * s);
			c.dl->AddRect(a, b, rgba(col::text_faint, alpha), 6.0f * s, 0, 1.0f * s);
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			words_centred(c, ImVec2((a.x + b.x) * 0.5f, a.y - ImGui::GetFontSize() - 4.0f * s), tr(what), rgba(col::text_dim, alpha));
			ImGui::PopFont();
			const float w = ui::formula_size(numbers.c_str(), fs * 0.85f).x;
			label(c, ImVec2((a.x + b.x) * 0.5f - w * 0.5f, b.y + fs * 1.2f), numbers, fs * 0.85f, rgba(col::text, alpha), alpha);
		};
		const auto sign = [&](float x, const char* glyph, float alpha) {
			const ImVec2 p = c.screen({ x, 1.75f });
			ImGui::PushFont(nullptr, 24.0f);
			const ImVec2 size = ImGui::CalcTextSize(glyph);
			c.dl->AddText(ImVec2(p.x - size.x * 0.5f, p.y - size.y * 0.5f), rgba(col::text, alpha), glyph);
			ImGui::PopFont();
		};
		swatch(-5.6f, light, N_("the light"), rgb(light), 1.0f, true);
		sign(-3.8f, "\xC3\x97", 1.0f);
		swatch(-2.0f, wall, N_("the wall's colour"), rgb(wall), 1.0f, false);
		sign(-0.2f, "=", 1.0f);
		swatch(1.6f, sent, N_("the light it sends on"), rgb(sent), 1.0f, true);
		if (second > 0.0f) {
			sign(3.4f, "\xC3\x97", second);
			swatch(5.2f, twice, N_("after a white ball, 0.9"), rgb(twice), second, true);
		}

		// The light to send on, for the exercise (left of the sliders).
		if (m_Goal == "tint" && m_Target.size() == 3) {
			const ImVec4 want(m_Target[0], m_Target[1], m_Target[2], 1.0f);
			const ImVec2 a = c.screen({ -6.75f, -0.9f }), b = c.screen({ -4.45f, -1.9f });
			c.dl->AddRectFilled(a, b, rgba(ImVec4(std::sqrt(want.x), std::sqrt(want.y), std::sqrt(want.z), 1.0f), 1.0f), 6.0f * s);
			c.dl->AddRect(a, b, rgba(col::success, 1.0f), 6.0f * s, 0, 2.0f * s);
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			words_at(c, ImVec2(b.x + 8.0f * s, a.y), tr("to send on:"), rgba(col::success, 1.0f));
			words_at(c, ImVec2(b.x + 8.0f * s, a.y + ImGui::GetFontSize() * 1.2f), rgb(want), rgba(col::success, 1.0f));
			ImGui::PopFont();
			bool all = true;
			for (int i = 0; i < 3; ++i)
				if (std::abs(kTintLight[i] * m_Wall[i] - m_Target[i]) > 0.01f) all = false;
			m_Exercise.solved = m_Touched && all;
			m_FlashAt = c.world(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f));
		}
	}

	// ====================================================================
	// SERIES: each bounce a share of the last, and all of them added up
	// ====================================================================

	void FigureView::draw_series(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float sum = part("sum", f.shows("sum"));
		const bool albedo_on = f.shows("albedo") || m_Goal == "total";
		if (albedo_on) slider(c, 0, "a", m_Albedo, 0.0f, 0.95f, 0.05f, rgba(col::accent_text, 1.0f));
		const float a = m_Albedo;
		const float total = 1.0f / std::max(1.0f - a, 1e-3f);

		// The bounces, 0 (the direct light) to 9: each a times the one before.
		constexpr int kShown = 10;
		const float base = -1.5f, tall = 2.8f, x0 = -6.5f, step = 0.88f, w = 0.62f;
		c.dl->AddLine(c.screen({ x0 - 0.2f, base }), c.screen({ x0 + kShown * step, base }), rgba(col::text_faint, 1.0f), 1.5f * s);
		float k_light = 1.0f;
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		for (int k = 0; k < kShown; ++k) {
			const float x = x0 + k * step;
			const ImVec4 bar = k == 0 ? kLight : col::accent_text;
			c.dl->AddRectFilled(c.screen({ x, base + k_light * tall }), c.screen({ x + w, base }), rgba(bar, k == 0 ? 0.95f : 0.75f), 2.0f * s);
			const std::string kn = std::to_string(k);
			words_centred(c, ImVec2(c.screen({ x + w * 0.5f, base }).x, c.screen({ 0.0f, base }).y + 4.0f * s), kn, rgba(col::text_faint, 1.0f));
			if (k <= 3 && k_light > 0.02f) {
				const std::string v = num(rounded(k_light));
				words_centred(c, ImVec2(c.screen({ x + w * 0.5f, 0.0f }).x, c.screen({ 0.0f, base + k_light * tall }).y - ImGui::GetFontSize() - 2.0f * s), v,
					rgba(col::text_dim, 1.0f));
			}
			k_light *= a;
		}
		words_at(c, ImVec2(c.screen({ x0, base }).x, c.screen({ 0.0f, base }).y + ImGui::GetFontSize() + 8.0f * s), tr("bounce"), rgba(col::text_faint, 1.0f));
		ImGui::PopFont();
		label_at(c, { x0 + 1.4f * step, base + tall }, 0.0f, 0.0f, "a^k", rgba(col::accent_text, 1.0f));

		// Every bounce stacked: the direct light at the bottom, the rest on it, up to all
		// of them, 1 / (1 - a) times the direct light, as tall as the column.
		if (sum > 0.0f) {
			const float cx0 = 3.4f, cx1 = 4.4f, ctall = 3.4f;
			float y = base;
			float bounce = 1.0f;
			for (int k = 0; k < 40 && bounce > 1e-4f; ++k) {
				const float h = bounce / total * ctall;
				const ImVec4 seg = k == 0 ? kLight : (k % 2 ? col::accent_text : col::accent);
				c.dl->AddRectFilled(c.screen({ cx0, y + h }), c.screen({ cx1, y }), rgba(seg, (k == 0 ? 0.95f : 0.7f) * sum));
				y += h;
				bounce *= a;
			}
			c.dl->AddRect(c.screen({ cx0, base + ctall }), c.screen({ cx1, base }), rgba(col::text_dim, sum), 0.0f, 0, 1.5f * s);
			label_at(c, { cx1, base + (1.0f / total) * ctall * 0.5f }, 10.0f, 6.0f, "1", rgba(kLight, sum), sum, 0.9f);
			label_at(c, { cx1, base + ctall }, 10.0f, 12.0f, "\\frac{1}{1 - a} = " + num(rounded(total)), rgba(col::text, sum), sum, 0.9f);
			corner_label(c, 0, "1 + a + a^2 + a^3 + \\ldots = \\frac{1}{1 - a}", rgba(col::text, sum), sum);
		}

		if (m_Goal == "total" && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && std::abs(a - (1.0f - 1.0f / m_Target[0])) < 0.005f;
			m_FlashAt = { 3.9f, base + 3.4f };
		}
		(void)fs;
	}

	// ====================================================================
	// HEMISPHERE: the light a point gathers from every direction above it
	// ====================================================================

	void FigureView::draw_hemisphere(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool gather = m_Goal == "gather";
		const float light_p = part("light", f.shows("light"));
		const float cosine = part("cosine", f.shows("cosine") || gather);
		const bool window_on = f.shows("window") || gather;
		const float recursion = part("recursion", f.shows("recursion"));
		const float estimate = part("estimate", f.shows("estimate"));
		const ImVec2 P = kHemP;
		const auto rim = [&](float a) { return add(P, mul(from_up(a), kHemR)); };

		// The window's edges, dragged round the half circle.
		if (window_on) {
			int over = -1;
			for (int i = 0; i < 2; ++i)
				if (c.hovered && length(sub(c.mouse, c.screen(rim(m_Window[i])))) < 14.0f * s) over = i;
			if (c.pressed && !c.taken && over >= 0) {
				m_Drag = over;
				c.taken = true;
			}
			if ((m_Drag == 0 || m_Drag == 1) && c.active) {
				const ImVec2 w = sub(c.world(c.mouse), P);
				if (length(w) > 0.3f) m_Window[m_Drag] = std::clamp(std::atan2(w.x, w.y), -kEdge, kEdge);
				m_Touched = true;
			}
			if (over >= 0 || m_Drag == 0 || m_Drag == 1) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		}
		const float w0 = std::min(m_Window[0], m_Window[1]), w1 = std::max(m_Window[0], m_Window[1]);
		// The light coming in from each direction: the window's, and a little from the rest
		// (not in the exercise: there, the window's light alone).
		const float dim = gather ? 0.0f : kDimLight * light_p;
		const auto incoming = [&](float a) { return a >= w0 && a <= w1 ? 1.0f : dim; };
		// The sum, the light P gathers: in the figure's plane, each direction's light by its
		// cosine, over the angle (the window's alone: sin(w1) - sin(w0)).
		const float E = (std::sin(w1) - std::sin(w0)) + dim * (2.0f - (std::sin(w1) - std::sin(w0)));

		ground_line(c, P.y);
		// The half circle of directions.
		{
			const ImVec2 centre = c.screen(P);
			const float r = kHemR * c.scale;
			for (int i = 0; i < 48; i += 2) {
				const float a0 = kPi + kPi * i / 48.0f, a1 = kPi + kPi * (i + 1) / 48.0f;
				c.dl->PathArcTo(centre, r, a0, a1, 4);
				c.dl->PathStroke(rgba(col::text_faint, 1.0f), 0, 1.5f * s);
			}
			// The window: its arc bright.
			c.dl->PathArcTo(centre, r, -kPi * 0.5f + w0, -kPi * 0.5f + w1, 48);
			c.dl->PathStroke(rgba(kLight, 1.0f), 0, 6.0f * s);
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const ImVec2 wm = c.screen(rim((w0 + w1) * 0.5f));
			const ImVec2 out = normalized(sub(wm, centre));
			words_centred(c, ImVec2(wm.x + out.x * 18.0f * s, wm.y + out.y * 18.0f * s - ImGui::GetFontSize() * 0.5f), tr("window"), rgba(kLight, 1.0f));
			ImGui::PopFont();
		}

		// The light coming in, as arrows toward P, as long as it is bright.
		if (light_p > 0.0f) {
			for (int i = 0; i <= 18; ++i) {
				const float a = -kPi * 0.5f + kPi * (static_cast<float>(i) + 0.5f) / 19.0f;
				const float L = incoming(a);
				if (L <= 0.0f) continue;
				const ImVec2 from = rim(a);
				const ImVec2 to = sub(from, mul(from_up(a), 0.25f + 0.9f * L));
				arrow(c, from, to, rgba(kLight, (L >= 1.0f ? 0.9f : 0.45f) * light_p), L >= 1.0f ? 2.0f : 1.5f);
			}
		}
		// Each direction's light by its cosine: the curve of what each brings, and the sum.
		if (cosine > 0.0f) {
			std::vector<ImVec2> pts;
			pts.push_back(c.screen(P));
			for (int i = 0; i <= 90; ++i) {
				const float a = -kPi * 0.5f + kPi * static_cast<float>(i) / 90.0f;
				pts.push_back(c.screen(add(P, mul(from_up(a), kLobe * incoming(a) * std::cos(a)))));
			}
			for (size_t i = 1; i + 1 < pts.size(); ++i) {
				const ImVec2 tri[3] = { pts[0], pts[i], pts[i + 1] };
				c.dl->AddConvexPolyFilled(tri, 3, rgba(kLight, 0.22f * cosine));
			}
			for (size_t i = 1; i + 1 < pts.size(); ++i) c.dl->AddLine(pts[i], pts[i + 1], rgba(kLight, 0.9f * cosine), 1.5f * s);
			corner_label(c, 0, "E = \\int L_i \\cos\\theta \\, d\\theta = " + num(rounded(E)), rgba(col::text, cosine), cosine);
		}

		// One direction's light is the light leaving the point it comes from, which gathers
		// its own from all round it: the same sum, again.
		if (recursion > 0.0f) {
			const ImVec2 a = c.screen({ kBoxX0, kBoxTop }), b = c.screen({ kBoxX1, P.y });
			c.dl->AddRectFilled(a, b, rgba(col::text_faint, 0.7f * recursion), 2.0f * s);
			const ImVec2 d = from_up(kRecurse);
			const float t = (kBoxX1 - P.x) / d.x;
			const ImVec2 Q = add(P, mul(d, t));
			c.dl->AddLine(c.screen(P), c.screen(Q), rgba(col::accent_text, recursion), 2.5f * s);
			c.dl->AddCircleFilled(c.screen(Q), 5.0f * s, rgba(col::accent_text, recursion), 16);
			label_at(c, Q, -26.0f, -8.0f, "\\mathbf{Q}", rgba(col::accent_text, recursion), recursion);
			// Q's own half circle, facing out of the box.
			const ImVec2 qs = c.screen(Q);
			c.dl->PathArcTo(qs, 0.75f * c.scale, -kPi * 0.5f, kPi * 0.5f, 32);
			c.dl->PathStroke(rgba(col::accent_text, 0.6f * recursion), 0, 1.5f * s);
			for (int i = 0; i < 5; ++i) {
				const float ang = -kPi * 0.5f + kPi * (static_cast<float>(i) + 0.5f) / 5.0f; // from Q's normal, +x
				const ImVec2 u{ std::cos(ang), std::sin(ang) };
				arrow(c, add(Q, mul(u, 0.75f)), add(Q, mul(u, 0.4f)), rgba(col::accent_text, 0.6f * recursion), 1.5f);
			}
			label(c, ImVec2(c.p0.x + 14.0f * c.s, c.p1.y - 16.0f * c.s), "L_i(\\mathbf{P}, \\omega) = L_o(\\mathbf{Q}, -\\omega)", c.fs, rgba(col::accent_text, recursion), recursion);
		}

		// Random directions, each as likely as any other, and the average of what each
		// says: the light it found, by its cosine, over how likely it was (1 / pi).
		if (estimate > 0.0f) {
			if (m_GatherFrom.x != w0 || m_GatherFrom.y != w1) {
				m_GatherFrom = { w0, w1 };
				m_Gathered = {};
				m_Gathers = 0;
				m_Bounces.clear();
			}
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += 0.06f;
				const float a = (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) - 0.5f) * kPi;
				m_Bounces.push_back(a);
				if (m_Bounces.size() > 50) m_Bounces.erase(m_Bounces.begin());
				m_Gathered.x += kPi * incoming(a) * std::cos(a);
				++m_Gathers;
			}
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				const bool in_window = incoming(m_Bounces[k]) >= 1.0f;
				c.dl->AddLine(c.screen(P), c.screen(rim(m_Bounces[k])), rgba(in_window ? kLight : col::info, (0.08f + 0.55f * age * age) * estimate),
					(k + 1 == m_Bounces.size() ? 2.0f : 1.0f) * s);
			}
			if (m_Gathers > 0) {
				const float mean = m_Gathered.x / static_cast<float>(m_Gathers);
				// A gauge: the sum, and the average closing in on it.
				const float gx0 = c.p1.x - 230.0f * s, gx1 = c.p1.x - 20.0f * s, gy = c.p0.y + 64.0f * s;
				const auto gauge_x = [&](float v) { return gx0 + std::clamp(v / 2.0f, 0.0f, 1.0f) * (gx1 - gx0); };
				c.dl->AddLine(ImVec2(gx0, gy), ImVec2(gx1, gy), rgba(col::text_faint, estimate), 2.0f * s);
				c.dl->AddLine(ImVec2(gauge_x(E), gy - 9.0f * s), ImVec2(gauge_x(E), gy + 9.0f * s), rgba(col::text, estimate), 2.0f * s);
				c.dl->AddCircleFilled(ImVec2(gauge_x(mean), gy), 6.0f * s, rgba(col::accent_text, estimate), 16);
				ImGui::PushFont(nullptr, ui::kFontSizeSmall);
				words_at(c, ImVec2(gx0, gy + 12.0f * s), fmt(tr("the average of %d: %s"), m_Gathers, num(rounded(mean)).c_str()), rgba(col::accent_text, estimate));
				words_at(c, ImVec2(gx0, gy + 12.0f * s + ImGui::GetFontSize() * 1.2f), fmt(tr("the sum: %s"), num(rounded(E)).c_str()), rgba(col::text, estimate));
				ImGui::PopFont();
			}
		}

		// The window's edges, to drag.
		if (window_on)
			for (int i = 0; i < 2; ++i) handle(c, rim(m_Window[i]), rgba(kLight, 1.0f), m_Drag == i || (c.hovered && length(sub(c.mouse, c.screen(rim(m_Window[i])))) < 14.0f * s));

		// P and its normal.
		arrow(c, P, add(P, { 0.0f, 1.0f }), rgba(col::text, 0.9f), 2.5f);
		label_at(c, add(P, { 0.0f, 1.0f }), 8.0f, 2.0f, "\\mathbf{n}", rgba(col::text, 0.9f));
		c.dl->AddCircleFilled(c.screen(P), 5.0f * s, rgba(col::warning, 1.0f), 16);
		label_at(c, P, -26.0f, 24.0f, "\\mathbf{P}", rgba(col::warning, 1.0f));

		if (gather && !m_Target.empty()) {
			m_Exercise.solved = m_Touched && std::abs(E - m_Target[0]) < 0.02f;
			m_FlashAt = add(P, { 0.0f, 0.6f });
		}
	}

} // namespace editor
