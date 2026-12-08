#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/core/log.h"
#include "eos/gpu/callback.h"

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
//
// The callback may run on another thread, so entries are guarded by a mutex.
// Each request carries a generation; a callback from an erased or replaced
// request is ignored instead of installing a stale pipeline. The callback
// captures the shared state rather than `this`, so destroying the cache while a
// request is in flight is safe.
class PipelineCache {
public:
	PipelineCache() = default;
	PipelineCache(const PipelineCache&) = delete;
	PipelineCache& operator=(const PipelineCache&) = delete;
	PipelineCache(PipelineCache&&) = delete;
	PipelineCache& operator=(PipelineCache&&) = delete;

	void request(const wgpu::Device& device, uint64_t key, const wgpu::RenderPipelineDescriptor& descriptor) {
		uint64_t generation = 0;
		{
			std::lock_guard lock(state_->mutex);
			if (state_->entries.contains(key))
				return;
			Entry& entry = state_->entries[key];
			entry.pending = true;
			entry.generation = ++state_->nextGeneration;
			generation = entry.generation;
		}

		auto state = state_;
		device.CreateRenderPipelineAsync(
			&descriptor,
			callbackMode(),
			[state, key, generation](
				wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline pipeline, wgpu::StringView message) {
				const std::string text{detail::stringViewOf(message)};
				bool failed = false;
				{
					std::lock_guard lock(state->mutex);
					auto it = state->entries.find(key);
					if (it == state->entries.end() || it->second.generation != generation)
						return;
					it->second.pending = false;
					if (status == wgpu::CreatePipelineAsyncStatus::Success && pipeline) {
						it->second.pipeline = std::move(pipeline);
					} else {
						it->second.failed = true;
						failed = true;
					}
				}
				if (failed)
					EOS_LOG_ERROR("eos.gpu.pipeline", "async pipeline {} failed: {}", key, text);
			});
	}

	[[nodiscard]] wgpu::RenderPipeline get(uint64_t key) const {
		std::lock_guard lock(state_->mutex);
		auto it = state_->entries.find(key);
		return it != state_->entries.end() ? it->second.pipeline : wgpu::RenderPipeline{};
	}

	[[nodiscard]] bool pending(uint64_t key) const {
		std::lock_guard lock(state_->mutex);
		auto it = state_->entries.find(key);
		return it != state_->entries.end() && it->second.pending;
	}

	[[nodiscard]] bool failed(uint64_t key) const {
		std::lock_guard lock(state_->mutex);
		auto it = state_->entries.find(key);
		return it != state_->entries.end() && it->second.failed;
	}

	void erase(uint64_t key) {
		std::lock_guard lock(state_->mutex);
		state_->entries.erase(key);
	}

	void clear() {
		std::lock_guard lock(state_->mutex);
		state_->entries.clear();
	}

	[[nodiscard]] size_t size() const noexcept {
		std::lock_guard lock(state_->mutex);
		return state_->entries.size();
	}

private:
	struct Entry {
		wgpu::RenderPipeline pipeline;
		uint64_t generation = 0;
		bool pending = false;
		bool failed = false;
	};

	struct State {
		std::mutex mutex;
		FlatMap<uint64_t, Entry> entries;
		uint64_t nextGeneration = 0;
	};

	std::shared_ptr<State> state_ = std::make_shared<State>();
};

} // namespace eos::gpu
