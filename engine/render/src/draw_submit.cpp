#include "eos/render/renderer.h"

#include <array>

#include "eos/core/profile.h"
#include <span>

namespace eos::render {

void Renderer::beginFrame() noexcept {
	EOS_TRACY_FRAME();
	for (FullscreenPass& pass : postPasses_)
		pass.beginFrame();
}

void Renderer::beginPass() { drawState_ = {}; }

bool Renderer::bindVertexBuffer(
	wgpu::RenderPassEncoder& pass,
	uint32_t slot,
	const wgpu::Buffer& buffer,
	uint64_t size) {
	if (slot >= kVertexStreamCount)
		return false;
	if (drawState_.vertexStreamSet[slot] && drawState_.vertexBuffers[slot].Get() == buffer.Get() &&
		drawState_.vertexBufferSizes[slot] == size) {
		++stats_.skippedVertexStreams;
		return false;
	}
	if (size == 0) {
		pass.SetVertexBuffer(slot, buffer);
	} else {
		pass.SetVertexBuffer(slot, buffer, 0, size);
	}
	drawState_.vertexBuffers[slot] = buffer;
	drawState_.vertexBufferSizes[slot] = size;
	drawState_.vertexStreamSet[slot] = true;
	++stats_.wgpuCalls;
	return true;
}

void Renderer::bindVertexStreams(
	wgpu::RenderPassEncoder& pass,
	const Mesh& mesh,
	const std::array<int8_t, kVertexStreamCount>& streamSlots) {
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		const int8_t slot = streamSlots[stream];
		if (slot < 0)
			continue;
		const VertexStream& vertexStream = mesh.streams[stream];
		if (vertexStream.buffer) {
			(void)bindVertexBuffer(pass, static_cast<uint32_t>(slot), vertexStream.buffer, 0);
		} else {
			(void)bindVertexBuffer(
				pass, static_cast<uint32_t>(slot), defaultVertexBuffers_[stream], defaultVertexBufferSizes_[stream]);
		}
	}
}

void Renderer::drawBatches(
	wgpu::RenderPassEncoder& pass,
	std::span<const Batch> batches,
	eos::material::PassKind kind) {
	for (const Batch& batch : batches) {
		const MaterialInstance& material = materials_[batch.material];
		const Mesh& mesh = meshes_[batch.mesh];
		if (!mesh.indexCount)
			continue;
		const PipelineRef* runtime = pipelineFor(material, kind, batch.featureMask);
		if (runtime == nullptr)
			continue;
		const wgpu::RenderPipeline pipeline = pipelines_.get(runtime->pipelineId);
		if (!pipeline)
			continue;
		const auto* slots = streamSlotsFor(material, kind, batch.featureMask);
		if (!slots)
			continue;

		if (!drawState_.hasPipeline || drawState_.pipeline.Get() != pipeline.Get()) {
			pass.SetPipeline(pipeline);
			drawState_.pipeline = pipeline;
			drawState_.hasPipeline = true;
			++stats_.wgpuCalls;
			++stats_.pipelineBinds;
		} else {
			++stats_.skippedPipelineBinds;
		}

		wgpu::BindGroup bindGroup = material.bindGroup;
		if (kind == eos::material::PassKind::Prepass && material.prepassBindGroup)
			bindGroup = material.prepassBindGroup;
		if (kind == eos::material::PassKind::Shadow && material.shadowBindGroup)
			bindGroup = material.shadowBindGroup;
		if (!drawState_.hasMaterialGroup || drawState_.materialGroup.Get() != bindGroup.Get()) {
			pass.SetBindGroup(2, bindGroup);
			drawState_.materialGroup = bindGroup;
			drawState_.hasMaterialGroup = true;
			++stats_.wgpuCalls;
			++stats_.bindGroups;
		} else {
			++stats_.skippedBindGroups;
		}

		const uint32_t reference =
			batch.stencilReference != UINT32_MAX ? batch.stencilReference : stateFor(material, kind).stencil.reference;
		if (!drawState_.hasStencilReference || drawState_.stencilReference != reference) {
			pass.SetStencilReference(reference);
			drawState_.stencilReference = reference;
			drawState_.hasStencilReference = true;
			++stats_.wgpuCalls;
		} else {
			++stats_.skippedStencilReferences;
		}

		bindVertexStreams(pass, mesh, *slots);
		if (!drawState_.hasIndexBuffer || drawState_.indexBuffer.Get() != mesh.indexBuffer.Get()) {
			pass.SetIndexBuffer(mesh.indexBuffer, wgpu::IndexFormat::Uint32);
			drawState_.indexBuffer = mesh.indexBuffer;
			drawState_.hasIndexBuffer = true;
			++stats_.wgpuCalls;
		} else {
			++stats_.skippedIndexBindings;
		}
		pass.DrawIndexed(mesh.indexCount, batch.instanceCount, 0, 0, batch.firstInstance);
		++stats_.wgpuCalls;

		switch (kind) {
		case eos::material::PassKind::Shadow:
			++stats_.shadowDraws;
			stats_.shadowInstances += batch.instanceCount;
			break;
		case eos::material::PassKind::Prepass:
			++stats_.draws;
			stats_.instances += batch.instanceCount;
			++stats_.prepassDraws;
			stats_.prepassInstances += batch.instanceCount;
			break;
		case eos::material::PassKind::Forward:
		case eos::material::PassKind::Outline:
		case eos::material::PassKind::Overlay:
		case eos::material::PassKind::Eyebrow:
			++stats_.draws;
			stats_.instances += batch.instanceCount;
			++stats_.forwardDraws;
			stats_.forwardInstances += batch.instanceCount;
			break;
		default:
			break;
		}
	}
}

} // namespace eos::render
