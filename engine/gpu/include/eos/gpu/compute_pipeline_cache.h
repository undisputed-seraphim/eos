#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/core/log.h"
#include "eos/gpu/callback.h"

namespace eos::gpu {

// Asynchronous compute-pipeline cache. Mirrors PipelineCache with
// wgpu::ComputePipeline entries and generation-tagged callbacks.
class ComputePipelineCache {
public:
	ComputePipelineCache() = default;
	ComputePipelineCache(const ComputePipelineCache&) = delete;
	ComputePipelineCache& operator=(const ComputePipelineCache&) = delete;

	void request(const wgpu::Device& device, uint64_t key, const wgpu::ComputePipelineDescriptor& descriptor) {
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
		device.CreateComputePipelineAsync(
			&descriptor,
			callbackMode(),
			[state, key, generation](
				wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline pipeline, wgpu::StringView message) {
				std::string text;
				if (message.data != nullptr)
					text = message.length == WGPU_STRLEN ? std::string(message.data)
														 : std::string(message.data, message.length);
				bool failed = false;
				{
					std::lock_guard lock(state->mutex);
					auto it = state->entries.find(key);
					if (it == state->entries.end() || it->second.generation != generation)
						return;
					it->second.pending = false;
					if (status == wgpu::CreatePipelineAsyncStatus::Success && pipeline)
						it->second.pipeline = std::move(pipeline);
					else {
						it->second.failed = true;
						failed = true;
					}
				}
				if (failed)
					EOS_LOG_ERROR("eos.gpu.pipeline", "async compute pipeline {} failed: {}", key, text);
			});
	}

	[[nodiscard]] wgpu::ComputePipeline get(uint64_t key) const {
		std::lock_guard lock(state_->mutex);
		auto it = state_->entries.find(key);
		return it != state_->entries.end() ? it->second.pipeline : wgpu::ComputePipeline{};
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

	[[nodiscard]] bool ready(uint64_t key) const { return static_cast<bool>(get(key)); }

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
		wgpu::ComputePipeline pipeline;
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
