#include "eos/core/jobs.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <latch>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace eos::jobs {
namespace {

// Nested calls from a worker run inline. Without this, a worker blocked in a
// nested parallelFor can starve the queue and deadlock.
thread_local bool tIsWorker = false;

} // namespace

uint32_t defaultThreadCount() noexcept {
#if defined(__EMSCRIPTEN__)
	// Threads require COOP/COEP and a SharedArrayBuffer. The default is the
	// single-thread fallback; the threaded web path is a later opt-in.
	return 0;
#else
	const uint32_t hardware = std::thread::hardware_concurrency();
	return hardware > 2 ? hardware - 1 : 1;
#endif
}

struct System::Impl {
	explicit Impl(uint32_t threadCount) {
		if (threadCount == 0)
			return;
		workers.reserve(threadCount);
		for (uint32_t i = 0; i < threadCount; ++i)
			workers.emplace_back([this] { workerLoop(); });
	}

	~Impl() {
		{
			std::lock_guard lock(mutex);
			stop = true;
		}
		cv.notify_all();
		workers.clear();
	}

	void workerLoop() {
		tIsWorker = true;
		for (;;) {
			std::function<void()> task;
			{
				std::unique_lock lock(mutex);
				cv.wait(lock, [this] { return stop || !queue.empty(); });
				if (queue.empty()) {
					if (stop) {
						tIsWorker = false;
						return;
					}
					continue;
				}
				task = std::move(queue.front());
				queue.pop_front();
			}
			task();
		}
	}

	void enqueue(std::function<void()> task) {
		{
			std::lock_guard lock(mutex);
			queue.push_back(std::move(task));
		}
		cv.notify_one();
	}

	std::vector<std::jthread> workers;
	std::deque<std::function<void()>> queue;
	std::mutex mutex;
	std::condition_variable cv;
	bool stop = false;
};

System::System(uint32_t threadCount)
	: impl_(std::make_unique<Impl>(threadCount)) {}

System::~System() = default;

uint32_t System::threadCount() const noexcept { return static_cast<uint32_t>(impl_->workers.size()); }

void System::parallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& fn) {
	if (count == 0 || !fn)
		return;
	if (impl_->workers.empty() || tIsWorker || grain == 0 || count <= grain) {
		fn(0, count);
		return;
	}

	const size_t maxChunks = std::max<size_t>(1, static_cast<size_t>(impl_->workers.size()) * 4);
	const size_t requestedChunks = std::min((count + grain - 1) / grain, maxChunks);
	const size_t chunkSize = (count + requestedChunks - 1) / requestedChunks;
	const size_t chunks = (count + chunkSize - 1) / chunkSize;

	// Each call owns its latch; the caller also executes a chunk instead of
	// only waiting. This keeps concurrent parallelFor calls independent.
	std::latch remaining{static_cast<std::ptrdiff_t>(chunks)};
	for (size_t chunk = 1; chunk < chunks; ++chunk) {
		const size_t begin = chunk * chunkSize;
		const size_t end = std::min(count, begin + chunkSize);
		impl_->enqueue([&fn, &remaining, begin, end] {
			fn(begin, end);
			remaining.count_down();
		});
	}

	fn(0, std::min(count, chunkSize));
	remaining.count_down();
	remaining.wait();
}

} // namespace eos::jobs
