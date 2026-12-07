#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/context.h"

namespace eos::samples {

// M0 renderer: hand-written WGSL, one scene pass into a linear HDR target and an
// explicit sRGB output-transform pass into a non-sRGB target.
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
	Result<void> ensureSize(uint32_t width, uint32_t height);
	Result<void> ensureOutputPipeline(wgpu::TextureFormat format);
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
	wgpu::Texture sceneTexture_;
	wgpu::TextureView sceneView_;
	wgpu::BindGroup sceneBindGroup_;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
};

} // namespace eos::samples
