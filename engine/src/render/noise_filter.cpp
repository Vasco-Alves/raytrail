#include "raytrail/render/noise_filter.hpp"

#include "raytrail/render/raytracing_math.hpp"

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <execution>
#include <initializer_list>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <utility>

namespace raytrail::render {

	// ====================================================================
	// ON THE CPU
	// ====================================================================
	// noise_filter.comp does the same, step by step, and tells what each one is for.

	namespace {

		// How far apart two pixels can be and still be averaged: at one of these, one counts
		// for the other a third of what it would.
		constexpr float kNormals = 0.18f;  // between two unit vectors: ten degrees
		constexpr float kDistance = 0.02f; // as a part of itself, once its slope is taken off
		constexpr float kAlbedo = 0.2f;
		constexpr float kLight = 2.0f;     // in standard errors
		// No albedo under this: dividing by next to nothing would make noise of rounding.
		constexpr float kDarkest = 0.03f;
		constexpr float kFirefly = 4.0f;   // times as bright as the brightest pixel around
		constexpr float kNone = 1e-4f;     // a pixel with less of a surface than this has none
		constexpr float kMixed = 0.5f;     // a contour: how much what a pixel's samples see differs

		// The albedo and the light seen straight go back into the image as its own samples have
		// them once they are twice as many as the guides'. Until then these know them better,
		// as each goes both ways at a glass (measured: with as many, a fifth less error there).
		bool own_know_better(int samples, int guides) { return samples >= 2 * guides; }

		struct Surface {
			Vector3 normal{};
			float nearness = 0.0f; // one over the distance
			Vector3 albedo{};
			float noise = 0.0f;    // twice the variance of the three, in the tolerances above
			float across = 0.0f, down = 0.0f; // how much the nearness changes to the next pixel
			float covers = 0.0f;   // how much of the pixel is a surface
		};

		float squared(const Vector3& v) { return Vector3DotProduct(v, v); }
		Vector3 color(const Vector4& v) { return { v.x, v.y, v.z }; }
		Vector3 at_least(const Vector3& v, float low) { return { std::max(v.x, low), std::max(v.y, low), std::max(v.z, low) }; }
		float luminance(const Vector3& c) { return raytrail::raytracing::luminance(c); }

