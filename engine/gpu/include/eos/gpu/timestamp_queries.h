#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"

namespace eos::gpu {

struct PassTiming {
	std::string name;
	double milliseconds = 0.0;
};

struct FrameTiming {
	uint64_t frame = 0;
	std::vector<PassTiming> passes;
	// Greatest common divisor of observed raw timestamp deltas, in nanoseconds.
	// 0 means the frame had no usable timestamp delta.
	uint64_t timestampResolutionNs = 0;
};

// Pure state machine for a frame-late timestamp readback ring. The WebGPU
// resource layer uses it to pace three mapped readback buffers; tests drive it
// directly with a fake query source.
class TimestampRing {
public:
	static constexpr uint32_t kSlotCount = 3;
	static constexpr uint32_t kDefaultMaxPasses = 64;
	static constexpr uint32_t kMaxCompletedFrames = 256;
	static constexpr uint32_t kInvalidSlot = UINT32_MAX;

	void configure(uint32_t maxPasses, bool enabled) noexcept;
	void setEnabled(bool enabled) noexcept { enabled_ = enabled; }
	[[nodiscard]] bool enabled() const noexcept { return enabled_; }
	[[nodiscard]] uint64_t droppedFrames() const noexcept { return droppedFrames_; }
	[[nodiscard]] uint32_t maxPasses() const noexcept { return maxPasses_; }

	// Reserves a free slot for `frame`. Returns false when disabled or all
	// slots are still in flight.
	[[nodiscard]] bool beginFrame(uint64_t frame) noexcept;
	// Allocates the next pass's (begin, end) query pair in the active frame and
	// returns the begin query index, or UINT32_MAX when timestamps are
	// unavailable or the pass cap is reached.
	[[nodiscard]] uint32_t beginPass(std::string_view name);
	// Removes the most recently allocated pass when its pass did not consume
	// timestamps (for example a pass that returned before BeginRenderPass).
	void dropLastPass() noexcept;
	// Finishes the active frame and returns its slot index, or kInvalidSlot if
	// no frame is active or it recorded no passes.
	[[nodiscard]] uint32_t finishFrame() noexcept;
	// Called by the fake source or the map callback when a slot's values are
	// available. Values are in nanoseconds, two entries per pass.
	void completeFrame(uint32_t slot, uint64_t frame, std::span<const uint64_t> timestamps);
	// Releases a slot whose map failed without publishing a result.
	void abortFrame(uint32_t slot, uint64_t frame) noexcept;

	[[nodiscard]] uint32_t activeSlot() const noexcept { return activeSlot_; }
	[[nodiscard]] bool slotInUse(uint32_t slot) const noexcept;
	// Drains completed frames in ascending frame order.
	[[nodiscard]] std::vector<FrameTiming> takeResults();

	void reset() noexcept;

private:
	struct Slot {
		uint64_t frame = 0;
		bool inUse = false;
		uint32_t passCount = 0;
		std::vector<std::string> passNames;
	};

	bool enabled_ = false;
	uint32_t maxPasses_ = kDefaultMaxPasses;
	std::vector<Slot> slots_;
	uint32_t activeSlot_ = kInvalidSlot;
	uint64_t activeFrame_ = 0;
	uint32_t activePasses_ = 0;
	uint64_t droppedFrames_ = 0;
	std::vector<std::string> activeNames_;
	std::vector<FrameTiming> completed_;
};

// WebGPU timestamp queries with a three-frame readback ring. Timestamps are
// recorded through render-pass descriptors supplied to frame-graph passes.
class TimestampQueries {
public:
	static constexpr uint32_t kDefaultMaxPasses = TimestampRing::kDefaultMaxPasses;

	TimestampQueries();
	~TimestampQueries();
	TimestampQueries(const TimestampQueries&) = delete;
	TimestampQueries& operator=(const TimestampQueries&) = delete;
	TimestampQueries(TimestampQueries&&) = delete;
	TimestampQueries& operator=(TimestampQueries&&) = delete;

	[[nodiscard]] Result<void> initialize(wgpu::Device device, bool supported, uint32_t maxPasses = kDefaultMaxPasses);
	void setEnabled(bool enabled) noexcept;
	[[nodiscard]] bool enabled() const noexcept;
	[[nodiscard]] bool supported() const noexcept;

	// Starts timestamp collection for this frame. Returns true when this frame
	// records timestamps. A false result is a normal no-op (disabled, no free
	// ring slot, or unsupported).
	[[nodiscard]] bool beginFrame(uint64_t frame) noexcept;
	// Starts timing one frame-graph pass. Returns the begin query index or
	// UINT32_MAX when this frame is not being timed or the pass cap is hit.
	[[nodiscard]] uint32_t beginPass(std::string_view name);
	void dropLastPass() noexcept;
	[[nodiscard]] const wgpu::QuerySet& querySet() const noexcept;
	[[nodiscard]] uint64_t droppedFrames() const noexcept;

	// Records ResolveQuerySet and the copy into the active slot's readback
	// buffer. Call after all pass callbacks and before encoder.Finish().
	void recordResolve(wgpu::CommandEncoder& encoder);
	// Issues MapAsync for the frame just submitted.
	void afterSubmit(const wgpu::Queue& queue);
	[[nodiscard]] std::vector<FrameTiming> takeResults();

	void release() noexcept;

private:
	struct Impl;
	std::shared_ptr<Impl> impl_;
};

} // namespace eos::gpu
