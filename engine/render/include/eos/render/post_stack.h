#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/pipeline_cache.h"
#include "eos/gpu/stats.h"
#include "eos/material/package.h"
#include "eos/render/edge_group_registry.h"
#include "eos/render/frame_data.h"
#include "eos/render/frame_graph.h"
#include "eos/render/fullscreen_pass.h"
#include "eos/render/pipeline_desc.h"
#include "eos/render/renderer_config.h"
#include "eos/render/view.h"

namespace eos::gpu {
class UploadRing;
}

namespace eos::render {

struct PostFramePasses {
	FrameTextureHandle edgeMask;
};

struct PostFrameInputs {
	uint32_t width = 0;
	uint32_t height = 0;
	const View* view = nullptr;
	FrameTextureHandle hdrResolved;
	FrameTextureHandle finalTarget;
	FrameTextureHandle prepassDepth;
	FrameTextureHandle prepassNormal;
	FrameTextureHandle prepassId;
	const EdgeGroupRegistry* edgeGroups = nullptr;
	eos::gpu::FrameStats* stats = nullptr;
};

// Owns the fullscreen post-pass set, buffers, bind groups and frame-graph
// wiring for screen-space edges, dual-filter bloom and output transform.
class PostStack {
public:
	PostStack() = default;
	~PostStack() = default;
	PostStack(const PostStack&) = delete;
	PostStack& operator=(const PostStack&) = delete;

	[[nodiscard]] Result<void> initialize(wgpu::Device device, const RendererConfig& config, uint32_t passParamsStride);
	void release() noexcept;

	void beginFrame() noexcept;

	[[nodiscard]] bool ownsLibrary(std::string_view name) const noexcept;
	[[nodiscard]] Result<void> replaceLibrary(
		eos::material::Library library,
		PipelineRegistry& registry,
		eos::gpu::PipelineCache& pipelines,
		wgpu::TextureFormat preparedFormat);

	[[nodiscard]] Result<void>
	requestPipelines(wgpu::TextureFormat format, PipelineRegistry& registry, eos::gpu::PipelineCache& pipelines);
	[[nodiscard]] bool
	ready(wgpu::TextureFormat targetFormat, const eos::gpu::PipelineCache& pipelines, bool requireEdges) const noexcept;
	[[nodiscard]] bool ready(
		const View& view,
		wgpu::TextureFormat targetFormat,
		const eos::gpu::PipelineCache& pipelines,
		bool requireEdges) const noexcept;

	[[nodiscard]] Result<void> updateFrameData(
		const View& view,
		uint32_t width,
		uint32_t height,
		const EdgeGroupRegistry& edgeGroups,
		eos::gpu::UploadRing& upload);

	// Edge-mask consumes the prepass targets and may be declared before the
	// forward pass so its transient lifetime does not overlap later post targets.
	[[nodiscard]] Result<PostFramePasses>
	addPrepassPasses(FrameGraph& graph, const PostFrameInputs& inputs, const eos::gpu::PipelineCache& pipelines);
	[[nodiscard]] Result<void> addPasses(
		FrameGraph& graph,
		const PostFrameInputs& inputs,
		const PostFramePasses& passes,
		const eos::gpu::PipelineCache& pipelines);

	[[nodiscard]] bool edgesConfigured() const noexcept;
	[[nodiscard]] bool edgesActive(const EdgeGroupRegistry& edgeGroups) const noexcept;
	[[nodiscard]] PipelineRef preparedPipeline(FullscreenPassId id) const noexcept {
		return preparedPostPipelines_[static_cast<size_t>(id)];
	}
	[[nodiscard]] size_t bindGroupCacheSize(FullscreenPassId id, uint32_t group) const noexcept {
		return postPasses_[static_cast<size_t>(id)].cachedBindGroupCount(group);
	}
	[[nodiscard]] uint32_t bindGroupCacheCapacity(FullscreenPassId id) const noexcept {
		return postPasses_[static_cast<size_t>(id)].maxCachedBindGroupsPerGroup();
	}

private:
	[[nodiscard]] Result<void> requestPipeline(
		FullscreenPassId id,
		wgpu::TextureFormat format,
		PipelineRegistry& registry,
		eos::gpu::PipelineCache& pipelines);
	[[nodiscard]] Result<wgpu::RenderPipeline>
	requirePipeline(FullscreenPassId id, const char* name, const eos::gpu::PipelineCache& pipelines) const;
	[[nodiscard]] Result<void> ensureEdgeGroupBuffer(uint32_t count);
	[[nodiscard]] Result<wgpu::BindGroup> configuredBindGroup(
		FullscreenPassId id,
		uint32_t group,
		const FullscreenPassBindings& bindings,
		eos::gpu::FrameStats* stats);

	wgpu::Device device_;
	std::array<FullscreenPass, kFullscreenPassCount> postPasses_{};
	std::array<PipelineRef, kFullscreenPassCount> preparedPostPipelines_{};
	wgpu::Sampler hdrSampler_;
	wgpu::Buffer outputBuffer_;
	wgpu::Buffer bloomParamsBuffer_;
	uint32_t bloomParamsStride_ = 0;
	wgpu::Buffer edgeParamsBuffer_;
	wgpu::Buffer edgeGroupBuffer_;
	uint32_t edgeGroupCapacity_ = 0;
	std::vector<EdgeGroupParams> edgeGroupData_;
};

} // namespace eos::render
