#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace eos::jobs {

// Number of worker threads to use by default. Zero means "run inline"; that is
// the web fallback when COOP/COEP (and therefore SharedArrayBuffer) is absent.
[[nodiscard]] uint32_t defaultThreadCount() noexcept;

class System {
public:
	explicit System(uint32_t threadCount = defaultThreadCount());
	~System();

	System(const System&) = delete;
	System& operator=(const System&) = delete;
	System(System&&) = delete;
	System& operator=(System&&) = delete;

	[[nodiscard]] uint32_t threadCount() const noexcept;

	// Splits [0, count) into ranges of at least grain elements and invokes fn on
	// each range. The caller blocks until every range has completed.
	void parallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& fn);
	void parallelFor(size_t count, const std::function<void(size_t, size_t)>& fn) { parallelFor(count, 1, fn); }

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace eos::jobs
