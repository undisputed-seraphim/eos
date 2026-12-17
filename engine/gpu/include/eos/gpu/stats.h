#pragma once

#include <cstdint>

#include "eos/core/log.h"

namespace eos::gpu {

// Renderer-level counters. A full per-wgpu-call facade is deferred until the
// performance milestone; these are enough to compare native and web scenes.
struct FrameStats {
	uint32_t passes = 0;
	uint32_t draws = 0;
	uint32_t instances = 0;
	uint32_t prepassDraws = 0;
	uint32_t prepassInstances = 0;
	uint32_t forwardDraws = 0;
	uint32_t forwardInstances = 0;
	uint32_t shadowDraws = 0;
	uint32_t shadowInstances = 0;
	uint32_t bindGroups = 0;
	uint32_t bindGroupsCreated = 0;
	uint32_t pipelineBinds = 0;
	uint32_t wgpuCalls = 0;
	uint32_t skippedPipelineBinds = 0;
	uint32_t skippedBindGroups = 0;
	uint32_t skippedStencilReferences = 0;
	uint32_t skippedVertexStreams = 0;
	uint32_t skippedIndexBindings = 0;
	uint32_t bufferWrites = 0;
	uint64_t bytesUploaded = 0;
	// CPU-side preparation work for the frame. Requirements are unique
	// (material, pass, variant) entries, not one per render item.
	uint32_t preparedItems = 0;
	uint32_t preparedRequirements = 0;

	void reset() noexcept {
		passes = 0;
		draws = 0;
		instances = 0;
		prepassDraws = 0;
		prepassInstances = 0;
		forwardDraws = 0;
		forwardInstances = 0;
		shadowDraws = 0;
		shadowInstances = 0;
		bindGroups = 0;
		bindGroupsCreated = 0;
		pipelineBinds = 0;
		wgpuCalls = 0;
		skippedPipelineBinds = 0;
		skippedBindGroups = 0;
		skippedStencilReferences = 0;
		skippedVertexStreams = 0;
		skippedIndexBindings = 0;
		bufferWrites = 0;
		bytesUploaded = 0;
		preparedItems = 0;
		preparedRequirements = 0;
	}

	void log(const char* logger) const {
		EOS_LOG_INFO(
			logger,
			"frame {}: passes={} draws={} instances={} prepass={}/{} forward={}/{} shadow={}/{} "
			"bindGroups={} pipelineBinds={} wgpuCalls={} skipped={} bufferWrites={} bytes={} prepared={}/{}",
			eos::log::frame(),
			passes,
			draws,
			instances,
			prepassDraws,
			prepassInstances,
			forwardDraws,
			forwardInstances,
			shadowDraws,
			shadowInstances,
			bindGroups,
			pipelineBinds,
			wgpuCalls,
			skippedPipelineBinds + skippedBindGroups + skippedStencilReferences + skippedVertexStreams +
				skippedIndexBindings,
			bufferWrites,
			bytesUploaded,
			preparedRequirements,
			preparedItems);
	}
};

} // namespace eos::gpu
