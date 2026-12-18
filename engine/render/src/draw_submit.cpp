#include <array>
#include <span>

#include "eos/core/profile.h"
#include "eos/render/renderer.h"

namespace eos::render {

void Renderer::beginFrame() noexcept {
	EOS_TRACY_FRAME();
	post_.beginFrame();
	frameGraph_.advancePoolEpoch();
	++applicationFrame_;
	applicationFrameCaching_ = true;
	rendersSincePostFrame_ = 0;
}

bool Renderer::bindVertexBuffer(DrawStateFilter& filter, uint32_t slot, const wgpu::Buffer& buffer, uint64_t size) {
	if (slot >= kVertexStreamCount)
		return false;
	if (filter.vertexStreamSet[slot] && filter.vertexBuffers[slot].Get() == buffer.Get() &&
		filter.vertexBufferSizes[slot] == size) {
		++filter.skippedVertexStreams;
		return false;
	}
	wgpu::RenderPassEncoder& pass = filter.encoder();
	if (size == 0) {
		pass.SetVertexBuffer(slot, buffer);
	} else {
		pass.SetVertexBuffer(slot, buffer, 0, size);
	}
	filter.vertexBuffers[slot] = buffer;
	filter.vertexBufferSizes[slot] = size;
	filter.vertexStreamSet[slot] = true;
	++filter.wgpuCalls;
	return true;
}

void Renderer::bindVertexStreams(
	DrawStateFilter& filter,
	const Mesh& mesh,
	const std::array<int8_t, kVertexStreamCount>& streamSlots) {
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		const int8_t slot = streamSlots[stream];
		if (slot < 0)
			continue;
		const VertexStream& vertexStream = mesh.streams[stream];
		if (vertexStream.buffer) {
			(void)bindVertexBuffer(filter, static_cast<uint32_t>(slot), vertexStream.buffer, 0);
		} else {
			(void)bindVertexBuffer(
				filter, static_cast<uint32_t>(slot), defaultVertexBuffers_[stream], defaultVertexBufferSizes_[stream]);
		}
	}
}

void Renderer::drawBatches(
	std::span<const Batch> batches,
	eos::material::PassKind kind,
	DrawStateFilter& filter,
	ForwardDepthMode depthMode) {
	wgpu::RenderPassEncoder& pass = filter.encoder();
	for (const Batch& batch : batches) {
		const MaterialInstance& material = materials_[batch.material];
		const Mesh& mesh = meshes_[batch.mesh];
		if (!mesh.indexCount)
			continue;
		if (depthMode == ForwardDepthMode::DepthPrepass && kind != eos::material::PassKind::Forward)
			continue;
		const auto depthPairReady = [&]() {
			const PipelineRef& depth = batch.depthPrepassPipeline;
			const PipelineRef& equal = batch.depthEqualForwardPipeline;
			if (!depth || !equal)
				return false;
			if (pipelineRegistry_.generation(depth.pipelineId) != depth.generation ||
				pipelineRegistry_.generation(equal.pipelineId) != equal.generation) {
				return false;
			}
			return pipelines_.get(depth.pipelineId) && pipelines_.get(equal.pipelineId);
		};
		const bool depthActive = kind == eos::material::PassKind::Forward && depthPairReady();
		if (depthMode == ForwardDepthMode::DepthPrepass && !depthActive)
			continue;
		const PipelineRef* runtime = &batch.pipeline;
		if (depthMode == ForwardDepthMode::DepthPrepass) {
			runtime = &batch.depthPrepassPipeline;
		} else if (depthMode == ForwardDepthMode::ForwardEqual && depthActive) {
			runtime = &batch.depthEqualForwardPipeline;
		} else if (!*runtime) {
			runtime = pipelineFor(material, kind, batch.featureMask);
		}
		if (runtime == nullptr)
			continue;
		const wgpu::RenderPipeline pipeline = pipelines_.get(runtime->pipelineId);
		if (!pipeline)
			continue;
		const auto* slots = streamSlotsFor(material, kind, batch.featureMask);
		if (!slots)
			continue;

		if (!filter.hasPipeline || filter.pipeline.Get() != pipeline.Get()) {
			pass.SetPipeline(pipeline);
			filter.pipeline = pipeline;
			filter.hasPipeline = true;
			++filter.wgpuCalls;
			++filter.pipelineBinds;
		} else {
			++filter.skippedPipelineBinds;
		}

		wgpu::BindGroup bindGroup = material.bindGroup;
		if (kind == eos::material::PassKind::Prepass && material.prepassBindGroup)
			bindGroup = material.prepassBindGroup;
		if (kind == eos::material::PassKind::Shadow && material.shadowBindGroup)
			bindGroup = material.shadowBindGroup;
		if (!filter.hasMaterialGroup || filter.materialGroup.Get() != bindGroup.Get()) {
			pass.SetBindGroup(2, bindGroup);
			filter.materialGroup = bindGroup;
			filter.hasMaterialGroup = true;
			++filter.wgpuCalls;
			++filter.bindGroups;
		} else {
			++filter.skippedBindGroups;
		}

		const uint32_t reference =
			batch.stencilReference != UINT32_MAX ? batch.stencilReference : stateFor(material, kind).stencil.reference;
		if (!filter.hasStencilReference || filter.stencilReference != reference) {
			pass.SetStencilReference(reference);
			filter.stencilReference = reference;
			filter.hasStencilReference = true;
			++filter.wgpuCalls;
		} else {
			++filter.skippedStencilReferences;
		}

		bindVertexStreams(filter, mesh, *slots);
		if (!filter.hasIndexBuffer || filter.indexBuffer.Get() != mesh.indexBuffer.Get()) {
			pass.SetIndexBuffer(mesh.indexBuffer, wgpu::IndexFormat::Uint32);
			filter.indexBuffer = mesh.indexBuffer;
			filter.hasIndexBuffer = true;
			++filter.wgpuCalls;
		} else {
			++filter.skippedIndexBindings;
		}
		pass.DrawIndexed(mesh.indexCount, batch.instanceCount, 0, 0, batch.firstInstance);
		++filter.wgpuCalls;

		if (depthMode == ForwardDepthMode::DepthPrepass) {
			++filter.draws;
			filter.instances += batch.instanceCount;
			++filter.depthPrepassDraws;
			filter.depthPrepassInstances += batch.instanceCount;
			continue;
		}
		switch (kind) {
		case eos::material::PassKind::Shadow:
			++filter.shadowDraws;
			filter.shadowInstances += batch.instanceCount;
			break;
		case eos::material::PassKind::Prepass:
			++filter.draws;
			filter.instances += batch.instanceCount;
			++filter.prepassDraws;
			filter.prepassInstances += batch.instanceCount;
			break;
		case eos::material::PassKind::Forward:
		case eos::material::PassKind::Outline:
		case eos::material::PassKind::Overlay:
		case eos::material::PassKind::Eyebrow:
			++filter.draws;
			filter.instances += batch.instanceCount;
			++filter.forwardDraws;
			filter.forwardInstances += batch.instanceCount;
			break;
		default:
			break;
		}
	}
}

} // namespace eos::render
