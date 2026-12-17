#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/stats.h"

namespace eos::gpu {

// Upload path: queue.writeBuffer, which is also the efficient path on the
// web. A staging-buffer ring can replace the internals later without changing
// callers.
class UploadRing {
public:
	UploadRing() = default;
	UploadRing(wgpu::Queue queue, FrameStats* stats = nullptr)
		: queue_(std::move(queue))
		, stats_(stats) {}

	Result<void> write(const wgpu::Buffer& buffer, uint64_t offset, const void* data, size_t size) {
		if (!buffer)
			return makeError("upload target buffer is null", "eos.gpu.upload");
		if (data == nullptr && size != 0)
			return makeError("upload source is null", "eos.gpu.upload");
		if (offset % 4 != 0 || size % 4 != 0)
			return makeError("upload offset and size must be 4-byte aligned", "eos.gpu.upload");
		if (size == 0)
			return {};
		queue_.WriteBuffer(buffer, offset, data, size);
		if (stats_ != nullptr) {
			++stats_->wgpuCalls;
			++stats_->bufferWrites;
			stats_->bytesUploaded += size;
		}
		return {};
	}

	void setStats(FrameStats* stats) noexcept { stats_ = stats; }

private:
	wgpu::Queue queue_;
	FrameStats* stats_ = nullptr;
};

} // namespace eos::gpu
