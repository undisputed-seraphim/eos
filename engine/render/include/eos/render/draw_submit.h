#pragma once

#include <array>
#include <cstdint>
#include <span>

#include <webgpu/webgpu_cpp.h>

#include "eos/gpu/stats.h"
#include "eos/render/draw_list.h"
#include "eos/render/mesh_registry.h"

namespace eos::render {

// Per-render-pass redundant-state tracker. A stack value is constructed from
// the pass encoder that owns the bindings, so pass state can never leak across
// encoders or parallel pass encodings. Skip counters are merged into FrameStats
// once after the pass finishes.
struct DrawStateFilter {
	explicit DrawStateFilter(wgpu::RenderPassEncoder& renderPass) noexcept
		: pass(&renderPass) {}

	[[nodiscard]] wgpu::RenderPassEncoder& encoder() const noexcept { return *pass; }

	wgpu::RenderPassEncoder* pass = nullptr;
	wgpu::RenderPipeline pipeline;
	wgpu::BindGroup materialGroup;
	uint32_t stencilReference = 0;
	std::array<wgpu::Buffer, kVertexStreamCount> vertexBuffers{};
	std::array<uint64_t, kVertexStreamCount> vertexBufferOffsets{};
	std::array<uint64_t, kVertexStreamCount> vertexBufferSizes{};
	std::array<bool, kVertexStreamCount> vertexStreamSet{};
	wgpu::Buffer indexBuffer;
	bool hasPipeline = false;
	bool hasMaterialGroup = false;
	bool hasStencilReference = false;
	bool hasIndexBuffer = false;
	uint32_t skippedPipelineBinds = 0;
	uint32_t skippedBindGroups = 0;
	uint32_t skippedStencilReferences = 0;
	uint32_t skippedVertexStreams = 0;
	uint32_t skippedIndexBindings = 0;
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
	uint32_t pipelineBinds = 0;
	uint32_t wgpuCalls = 0;

	void commit(eos::gpu::FrameStats& stats) noexcept {
		stats.passes += passes;
		stats.draws += draws;
		stats.instances += instances;
		stats.prepassDraws += prepassDraws;
		stats.prepassInstances += prepassInstances;
		stats.depthPrepassDraws += depthPrepassDraws;
		stats.depthPrepassInstances += depthPrepassInstances;
		stats.forwardDraws += forwardDraws;
		stats.forwardInstances += forwardInstances;
		stats.shadowDraws += shadowDraws;
		stats.shadowInstances += shadowInstances;
		stats.bindGroups += bindGroups;
		stats.pipelineBinds += pipelineBinds;
		stats.wgpuCalls += wgpuCalls;
		stats.skippedPipelineBinds += skippedPipelineBinds;
		stats.skippedBindGroups += skippedBindGroups;
		stats.skippedStencilReferences += skippedStencilReferences;
		stats.skippedVertexStreams += skippedVertexStreams;
		stats.skippedIndexBindings += skippedIndexBindings;
	}
};

// Selects which forward-depth pipeline path a draw uses.
enum class ForwardDepthMode : uint8_t {
	Default,
	DepthPrepass,
	ForwardEqual,
};

// Narrow callback interface handed to frame-graph passes for drawing material
// batches. Replaces the old void*/function-pointer trampoline back into
// Renderer.
class DrawRecorder {
public:
	virtual ~DrawRecorder() = default;
	virtual void drawBatches(
		std::span<const Batch> batches,
		eos::material::PassKind kind,
		DrawStateFilter& filter,
		ForwardDepthMode depthMode = ForwardDepthMode::Default) = 0;
};

} // namespace eos::render
