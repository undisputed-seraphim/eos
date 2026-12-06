#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/core/log.h"

namespace eos::gpu {
namespace detail {

inline std::string_view stringViewOf(wgpu::StringView text) noexcept {
	if (!text.data)
		return {};
	if (text.length == WGPU_STRLEN)
		return std::string_view(text.data);
	return std::string_view(text.data, text.length);
}

} // namespace detail

// Asynchronous render-pipeline cache. request() returns immediately; a draw
// using a pending pipeline is skipped until the callback fires (native:
// Context::poll(); web: browser event loop). This keeps first-use hitches out
// of the frame loop.
class PipelineCache {
public:
	void request(const wgpu::Device& device, uint64_t key, const wgpu::RenderPipelineDescriptor& descriptor) {
		if (entries_.contains(key))
			return;

		Entry& entry = entries_[key];
		entry.pending = true;
		device.CreateRenderPipelineAsync(
			&descriptor,
			wgpu::CallbackMode::AllowSpontaneous,
			[this,
			 key](wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline pipeline, wgpu::StringView message) {
				auto it = entries_.find(key);
				if (it == entries_.end())
					return;
				it->second.pending = false;
				if (status == wgpu::CreatePipelineAsyncStatus::Success && pipeline) {
					it->second.pipeline = std::move(pipeline);
				} else {
					it->second.failed = true;
					EOS_LOG_ERROR(
						"eos.gpu.pipeline", "async pipeline {} failed: {}", key, detail::stringViewOf(message));
				}
			});
	}

	[[nodiscard]] wgpu::RenderPipeline get(uint64_t key) const {
		auto it = entries_.find(key);
		return it != entries_.end() ? it->second.pipeline : wgpu::RenderPipeline{};
	}

	[[nodiscard]] bool pending(uint64_t key) const {
		auto it = entries_.find(key);
		return it != entries_.end() && it->second.pending;
	}

	[[nodiscard]] bool failed(uint64_t key) const {
		auto it = entries_.find(key);
		return it != entries_.end() && it->second.failed;
	}

	void erase(uint64_t key) { entries_.erase(key); }
	void clear() { entries_.clear(); }
	[[nodiscard]] size_t size() const noexcept { return entries_.size(); }

private:
	struct Entry {
		wgpu::RenderPipeline pipeline;
		bool pending = false;
		bool failed = false;
	};

	FlatMap<uint64_t, Entry> entries_;
};

} // namespace eos::gpu
