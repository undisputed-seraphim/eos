#pragma once

#include <array>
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
	uint32_t depthPrepassDraws = 0;
	uint32_t depthPrepassInstances = 0;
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
	// Items that failed scene resolution (stale handles/invalid pairs) and
	// per-view frustum-culled items are reported separately.
	uint32_t unresolvedItems = 0;
	uint32_t culledItems = 0;
	// Per-cascade shadow caster rejection, summed over the four cascades and
	// broken out by cascade index.
	uint32_t culledCasters = 0;
	std::array<uint32_t, 4> culledCastersPerCascade{};

	void reset() noexcept {
		passes = 0;
		draws = 0;
		instances = 0;
		prepassDraws = 0;
		prepassInstances = 0;
		depthPrepassDraws = 0;
		depthPrepassInstances = 0;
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
		unresolvedItems = 0;
		culledItems = 0;
		culledCasters = 0;
		culledCastersPerCascade = {};
	}

	void log(const char* logger) const {
		EOS_LOG_INFO(
			logger,
			"frame {}: passes={} draws={} instances={} prepass={}/{} depthPrepass={}/{} forward={}/{} shadow={}/{} "
			"bindGroups={} pipelineBinds={} wgpuCalls={} skipped={} bufferWrites={} bytes={} prepared={}/{} "
			"unresolved={} culled={}/{}",
			eos::log::frame(),
			passes,
			draws,
			instances,
			prepassDraws,
			prepassInstances,
			depthPrepassDraws,
			depthPrepassInstances,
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
			preparedItems,
			unresolvedItems,
			culledItems,
			culledCasters);
	}
};

} // namespace eos::gpu
