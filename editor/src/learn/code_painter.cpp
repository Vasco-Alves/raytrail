#include "editor/learn/code_painter.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>

namespace editor::lessons {

	namespace {

		using Clock = std::chrono::steady_clock;

		constexpr int kRough = 9, kFine = 3; // the blocks: the middle of one is the middle of its middle one
		constexpr int kShare = 32;           // the pixels a thread takes at a time

		constexpr std::uint32_t rgba(std::uint32_t r, std::uint32_t g, std::uint32_t b) { return r | g << 8 | b << 16 | 0xFF000000u; }
		std::uint32_t level(float v) { return static_cast<std::uint32_t>(v * 255.0f + 0.5f); }

		// How many blocks of `size` it takes to cover `length` pixels.
		int blocks(int length, int size) { return (length + size - 1) / size; }
		// The middle of the block a pixel is in, in one direction (or the last one there is of it).
		int middle(int at, int size, int length) { return std::min(at / size * size + size / 2, length - 1); }

	} // namespace

	struct CodePainter::Job {
		CodeExercise exercise;
		std::string code;
		int columns = 0, rows = 0;
		int rough = 0, fine = 0, all = 0; // the places of the last rough one, the last fine one, and the last
		std::vector<std::atomic<std::uint32_t>> pixels; // 0: not painted
		std::atomic<int> next{ 0 };        // the first place nobody has taken yet
		std::atomic<int> done{ 0 };        // how many were gone through
		std::atomic<int> without{ -1 };
		std::atomic<bool> stop{ false };
		std::atomic<float> seconds{ 0.0f };
		Clock::time_point began = Clock::now();

		// The pixel in a place of the order they're painted in.
		std::pair<int, int> pixel(int place) const {
			const auto of = [&](int i, int size) {
				const int across = blocks(columns, size);
				return std::pair(middle(i % across * size, size, columns), middle(i / across * size, size, rows));
			};
			if (place < rough) return of(place, kRough);
			if (place < fine) return of(place - rough, kFine);
			return { (place - fine) % columns, (place - fine) / columns };
		}
	};

	std::pair<double, double> CodePainter::place(int x, int y, int columns, int rows) {
		const double w = columns, h = rows;
		return { ((x + 0.5) * 2.0 - w) / h, (h - (y + 0.5) * 2.0) / h };
	}

	void CodePainter::paint(Job& job) {
		CodeRun run(job.exercise, job.code, &job.stop);
		for (int from; !job.stop && (from = job.next.fetch_add(kShare)) < job.all;) {
			const int to = std::min(from + kShare, job.all);
			for (int i = from; i < to; ++i) {
				const auto [x, y] = job.pixel(i);
				const int number = y * job.columns + x;
				if (job.pixels[number].load(std::memory_order_relaxed) != 0) continue; // the middle of a block
				const auto [u, v] = place(x, y, job.columns, job.rows);
				float rgb[3];
				std::uint32_t colour = (x + y) / 3 % 2 ? rgba(96, 38, 46) : rgba(68, 30, 38); // it has none
				if (run.pixel(u, v, rgb)) {
					colour = rgba(level(rgb[0]), level(rgb[1]), level(rgb[2]));
				} else {
					if (job.stop) return; // it was told to leave it
					if (!run.draws()) { // it never ends there: the one to tell
						job.without = number;
						job.stop = true;
						return;
					}
					int none = -1;
					job.without.compare_exchange_strong(none, number);
				}
				job.pixels[number].store(colour, std::memory_order_relaxed);
			}
			if (job.done.fetch_add(to - from) + to - from == job.all)
				job.seconds = std::max(1e-6f, std::chrono::duration<float>(Clock::now() - job.began).count());
		}
	}

	void CodePainter::work() {
		int begun = 0;
		std::unique_lock lock(m_Mutex);
		for (;;) {
			m_Wake.wait(lock, [&] { return m_Quit || m_Begun != begun; });
			if (m_Quit) return;
			begun = m_Begun;
			const std::shared_ptr<Job> job = m_Job;
			lock.unlock();
			if (job) paint(*job);
			lock.lock();
		}
	}

	CodePainter::~CodePainter() {
		if (m_Job) m_Job->stop = true;
		{
			std::lock_guard lock(m_Mutex);
			m_Quit = true;
		}
		m_Wake.notify_all();
		for (std::thread& t : m_Threads) t.join();
	}

	void CodePainter::start(const CodeExercise& exercise, const std::string& code, int columns, int rows) {
		if (m_Job) m_Job->stop = true;
		const size_t size = static_cast<size_t>(columns) * static_cast<size_t>(rows);
		if (columns != m_Columns || rows != m_Rows) {
			std::vector<std::uint32_t> resized(size, 0);
			for (size_t i = 0; i < size && !m_Picture.empty(); ++i) {
				const int x = static_cast<int>(i) % columns * m_Columns / columns, y = static_cast<int>(i) / columns * m_Rows / rows;
				resized[i] = m_Picture[static_cast<size_t>(y) * static_cast<size_t>(m_Columns) + static_cast<size_t>(x)];
			}
			m_Picture = std::move(resized);
			m_Columns = columns;
			m_Rows = rows;
		}
		m_Before = m_Picture;
		m_Seen = -1;

		auto job = std::make_shared<Job>();
		job->exercise = exercise;
		job->code = code;
		job->columns = columns;
		job->rows = rows;
		job->rough = blocks(columns, kRough) * blocks(rows, kRough);
		job->fine = job->rough + blocks(columns, kFine) * blocks(rows, kFine);
		job->all = job->fine + static_cast<int>(size);
		job->pixels = std::vector<std::atomic<std::uint32_t>>(size);
		{
			std::lock_guard lock(m_Mutex);
			m_Job = std::move(job);
			++m_Begun;
		}
		m_Wake.notify_all();
		if (!m_Threads.empty()) return;
		const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 8);
		for (int i = 0; i < threads; ++i) m_Threads.emplace_back([this] { work(); });
	}

	void CodePainter::clear() {
		if (m_Job) m_Job->stop = true;
		{
			std::lock_guard lock(m_Mutex);
			m_Job.reset();
		}
		m_Picture.clear();
		m_Before.clear();
		m_Columns = m_Rows = 0;
	}

	bool CodePainter::update() {
		if (!m_Job) return false;
		const Job& job = *m_Job;
		const int done = job.done;
		if (done == m_Seen) return false;
		m_Seen = done;
		const auto at = [&](int x, int y) { return static_cast<size_t>(y) * static_cast<size_t>(job.columns) + static_cast<size_t>(x); };
		for (int y = 0; y < job.rows; ++y)
			for (int x = 0; x < job.columns; ++x) {
				const size_t i = at(x, y);
				std::uint32_t colour = job.pixels[i].load(std::memory_order_relaxed);
				for (const int size : { kFine, kRough }) {
					if (colour != 0) break;
					const size_t m = at(middle(x, size, job.columns), middle(y, size, job.rows));
					colour = job.pixels[m].load(std::memory_order_relaxed);
					if (colour == m_Before[m]) colour = m_Before[i]; // as it was, with its detail
				}
				m_Picture[i] = colour != 0 ? colour : m_Before[i];
			}
		return true;
	}

	bool CodePainter::painting() const { return m_Job && !m_Job->stop && m_Job->seconds == 0.0f; }
	float CodePainter::seconds() const { return m_Job ? m_Job->seconds.load() : 0.0f; }
	int CodePainter::without() const { return m_Job ? m_Job->without.load() : -1; }

} // namespace editor::lessons
