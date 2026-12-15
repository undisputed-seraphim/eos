#pragma once

#include <cstdint>
#include <span>

#include <webgpu/webgpu_cpp.h>

#include "eos/gpu/stats.h"
#include "eos/material/package.h"
#include "eos/render/frame_graph.h"
#include "eos/render/renderer.h"

namespace eos::render {

// Narrow per-frame view handed to the frame-graph passes. It carries only the
// bind groups, batches, pipelines, stats and targets a pass records against,
// instead of exposing Renderer internals.
struct PassResources {
	std::span<const wgpu::TextureView> shadowCascadeViews;
	wgpu::BindGroup shadowCastingBindGroup;
	wgpu::BindGroup viewBindGroup;
	wgpu::BindGroup passParamsBindGroup;
	std::span<const uint32_t> passParamsOffsets;
	wgpu::BindGroup objectBindGroup;
	wgpu::BindGroup edgeMaskBindGroup;
	wgpu::BindGroup edgeBindGroup;
	wgpu::BindGroup hdrBindGroup;
	wgpu::BindGroup outputParamsBindGroup;
	std::span<const Batch> shadowBatches;
	std::span<const Batch> prepassBatches;
	std::span<const ForwardDraw> forwardDraws;
	wgpu::RenderPipeline edgeMaskPipeline;
	wgpu::RenderPipeline edgePipeline;
	wgpu::RenderPipeline outputPipeline;
	wgpu::RenderPipeline bloomDownPipeline;
	wgpu::RenderPipeline bloomUpPipeline;
	std::span<const wgpu::BindGroup> bloomDownBindGroups;
	std::span<const wgpu::BindGroup> bloomUpBindGroups;
	eos::gpu::FrameStats* stats = nullptr;

	using DrawBatchesFn = void (*)(
		void* context,
		wgpu::RenderPassEncoder& pass,
		std::span<const Batch> batches,
		eos::material::PassKind kind,
		eos::gpu::FrameStats& stats);
	DrawBatchesFn drawBatches = nullptr;
	void* drawContext = nullptr;

	void draw(wgpu::RenderPassEncoder& pass, std::span<const Batch> batches, eos::material::PassKind kind) const {
		if (drawBatches != nullptr && stats != nullptr)
			drawBatches(drawContext, pass, batches, kind, *stats);
	}
};

// One class per frame-graph pass. Each registers its own frame-graph pass and
// records its commands against PassResources.
class ShadowPass {
public:
	void addToFrameGraph(FrameGraph& graph, PassResources& resources);

private:
	void record(PassResources& resources, PassContext& context);
};

class PrepassPass {
public:
	void addToFrameGraph(
		FrameGraph& graph,
		PassResources& resources,
		FrameTextureHandle depth,
		FrameTextureHandle normal,
		FrameTextureHandle id);

private:
	void record(
		PassResources& resources,
		PassContext& context,
		FrameTextureHandle depth,
		FrameTextureHandle normal,
		FrameTextureHandle id);
};

class ForwardPass {
public:
	void addToFrameGraph(
		FrameGraph& graph,
		PassResources& resources,
		FrameTextureHandle color,
		FrameTextureHandle resolved,
		FrameTextureHandle depth);

private:
	void record(
		PassResources& resources,
		PassContext& context,
		FrameTextureHandle color,
		FrameTextureHandle resolved,
		FrameTextureHandle depth);
};

class EdgeMaskPass {
public:
	void addToFrameGraph(
		FrameGraph& graph,
		PassResources& resources,
		FrameTextureHandle depth,
		FrameTextureHandle normal,
		FrameTextureHandle id,
		FrameTextureHandle mask);

private:
	void record(PassResources& resources, PassContext& context, FrameTextureHandle mask);
};

class EdgePass {
public:
	void
	addToFrameGraph(FrameGraph& graph, PassResources& resources, FrameTextureHandle target, FrameTextureHandle mask);

private:
	void record(PassResources& resources, PassContext& context, FrameTextureHandle target);
};

class BloomDownPass {
public:
	void addToFrameGraph(
		FrameGraph& graph,
		PassResources& resources,
		uint32_t index,
		FrameTextureHandle source,
		FrameTextureHandle target);

private:
	void record(PassResources& resources, PassContext& context, uint32_t index, FrameTextureHandle target);
};

class BloomUpPass {
public:
	void addToFrameGraph(
		FrameGraph& graph,
		PassResources& resources,
		uint32_t index,
		FrameTextureHandle source,
		FrameTextureHandle target);

private:
	void record(PassResources& resources, PassContext& context, uint32_t index, FrameTextureHandle target);
};

class OutputPass {
public:
	void addToFrameGraph(
		FrameGraph& graph,
		PassResources& resources,
		FrameTextureHandle resolved,
		FrameTextureHandle target);

private:
	void record(PassResources& resources, PassContext& context, FrameTextureHandle target);
};

} // namespace eos::render
