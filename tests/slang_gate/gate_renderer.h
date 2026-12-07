#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/context.h"

namespace eos::slang_gate {

// Renders the M0.9 Slang gate shader. The bind-group layout and uniform offsets
// come from slang_gate_generated.h, which run_gate.py produces from Slang
// reflection.
class GateRenderer {
public:
	Result<void> initialize(const gpu::Context& context);

	Result<void> render(
		uint32_t variant,
		const wgpu::TextureView& target,
		wgpu::TextureFormat format,
		uint32_t width,
		uint32_t height,
		float gain = 1.0f);

private:
	Result<void> ensurePipelines(wgpu::TextureFormat format, float gain);
	wgpu::ShaderModule makeModule(const char* label, std::string_view wgsl) const;

	wgpu::Device device_;
	wgpu::Queue queue_;
	std::array<wgpu::ShaderModule, 2> vertexModules_{};
	std::array<wgpu::ShaderModule, 2> fragmentModules_{};
	std::array<wgpu::RenderPipeline, 2> pipelines_{};
	wgpu::TextureFormat pipelineFormat_ = wgpu::TextureFormat::Undefined;
	float pipelineGain_ = 1.0f;
	wgpu::BindGroupLayout emptyLayout_;
	wgpu::BindGroupLayout bindGroupLayout_;
	wgpu::PipelineLayout pipelineLayout_;
	wgpu::Buffer paramsBuffer_;
	wgpu::Texture texture_;
	wgpu::Sampler sampler_;
	wgpu::BindGroup bindGroup_;
};

} // namespace eos::slang_gate
