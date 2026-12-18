#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>

#include <webgpu/webgpu_cpp.h>

#include "eos/gpu/stats.h"
#include "eos/material/package.h"
#include "eos/render/draw_list.h"
#include "eos/render/draw_submit.h"
#include "eos/render/frame_graph.h"
#include "eos/render/shadow.h"

namespace eos::render {

// Each frame-graph pass receives only the small input struct it records
// against, built by the renderer when the pass is added and captured by value.
struct PreDeformPassInputs {
	FrameBufferHandle arena;
	wgpu::BindGroup bindGroup;
	std::array<wgpu::ComputePipeline, 4> pipelines{};
	std::array<uint32_t, 4> dispatchOffsets{};
	std::array<uint32_t, 4> groupCounts{};
	uint32_t workgroupsX = 0;
	eos::gpu::FrameStats* stats = nullptr;
};

struct DeformBoundsPassInputs {
	FrameBufferHandle arena;
	FrameBufferHandle bounds;
	wgpu::BindGroup bindGroup;
	wgpu::ComputePipeline pipeline;
	uint32_t dispatchOffset = 0;
	uint32_t instanceCount = 0;
	eos::gpu::FrameStats* stats = nullptr;
};

struct ShadowPassInputs {
	FrameTextureHandle csm;
	FrameBufferHandle deformArena;
	std::span<const wgpu::TextureView> cascadeViews;
	uint32_t cascade = 0;
	wgpu::BindGroup shadowCastingBindGroup;
	wgpu::BindGroup passParamsBindGroup;
	std::span<const uint32_t> passParamsOffsets;
	wgpu::BindGroup objectBindGroup;
	std::span<const Batch> batches;
	std::array<std::span<const Batch>, kShadowCascadeCount> batchesByCascade{};
	std::array<bool, kShadowCascadeCount> addCascade{};
	eos::gpu::FrameStats* stats = nullptr;
	DrawRecorder* drawRecorder = nullptr;
};

struct PrepassPassInputs {
	FrameBufferHandle deformArena;
	FrameTextureHandle depth;
	FrameTextureHandle normal;
	FrameTextureHandle id;
	wgpu::BindGroup viewBindGroup;
	wgpu::BindGroup passParamsBindGroup;
	std::span<const uint32_t> passParamsOffsets;
	wgpu::BindGroup objectBindGroup;
	std::span<const Batch> batches;
	eos::gpu::FrameStats* stats = nullptr;
	DrawRecorder* drawRecorder = nullptr;
};

struct DepthPrepassPassInputs {
	FrameBufferHandle deformArena;
	FrameTextureHandle depth;
	wgpu::BindGroup viewBindGroup;
	wgpu::BindGroup passParamsBindGroup;
	std::span<const uint32_t> passParamsOffsets;
	wgpu::BindGroup objectBindGroup;
	std::span<const ForwardDraw> forwardDraws;
	eos::gpu::FrameStats* stats = nullptr;
	DrawRecorder* drawRecorder = nullptr;
};

struct ForwardPassInputs {
	FrameBufferHandle deformArena;
	FrameTextureHandle color;
	FrameTextureHandle resolved;
	FrameTextureHandle depth;
	FrameTextureHandle csm;
	bool depthPrepass = false;
	wgpu::BindGroup viewBindGroup;
	wgpu::BindGroup passParamsBindGroup;
	std::span<const uint32_t> passParamsOffsets;
	wgpu::BindGroup objectBindGroup;
	std::span<const ForwardDraw> forwardDraws;
	eos::gpu::FrameStats* stats = nullptr;
	DrawRecorder* drawRecorder = nullptr;
};

struct EdgeMaskPassInputs {
	FrameTextureHandle depth;
	FrameTextureHandle normal;
	FrameTextureHandle id;
	FrameTextureHandle target;
	std::function<wgpu::BindGroup(PassContext&)> resolveBindGroup;
	wgpu::RenderPipeline pipeline;
	eos::gpu::FrameStats* stats = nullptr;
};

struct EdgePassInputs {
	FrameTextureHandle target;
	FrameTextureHandle mask;
	std::function<wgpu::BindGroup(PassContext&)> resolveBindGroup;
	wgpu::RenderPipeline pipeline;
	eos::gpu::FrameStats* stats = nullptr;
};

struct BloomDownPassInputs {
	uint32_t index = 0;
	FrameTextureHandle source;
	FrameTextureHandle target;
	std::function<wgpu::BindGroup(PassContext&)> resolveBindGroup;
	wgpu::RenderPipeline pipeline;
	eos::gpu::FrameStats* stats = nullptr;
};

struct BloomUpPassInputs {
	uint32_t index = 0;
	FrameTextureHandle source;
	FrameTextureHandle target;
	std::function<wgpu::BindGroup(PassContext&)> resolveBindGroup;
	wgpu::RenderPipeline pipeline;
	eos::gpu::FrameStats* stats = nullptr;
};

struct OutputPassInputs {
	FrameTextureHandle resolved;
	FrameTextureHandle target;
	std::function<wgpu::BindGroup(PassContext&)> resolveHdrBindGroup;
	std::function<wgpu::BindGroup(PassContext&)> resolveOutputParamsBindGroup;
	wgpu::RenderPipeline pipeline;
	eos::gpu::FrameStats* stats = nullptr;
};

class PreDeformPass {
public:
	void addToFrameGraph(FrameGraph& graph, PreDeformPassInputs inputs);

private:
	void record(const PreDeformPassInputs& inputs, PassContext& context);
};

class DeformBoundsPass {
public:
	void addToFrameGraph(FrameGraph& graph, DeformBoundsPassInputs inputs);

private:
	void record(const DeformBoundsPassInputs& inputs, PassContext& context);
};

class ShadowPass {
public:
	void addToFrameGraph(FrameGraph& graph, ShadowPassInputs inputs);

private:
	void record(const ShadowPassInputs& inputs, PassContext& context);
};

class PrepassPass {
public:
	void addToFrameGraph(FrameGraph& graph, PrepassPassInputs inputs);

private:
	void record(const PrepassPassInputs& inputs, PassContext& context);
};

class DepthPrepassPass {
public:
	void addToFrameGraph(FrameGraph& graph, DepthPrepassPassInputs inputs);

private:
	void record(const DepthPrepassPassInputs& inputs, PassContext& context);
};

class ForwardPass {
public:
	void addToFrameGraph(FrameGraph& graph, ForwardPassInputs inputs);

private:
	void record(const ForwardPassInputs& inputs, PassContext& context);
};

class EdgeMaskPass {
public:
	void addToFrameGraph(FrameGraph& graph, EdgeMaskPassInputs inputs);

private:
	void record(const EdgeMaskPassInputs& inputs, PassContext& context);
};

class EdgePass {
public:
	void addToFrameGraph(FrameGraph& graph, EdgePassInputs inputs);

private:
	void record(const EdgePassInputs& inputs, PassContext& context);
};

class BloomDownPass {
public:
	void addToFrameGraph(FrameGraph& graph, BloomDownPassInputs inputs);

private:
	void record(const BloomDownPassInputs& inputs, PassContext& context);
};

class BloomUpPass {
public:
	void addToFrameGraph(FrameGraph& graph, BloomUpPassInputs inputs);

private:
	void record(const BloomUpPassInputs& inputs, PassContext& context);
};

class OutputPass {
public:
	void addToFrameGraph(FrameGraph& graph, OutputPassInputs inputs);

private:
	void record(const OutputPassInputs& inputs, PassContext& context);
};

} // namespace eos::render
