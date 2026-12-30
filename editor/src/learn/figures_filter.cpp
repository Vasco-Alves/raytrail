// The noise filter's figures, of the course's fifth part (learn/figures.hpp): a small noisy
// picture, the same one filtered as Raytrail filters its image (filter_noise) by as much as it
// is told of it, and which pixels count for a marked one; and how few of them the filter reads,
// pass by pass, for so many to count.

#include "figure_canvas.hpp"

#include <raytrail/render/noise_filter.hpp>
#include <raytrail/render/raytracing_math.hpp>

#include <raylib.h>
#include <raymath.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace editor {

	using lessons::Figure;
	using namespace fig;
	namespace render = raytrail::render;
	using raytrail::raytracing::luminance;

	namespace {

		// ---- noise_filter ----
		// A small room, made up: a tiled floor, a wall, a board standing in front of it and of
		// its colour, a ball, and a lamp. Its samples have a path tracer's luck: one in five finds
		// the lamp and another the light of the rest of the room, five times as bright; the
		// other three, nothing.
		constexpr int kWide = 72, kHigh = 48;
		constexpr size_t kAll = static_cast<size_t>(kWide) * kHigh;
		constexpr int kMostSamples = 64;
		constexpr float kFound = 0.2f;
		constexpr Vector3 kEye{ 0.0f, 1.45f, 5.6f };
		constexpr Vector3 kBall{ -1.0f, 0.8f, 0.2f };
		constexpr float kBallRadius = 0.8f;
		constexpr Vector3 kBoardLow{ 0.8f, 0.0f, -0.8f }, kBoardHigh{ 2.0f, 1.9f, -0.65f };
		constexpr float kWall = -3.0f;
		constexpr Vector3 kLamp{ -1.8f, 3.4f, 2.6f };
		constexpr float kLampHalf = 0.3f;
		constexpr Vector3 kRoomLight{ 0.1f, 0.13f, 0.19f };

		// What a ray meets first.
		struct Place {
			float t = 1e9f;
			Vector3 at{}, normal{}, albedo{};
		};
		Place meet(const Vector3& from, const Vector3& way) {
			Place p;
			const auto meets = [&](float t, const Vector3& normal, const Vector3& albedo) {
				if (t > 1e-3f && t < p.t) p = { t, from + way * t, normal, albedo };
			};
			constexpr Vector3 kPlaster{ 0.62f, 0.6f, 0.56f };
			meets((kWall - from.z) / way.z, { 0.0f, 0.0f, 1.0f }, kPlaster);
			{
				constexpr float kTile = 0.8f;
				const float t = -from.y / way.y;
				if (t > 0.0f && t < p.t) { // (a ray along the floor meets it as far as no int can count tiles)
					const Vector3 at = from + way * t;
					const bool light = (static_cast<int>(std::floor(at.x / kTile)) + static_cast<int>(std::floor(at.z / kTile))) % 2 == 0;
					meets(t, { 0.0f, 1.0f, 0.0f }, light ? Vector3{ 0.75f, 0.74f, 0.7f } : Vector3{ 0.2f, 0.27f, 0.4f });
				}
			}
			{
				const Vector3 to = from - kBall;
				const float a = Vector3DotProduct(way, way), b = Vector3DotProduct(to, way);
				const float under = b * b - a * (Vector3DotProduct(to, to) - kBallRadius * kBallRadius);
				if (under > 0.0f) {
					const float t = (-b - std::sqrt(under)) / a;
					meets(t, (from + way * t - kBall) / kBallRadius, { 0.8f, 0.3f, 0.2f });
				}
			}
			{
				// In the board from when it's between all its pairs of sides until it leaves one.
				const Vector3 a = (kBoardLow - from) / way, b = (kBoardHigh - from) / way;
				const Vector3 in = Vector3Min(a, b), out = Vector3Max(a, b);
				const float t = std::max({ in.x, in.y, in.z });
				const Vector3 normal = t == in.x ? Vector3{ way.x < 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f } : t == in.y ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 0.0f, 0.0f, 1.0f };
				if (t < std::min({ out.x, out.y, out.z })) meets(t, normal, kPlaster);
			}
			return p;
		}
		// What a place of the picture shows, across and down it in its pixels.
		Place looked_at(float x, float y) {
			constexpr float kTall = 0.36f; // half as tall as it is far
			return meet(kEye, { (2.0f * x / kWide - 1.0f) * kTall * kWide / kHigh, (1.0f - 2.0f * y / kHigh) * kTall - 0.09f, -1.0f });
		}
		// The light it gets from a place of the lamp (0 to 1 each way).
		Vector3 lamp_light(const Place& p, float u, float v) {
			const Vector3 to = kLamp + Vector3{ (2.0f * u - 1.0f) * kLampHalf, 0.0f, (2.0f * v - 1.0f) * kLampHalf } - p.at;
			const float squared = Vector3DotProduct(to, to), facing = Vector3DotProduct(p.normal, to) / std::sqrt(squared);
			if (facing <= 0.0f || meet(p.at + p.normal * 1e-3f, to).t < 1.0f) return {};
			return Vector3{ 1.0f, 0.93f, 0.8f } * (34.0f * facing / squared);
		}

		// Number `which` of sample k of pixel i, from 0 to 1: at random, but always the same.
		float luck(size_t i, int k, int which) {
			uint32_t h = static_cast<uint32_t>(i) * 73856093u ^ (static_cast<uint32_t>(k) * 8u + static_cast<uint32_t>(which)) * 19349663u ^ 0x9E3779B9u;
			h = (h ^ h >> 16) * 0x7feb352du;
			h = (h ^ h >> 15) * 0x846ca68bu;
			return static_cast<float>((h ^ h >> 16) & 0xFFFFFFu) / 16777216.0f;
		}

		// The picture after so many samples a pixel, and what the camera's rays see in it: its
		// colours too, or (`paint` false) as if it were all white.
		render::NoisyImage take(int samples, bool paint) {
			render::NoisyImage image;
			image.width = kWide;
			image.height = kHigh;
			image.samples = samples;
			image.guide_samples = kMostSamples;
			const auto add_to = [](Vector4& sum, const Vector3& v, float w) { sum = { sum.x + v.x, sum.y + v.y, sum.z + v.z, sum.w + w }; };
			for (size_t i = 0; i < kAll; ++i) {
				Vector4 light{}, own_albedo{}, albedo{}, seen{}, faces{}, ground{};
				float squares = 0.0f;
				for (int k = 0; k < kMostSamples; ++k) {
					const Place p = looked_at(static_cast<float>(i % kWide) + luck(i, k, 0), static_cast<float>(i / kWide) + luck(i, k, 1));
					const Vector3 known = paint ? p.albedo : Vector3{ 1.0f, 1.0f, 1.0f };
					if (k < samples) {
						const float found = luck(i, k, 2);
						const Vector3 what = found < kFound ? lamp_light(p, luck(i, k, 3), luck(i, k, 4)) : found < 2.0f * kFound ? kRoomLight : Vector3{};
						const Vector3 brought = p.albedo * what / kFound;
						add_to(light, brought, luminance(brought) * luminance(brought));
						add_to(own_albedo, known, 1.0f);
					}
					const float nearness = 1.0f / Vector3Distance(p.at, kEye);
					add_to(albedo, known, 1.0f);
					add_to(faces, p.normal, 1.0f);
					add_to(ground, known, nearness);
					seen.w += nearness * nearness;
					squares += luminance(known) * luminance(known);
				}
				image.light.push_back(light);
				image.own_albedo.push_back(own_albedo);
				image.own_seen.push_back({});
				image.albedo.push_back(albedo);
				image.seen.push_back(seen);
				image.faces.push_back(faces);
				image.ground.push_back(ground);
				image.ground_squares.push_back(squares);
			}
			return image;
		}
		// What it converges to: each pixel by 64 places of it and of the lamp, all alike.
		std::vector<Vector3> finished_picture() {
			std::vector<Vector3> all;
			for (size_t i = 0; i < kAll; ++i) {
				Vector3 sum{};
				for (int k = 0; k < 64; ++k) {
					const int a = k % 8, b = k / 8;
					const auto eighth = [](int n) { return (static_cast<float>(n % 8) + 0.5f) / 8.0f; };
					const Place p = looked_at(static_cast<float>(i % kWide) + eighth(a), static_cast<float>(i / kWide) + eighth(b));
					sum += p.albedo * (lamp_light(p, eighth(a * 5 + b), eighth(b * 3 + a)) + kRoomLight);
				}
				all.push_back(sum / 64.0f);
			}
			return all;
		}
		// How far a picture is from that one, as a part of how bright it is.
		float off_by(const std::vector<Vector3>& picture, const std::vector<Vector3>& finished) {
			float sum = 0.0f, all = 0.0f;
			for (size_t i = 0; i < picture.size(); ++i) {
				const Vector3 d = picture[i] - finished[i];
				sum += Vector3DotProduct(d, d);
				all += Vector3DotProduct(finished[i], finished[i]);
			}
			return std::sqrt(sum / all);
		}
		// How much each pixel of the noisy picture counts for one of the filtered: back through
		// the passes, by how much each counted for those that read it (filter_noise's `looks`).
		std::vector<float> counts_for(int x, int y, const std::vector<float>& looks) {
			std::vector<float> now(kAll, 0.0f);
			now[static_cast<size_t>(y) * kWide + x] = 1.0f;
			for (int pass = static_cast<int>(looks.size() / (kAll * 25)) - 1; pass >= 0; --pass) {
				std::vector<float> before(kAll, 0.0f);
				for (size_t i = 0; i < kAll; ++i) {
					if (now[i] <= 0.0f) continue;
					for (int l = 0; l < 25; ++l) {
						const int px = static_cast<int>(i % kWide) + (l % 5 - 2) * (1 << pass), py = static_cast<int>(i / kWide) + (l / 5 - 2) * (1 << pass);
						if (px < 0 || py < 0 || px >= kWide || py >= kHigh) continue;
						before[static_cast<size_t>(py) * kWide + px] += now[i] * looks[(static_cast<size_t>(pass) * kAll + i) * 25 + l];
					}
				}
				now = std::move(before);
			}
			return now;
		}

		// The two pictures as the figure shows them, made again when what they hang on changes.
		struct Pictures {
			int samples = 0;
			bool shape = false, paint = false, light = false;
			int x = -1, y = -1; // the pixel marked
			std::vector<Vector3> finished, noisy;
			std::vector<float> looks;
			float noisy_off = 0.0f, filtered_off = 0.0f;
			Texture2D left{}, right{};
		};
		// As the path tracer's image shows light: squeezed into 0 to 1, and square-rooted.
		ImVec4 on_screen(const Vector3& light) {
			const auto level = [](float v) { return std::sqrt(std::max(v, 0.0f) / (1.0f + std::max(v, 0.0f))); };
			return { level(light.x), level(light.y), level(light.z), 1.0f };
		}
		void put(Texture2D& texture, const std::vector<ImVec4>& pixels) {
			std::vector<Color> bytes;
			bytes.reserve(pixels.size());
			for (const ImVec4& p : pixels) bytes.push_back(ColorFromNormalized({ p.x, p.y, p.z, 1.0f }));
			if (texture.id == 0) texture = LoadTextureFromImage({ bytes.data(), kWide, kHigh, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 }); // its pixels as they are, however big
			else UpdateTexture(texture, bytes.data());
		}
		const Pictures& pictures(int samples, bool shape, bool paint, bool light, int x, int y) {
			static Pictures p;
			if (p.finished.empty()) p.finished = finished_picture();
			const bool same_ones = samples == p.samples && shape == p.shape && paint == p.paint && light == p.light;
			if (!same_ones) {
				p.samples = samples, p.shape = shape, p.paint = paint, p.light = light;
				const render::NoisyImage image = take(samples, paint);
				p.noisy.clear();
				for (const Vector4& sum : image.light) p.noisy.push_back(Vector3{ sum.x, sum.y, sum.z } / static_cast<float>(samples));
				render::NoiseFilterOptions options;
				options.normals = options.distance = shape;
				options.albedo = paint;
				options.light = light;
				const std::vector<Vector3> filtered = render::filter_noise(image, options, &p.looks);
				p.noisy_off = off_by(p.noisy, p.finished);
				p.filtered_off = off_by(filtered, p.finished);
				std::vector<ImVec4> shown;
				for (const Vector3& v : filtered) shown.push_back(on_screen(v));
				put(p.right, shown);
			}
			if (!same_ones || x != p.x || y != p.y) {
				p.x = x, p.y = y;
				// The pixels that count for the one marked, in violet: the more, the more so.
				const std::vector<float> counts = counts_for(x, y, p.looks);
				const float most = *std::max_element(counts.begin(), counts.end());
				std::vector<ImVec4> shown;
				for (size_t i = 0; i < kAll; ++i) {
					const ImVec4 v = on_screen(p.noisy[i]);
					const float k = 0.85f * std::sqrt(counts[i] / most);
					shown.push_back({ mix(v.x, col::accent.x, k), mix(v.y, col::accent.y, k), mix(v.z, col::accent.z, k), 1.0f });
				}
				put(p.left, shown);
			}
			return p;
		}

		// ---- filter_passes ----
		constexpr float kPixelWide = 0.17f;             // of a row of the picture
		constexpr float kRowX = 1.75f, kRowTop = 1.75f; // the pixel in its middle
		constexpr float kPassTall = 1.0f;               // from a row to what a pass makes of it
		constexpr int kMostPasses = 4;
		constexpr int reach(int passes) { return 2 * ((1 << passes) - 1); } // two pixels, two of two, two of four...
		int passes_to(int far_away) {
			int n = 1;
			while (n < kMostPasses && reach(n) < far_away) ++n;
			return n;
		}

	} // namespace

	bool FigureView::pick_filter_target() {
		if (m_Goal != "reach") return false;
		const std::vector<float> old = m_Target;
		for (int tries = 0; tries < 60; ++tries) {
			const int far_away = std::uniform_int_distribution<int>(1, reach(kMostPasses))(m_Rng);
			m_Target = { static_cast<float>(far_away) };
			if (m_Target != old && passes_to(far_away) != static_cast<int>(m_Passes)) break;
		}
		return true;
	}

	// ====================================================================
	// NOISE_FILTER: each pixel averaged with those that are like it
	// ====================================================================

	void FigureView::draw_noise_filter(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		if (f.shows("samples")) slider(c, 0, "N", m_FilterSamples, 1.0f, static_cast<float>(kMostSamples), 1.0f, rgba(col::accent_text, 1.0f));
		const int samples = static_cast<int>(m_FilterSamples);

		// The pictures side by side, each of their pixels a square on the screen: of a whole
		// number of the screen's and quarters, so that they come out all but the same.
		const float room = (c.p1.x - c.p0.x) * 0.5f - 0.12f * c.scale - 14.0f * s;
		const float px = std::max(1.0f, std::floor(4.0f * std::min(room, 6.88f * c.scale) / kWide) * 0.25f);
		const ImVec2 size(px * kWide, px * kHigh);
		const ImVec2 left(std::round(c.centre.x - 0.12f * c.scale - size.x), std::round(c.screen({ 0.0f, 0.4f }).y - size.y * 0.5f));
		const ImVec2 right(std::round(c.centre.x + 0.12f * c.scale), left.y);

		// The pixel marked, dragged on either.
		const auto over = [&](ImVec2 at) { return c.hovered && c.mouse.x >= at.x && c.mouse.x < at.x + size.x && c.mouse.y >= at.y && c.mouse.y < at.y + size.y; };
		if (c.pressed && !c.taken && (over(left) || over(right))) {
			m_Drag = over(left) ? 0 : 1;
			c.taken = true;
		}
		if (m_Drag >= 0 && c.active) {
			const ImVec2 at = m_Drag == 0 ? left : right;
			m_PixelX = std::clamp(static_cast<int>(std::floor((c.mouse.x - at.x) / px)), 0, kWide - 1);
			m_PixelY = std::clamp(static_cast<int>(std::floor((c.mouse.y - at.y) / px)), 0, kHigh - 1);
		}
		if (over(left) || over(right) || m_Drag >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

		const Pictures& p = pictures(samples, f.shows("shape"), f.shows("paint"), f.shows("light"), m_PixelX, m_PixelY);
		for (const auto& [at, texture] : { std::pair(left, &p.left), std::pair(right, &p.right) }) {
			const ImVec2 end = add(at, size);
			if (texture->id != 0) c.dl->AddImage(ImTextureID(texture->id), at, end);
			c.dl->AddRect(at, end, rgba(col::border, 1.0f));
			const ImVec2 m0(at.x + px * static_cast<float>(m_PixelX) - 1.0f, at.y + px * static_cast<float>(m_PixelY) - 1.0f), m1(m0.x + px + 2.0f, m0.y + px + 2.0f);
			c.dl->AddRect(ImVec2(m0.x - s, m0.y - s), ImVec2(m1.x + s, m1.y + s), rgba(ImVec4(0.0f, 0.0f, 0.0f, 1.0f), 0.8f), 0.0f, 0, 3.5f * s);
			c.dl->AddRect(ImVec2(m0.x - s, m0.y - s), ImVec2(m1.x + s, m1.y + s), rgba(kLight, 1.0f), 0.0f, 0, 1.5f * s);
		}

		// What each is, over it; how far from the finished picture, under it: the filtered one
		// too by how many samples would take it as near, as noise goes down (their square root).
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		const float line = ImGui::GetFontSize(), above = left.y - line - 4.0f * s, below = left.y + size.y + 4.0f * s;
		const auto percent = [](float part) { return num(std::round(100.0f * part)) + "%"; };
		words_at(c, ImVec2(left.x, above), samples == 1 ? std::string(tr("1 sample a pixel")) : fmt(tr("%d samples a pixel"), samples), rgba(col::text_dim, 1.0f));
		words_at(c, ImVec2(right.x, above), tr("each pixel averaged with others"), rgba(col::text_dim, 1.0f));
		words_at(c, ImVec2(left.x, below), fmt(tr("off by %s"), percent(p.noisy_off).c_str()), rgba(col::text_dim, 1.0f));
		const float as_many = static_cast<float>(samples) * (p.noisy_off / p.filtered_off) * (p.noisy_off / p.filtered_off);
		words_at(c, ImVec2(right.x, below), fmt(tr("off by %s, as with %d samples"), percent(p.filtered_off).c_str(), static_cast<int>(std::lround(as_many))), rgba(col::text, 1.0f));
		ImGui::PopFont();
	}

	// ====================================================================
	// FILTER_PASSES: many pixels heard, few read
	// ====================================================================

	void FigureView::draw_filter_passes(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool goal = m_Goal == "reach" && !m_Target.empty();
		if (f.shows("passes") || goal) slider(c, 0, tex_words("passes").c_str(), m_Passes, 1.0f, static_cast<float>(kMostPasses), 1.0f, rgba(col::accent_text, 1.0f));
		const int passes = static_cast<int>(m_Passes), wide = 2 * reach(passes) + 1;
		const auto at = [](int row, int pixel) { return ImVec2(kRowX + kPixelWide * static_cast<float>(pixel), kRowTop - kPassTall * static_cast<float>(row)); };

		// Which pixels of each row count for the last one's: those read, and those they read.
		std::vector<std::vector<bool>> counts(static_cast<size_t>(passes) + 1, std::vector<bool>(static_cast<size_t>(wide), false));
		const int middle = reach(passes);
		counts[passes][middle] = true;
		for (int row = passes; row > 0; --row)
			for (int i = 0; i < wide; ++i)
				if (counts[row][i])
					for (int k = -2; k <= 2; ++k) counts[row - 1][i + k * (1 << (row - 1))] = true;

		// The pixel whose way down is shown: the exercise's, or the one under the mouse.
		int from = 0;
		bool shown = false;
		if (goal) {
			from = static_cast<int>(m_Target[0]);
			shown = true;
		} else if (c.hovered) {
			const ImVec2 w = c.world(c.mouse);
			from = static_cast<int>(std::lround((w.x - kRowX) / kPixelWide));
			shown = std::abs(w.y - kRowTop) < 0.35f && std::abs(from) <= reach(kMostPasses);
		}
		const bool heard = shown && std::abs(from) <= middle;

		// What each pass reads: five pixels of the row over it, further apart each time.
		for (int row = passes; row > 0; --row) {
			const int apart = 1 << (row - 1);
			for (int i = 0; i < wide; ++i)
				if (counts[row][i])
					for (int k = -2; k <= 2; ++k)
						segment(c, at(row, i - middle), at(row - 1, i - middle + k * apart), rgba(col::accent, 0.45f), 1.0f);
			small_words(c, ImVec2(c.p0.x + 14.0f * s, c.screen({ 0.0f, at(row, 0).y + 0.5f * kPassTall }).y - ui::kFontSizeSmall * s * 0.5f),
				fmt(tr("pass %d: %d apart"), row, apart), rgba(col::text_dim, 1.0f));
		}
		if (heard) { // from the last pass back, as near as five pixels can get
			int now = 0;
			for (int row = passes; row > 0; --row) {
				const int apart = 1 << (row - 1);
				const int step = std::clamp(static_cast<int>(std::lround(static_cast<float>(from - now) / static_cast<float>(apart))), -2, 2) * apart;
				segment(c, at(row, now), at(row - 1, now + step), rgba(kLight, 1.0f), 2.5f);
				now += step;
			}
		}

		// The rows: the picture's, all of it, and what each pass makes, where it counts.
		for (int row = 0; row <= passes; ++row) {
			const int far_away = row == 0 ? reach(kMostPasses) : middle;
			for (int i = -far_away; i <= far_away; ++i) {
				const bool in = std::abs(i) <= middle && counts[row][i + middle];
				if (row > 0 && !in) continue;
				const ImVec2 p = c.screen(at(row, i));
				const float r = (row == passes ? 0.62f : 0.4f) * kPixelWide * c.scale;
				const bool marked = row == 0 && shown && i == from;
				c.dl->AddRectFilled(ImVec2(p.x - r, p.y - r), ImVec2(p.x + r, p.y + r), marked ? rgba(kLight, 1.0f) : in ? rgba(col::accent_text, 1.0f) : rgba(col::text_faint, 0.5f));
			}
		}
		if (shown) {
			const std::string far_text = std::to_string(std::abs(from));
			const ImVec2 p = c.screen(at(0, from));
			small_words(c, ImVec2(p.x, p.y - ui::kFontSizeSmall * s - 0.8f * kPixelWide * c.scale), far_text, rgba(kLight, 1.0f), true);
		}

		// How many it reads, across and down, and how many count.
		const std::string across = std::to_string(wide);
		corner_label(c, 0, std::to_string(passes) + " \\times 25 = " + std::to_string(passes * 25) + "\\;" + tex_words("pixels read"), rgba(col::text, 1.0f));
		const std::string all = across + " \\times " + across + " = " + std::to_string(wide * wide) + "\\;" + tex_words("that count");
		label(c, ImVec2(c.p1.x - ui::formula_box(all.c_str(), fs).width - 14.0f * s, c.p0.y + 12.0f * s + fs), all, fs, rgba(col::accent_text, 1.0f));

		if (goal) {
			m_Exercise.solved = m_Touched && passes == passes_to(from);
			m_FlashAt = at(0, from);
		}
	}

} // namespace editor
