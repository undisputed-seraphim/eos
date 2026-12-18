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

bool Renderer::bindVertexBuffer(
	DrawStateFilter& filter,
	uint32_t slot,
	const wgpu::Buffer& buffer,
	uint64_t offset,
	uint64_t size) {
	if (slot >= kVertexStreamCount)
		return false;
	if (filter.vertexStreamSet[slot] && filter.vertexBuffers[slot].Get() == buffer.Get() &&
		filter.vertexBufferOffsets[slot] == offset && filter.vertexBufferSizes[slot] == size) {
		++filter.skippedVertexStreams;
		return false;
	}
	wgpu::RenderPassEncoder& pass = filter.encoder();
	if (offset == 0 && size == 0) {
		pass.SetVertexBuffer(slot, buffer);
	} else {
		pass.SetVertexBuffer(slot, buffer, offset, size == 0 ? wgpu::kWholeSize : size);
	}
	filter.vertexBuffers[slot] = buffer;
	filter.vertexBufferOffsets[slot] = offset;
	filter.vertexBufferSizes[slot] = size;
	filter.vertexStreamSet[slot] = true;
	++filter.wgpuCalls;
	return true;
}

void Renderer::bindVertexStreams(
	DrawStateFilter& filter,
	const Mesh& mesh,
	const std::array<int8_t, kVertexStreamCount>& streamSlots,
	const DeformDrawInfo* deform) {
	const bool deformed = deform != nullptr && deform->active;
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		const int8_t slot = streamSlots[stream];
		if (slot < 0)
			continue;
		if (deformed && (stream == 0 || stream == 1 || (stream == 3 && deform->hasOutline))) {
			uint32_t offset = 0;
			uint64_t stride = 0;
			if (stream == 0) {
				offset = deform->positionByteOffset;
				stride = kPositionStreamStride;
			} else if (stream == 1) {
				offset = deform->normalByteOffset;
				stride = kNormalTangentStreamStride;
			} else {
				offset = deform->outlineByteOffset;
				stride = kOutlineStreamStride;
			}
			(void)bindVertexBuffer(
				filter,
				static_cast<uint32_t>(slot),
				deformArena_,
				offset,
				static_cast<uint64_t>(deform->vertexCount) * stride);
			continue;
		}
		const VertexStream& vertexStream = mesh.streams[stream];
		if (vertexStream.buffer && !(deformed && stream == 3 && !deform->hasOutline)) {
			(void)bindVertexBuffer(filter, static_cast<uint32_t>(slot), vertexStream.buffer, 0, 0);
		} else {
			(void)bindVertexBuffer(
				filter,
				static_cast<uint32_t>(slot),
				defaultVertexBuffers_[stream],
				0,
				defaultVertexBufferSizes_[stream]);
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
		const bool depthActive = kind == eos::material::PassKind::Forward && batch.depthPrepassActive;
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

		const DeformDrawInfo* deform = nullptr;
		if (batch.firstInstance < deformDraws_.size() && deformDraws_[batch.firstInstance].active)
			deform = &deformDraws_[batch.firstInstance];
		bindVertexStreams(filter, mesh, *slots, deform);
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
