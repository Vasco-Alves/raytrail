// Less noise: the figures of the course's fifth part (learn/figures.hpp): guessing
// an area with random points (the Monte Carlo method) and how fast the guess
// settles, evenly spread samples; a sample weighed by how likely it was, and a
// density shaped like what is added up; drawing from a density through its
// cumulative curve; two ways of drawing a direction weighed against each other
// (multiple importance sampling); and the Russian roulette's fair bet.

#include "figure_canvas.hpp"
#include "editor/ui/ease.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace editor {

	using lessons::Figure;
	using Kind = lessons::Figure::Kind;
	using namespace fig;

	namespace {

		float degrees(float radians) { return radians * 180.0f / kPi; }
		float radians(float degrees_) { return degrees_ * kPi / 180.0f; }
		float rounded(float v, float step = 0.01f) { return std::round(v / step) * step; }
		void words_at(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour) { c.dl->AddText(at, colour, text.c_str()); }
		void words_centred(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour) {
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			c.dl->AddText(ImVec2(at.x - size.x * 0.5f, at.y), colour, text.c_str());
		}
		void small_words(const FigureCanvas& c, ImVec2 at, const std::string& text, ImU32 colour, bool centred = false) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			if (centred) words_centred(c, at, text, colour);
			else words_at(c, at, text, colour);
			ImGui::PopFont();
		}
		// Words that end at `end`, half a line above it and half below: kept inside the
		// figure's left edge.
		void small_words_to(const FigureCanvas& c, ImVec2 end, const std::string& text, ImU32 colour) {
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			words_at(c, ImVec2(std::max(end.x - size.x, c.p0.x + 8.0f * c.s), end.y - size.y * 0.5f), text, colour);
			ImGui::PopFont();
		}

		float mix(float a, float b, float t) { return a + (b - a) * t; }
		void curve_line(const FigureCanvas& c, const std::vector<ImVec2>& curve, ImU32 colour, float thickness) {
			c.dl->AddPolyline(curve.data(), static_cast<int>(curve.size()), colour, thickness * c.s);
		}
		// The area between two curves, slice by slice. The slices' edges aren't smoothed:
		// where two met, both edges would show.
		void fill_between(const FigureCanvas& c, const std::vector<ImVec2>& a, const std::vector<ImVec2>& b, ImU32 colour) {
			const ImDrawListFlags flags = c.dl->Flags;
			c.dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
			for (size_t i = 0; i + 1 < a.size(); ++i) {
				const ImVec2 quad[4] = { a[i], a[i + 1], b[i + 1], b[i] };
				c.dl->AddConvexPolyFilled(quad, 4, colour);
			}
			c.dl->Flags = flags;
		}
		// The area under a curve, down to the height `base` (on the screen).
		void fill_under(const FigureCanvas& c, const std::vector<ImVec2>& curve, float base, ImU32 colour) {
			std::vector<ImVec2> floor;
			floor.reserve(curve.size());
			for (const ImVec2 p : curve) floor.push_back(ImVec2(p.x, base));
			fill_between(c, curve, floor, colour);
		}

		constexpr ImVec4 kLight{ 1.0f, 0.84f, 0.35f, 1.0f };

		// A number from 0 to 1, the same every time for the same two.
		float hash01(uint32_t a, uint32_t b) {
			uint32_t h = a * 73856093u ^ b * 19349663u ^ 0x9E3779B9u;
			h ^= h >> 16;
			h *= 0x7feb352du;
			h ^= h >> 15;
			h *= 0x846ca68bu;
			h ^= h >> 16;
			return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f;
		}

		// ---- monte_carlo ----
		constexpr float kSquareX = -3.6f, kSquareY = -0.2f; // the square's centre, beside the graph
		constexpr float kSquareH = 2.6f;                 // its half side, the circle's radius
		constexpr float kPointSigma = 1.6422f;           // one point's guess at pi, 4 or 0: its spread, 4 sqrt(p (1 - p)), p = pi / 4
		constexpr int kMostPoints = 4096;
		constexpr float kGraphX0 = 0.7f, kGraphX1 = 6.4f, kGraphY0 = -2.35f, kGraphY1 = 2.05f;
		constexpr float kGraphSpan = 0.8f;               // the graph shows pi give or take this much
		constexpr uint32_t kTypicalThrow = 193u;         // the exercise's points: off by as much as is typical, at every number of them
		constexpr uint32_t kEvenGuesses = 8;             // evenly spread guesses shown for each number of points
		// Point i of a fixed sequence, in the square (-1 to 1 each way).
		ImVec2 fixed_point(int i, uint32_t salt) {
			return { 2.0f * hash01(static_cast<uint32_t>(i), 2u * salt) - 1.0f, 2.0f * hash01(static_cast<uint32_t>(i), 2u * salt + 1u) - 1.0f };
		}
		// n by n points, one at random in each cell of a grid over the square.
		std::vector<ImVec2> jittered(int n, uint32_t salt) {
			std::vector<ImVec2> pts;
			pts.reserve(static_cast<size_t>(n) * n);
			for (int j = 0; j < n; ++j)
				for (int i = 0; i < n; ++i) {
					const uint32_t k = static_cast<uint32_t>(j * n + i);
					pts.push_back({ -1.0f + 2.0f * (static_cast<float>(i) + hash01(k, 7u * salt + 3u)) / static_cast<float>(n),
						-1.0f + 2.0f * (static_cast<float>(j) + hash01(k, 7u * salt + 5u)) / static_cast<float>(n) });
				}
			return pts;
		}
		float guess_pi(const std::vector<ImVec2>& pts, size_t count) {
			size_t inside = 0;
			for (size_t i = 0; i < count && i < pts.size(); ++i)
				if (pts[i].x * pts[i].x + pts[i].y * pts[i].y <= 1.0f) ++inside;
			return count > 0 ? 4.0f * static_cast<float>(inside) / static_cast<float>(count) : 0.0f;
		}

		// ---- estimator ----
		// What is added up: a little light all along, and a bright spot.
		float spot(float x) { return 0.15f + 2.6f * std::exp(-((x - 0.68f) / 0.09f) * ((x - 0.68f) / 0.09f)); }
		constexpr int kTable = 256;
		struct SpotSums {
			float integral = 0.0f; // the area under it, from 0 to 1
			float most = 0.0f;
		};
		const SpotSums& spot_sums() {
			static SpotSums s;
			if (s.integral > 0.0f) return s;
			constexpr int n = 4000;
			for (int i = 0; i < n; ++i) {
				const float x = (static_cast<float>(i) + 0.5f) / n;
				s.integral += spot(x) / n;
				s.most = std::max(s.most, spot(x));
			}
			return s;
		}
		// The density, uniform (shape 0) to the spot's own shape (shape 1), and a
		// blend between.
		float density(float x, float shape) { return (1.0f - shape) + shape * spot(x) / spot_sums().integral; }
		// Its cumulative table, for drawing x by a uniform number; and the spread of
		// what the samples say, sqrt(integral of f^2 / p - I^2).
		struct Drawn {
			float shape = -1.0f;
			std::array<float, kTable + 1> cdf{};
			float spread = 0.0f;
		};
		const Drawn& drawn(float shape) {
			static Drawn d;
			if (d.shape == shape) return d;
			d.shape = shape;
			d.cdf[0] = 0.0f;
			for (int i = 0; i < kTable; ++i) {
				const float x = (static_cast<float>(i) + 0.5f) / kTable;
				d.cdf[i + 1] = d.cdf[i] + density(x, shape) / kTable;
			}
			for (float& v : d.cdf) v /= d.cdf[kTable];
			constexpr int n = 4000;
			float second = 0.0f;
			for (int i = 0; i < n; ++i) {
				const float x = (static_cast<float>(i) + 0.5f) / n;
				second += spot(x) * spot(x) / density(x, shape) / n;
			}
			const float I = spot_sums().integral;
			d.spread = std::sqrt(std::max(second - I * I, 0.0f));
			return d;
		}
		float draw_x(const Drawn& d, float u) {
			const auto it = std::upper_bound(d.cdf.begin(), d.cdf.end(), u);
			const int i = std::clamp(static_cast<int>(std::distance(d.cdf.begin(), it)) - 1, 0, kTable - 1);
			const float span = d.cdf[i + 1] - d.cdf[i];
			const float f = span > 1e-9f ? (u - d.cdf[i]) / span : 0.5f;
			return (static_cast<float>(i) + f) / kTable;
		}

		// ---- inverse_cdf ----
		constexpr float kCdfX0 = -5.2f, kCdfX1 = 2.8f, kCdfY0 = -2.4f, kCdfY1 = 2.3f;
		constexpr float kCdfHandle = kCdfX0 - 0.8f;      // where u is dragged, left of its axis and the axis' numbers
		// The cosine's density across the half circle of directions, in the figure's
		// plane, and its cumulative curve: u = (sin(theta) + 1) / 2.
		float bounce_for(float u) { return std::asin(std::clamp(2.0f * u - 1.0f, -1.0f, 1.0f)); }

		// ---- mis_weights ----
		constexpr float kMisX0 = -6.0f, kMisX1 = 6.0f;
		constexpr float kLightCentre = -0.26f;           // the light seen from the point, its middle (radians)
		constexpr float kMirror = -0.09f;                // the lobe's middle, the mirror direction
		constexpr float kLightHalf = 0.52f;              // half the light's width, as seen from the point (30 degrees)
		float lobe_norm(float width) {
			constexpr int n = 600;
			float s = 0.0f;
			for (int i = 0; i < n; ++i) {
				const float a = -0.5f * kPi + kPi * (static_cast<float>(i) + 0.5f) / n;
				s += std::exp(-((a - kMirror) / width) * ((a - kMirror) / width)) * kPi / n;
			}
			return s > 0.0f ? 1.0f / s : 0.0f;
		}
		float lobe_pdf(float a, float width, float norm) { return norm * std::exp(-((a - kMirror) / width) * ((a - kMirror) / width)); }
		float light_pdf(float a, float half) { return std::abs(a - kLightCentre) <= half ? 1.0f / (2.0f * half) : 0.0f; }
		// The power heuristic: the shadow ray's share of a direction both can find.
		float light_share(float pl, float pb) { return pl > 0.0f ? pl * pl / (pl * pl + pb * pb) : 0.0f; }

		// ---- roulette ----
		constexpr float kRouletteAlbedo = 0.7f;
		constexpr int kRouletteFrom = 4;   // the hit from which the roulette plays, as Raytrail's
		constexpr int kRouletteMost = 12;

	} // namespace

	// ====================================================================
	// RANDOM TARGETS
	// ====================================================================

	bool FigureView::pick_noise_target() {
		const auto rnd = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(m_Rng); };
		const std::vector<float> old = m_Target;
		const auto pick = [&](auto make, auto fine) {
			for (int tries = 0; tries < 60; ++tries) {
				m_Target = make();
				if (m_Target != old && fine()) break;
			}
		};
		if (m_Goal == "shrink") {
			pick([&] { return std::vector<float>{ static_cast<float>(1 << rnd(1, 3)) }; },
				[&] { return 6.0f + 2.0f * std::log2(m_Target[0]) != m_SamplesLog; });
			return true;
		}
		if (m_Goal == "send") {
			static const float aims[] = { -60.0f, -45.0f, -30.0f, 30.0f, 45.0f, 60.0f };
			const float now = degrees(bounce_for(m_U));
			pick([&] { return std::vector<float>{ aims[rnd(0, static_cast<int>(std::size(aims)) - 1)] }; },
				[&] { return std::abs(m_Target[0] - now) > 5.0f; });
			return true;
		}
		if (m_Goal == "split") {
			pick([&] { return std::vector<float>{ static_cast<float>(rnd(1, 3)) * 0.25f }; }, [&] { return true; });
			return true;
		}
		if (m_Goal == "fair") {
			static const float chances[] = { 0.2f, 0.25f, 0.4f, 0.5f, 0.8f };
			pick([&] { return std::vector<float>{ chances[rnd(0, static_cast<int>(std::size(chances)) - 1)] }; },
				[&] { return std::abs(1.0f / m_Target[0] - m_Weight) > 0.1f; });
			return true;
		}
		return false;
	}

	// ====================================================================
	// MONTE_CARLO: an area guessed by throwing points at random
	// ====================================================================

	void FigureView::draw_monte_carlo(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool fixed = f.shows("samples") || m_Goal == "shrink";
		const float error_p = part("error", f.shows("error") || fixed);
		const float strat = part("stratified", f.shows("stratified"));
		if (fixed) slider(c, 0, "\\log_2 N", m_SamplesLog, 4.0f, 12.0f, 1.0f, rgba(col::accent_text, 1.0f));

		// The points: a fixed number (the exercise), or more and more, thrown as the
		// figure runs, then thrown again.
		std::vector<ImVec2> shown;
		size_t count = 0;
		if (fixed) {
			count = static_cast<size_t>(1) << static_cast<int>(m_SamplesLog);
			shown.reserve(count);
			for (size_t i = 0; i < count; ++i) shown.push_back(fixed_point(static_cast<int>(i), kTypicalThrow));
		} else {
			if (m_Points.size() >= static_cast<size_t>(kMostPoints)) {
				m_Points.clear();
				m_Estimates.clear();
				++m_Seed;
			}
			m_BounceWait -= m_Dt;
			int added = 0;
			while (m_BounceWait <= 0.0f && added < 64) {
				// Slowly at first, then faster: a point at a time, then dozens.
				m_BounceWait += m_Points.size() < 64 ? 0.08f : m_Points.size() < 512 ? 0.01f : 0.0025f;
				m_Points.push_back(fixed_point(static_cast<int>(m_Points.size()), 11u + m_Seed));
				const float est = guess_pi(m_Points, m_Points.size());
				m_Estimates.push_back({ std::log2(static_cast<float>(m_Points.size())), est });
				++added;
			}
			count = m_Points.size();
		}
		const std::vector<ImVec2>& pts = fixed ? shown : m_Points;

		// The square and its circle: in the middle, until the graph comes in beside them.
		const ImVec2 middle{ kSquareX * error_p, kSquareY };
		const ImVec2 sq0 = c.screen({ middle.x - kSquareH, middle.y + kSquareH }), sq1 = c.screen({ middle.x + kSquareH, middle.y - kSquareH });
		c.dl->AddRectFilled(sq0, sq1, rgba(col::raised, 0.6f));
		c.dl->AddRect(sq0, sq1, rgba(col::text_dim, 1.0f), 0.0f, 0, 1.5f * s);
		c.dl->AddCircle(c.screen(middle), kSquareH * c.scale, rgba(col::text, 0.9f), 96, 2.0f * s);
		// Evenly spread: one point in each cell of a grid.
		std::vector<ImVec2> even;
		if (strat > 0.0f) {
			constexpr int n = 16;
			even = jittered(n, 3u + m_Seed);
			for (int i = 1; i < n; ++i) {
				const float k = -1.0f + 2.0f * static_cast<float>(i) / n;
				segment(c, add(middle, { k * kSquareH, -kSquareH }), add(middle, { k * kSquareH, kSquareH }), rgba(col::border, 0.8f * strat), 1.0f);
				segment(c, add(middle, { -kSquareH, k * kSquareH }), add(middle, { kSquareH, k * kSquareH }), rgba(col::border, 0.8f * strat), 1.0f);
			}
		}
		const std::vector<ImVec2>& drawn_pts = strat > 0.5f ? even : pts;
		const size_t drawn_count = strat > 0.5f ? even.size() : count;
		// Fewer corners the more points there are: the page's draw list holds 65536
		// vertices, words and all, and thousands of round points would go past that.
		const int corners = drawn_count > 1024 ? 4 : drawn_count > 256 ? 8 : 12;
		const float r = (drawn_count > 1024 ? 1.4f : drawn_count > 256 ? 1.8f : 2.6f) * s;
		size_t inside = 0;
		for (size_t i = 0; i < drawn_count; ++i) {
			const ImVec2 p = drawn_pts[i];
			const bool in = p.x * p.x + p.y * p.y <= 1.0f;
			if (in) ++inside;
			c.dl->AddCircleFilled(c.screen(add(middle, mul(p, kSquareH))), r, rgba(in ? kLight : col::text_faint, in ? 0.9f : 0.7f), corners);
		}
		const float guess = drawn_count > 0 ? 4.0f * static_cast<float>(inside) / static_cast<float>(drawn_count) : 0.0f;
		const std::string words = "\\pi \\approx 4 \\times \\frac{" + std::to_string(inside) + "}{" + std::to_string(drawn_count) + "} = " + num(rounded(guess, 0.001f));
		label(c, ImVec2(sq0.x + fs * 0.25f, sq0.y - ui::formula_box(words.c_str(), fs).descent - 7.0f * s), words, fs, rgba(col::text, 1.0f));

		// The guess as the points came in, against pi, and how far it may be off:
		// the spread of one point's guess over the square root of how many.
		if (error_p > 0.0f) {
			const auto gx = [&](float log2n) { return mix(kGraphX0, kGraphX1, std::clamp(log2n / 12.0f, 0.0f, 1.0f)); };
			const auto gy = [&](float v) {
				return 0.5f * (kGraphY0 + kGraphY1) + std::clamp((v - kPi) / kGraphSpan, -1.0f, 1.0f) * (kGraphY1 - kGraphY0) * 0.5f;
			};
			// The funnel: pi give or take sigma / sqrt(N).
			std::vector<ImVec2> top, bottom;
			for (int i = 0; i <= 48; ++i) {
				const float l = 12.0f * static_cast<float>(i) / 48.0f;
				const float e = kPointSigma / std::sqrt(std::exp2(l));
				top.push_back(c.screen({ gx(l), gy(kPi + e) }));
				bottom.push_back(c.screen({ gx(l), gy(kPi - e) }));
			}
			fill_between(c, top, bottom, rgba(col::accent, 0.12f * error_p));
			curve_line(c, top, rgba(col::accent_text, 0.5f * error_p), 1.0f);
			curve_line(c, bottom, rgba(col::accent_text, 0.5f * error_p), 1.0f);
			c.dl->AddLine(c.screen({ gx(0.0f), gy(kPi) }), c.screen({ gx(12.0f), gy(kPi) }), rgba(col::text, 0.8f * error_p), 1.5f * s);
			label(c, add(c.screen({ gx(12.0f), gy(kPi) }), ImVec2(17.0f * s, 5.0f * s)), "\\pi", fs, rgba(col::text, error_p), error_p);
			// The guesses so far: those a pixel apart, not thousands on the last few.
			if (!fixed) {
				std::vector<ImVec2> line;
				for (size_t i = 0; i < m_Estimates.size(); ++i) {
					const ImVec2 at = c.screen({ gx(m_Estimates[i].x), gy(m_Estimates[i].y) });
					if (line.empty() || at.x - line.back().x >= 1.0f || i + 1 == m_Estimates.size()) line.push_back(at);
				}
				for (size_t i = 0; i + 1 < line.size(); ++i) c.dl->AddLine(line[i], line[i + 1], rgba(kLight, 0.9f * error_p), 1.5f * s);
			}
			// Evenly spread guesses, a few at 16, 64, 256, ... points: nearer pi sooner.
			if (strat > 0.0f) {
				if (m_EvenSeed != m_Seed) {
					m_EvenSeed = m_Seed;
					m_Even.clear();
					for (int k = 2; k <= 6; ++k)
						for (uint32_t i = 0; i < kEvenGuesses; ++i) {
							const std::vector<ImVec2> grid = jittered(1 << k, 3u + m_Seed + static_cast<uint32_t>(k) * 17u + i * 131u);
							m_Even.push_back({ 2.0f * static_cast<float>(k), guess_pi(grid, grid.size()) });
						}
				}
				for (size_t i = 0; i < m_Even.size(); ++i) {
					const float aside = (static_cast<float>(i % kEvenGuesses) - 0.5f * static_cast<float>(kEvenGuesses - 1)) * 2.5f * s;
					c.dl->AddCircleFilled(add(c.screen({ gx(m_Even[i].x), gy(m_Even[i].y) }), ImVec2(aside, 0.0f)), 2.8f * s, rgba(col::success, strat), 12);
				}
			}
			// The axis, its numbers of points.
			const float base = c.screen({ 0.0f, kGraphY0 }).y;
			c.dl->AddLine(c.screen({ gx(0.0f), kGraphY0 }), c.screen({ gx(12.0f), kGraphY0 }), rgba(col::text_faint, error_p), 1.0f * s);
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			for (int l = 0; l <= 12; l += 2) {
				const float x = c.screen({ gx(static_cast<float>(l)), 0.0f }).x;
				c.dl->AddLine(ImVec2(x, base - 3.0f * s), ImVec2(x, base + 3.0f * s), rgba(col::text_faint, error_p), 1.0f * s);
				words_centred(c, ImVec2(x, base + 4.0f * s), std::to_string(1 << l), rgba(col::text_faint, error_p));
			}
			if (!fixed)
				words_at(c, ImVec2(c.screen({ gx(0.0f), 0.0f }).x, c.screen({ 0.0f, kGraphY1 }).y - ImGui::GetFontSize() - 2.0f * s),
					tr("the guess, as the points come in"), rgba(col::text_dim, error_p));
			ImGui::PopFont();
			// The error at the samples set: what the exercise is about. Its words follow
			// it along the top, clear of the band and of the guess.
			if (fixed) {
				const float l = m_SamplesLog;
				const float e = kPointSigma / std::sqrt(std::exp2(l));
				const ImVec2 at0 = c.screen({ gx(l), gy(kPi + e) }), at1 = c.screen({ gx(l), gy(kPi - e) });
				c.dl->AddLine(at0, at1, rgba(col::accent_text, 1.0f), 3.0f * s);
				c.dl->AddCircleFilled(c.screen({ gx(l), gy(guess) }), 4.5f * s, rgba(kLight, 1.0f), 12);
				char typical[16];
				std::snprintf(typical, sizeof(typical), "%.2g", e); // two figures: 0.21, and 0.026 eight times closer
				const std::string off = "N = " + std::to_string(1 << static_cast<int>(l)) + ", \\; \\frac{\\sigma}{\\sqrt{N}} = " + typical;
				const float left = std::max(at0.x - 40.0f * s, c.screen({ gx(4.4f), 0.0f }).x);
				label(c, ImVec2(std::min(left, c.p1.x - ui::formula_box(off.c_str(), fs * 0.9f).width - 12.0f * s), c.screen({ 0.0f, kGraphY1 - 0.4f }).y),
					off, fs * 0.9f, rgba(col::accent_text, 1.0f));
				m_FlashAt = { gx(l), gy(kPi) };
			}
		}
		if (strat > 0.0f)
			small_words(c, ImVec2(sq0.x, sq1.y + 6.0f * s), tr("one point in each cell of a grid"), rgba(col::success, strat));

		if (m_Goal == "shrink" && !m_Target.empty())
			m_Exercise.solved = m_Touched && std::abs(m_SamplesLog - (6.0f + 2.0f * std::log2(m_Target[0]))) < 0.01f;
	}

	// ====================================================================
	// ESTIMATOR: a sample weighed by how likely it was
	// ====================================================================

	void FigureView::draw_estimator(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool shape_on = f.shows("shape");
		const float spread_p = part("spread", f.shows("spread"));
		if (shape_on) slider(c, 0, tex_words("shape").c_str(), m_Shape, 0.0f, 1.0f, 0.05f, rgba(col::accent_text, 1.0f));
		const SpotSums& sums = spot_sums();
		const Drawn& d = drawn(m_Shape);
		const float I = sums.integral;

		// The plot: x from 0 to 1 across, the spot's light and the density up.
		constexpr float x0 = -6.2f, x1 = 2.2f, y0 = -2.3f, tall = 4.0f;
		const auto px = [&](float x) { return x0 + (x1 - x0) * x; };
		const float most_p = std::max(1.0f, (1.0f - m_Shape) + m_Shape * sums.most / I);
		// f, filled: its area is the sum wanted. Its name beside its bright spot.
		{
			std::vector<ImVec2> curve;
			for (int i = 0; i <= 120; ++i) {
				const float x = static_cast<float>(i) / 120.0f;
				curve.push_back(c.screen({ px(x), y0 + tall * spot(x) / sums.most }));
			}
			fill_under(c, curve, c.screen({ 0.0f, y0 }).y, rgba(kLight, 0.18f));
			curve_line(c, curve, rgba(kLight, 1.0f), 2.0f);
			label(c, add(c.screen({ px(0.77f), y0 + tall * spot(0.77f) / sums.most }), ImVec2(12.0f * s, 0.0f)), "f(x)", fs, rgba(kLight, 1.0f));
		}
		// The density the samples are drawn with, scaled to the plot's height.
		{
			std::vector<ImVec2> curve;
			for (int i = 0; i <= 120; ++i) {
				const float x = static_cast<float>(i) / 120.0f;
				curve.push_back(c.screen({ px(x), y0 + tall * 0.85f * density(x, m_Shape) / most_p }));
			}
			curve_line(c, curve, rgba(col::accent_text, 0.95f), 2.0f);
			label(c, add(curve[20], ImVec2(0.0f, -10.0f * s)), "p(x)", fs, rgba(col::accent_text, 1.0f));
		}
		c.dl->AddLine(c.screen({ x0, y0 }), c.screen({ x1, y0 }), rgba(col::text_faint, 1.0f), 1.0f * s);
		small_words(c, add(c.screen({ x0, y0 }), ImVec2(0.0f, 4.0f * s)), "0", rgba(col::text_faint, 1.0f));
		small_words(c, add(c.screen({ x1, y0 }), ImVec2(-6.0f * s, 4.0f * s)), "1", rgba(col::text_faint, 1.0f));

		// Samples: x drawn with p, each saying f(x) / p(x): as many as there are,
		// the newest brightest; and where they put the sum. A new shape, new samples.
		if (m_GatherFrom.x != m_Shape) {
			m_GatherFrom.x = m_Shape;
			m_Bounces.clear();
		}
		m_BounceWait -= m_Dt;
		while (m_BounceWait <= 0.0f) {
			m_BounceWait += 0.09f;
			const float u = std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng);
			m_Bounces.push_back(draw_x(d, u));
			if (m_Bounces.size() > 40) m_Bounces.erase(m_Bounces.begin());
		}
		constexpr float sx = 4.6f;                // the column of what the samples say
		constexpr float say_top = 2.1f, say_bottom = -2.3f;
		const float say_most = 5.0f * I;          // all of it: a sample on the spot, drawn evenly, says 4.9 times the sum
		const auto sy = [&](float v) { return say_bottom + (say_top - say_bottom) * std::clamp(v / say_most, 0.0f, 1.0f); };
		c.dl->AddLine(c.screen({ sx, say_bottom }), c.screen({ sx, say_top }), rgba(col::text_faint, 1.0f), 1.0f * s);
		if (spread_p > 0.0f)
			c.dl->AddRectFilled(c.screen({ sx - 0.35f, sy(I + d.spread) }), c.screen({ sx + 0.35f, sy(std::max(I - d.spread, 0.0f)) }),
				rgba(col::accent, 0.25f * spread_p));
		c.dl->AddLine(c.screen({ sx - 0.5f, sy(I) }), c.screen({ sx + 0.5f, sy(I) }), rgba(col::text, 1.0f), 2.0f * s);
		// The sum's name beside its line, and the spread's beside the band's top, a line
		// above it at least: with p as f, every sample says the sum and the band closes.
		const ImVec2 beside = add(c.screen({ sx + 0.5f, sy(I) }), ImVec2(8.0f * s, 6.0f * s));
		label(c, beside, tex_words("the sum:") + "\\; " + num(rounded(I)), fs * 0.85f, rgba(col::text, 1.0f));
		if (spread_p > 0.0f)
			label(c, ImVec2(beside.x, std::min(c.screen({ sx, sy(I + d.spread) }).y + 5.0f * s, beside.y - fs * 1.25f)),
				"\\sigma = " + num(rounded(d.spread)), fs * 0.9f, rgba(col::accent_text, spread_p), spread_p);
		float sum = 0.0f;
		for (size_t k = 0; k < m_Bounces.size(); ++k) {
			const float x = m_Bounces[k];
			const float says = spot(x) / density(x, m_Shape);
			sum += says;
			const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
			const bool newest = k + 1 == m_Bounces.size();
			const float a = 0.2f + 0.8f * age * age;
			// Where it was drawn, and what it says: the newest's over the column.
			const ImVec2 at = c.screen({ px(x), y0 });
			c.dl->AddLine(ImVec2(at.x, at.y), ImVec2(at.x, at.y - 10.0f * s), rgba(col::accent_text, a), (newest ? 2.5f : 1.5f) * s);
			c.dl->AddCircleFilled(c.screen({ sx, sy(says) }), (newest ? 5.0f : 3.0f) * s, rgba(col::accent_text, a), 12);
			if (newest) {
				c.dl->AddLine(ImVec2(at.x, at.y - 10.0f * s), c.screen({ sx, sy(says) }), rgba(col::accent_text, 0.25f), 1.0f * s);
				const std::string words = "\\frac{f(x)}{p(x)} = " + num(rounded(says));
				const ui::FormulaBox box = ui::formula_box(words.c_str(), fs * 0.9f);
				const ImVec2 over = c.screen({ sx, say_top });
				label(c, ImVec2(over.x - box.width * 0.5f, over.y - box.descent - 9.0f * s), words, fs * 0.9f, rgba(col::accent_text, 1.0f));
			}
		}
		if (!m_Bounces.empty()) {
			const float mean = sum / static_cast<float>(m_Bounces.size());
			const ImVec2 m0 = c.screen({ sx - 0.6f, sy(mean) });
			c.dl->AddTriangleFilled(m0, ImVec2(m0.x - 9.0f * s, m0.y - 6.0f * s), ImVec2(m0.x - 9.0f * s, m0.y + 6.0f * s), rgba(kLight, 1.0f));
			// Its words beside it, or under the column when the page is too narrow for them.
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const float wide = ImGui::CalcTextSize(fmt(tr("their average: %s"), "0.00").c_str()).x;
			ImGui::PopFont();
			const std::string words = fmt(tr("their average: %s"), num(rounded(mean)).c_str());
			if (m0.x - 15.0f * s - wide > c.screen({ x1, 0.0f }).x + 8.0f * s)
				small_words_to(c, ImVec2(m0.x - 15.0f * s, m0.y), words, rgba(kLight, 1.0f));
			else
				small_words(c, add(c.screen({ sx, say_bottom }), ImVec2(0.0f, 5.0f * s)), words, rgba(kLight, 1.0f), true);
		}
	}

	// ====================================================================
	// INVERSE_CDF: a uniform number turned into a direction
	// ====================================================================

	void FigureView::draw_inverse_cdf(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const float pdf_p = part("pdf", f.shows("pdf"));
		const float samples_p = part("samples", f.shows("samples"));
		const auto px = [&](float theta) { return kCdfX0 + (kCdfX1 - kCdfX0) * (theta / kPi + 0.5f); };
		const auto py = [&](float u) { return kCdfY0 + (kCdfY1 - kCdfY0) * u; };

		// u, dragged up and down its axis.
		{
			const ImVec2 h = c.screen({ kCdfHandle, py(m_U) });
			const bool over = c.hovered && length(sub(c.mouse, h)) < 14.0f * s;
			if (c.pressed && !c.taken && over) {
				m_Drag = 0;
				c.taken = true;
			}
			if (m_Drag == 0 && c.active) {
				m_U = std::clamp(c.world(c.mouse).y - kCdfY0, 0.0f, kCdfY1 - kCdfY0) / (kCdfY1 - kCdfY0);
				m_U = std::clamp(m_U, 0.001f, 0.999f);
				m_Touched = true;
			}
			if (over || m_Drag == 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		}
		// In the exercise, u let go near the one that sends the bounce to the angle asked
		// lands on it: near the ends the curve is steep, and a pixel there is degrees.
		const bool send = m_Goal == "send" && !m_Target.empty();
		const float aim_u = send ? (std::sin(radians(m_Target[0])) + 1.0f) * 0.5f : 0.0f;
		if (send && m_Touched && m_Drag != 0 && std::abs(m_U - aim_u) * (kCdfY1 - kCdfY0) * c.scale < 5.0f * s) m_U = aim_u;
		const float theta = bounce_for(m_U);

		// The axes: u up the side, the direction's angle across.
		c.dl->AddLine(c.screen({ kCdfX0, py(0.0f) }), c.screen({ kCdfX1, py(0.0f) }), rgba(col::text_faint, 1.0f), 1.0f * s);
		c.dl->AddLine(c.screen({ kCdfX0, py(0.0f) }), c.screen({ kCdfX0, py(1.0f) }), rgba(col::text_faint, 1.0f), 1.0f * s);
		ImGui::PushFont(nullptr, ui::kFontSizeSmall);
		for (const float deg : { -90.0f, -45.0f, 0.0f, 45.0f, 90.0f }) {
			const ImVec2 at = c.screen({ px(radians(deg)), py(0.0f) });
			c.dl->AddLine(ImVec2(at.x, at.y - 3.0f * s), ImVec2(at.x, at.y + 3.0f * s), rgba(col::text_faint, 1.0f), 1.0f * s);
			words_centred(c, ImVec2(at.x, at.y + 4.0f * s), (deg < 0.0f ? "\xE2\x88\x92" : "") + num(std::abs(deg)) + "\xC2\xB0", rgba(col::text_faint, 1.0f)); // a minus, not a hyphen
		}
		for (const float u : { 0.0f, 0.5f, 1.0f }) {
			const ImVec2 at = c.screen({ kCdfX0, py(u) });
			c.dl->AddText(ImVec2(at.x - 24.0f * s, at.y - ImGui::GetFontSize() * 0.5f), rgba(col::text_faint, 1.0f), num(u).c_str());
		}
		ImGui::PopFont();

		// The density: as many bounces each way as the cosine says.
		if (pdf_p > 0.0f) {
			std::vector<ImVec2> curve;
			for (int i = 0; i <= 90; ++i) {
				const float a = -0.5f * kPi + kPi * static_cast<float>(i) / 90.0f;
				curve.push_back(c.screen({ px(a), py(0.0f) + 1.3f * std::cos(a) }));
			}
			fill_under(c, curve, c.screen({ 0.0f, py(0.0f) }).y, rgba(col::info, 0.15f * pdf_p));
			curve_line(c, curve, rgba(col::info, 0.8f * pdf_p), 1.5f);
			label(c, add(curve[22], ImVec2(-76.0f * s, -12.0f * s)), "p(\\theta) = \\frac{\\cos\\theta}{2}", fs * 0.85f, rgba(col::info, pdf_p), pdf_p);
		}
		// The cumulative curve: how many of the bounces go up to each angle.
		{
			std::vector<ImVec2> curve;
			for (int i = 0; i <= 90; ++i) {
				const float a = -0.5f * kPi + kPi * static_cast<float>(i) / 90.0f;
				curve.push_back(c.screen({ px(a), py((std::sin(a) + 1.0f) * 0.5f) }));
			}
			curve_line(c, curve, rgba(col::accent_text, 1.0f), 2.5f);
			label(c, add(curve[70], ImVec2(16.0f * s, 24.0f * s)), "u = \\frac{\\sin\\theta + 1}{2}", fs * 0.9f, rgba(col::accent_text, 1.0f));
		}
		// Bounces drawn so: a uniform u each, through the curve to its angle.
		if (samples_p > 0.0f) {
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += 0.05f;
				m_Bounces.push_back(bounce_for(std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng)));
				if (m_Bounces.size() > 60) m_Bounces.erase(m_Bounces.begin());
			}
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				const ImVec2 at = c.screen({ px(m_Bounces[k]), py(0.0f) });
				c.dl->AddLine(ImVec2(at.x, at.y), ImVec2(at.x, at.y - 9.0f * s), rgba(col::info, (0.15f + 0.75f * age) * samples_p), 1.5f * s);
			}
		}
		// The u set, across to the curve and down to its angle.
		{
			const ImVec2 hu = c.screen({ kCdfHandle, py(m_U) });
			const ImVec2 on = c.screen({ px(theta), py(m_U) });
			const ImVec2 down = c.screen({ px(theta), py(0.0f) });
			dashed(c, { kCdfX0, py(m_U) }, { px(theta), py(m_U) }, rgba(kLight, 1.0f), 2.0f);
			dashed(c, { px(theta), py(m_U) }, { px(theta), py(0.0f) }, rgba(kLight, 1.0f), 2.0f);
			c.dl->AddCircleFilled(on, 4.5f * s, rgba(kLight, 1.0f), 12);
			handle(c, c.world(hu), rgba(kLight, 1.0f), m_Drag == 0 || (c.hovered && length(sub(c.mouse, hu)) < 14.0f * s));
			const std::string says_u = "u = " + num(rounded(m_U));
			label(c, ImVec2(hu.x - ui::formula_box(says_u.c_str(), fs * 0.9f).width * 0.5f, hu.y - 14.0f * s), says_u, fs * 0.9f, rgba(kLight, 1.0f));
			label(c, ImVec2(down.x + 12.0f * s, down.y - 14.0f * s), "\\theta = " + num(std::round(degrees(theta))) + "\xC2\xB0", fs * 0.9f, rgba(kLight, 1.0f));
		}
		// The bounce itself, off a surface: the angle from the normal.
		{
			const ImVec2 P{ 4.9f, -1.6f };
			c.dl->AddLine(c.screen({ 3.4f, P.y }), c.screen({ 6.4f, P.y }), rgba(col::text_dim, 1.0f), 2.0f * s);
			arrow(c, P, add(P, { 0.0f, 1.0f }), rgba(col::text_dim, 1.0f), 2.0f);
			label_at(c, add(P, { 0.0f, 1.0f }), 6.0f, 2.0f, "\\mathbf{n}", rgba(col::text_dim, 1.0f), 1.0f, 0.85f);
			arrow(c, P, add(P, mul({ std::sin(theta), std::cos(theta) }, 1.9f)), rgba(kLight, 1.0f), 2.5f);
			angle_arc(c, P, { 0.0f, 1.0f }, { std::sin(theta), std::cos(theta) }, 26.0f, rgba(kLight, 0.8f));
		}

		if (send) {
			m_Exercise.solved = m_Touched && std::abs(m_U - aim_u) < 1e-5f;
			m_FlashAt = { px(theta), py(m_U) };
		}
	}

	// ====================================================================
	// MIS_WEIGHTS: two ways to find the light, and each one's share
	// ====================================================================

	void FigureView::draw_mis_weights(FigureCanvas& c, const Figure& f) {
		const float s = c.s;
		const bool goal = m_Goal == "split" && !m_Target.empty();
		const float weights_p = part("weights", f.shows("weights") || goal);
		if (f.shows("roughness")) slider(c, 0, tex_words("lobe").c_str(), m_Lobe, 0.03f, 0.6f, 0.01f, rgba(col::accent_text, 1.0f));
		const float norm = lobe_norm(m_Lobe);
		const float light_p = 1.0f / (2.0f * kLightHalf);
		const auto px = [&](float a) { return kMisX0 + (kMisX1 - kMisX0) * (a / kPi + 0.5f); };
		const auto angle = [&](float x) { return ((x - kMisX0) / (kMisX1 - kMisX0) - 0.5f) * kPi; };

		// The direction marked, dragged across.
		bool hot = m_Drag == 0;
		{
			const ImVec2 h = c.screen({ px(m_Aim), 0.0f });
			const bool over = c.hovered && std::abs(c.mouse.x - h.x) < 10.0f * s && !c.taken;
			if (c.pressed && over) {
				m_Drag = 0;
				c.taken = true;
			}
			if (m_Drag == 0 && c.active) {
				m_Aim = std::clamp(angle(c.world(c.mouse).x), -0.5f * kPi + 0.01f, 0.5f * kPi - 0.01f);
				m_Touched = true;
			}
			hot = hot || over;
			if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		}
		// In the exercise, the mark let go near a direction where the shadow rays' share
		// is the one asked lands on it: round the lobe the shares change fast.
		if (goal && m_Touched && m_Drag != 0) {
			const float a0 = kLightCentre - kLightHalf + 1e-4f, a1 = kLightCentre + kLightHalf - 1e-4f;
			const auto off = [&](float a) { return light_share(light_p, lobe_pdf(a, m_Lobe, norm)) - m_Target[0]; };
			constexpr int n = 1200;
			float best = FLT_MAX, at = m_Aim, was_a = a0, was = off(a0);
			for (int i = 1; i <= n; ++i) {
				const float a = a0 + (a1 - a0) * static_cast<float>(i) / n, v = off(a);
				if ((was < 0.0f) != (v < 0.0f)) {
					const float cross = was_a + (a - was_a) * was / (was - v);
					if (std::abs(cross - m_Aim) < best) {
						best = std::abs(cross - m_Aim);
						at = cross;
					}
				}
				was_a = a;
				was = v;
			}
			if (best * (kMisX1 - kMisX0) / kPi * c.scale < 5.0f * s) m_Aim = at;
		}

		// The two densities over the directions: the light's, flat across the light;
		// the lobe's, round the mirror direction. As tall as the figure, until the
		// shares come in under them.
		const float top0 = mix(-1.4f, 0.2f, weights_p), top_tall = mix(3.1f, 1.7f, weights_p);
		const float most = std::max(light_p, lobe_pdf(kMirror, m_Lobe, norm));
		const auto ty = [&](float p) { return top0 + top_tall * p / most; };
		const ImVec2 l0 = c.screen({ px(kLightCentre - kLightHalf), ty(light_p) }), l1 = c.screen({ px(kLightCentre + kLightHalf), top0 });
		c.dl->AddLine(c.screen({ kMisX0, top0 }), c.screen({ kMisX1, top0 }), rgba(col::text_faint, 1.0f), 1.0f * s);
		c.dl->AddRectFilled(l0, l1, rgba(kLight, 0.2f));
		c.dl->AddRect(l0, l1, rgba(kLight, 0.9f), 0.0f, 0, 1.5f * s);
		{
			// Finer round its middle: evenly spaced, a narrow lobe would lose its top.
			std::vector<float> at;
			for (int i = 0; i <= 180; ++i) at.push_back(-0.5f * kPi + kPi * static_cast<float>(i) / 180.0f);
			for (int i = -40; i <= 40; ++i) at.push_back(std::clamp(kMirror + m_Lobe * 0.08f * static_cast<float>(i), -0.5f * kPi, 0.5f * kPi));
			std::sort(at.begin(), at.end());
			at.erase(std::unique(at.begin(), at.end(), [](float a, float b) { return b - a < 1e-4f; }), at.end());
			std::vector<ImVec2> curve;
			for (const float a : at) curve.push_back(c.screen({ px(a), ty(lobe_pdf(a, m_Lobe, norm)) }));
			curve_line(c, curve, rgba(col::accent_text, 1.0f), 2.0f);
		}
		// Their names where neither curve comes, however wide the lobe: under the axis,
		// up to the light's edge; and past its other edge, at the top.
		small_words_to(c, ImVec2(l0.x - 6.0f * s, l1.y + 12.0f * s), tr("shadow rays: across the light"), rgba(kLight, 1.0f));
		small_words(c, ImVec2(l1.x + 12.0f * s, c.screen({ 0.0f, top0 + top_tall }).y - 6.0f * s), tr("bounces: the surface's lobe"), rgba(col::accent_text, 1.0f));

		// Each one's share where both can find the light (the power heuristic): they
		// add up to the whole of it, everywhere across the light.
		constexpr float bot0 = -2.2f, bot_tall = 1.9f;
		if (weights_p > 0.0f) {
			c.dl->AddRect(c.screen({ kMisX0, bot0 + bot_tall }), c.screen({ kMisX1, bot0 }), rgba(col::border, weights_p), 0.0f, 0, 1.0f * s);
			const float up = c.screen({ 0.0f, bot0 + bot_tall }).y, down = c.screen({ 0.0f, bot0 }).y;
			for (float x = std::floor(l0.x); x < l1.x; x += 1.0f) { // a pixel's column at a time
				const float left = std::max(x, l0.x), right = std::min(x + 1.0f, l1.x);
				const float split = mix(down, up, light_share(light_p, lobe_pdf(angle(c.world({ 0.5f * (left + right), 0.0f }).x), m_Lobe, norm)));
				c.dl->AddRectFilled(ImVec2(left, split), ImVec2(right, down), rgba(kLight, 0.65f * weights_p));
				c.dl->AddRectFilled(ImVec2(left, up), ImVec2(right, split), rgba(col::accent, 0.55f * weights_p));
			}
			small_words(c, ImVec2(l1.x + 12.0f * s, up + 4.0f * s), tr("each one's share of the light"), rgba(col::text_dim, weights_p));
		}

		// The direction marked: both densities there, and the shares.
		{
			const float pl = light_pdf(m_Aim, kLightHalf), pb = lobe_pdf(m_Aim, m_Lobe, norm);
			const float wl = light_share(pl, pb);
			segment(c, { px(m_Aim), top0 + top_tall + 0.15f }, { px(m_Aim), mix(top0 - 0.3f, bot0, weights_p) }, rgba(col::text, hot ? 1.0f : 0.7f), 1.5f);
			handle(c, { px(m_Aim), top0 }, rgba(col::text, 1.0f), hot);
			std::string words = "p_{L} = " + num(rounded(pl)) + ", \\; p_{B} = " + num(rounded(pb));
			if (pl > 0.0f && weights_p > 0.0f)
				words += "\\quad w_{L} = \\frac{p_{L}^2}{p_{L}^2 + p_{B}^2} = " + num(rounded(wl));
			corner_label(c, 0, words, rgba(col::text, 1.0f));
			if (goal) {
				m_Exercise.solved = m_Touched && pl > 0.0f && std::abs(wl - m_Target[0]) < 0.005f;
				m_FlashAt = { px(m_Aim), bot0 + bot_tall * wl };
			}
		}
	}

	// ====================================================================
	// ROULETTE: stopping paths at random, and the fair bet that keeps the average
	// ====================================================================

	void FigureView::draw_roulette(FigureCanvas& c, const Figure& f) {
		const float s = c.s, fs = c.fs;
		const bool fair = m_Goal == "fair" && !m_Target.empty();
		const bool weight_on = f.shows("weight") || fair;
		const float chance_p = part("chance", f.shows("chance"));
		const float average_p = part("average", f.shows("average"));
		const float weight_p = part("weight", weight_on);
		const float bars_p = 1.0f - weight_p; // the bet is about one bounce: the rest make way
		if (weight_on) slider(c, 0, "w", m_Weight, 1.0f, 5.0f, 0.25f, rgba(col::accent_text, 1.0f));

		// A path's light, bounce by bounce: each keeps 0.7 of the light. With the
		// roulette, from the fourth bounce on, the chance a path is still going is as
		// small as that light: one that is carries 1 where it would carry 0.24.
		if (bars_p > 0.0f) {
			constexpr float base = -1.35f, tall = 3.6f, step = 0.95f, w = 0.6f, wide = 9.0f * step + w;
			const float x0 = mix(-0.5f * wide, -6.5f, average_p); // in the middle, until the many paths come in beside
			float beta = 1.0f;
			ImGui::PushFont(nullptr, ui::kFontSizeSmall);
			const float line = ImGui::GetFontSize();
			const ImVec2 full = c.screen({ x0, base + tall }); // all the light it started with
			const float below = c.screen({ 0.0f, base }).y + 3.0f * s;
			dashed(c, { x0, base + tall }, { x0 + wide, base + tall }, rgba(col::text_faint, bars_p), 1.0f);
			words_at(c, ImVec2(full.x - 14.0f * s, full.y - line * 0.5f), "1", rgba(col::text_faint, bars_p));
			for (int k = 1; k <= 10; ++k) {
				beta *= kRouletteAlbedo;
				const float x = x0 + static_cast<float>(k - 1) * step;
				const float mid = c.screen({ x + w * 0.5f, 0.0f }).x;
				const bool played = k >= kRouletteFrom;
				const ImVec2 b0 = c.screen({ x, base + beta * tall }), b1 = c.screen({ x + w, base });
				c.dl->AddRectFilled(b0, b1, rgba(kLight, 0.85f * bars_p * (played ? 1.0f - chance_p : 1.0f)), 2.0f * s);
				if (played && chance_p > 0.0f) c.dl->AddRectFilled(b0, b1, rgba(col::accent_text, 0.7f * chance_p * bars_p), 2.0f * s);
				words_centred(c, ImVec2(mid, b0.y - line - 2.0f * s), num(rounded(beta)), rgba(col::text_dim, bars_p));
				words_centred(c, ImVec2(mid, below), std::to_string(k), rgba(col::text_faint, bars_p));
				if (chance_p > 0.0f)
					words_centred(c, ImVec2(mid, below + line * 1.3f), played ? num(rounded(beta)) : std::string("1"),
						rgba(played ? col::accent_text : col::text_dim, chance_p * bars_p));
			}
			words_at(c, ImVec2(full.x, full.y - line - 5.0f * s), tr("the light a path still carries, bounce by bounce"), rgba(col::text_dim, bars_p));
			if (chance_p > 0.0f)
				words_at(c, ImVec2(full.x, below + line * 2.7f), tr("the chance it is still going, with the roulette"),
					rgba(col::accent_text, chance_p * bars_p));
			ImGui::PopFont();
		}

		// Many paths, played to the end: with the roulette, most stop sooner, those
		// that go on carry their light over their chance; on average, the same.
		if (average_p > 0.0f) {
			m_BounceWait -= m_Dt;
			while (m_BounceWait <= 0.0f) {
				m_BounceWait += 0.03f;
				// One path: each bounce adds 0.25 of the light it carries.
				std::uniform_real_distribution<float> u(0.0f, 1.0f);
				float carried = 1.0f, without = 0.0f, with = 0.0f, carried_w = 1.0f;
				int length = kRouletteMost;
				bool alive = true;
				for (int k = 0; k < kRouletteMost; ++k) {
					without += 0.25f * carried;
					if (alive) {
						with += 0.25f * carried_w;
						if (k + 1 >= kRouletteFrom) {
							const float q = std::min(carried_w * kRouletteAlbedo, 1.0f);
							if (u(m_Rng) >= q) {
								alive = false;
								length = k + 1;
							} else {
								carried_w = carried_w * kRouletteAlbedo / q;
							}
						} else {
							carried_w *= kRouletteAlbedo;
						}
					}
					carried *= kRouletteAlbedo;
				}
				m_Gathered.x += with;
				m_Gathered.y += without;
				m_Gathered.z += static_cast<float>(length);
				++m_Gathers;
				m_Bounces.push_back(with);
				if (m_Bounces.size() > 60) m_Bounces.erase(m_Bounces.begin());
			}
			// What each path brought back, and their averages, with and without. A path
			// that goes all the way brings back 2.63.
			const float shown = average_p * bars_p;
			constexpr float gx = 4.6f, g0 = -2.3f, g1 = 2.25f, top = 2.75f;
			const auto gy = [&](float v) { return g0 + (g1 - g0) * std::clamp(v / top, 0.0f, 1.0f); };
			c.dl->AddLine(c.screen({ gx, g0 }), c.screen({ gx, g1 }), rgba(col::text_faint, shown), 1.0f * s);
			small_words(c, add(c.screen({ gx, g0 }), ImVec2(0.0f, 4.0f * s)), "0", rgba(col::text_faint, shown), true);
			for (size_t k = 0; k < m_Bounces.size(); ++k) {
				const float age = static_cast<float>(k + 1) / static_cast<float>(m_Bounces.size());
				c.dl->AddCircleFilled(c.screen({ gx + (hash01(static_cast<uint32_t>(k), 9u) - 0.5f) * 0.9f, gy(m_Bounces[k]) }), 3.0f * s,
					rgba(col::accent_text, (0.15f + 0.6f * age) * shown), 10);
			}
			if (m_Gathers > 0) {
				const float with = m_Gathered.x / static_cast<float>(m_Gathers), without = m_Gathered.y / static_cast<float>(m_Gathers);
				const float bounces = m_Gathered.z / static_cast<float>(m_Gathers);
				c.dl->AddLine(c.screen({ gx - 0.8f, gy(without) }), c.screen({ gx + 0.8f, gy(without) }), rgba(col::text, shown), 2.0f * s);
				const ImVec2 m0 = c.screen({ gx + 0.85f, gy(with) });
				c.dl->AddTriangleFilled(m0, ImVec2(m0.x + 9.0f * s, m0.y - 6.0f * s), ImVec2(m0.x + 9.0f * s, m0.y + 6.0f * s), rgba(col::accent_text, shown));
				// In words, over the last bars, where there is room.
				const ImVec2 at = c.screen({ gx - 1.1f, g1 - 0.35f });
				const float line = ui::kFontSizeSmall * s * 1.35f;
				small_words_to(c, at, fmt(tr("without the roulette: %s"), num(rounded(without)).c_str()), rgba(col::text, shown));
				small_words_to(c, ImVec2(at.x, at.y + line), fmt(tr("with it, the average of %d: %s"), m_Gathers, num(rounded(with)).c_str()),
					rgba(col::accent_text, shown));
				small_words_to(c, ImVec2(at.x, at.y + line * 2.0f), fmt(tr("bounces per path: %s of 12"), num(rounded(bounces, 0.1f)).c_str()),
					rgba(col::text_dim, shown));
			}
		}

		// The bet: go on with a chance q, carrying the light times w; stop otherwise. As
		// an area: chances across, light up. Fair when, spread over every path, it is as
		// tall as the light there was: q w = 1.
		if (weight_p > 0.0f) {
			const float q = fair ? m_Target[0] : 0.5f;
			const float pays = q * m_Weight;
			const bool even = std::abs(pays - 1.0f) < 0.01f;
			constexpr float x0 = -3.8f, x1 = 3.0f, base = -1.75f, unit = 0.8f; // L, the light there was, is this tall
			const float xq = mix(x0, x1, q);
			c.dl->AddRectFilled(c.screen({ x0, base + unit * m_Weight }), c.screen({ xq, base }), rgba(col::accent, 0.4f * weight_p));
			c.dl->AddRect(c.screen({ x0, base + unit * m_Weight }), c.screen({ xq, base }), rgba(col::accent_text, 0.9f * weight_p), 0.0f, 0, 1.5f * s);
			segment(c, { x0, base }, { x1, base }, rgba(col::text_faint, weight_p), 1.0f);
			dashed(c, { x0, base + unit }, { x1, base + unit }, rgba(col::text_dim, weight_p), 1.5f);
			segment(c, { x0, base + unit * pays }, { x1, base + unit * pays }, rgba(even ? col::success : kLight, weight_p), 2.5f);
			label(c, add(c.screen({ x0, base + unit }), ImVec2(-20.0f * s, fs * 0.35f)), "L", fs, rgba(col::text_dim, weight_p), weight_p);
			label(c, add(c.screen({ x0, base + unit * m_Weight }), ImVec2(fs * 0.25f, -9.0f * s)), "w \\, L = " + num(m_Weight) + "\\, L", fs,
				rgba(col::accent_text, weight_p), weight_p);
			label(c, add(c.screen({ x1, base + unit * pays }), ImVec2(12.0f * s, fs * 0.35f)),
				tex_words("on average:") + "\\; q \\cdot w \\, L = " + num(rounded(pays)) + "\\, L", fs, rgba(even ? col::success : kLight, weight_p), weight_p);
			// Who goes on, and who stops, under the axis.
			const float under = c.screen({ 0.0f, base }).y + fs * 1.25f;
			label(c, ImVec2(c.screen({ x0, 0.0f }).x + fs * 0.25f, under), tex_words("goes on:") + "\\; q = " + num(q), fs, rgba(col::accent_text, weight_p), weight_p);
			const std::string stops = tex_words("stops:") + "\\; 1 - q = " + num(rounded(1.0f - q));
			label(c, ImVec2(c.screen({ x1, 0.0f }).x - ui::formula_box(stops.c_str(), fs).width, under), stops, fs, rgba(col::text_dim, weight_p), weight_p);
			if (fair) {
				m_Exercise.solved = m_Touched && even;
				m_FlashAt = { 0.5f * (x0 + x1), base + unit * pays };
			}
		}
	}

} // namespace editor
