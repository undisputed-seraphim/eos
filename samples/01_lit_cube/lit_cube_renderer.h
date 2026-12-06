#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/context.h"
#include "eos/gpu/pipeline_cache.h"
#include "eos/gpu/stats.h"
#include "eos/gpu/upload_ring.h"
#include "eos/material/package.h"
#include "eos/render/frame_graph.h"

namespace eos::samples {

// M1 material-renderer validation: a lit cube with a reflection-driven material
// bind group, a depth/normal/ID prepass, 4x MSAA forward rendering and an
// explicit output transform.
class LitCubeRenderer {
public:
	LitCubeRenderer() = default;
	~LitCubeRenderer() = default;
	LitCubeRenderer(const LitCubeRenderer&) = delete;
	LitCubeRenderer& operator=(const LitCubeRenderer&) = delete;

	Result<void> initialize(const gpu::Context& context);
	Result<void> prepare(wgpu::TextureFormat targetFormat);
	Result<void>
	render(const wgpu::TextureView& target, wgpu::TextureFormat targetFormat, uint32_t width, uint32_t height);

	[[nodiscard]] bool initialized() const noexcept { return device_ != nullptr; }
	[[nodiscard]] bool ready(wgpu::TextureFormat targetFormat) const;
	[[nodiscard]] const gpu::FrameStats& stats() const noexcept { return stats_; }

private:
	Result<void> requestMaterialPipelines();
	Result<void> requestOutputPipeline(wgpu::TextureFormat targetFormat);
	Result<void> ensureHdrBindGroup(const wgpu::TextureView& view);
	Result<void> updateFrameData(uint32_t width, uint32_t height);
	void renderPrepass(
		eos::render::PassContext& context,
		eos::render::TextureHandle normal,
		eos::render::TextureHandle id,
		eos::render::TextureHandle depth,
		const wgpu::RenderPipeline& pipeline);
	void renderForward(
		eos::render::PassContext& context,
		eos::render::TextureHandle color,
		eos::render::TextureHandle resolved,
		eos::render::TextureHandle depth,
		const wgpu::RenderPipeline& pipeline);
	void renderOutput(
		eos::render::PassContext& context,
		eos::render::TextureHandle target,
		const wgpu::RenderPipeline& pipeline);

	[[nodiscard]] static uint64_t outputPipelineKey(wgpu::TextureFormat format) noexcept {
		return kOutputPipelineBase + static_cast<uint64_t>(format);
	}

	static constexpr uint64_t kMaterialPipelineKey = 0x100;
	static constexpr uint64_t kPrepassPipelineKey = 0x101;
	static constexpr uint64_t kOutputPipelineBase = 0x200;

	wgpu::Device device_;
	wgpu::Queue queue_;

	eos::material::Library materialLibrary_;
	eos::material::Library outputLibrary_;
	eos::material::Library prepassLibrary_;
	const eos::material::MaterialDesc* material_ = nullptr;

	std::array<wgpu::ShaderModule, 2> materialVertexModules_{};
	std::array<wgpu::ShaderModule, 2> materialFragmentModules_{};
	wgpu::ShaderModule outputVertexModule_;
	wgpu::ShaderModule outputFragmentModule_;
	wgpu::ShaderModule prepassVertexModule_;
	wgpu::ShaderModule prepassFragmentModule_;

	wgpu::BindGroupLayout viewLayout_;
	wgpu::BindGroupLayout emptyLayout_;
	wgpu::BindGroupLayout materialLayout_;
	wgpu::BindGroupLayout objectLayout_;
	wgpu::BindGroupLayout prepassViewLayout_;
	wgpu::BindGroupLayout prepassObjectLayout_;
	wgpu::BindGroupLayout outputGroup0Layout_;
	wgpu::BindGroupLayout outputGroup1Layout_;

	wgpu::PipelineLayout materialPipelineLayout_;
	wgpu::PipelineLayout prepassPipelineLayout_;
	wgpu::PipelineLayout outputPipelineLayout_;

	eos::gpu::PipelineCache pipelines_;
	eos::gpu::UploadRing upload_;
	eos::gpu::FrameStats stats_;

	wgpu::Buffer vertexBuffer_;
	wgpu::Buffer indexBuffer_;
	wgpu::Buffer objectBuffer_;
	wgpu::Buffer viewBuffer_;
	wgpu::Buffer materialBuffer_;
	wgpu::Buffer outputBuffer_;

	wgpu::Texture baseColorTexture_;
	wgpu::TextureView baseColorView_;
	wgpu::Sampler baseColorSampler_;
	wgpu::Sampler hdrSampler_;

	wgpu::BindGroup viewBindGroup_;
	wgpu::BindGroup materialBindGroup_;
	wgpu::BindGroup objectBindGroup_;
	wgpu::BindGroup outputParamsBindGroup_;

	wgpu::TextureView hdrView_;
	wgpu::BindGroup hdrBindGroup_;

	eos::render::FrameGraph frameGraph_;
	std::vector<wgpu::TextureFormat> requestedOutputFormats_;
	bool materialPipelinesRequested_ = false;
};

} // namespace eos::samples
