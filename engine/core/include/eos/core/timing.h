#pragma once

#include <chrono>

namespace eos::core {

// Lightweight phase timer. A null destination compiles to no clock reads and no
// writes, so renderer timing can stay disabled at no cost beyond a branch.
class ScopedTimer {
public:
	explicit ScopedTimer(double* milliseconds) noexcept
		: destination_(milliseconds)
		, start_(milliseconds != nullptr ? Clock::now() : Clock::time_point{}) {}

	~ScopedTimer() {
		if (destination_ != nullptr) {
			const auto elapsed = Clock::now() - start_;
			*destination_ = std::chrono::duration<double, std::milli>(elapsed).count();
		}
	}

	ScopedTimer(const ScopedTimer&) = delete;
	ScopedTimer& operator=(const ScopedTimer&) = delete;

private:
	using Clock = std::chrono::steady_clock;
	double* destination_ = nullptr;
	Clock::time_point start_{};
};

} // namespace eos::core
