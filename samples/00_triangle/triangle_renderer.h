#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/context.h"
#include "eos/render/frame_graph.h"

namespace eos::samples {

// Triangle renderer: hand-written WGSL, one scene pass into a linear HDR target and an
// explicit sRGB output-transform pass into a non-sRGB target. The passes run
// through the frame graph so the resource/culling path is exercised.
class TriangleRenderer {
public:
	TriangleRenderer() = default;
	~TriangleRenderer() = default;
	TriangleRenderer(const TriangleRenderer&) = delete;
	TriangleRenderer& operator=(const TriangleRenderer&) = delete;

	Result<void> initialize(const gpu::Context& context);
	void shutdown();

	Result<void>
	render(const wgpu::TextureView& target, wgpu::TextureFormat targetFormat, uint32_t width, uint32_t height);

	[[nodiscard]] bool initialized() const noexcept { return device_ != nullptr; }

private:
	Result<void> ensureOutputPipeline(wgpu::TextureFormat format);
	Result<void> ensureSceneBindGroup(const wgpu::TextureView& view);
	wgpu::ShaderModule makeModule(const char* label, const char* wgsl) const;

	wgpu::Device device_;
	wgpu::Queue queue_;
	wgpu::Buffer vertexBuffer_;
	wgpu::ShaderModule sceneModule_;
	wgpu::ShaderModule outputModule_;
	wgpu::PipelineLayout scenePipelineLayout_;
	wgpu::RenderPipeline scenePipeline_;
	wgpu::BindGroupLayout outputBindGroupLayout_;
	wgpu::PipelineLayout outputPipelineLayout_;
	wgpu::RenderPipeline outputPipeline_;
	wgpu::TextureFormat outputFormat_ = wgpu::TextureFormat::Undefined;
	wgpu::TextureView sceneView_;
	wgpu::BindGroup sceneBindGroup_;
	eos::render::FrameGraph frameGraph_;
};

} // namespace eos::samples
