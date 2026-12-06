#include "eos/core/jobs.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace eos::jobs {

uint32_t defaultThreadCount() noexcept {
#if defined(__EMSCRIPTEN__)
	// Threads require COOP/COEP and a SharedArrayBuffer. M1 defaults to the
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
		for (;;) {
			std::function<void()> task;
			{
				std::unique_lock lock(mutex);
				cv.wait(lock, [this] { return stop || !queue.empty(); });
				if (queue.empty()) {
					if (stop)
						return;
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

	void taskFinished() {
		{
			std::lock_guard lock(mutex);
			--pending;
			if (pending != 0)
				return;
		}
		done.notify_all();
	}

	std::vector<std::jthread> workers;
	std::deque<std::function<void()>> queue;
	std::mutex mutex;
	std::condition_variable cv;
	std::condition_variable done;
	size_t pending = 0;
	bool stop = false;
};

System::System(uint32_t threadCount)
	: impl_(std::make_unique<Impl>(threadCount)) {}

System::~System() = default;

uint32_t System::threadCount() const noexcept { return static_cast<uint32_t>(impl_->workers.size()); }

void System::parallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& fn) {
	if (count == 0 || !fn)
		return;
	if (impl_->workers.empty() || grain == 0 || count <= grain) {
		fn(0, count);
		return;
	}

	const size_t maxChunks = std::max<size_t>(1, static_cast<size_t>(impl_->workers.size()) * 4);
	const size_t requestedChunks = std::min((count + grain - 1) / grain, maxChunks);
	const size_t chunkSize = (count + requestedChunks - 1) / requestedChunks;
	const size_t chunks = (count + chunkSize - 1) / chunkSize;

	{
		std::lock_guard lock(impl_->mutex);
		impl_->pending = chunks;
	}
	for (size_t chunk = 0; chunk < chunks; ++chunk) {
		const size_t begin = chunk * chunkSize;
		const size_t end = std::min(count, begin + chunkSize);
		impl_->enqueue([this, begin, end, &fn] {
			fn(begin, end);
			impl_->taskFinished();
		});
	}

	std::unique_lock lock(impl_->mutex);
	impl_->done.wait(lock, [this] { return impl_->pending == 0; });
}

} // namespace eos::jobs