		// Runs f(x, y, index) for every pixel, the rows in parallel.
		template <typename Function>
		void each_pixel(int width, int height, const Function& f) {
			std::vector<int> rows(static_cast<size_t>(height));
			std::iota(rows.begin(), rows.end(), 0);
			std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int y) {
				for (int x = 0; x < width; ++x) f(x, y, static_cast<size_t>(y) * width + x);
			});
		}

	} // namespace

	std::vector<Vector3> filter_noise(const NoisyImage& in, const NoiseFilterOptions& options, std::vector<float>* looks) {
		const int w = in.width, h = in.height;
		const size_t count = static_cast<size_t>(std::max(w, 0)) * static_cast<size_t>(std::max(h, 0));
		const float n = static_cast<float>(std::max(in.samples, 1)), gn = static_cast<float>(std::max(in.guide_samples, 1));
		const float by_normals = options.normals ? 1.0f / (kNormals * kNormals) : 0.0f;
		const float by_distance = options.distance ? 1.0f / (kDistance * kDistance) : 0.0f;
		const float by_albedo = options.albedo ? 1.0f / (kAlbedo * kAlbedo) : 0.0f;

		// Calls f(dx, dy, index) for the pixels around one, up to `reach` away and `stride` apart.
		const auto around = [w, h](int x, int y, int reach, int stride, const auto& f) {
			for (int dy = -reach * stride; dy <= reach * stride; dy += stride) {
				if (y + dy < 0 || y + dy >= h) continue;
				for (int dx = -reach * stride; dx <= reach * stride; dx += stride)
					if (x + dx >= 0 && x + dx < w) f(dx, dy, static_cast<size_t>(y + dy) * w + (x + dx));
			}
		};
		// How different the surfaces of two pixels are, in the tolerances, beyond their noise.
		const auto apart = [&](const Surface& a, const Surface& b, int dx, int dy) {
			const float off = b.nearness - a.nearness - (a.across * dx + a.down * dy), top = std::max(a.nearness, b.nearness);
			return std::max(0.0f, squared(a.normal - b.normal) * by_normals + off * off * by_distance / std::max(top * top, 1e-12f)
				+ squared(a.albedo - b.albedo) * by_albedo - a.noise - b.noise);
		};
		// How much what the guides' samples see in a pixel differs, in the same tolerances: the
		// variance of one of them, out of that of their mean.
		const auto mixed = [&](const Surface& s) { return 0.5f * s.noise * std::max(1.0f, gn * s.covers - 1.0f); };

		// --- Take the image apart ---
		std::vector<Surface> surfaces(count);
		std::vector<Vector3> light(count), next(count), blurred(count);
		std::vector<float> variance(count), next_variance(count), blurred_variance(count); // below 0: not known
		std::vector<float> share(count), next_share(count);
		each_pixel(w, h, [&](int x, int y, size_t i) {
			Surface& s = surfaces[i];
			s.covers = in.faces[i].w / gn;
			if (s.covers > kNone) {
				const float k = 1.0f / in.faces[i].w;
				s.normal = color(in.faces[i]) * k;
				s.albedo = color(in.ground[i]) * k;
				s.nearness = in.ground[i].w * k;
				const float looks = std::max(1.0f, gn * s.covers - 1.0f), lum = luminance(s.albedo);
				const float normals = std::max(0.0f, 1.0f - squared(s.normal));
				const float distances = std::max(0.0f, in.seen[i].w * k - s.nearness * s.nearness);
				const float albedos = std::max(0.0f, in.ground_squares[i] * k - lum * lum);
				s.noise = 2.0f * (normals * by_normals + distances * by_distance / std::max(s.nearness * s.nearness, 1e-12f) + albedos * by_albedo) / looks;
				// The slope, toward the neighbour whose distance is closer to its own: the
				// other may be past an edge.
				const auto nearness = [&](int px, int py) {
					const size_t j = static_cast<size_t>(py) * w + px;
					return px < 0 || py < 0 || px >= w || py >= h || in.faces[j].w / gn <= kNone ? -1.0f : in.ground[j].w / in.faces[j].w;
				};
				const auto slope = [&](float before, float after) {
					const float a = before >= 0.0f ? s.nearness - before : 1e9f, b = after >= 0.0f ? after - s.nearness : 1e9f;
					const float least = std::abs(a) < std::abs(b) ? a : b;
					return least == 1e9f ? 0.0f : least;
				};
				s.across = slope(nearness(x - 1, y), nearness(x + 1, y));
				s.down = slope(nearness(x, y - 1), nearness(x, y + 1));
			}
			variance[i] = -1.0f;
			const float ended = in.own_albedo[i].w; // how many of its samples ended on a surface
			if (ended / n <= kNone) return;
			const Vector3 rest = at_least(color(in.light[i]) - color(in.own_seen[i]), 0.0f) / ended;
			const Vector3 albedo = at_least(color(in.own_albedo[i]) / ended, kDarkest);
			const float lum = luminance(rest), dark = luminance(albedo);
			if (!std::isfinite(lum)) return;
			light[i] = rest / albedo;
			share[i] = ended / n;
			if (ended > 1.5f)
				variance[i] = std::max(0.0f, std::max(0.0f, in.light[i].w - in.own_seen[i].w) / ended - lum * lum) / (ended - 1.0f) / (dark * dark);
		});

		// --- Fireflies ---
		each_pixel(w, h, [&](int x, int y, size_t i) {
			float top = 0.0f;
			around(x, y, 1, 1, [&](int, int, size_t j) { if (j != i) top = std::max(top, luminance(light[j])); });
			const float lum = luminance(light[i]);
			const float k = top > 0.0f && lum > kFirefly * top ? kFirefly * top / lum : 1.0f;
			next[i] = light[i] * k;
			next_variance[i] = variance[i] < 0.0f ? variance[i] : variance[i] * k * k;
		});
		light.swap(next);
		variance.swap(next_variance);

		// --- How noisy each pixel is ---
		each_pixel(w, h, [&](int x, int y, size_t i) {
			const Surface& s = surfaces[i];
			float v = variance[i];
			if (v < 0.0f && s.covers > kNone) {
				float known = 0.0f, weights = 0.0f, all = 0.0f, sum = 0.0f, squares = 0.0f, own = 0.0f;
				around(x, y, 3, 1, [&](int dx, int dy, size_t j) {
					if (share[j] <= 0.0f) return;
					const float k = std::exp(-apart(s, surfaces[j], dx, dy)), lum = luminance(light[j]);
					all += k;
					sum += k * lum;
					squares += k * lum * lum;
					own += k * k;
					if (variance[j] < 0.0f) return;
					known += k * variance[j];
					weights += k;
				});
				if (weights > 0.0f) v = known / weights;
				else if (all * all > own * 1.0001f) v = std::max(0.0f, squares / all - (sum / all) * (sum / all)) / (1.0f - own / (all * all));
			}
			if (s.covers > kNone && mixed(s) >= kMixed) {
				float known = 0.0f, weights = 0.0f;
				around(x, y, 1, 1, [&](int, int, size_t j) {
					if (share[j] <= 0.0f || variance[j] < 0.0f) return;
					known += share[j] * variance[j];
					weights += share[j];
				});
				if (weights > 0.0f) v = std::max(v, known / weights);
			}
			next_variance[i] = std::max(v, 0.0f);
		});
		variance.swap(next_variance);

		// --- The passes ---
		constexpr float kKernel[] = { 3.0f / 8.0f, 1.0f / 4.0f, 1.0f / 16.0f };
		constexpr float kLeft[] = { 1.0f, 2.85f, 3.18f, 3.3f }; // see noise_filter.comp
		const int passes = std::clamp(options.passes, 0, static_cast<int>(std::size(kLeft)));
		if (looks) looks->assign(static_cast<size_t>(passes) * count * 25, 0.0f);
		for (int pass = 0; pass < passes; ++pass) {
			each_pixel(w, h, [&](int x, int y, size_t i) {
				const Surface& s = surfaces[i];
				Vector3 sum{};
				float v = 0.0f, weights = 0.0f;
				if (s.covers > kNone) around(x, y, 1, 1, [&](int dx, int dy, size_t j) {
					if (share[j] <= 0.0f) return;
					const float k = share[j] * std::exp(-apart(s, surfaces[j], dx, dy));
					sum += light[j] * k;
					v += (pass == 0 ? k * k : k) * variance[j];
					weights += k;
				});
				blurred[i] = weights > 0.0f ? sum / weights : Vector3{};
				blurred_variance[i] = weights > 0.0f ? (pass == 0 ? v / (weights * weights) : v / weights) : -1.0f;
			});
			const int stride = 1 << pass;
			each_pixel(w, h, [&](int x, int y, size_t i) {
				const Surface& s = surfaces[i];
				next[i] = light[i];
				next_variance[i] = variance[i];
				next_share[i] = share[i];
				float counts[25]{};
				Vector3 sum{};
				float v = 0.0f, weights = 0.0f, squares = 0.0f, whole = 0.0f;
				if (s.covers > kNone) around(x, y, 2, stride, [&](int dx, int dy, size_t j) {
					if (share[j] <= 0.0f) return;
					float e = apart(s, surfaces[j], dx, dy);
					if (e > 12.0f) return;
					const float a = blurred_variance[i], b = blurred_variance[j];
					if (options.light && a >= 0.0f && b >= 0.0f)
						e += std::max(0.0f, squared(blurred[i] - blurred[j]) / 3.0f - (a + std::min(a, b))) / (kLight * kLight * (a + b) + 1e-10f);
					const float k0 = kKernel[std::abs(dx) / stride] * kKernel[std::abs(dy) / stride] * std::exp(-e), k = k0 * share[j];
					sum += light[j] * k;
					v += k * k * variance[j];
					squares += k * k;
					weights += k;
					whole += k0;
					counts[(dy / stride + 2) * 5 + dx / stride + 2] = k;
				});
				const bool alone = weights <= 1e-12f;
				if (alone) counts[12] = weights = 1.0f;
				if (looks) std::transform(counts, counts + 25, looks->begin() + (static_cast<size_t>(pass) * count + i) * 25, [weights](float k) { return k / weights; });
				if (alone) return;
				next[i] = sum / weights;
				next_variance[i] = v / (weights * weights) * (1.0f + (kLeft[pass] - 1.0f) * (weights * weights / squares - 1.0f) / 12.4f);
				next_share[i] = weights / whole;
			});
			light.swap(next);
			variance.swap(next_variance);
			share.swap(next_share);
		}

		// --- Contours ---
		each_pixel(w, h, [&](int x, int y, size_t i) {
			next[i] = light[i];
			const Surface& s = surfaces[i];
			const float mine = mixed(s);
			if (s.covers <= kNone || share[i] <= 0.0f || mine < kMixed) return;
			float best = 1e9f, much = 0.0f;
			size_t from = i, to = i;
			constexpr int kWays[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
			for (const auto& way : kWays) {
				const int dx = way[0], dy = way[1];
				if (x - dx < 0 || x + dx >= w || y - std::abs(dy) < 0 || y + std::abs(dy) >= h) continue;
				const size_t i_a = static_cast<size_t>(y + dy) * w + (x + dx), i_b = static_cast<size_t>(y - dy) * w + (x - dx);
				const Surface &a = surfaces[i_a], &b = surfaces[i_b];
				if (a.covers <= kNone || b.covers <= kNone || share[i_a] <= 0.0f || share[i_b] <= 0.0f
					|| std::max(mixed(a), mixed(b)) > 0.5f * mine) continue;
				const float near_a = a.nearness - (a.across * dx + a.down * dy), near_b = b.nearness + (b.across * dx + b.down * dy);
				const float top = std::max({ s.nearness, near_a, near_b }), by_near = by_distance / std::max(top * top, 1e-12f);
				const Vector3 normals = a.normal - b.normal, albedos = a.albedo - b.albedo, normal = s.normal - b.normal, albedo = s.albedo - b.albedo;
				const float nears = near_a - near_b, near_s = s.nearness - near_b;
				const float length = squared(normals) * by_normals + nears * nears * by_near + squared(albedos) * by_albedo;
				if (length < 1e-6f) continue;
				const float t = std::clamp((Vector3DotProduct(normal, normals) * by_normals + near_s * nears * by_near
					+ Vector3DotProduct(albedo, albedos) * by_albedo) / length, 0.0f, 1.0f);
				const float off = near_s - nears * t;
				const float rest = squared(normal - normals * t) * by_normals + off * off * by_near + squared(albedo - albedos * t) * by_albedo;
				if (rest < best) {
					best = rest;
					much = t;
					from = i_a;
					to = i_b;
				}
			}
			if (best > 0.5f * mine) return;
			const Vector3 of_a = at_least(surfaces[from].albedo, kDarkest) * much, of_b = at_least(surfaces[to].albedo, kDarkest) * (1.0f - much);
			const Vector3 all = of_a + of_b, made = (light[from] * of_a + light[to] * of_b) / all;
			const Vector3 toss = (light[from] * of_a * (1.0f - much) - light[to] * of_b * much) / all;
			const float v = variance[i] + squared(toss) / 3.0f / std::max(much * (1.0f - much), 1e-3f) / (n * std::sqrt(n));
			const float e = std::max(0.0f, squared(made - light[i]) / 3.0f - v) / (kLight * kLight * v + 1e-10f);
			next[i] = Vector3Lerp(light[i], made, std::exp(-e));
		});
		light.swap(next);

		// --- The albedo and the light set aside, back ---
		const bool own = own_know_better(in.samples, in.guide_samples);
		const std::vector<Vector4>&albedo = own ? in.own_albedo : in.albedo, &seen = own ? in.own_seen : in.seen;
		const float of = own ? n : gn;
		each_pixel(w, h, [&](int, int, size_t i) {
			const float ended = albedo[i].w;
			next[i] = share[i] <= 0.0f || ended / of <= kNone ? color(in.light[i]) / n
				: light[i] * at_least(color(albedo[i]) / ended, kDarkest) * (ended / of) + color(seen[i]) / of;
		});
		return next;
	}

	// ====================================================================
	// ON THE GPU
	// ====================================================================

	namespace {

		constexpr int kFloats = RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32;
		constexpr int kFloat = RL_PIXELFORMAT_UNCOMPRESSED_R32;
		constexpr int kHalves = RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16;
		constexpr int kHalf = RL_PIXELFORMAT_UNCOMPRESSED_R16;

		// The textures a step reads, on units 0, 1... and the images it writes. (0: none.)
		void read_from(std::initializer_list<unsigned int> textures) {
			int unit = 0;
			for (unsigned int id : textures) {
				if (id != 0) {
					rlActiveTextureSlot(unit);
					rlEnableTexture(id);
				}
				++unit;
			}
		}
		constexpr int kUnits = 7; // the most any step reads

		void write_to(int unit, unsigned int id, int format) { rlBindImageTexture(id, static_cast<unsigned int>(unit), format, false); }

		void free_texture(unsigned int& id) {
			if (id != 0) rlUnloadTexture(id);
			id = 0;
		}

	} // namespace

	void NoiseFilter::set_source(std::string source) {
		if (source != m_Source) unload();
		m_Source = std::move(source);
		for (ComputeProgram& program : m_Programs)
			if (program.state() == ComputeProgram::State::Failed) program.unload(); // another go
	}

	ComputeProgram::State NoiseFilter::update(bool wait) {
		using State = ComputeProgram::State;
		if (!has_source()) return State::Failed;
		static constexpr const char* kSteps[Steps] = { "TAKE_APART", "FIREFLIES", "HOW_NOISY", "BLUR", "PASS", "CONTOURS", "SHOW" };
		for (int i = 0; i < Steps; ++i) {
			if (m_Programs[i].state() != State::None) continue;
			std::string source = m_Source;
			const size_t eol = source.find('\n');
			source.insert(eol == std::string::npos ? source.size() : eol + 1, std::string("#define ") + kSteps[i] + "\n#line 2\n");
			m_Programs[i].start(std::move(source), std::string("the noise filter (") + kSteps[i] + ")");
		}
		for (ComputeProgram& program : m_Programs)
			if (program.state() == State::Compiling) program.update(wait);
		return state();
	}

	ComputeProgram::State NoiseFilter::state() const {
		using State = ComputeProgram::State;
		State all = State::Ready;
		for (const ComputeProgram& program : m_Programs) {
			if (program.state() == State::Failed) return State::Failed;
			if (program.state() != State::Ready && all != State::None) all = program.state();
		}
		return all;
	}

	void NoiseFilter::prepare(int width, int height) {
		if (width == m_Width && height == m_Height && m_Guides[0] != 0) return;
		release();
		m_Width = width;
		m_Height = height;
		const auto make = [&](int format) { return rlLoadTexture(nullptr, width, height, format, 1); };
		// The sums and the plain average they're taken off need whole floats. What the steps
		// pass on doesn't: with half as many bits the image is the same to a tenth of a level.
		for (int i = 0; i < Guides; ++i) m_Guides[i] = make(i == GroundSquares ? kFloat : kFloats);
		m_Surface = make(kHalves);
		m_SurfaceAlbedo = make(kHalves);
		m_Slope = make(kHalves);
		m_Blurred = make(kHalves);
		for (int i = 0; i < 2; ++i) {
			m_Light[i] = make(kHalves);
			m_Share[i] = make(kHalf);
		}
	}

	void NoiseFilter::release() {
		for (unsigned int& id : m_Guides) free_texture(id);
		for (unsigned int* id : { &m_Surface, &m_SurfaceAlbedo, &m_Slope, &m_Blurred, &m_Light[0], &m_Light[1], &m_Share[0], &m_Share[1] })
			free_texture(*id);
		m_Width = m_Height = 0;
	}

	void NoiseFilter::unload() {
		release();
		for (ComputeProgram& program : m_Programs) program.unload();
	}

	void NoiseFilter::bind_guides() const {
		for (int i = 0; i < Guides; ++i) write_to(i, m_Guides[i], i == GroundSquares ? kFloat : kFloats);
	}

	// Runs the program enabled over some columns, and leaves what it wrote ready to read.
	void NoiseFilter::dispatch(int from, int to) {
		const int columns[2] = { from, to };
		rlSetUniform(0, columns, RL_SHADER_UNIFORM_IVEC2, 1);
		rlComputeShaderDispatch(static_cast<unsigned int>(to - from + 7) / 8, static_cast<unsigned int>(m_Height + 7) / 8, 1);
		image_writes_barrier();
	}

	void NoiseFilter::run(unsigned int accumulation, const Taken& taken, int from, int to) {
		if (state() != ComputeProgram::State::Ready || m_Guides[0] == 0 || to <= from) return;
		const float counts[2] = { static_cast<float>(taken.samples), static_cast<float>(taken.guides) };
		const auto step = [&](Step s) {
			rlEnableShader(m_Programs[s].id());
			if (s == TakeApart || s == HowNoisy || s == Contours) rlSetUniform(1, counts, RL_SHADER_UNIFORM_VEC2, 1); // the others have none
		};
		int light = 0, share = 0;

		step(TakeApart);
		read_from({ accumulation, m_Guides[OwnAlbedo], m_Guides[OwnSeen], m_Guides[Seen], m_Guides[Faces], m_Guides[Ground], m_Guides[GroundSquares] });
		write_to(0, m_Light[light], kHalves);
		write_to(1, m_Surface, kHalves);
		write_to(2, m_SurfaceAlbedo, kHalves);
		write_to(3, m_Slope, kHalves);
		write_to(4, m_Share[share], kHalf);
		dispatch(from, to);

		// From here on, the same surfaces on the same units: 0 the light, 1 to 3 the
		// surfaces, 4 the shares, 5 the light as compared.
		read_from({ 0, m_Surface, m_SurfaceAlbedo, m_Slope, m_Share[share] });
		for (Step s : { Fireflies, HowNoisy }) {
			step(s);
			read_from({ m_Light[light] });
			write_to(0, m_Light[1 - light], kHalves);
			dispatch(from, to);
			light = 1 - light;
		}
		for (int pass = 0; pass < 4; ++pass) {
			step(Blur);
			rlSetUniform(2, &pass, RL_SHADER_UNIFORM_INT, 1);
			read_from({ m_Light[light], 0, 0, 0, m_Share[share] });
			write_to(0, m_Blurred, kHalves);
			dispatch(from, to);

			step(Pass);
			rlSetUniform(2, &pass, RL_SHADER_UNIFORM_INT, 1);
			read_from({ 0, 0, 0, 0, 0, m_Blurred });
			write_to(0, m_Light[1 - light], kHalves);
			write_to(1, m_Share[1 - share], kHalf);
			dispatch(from, to);
			light = 1 - light;
			share = 1 - share;
		}
		step(Contours);
		read_from({ m_Light[light], 0, 0, 0, m_Share[share] });
		write_to(0, m_Light[1 - light], kHalves);
		dispatch(from, to);
		m_LightNow = 1 - light;
		m_ShareNow = share;

		// Nothing of it left on the units: raylib and the rest count on theirs.
		for (int unit = kUnits - 1; unit >= 0; --unit) {
			rlActiveTextureSlot(unit);
			rlDisableTexture();
		}
		rlDisableShader();
	}

	void NoiseFilter::show(unsigned int accumulation, const Taken& taken, float exposure, unsigned int output, int split, bool left, bool right) {
		if (state() != ComputeProgram::State::Ready || m_Guides[0] == 0) return;
		const bool own = own_know_better(taken.own_guides, taken.guides);
		const float of = static_cast<float>(own ? taken.own_guides : taken.guides);
		const int filtered[3] = { split, left ? 1 : 0, right ? 1 : 0 };
		rlEnableShader(m_Programs[Show].id());
		rlSetUniform(1, &taken.samples, RL_SHADER_UNIFORM_INT, 1);
		rlSetUniform(2, &of, RL_SHADER_UNIFORM_FLOAT, 1);
		rlSetUniform(3, &exposure, RL_SHADER_UNIFORM_FLOAT, 1);
		rlSetUniform(4, filtered, RL_SHADER_UNIFORM_IVEC3, 1);
		read_from({ accumulation, m_Light[m_LightNow], m_Share[m_ShareNow], m_Guides[own ? OwnAlbedo : Albedo], m_Guides[own ? OwnSeen : Seen] });
		write_to(0, output, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		dispatch(0, m_Width);
		for (int unit = 4; unit >= 0; --unit) {
			rlActiveTextureSlot(unit);
			rlDisableTexture();
		}
		rlDisableShader();
	}

	NoisyImage NoiseFilter::read(unsigned int accumulation, const Taken& taken) const {
		NoisyImage out;
		if (m_Guides[0] == 0) return out;
		out.width = m_Width;
		out.height = m_Height;
		out.samples = taken.samples;
		out.guide_samples = taken.guides;
		const size_t count = static_cast<size_t>(m_Width) * m_Height;
		const auto get = [&](unsigned int id, int format, auto& values) {
			using Value = typename std::remove_reference_t<decltype(values)>::value_type;
			void* pixels = rlReadTexturePixels(id, m_Width, m_Height, format);
			if (pixels) values.assign(static_cast<const Value*>(pixels), static_cast<const Value*>(pixels) + count);
			else values.assign(count, Value{});
			RL_FREE(pixels);
		};
		get(accumulation, kFloats, out.light);
		std::vector<Vector4>* const guides[] = { &out.own_albedo, &out.own_seen, &out.albedo, &out.seen, &out.faces, &out.ground };
		for (int i = 0; i < GroundSquares; ++i) get(m_Guides[i], kFloats, *guides[i]);
		get(m_Guides[GroundSquares], kFloat, out.ground_squares);
		return out;
	}

} // namespace raytrail::render
