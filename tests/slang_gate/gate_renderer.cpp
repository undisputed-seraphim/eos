#include "gate_renderer.h"

#include <array>
#include <cstring>
#include <string>
#include <string_view>

#include "eos/core/log.h"
#include "slang_gate_generated.h"

namespace eos::slang_gate {
namespace {

constexpr const char* kLogger = "eos.slang_gate";

constexpr wgpu::ShaderStage operator|(wgpu::ShaderStage a, wgpu::ShaderStage b) {
	return static_cast<wgpu::ShaderStage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr wgpu::BufferUsage operator|(wgpu::BufferUsage a, wgpu::BufferUsage b) {
	return static_cast<wgpu::BufferUsage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

constexpr wgpu::TextureUsage operator|(wgpu::TextureUsage a, wgpu::TextureUsage b) {
	return static_cast<wgpu::TextureUsage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

void putFloat(std::array<uint8_t, kParamsSize>& data, uint32_t offset, float value) {
	std::memcpy(data.data() + offset, &value, sizeof(value));
}

void putVec3(std::array<uint8_t, kParamsSize>& data, uint32_t offset, float x, float y, float z) {
	putFloat(data, offset + 0, x);
	putFloat(data, offset + 4, y);
	putFloat(data, offset + 8, z);
}

void putVec4(std::array<uint8_t, kParamsSize>& data, uint32_t offset, float x, float y, float z, float w) {
	putFloat(data, offset + 0, x);
	putFloat(data, offset + 4, y);
	putFloat(data, offset + 8, z);
	putFloat(data, offset + 12, w);
}

} // namespace

wgpu::ShaderModule GateRenderer::makeModule(const char* label, std::string_view wgsl) const {
	wgpu::ShaderSourceWGSL source{};
	source.code = wgsl;
	wgpu::ShaderModuleDescriptor descriptor{};
	descriptor.label = label;
	descriptor.nextInChain = &source;
	return device_.CreateShaderModule(&descriptor);
}

Result<void> GateRenderer::initialize(const gpu::Context& context) {
	if (!context.ready()) {
		return makeError("gate renderer needs a ready context", "eos.slang_gate");
	}
	device_ = context.device();
	queue_ = context.queue();

	for (uint32_t variant = 0; variant < 2; ++variant) {
		vertexModules_[variant] = makeModule("slang gate vertex", kVertexWgsl[variant]);
		fragmentModules_[variant] = makeModule("slang gate fragment", kFragmentWgsl[variant]);
	}

	{
		wgpu::BindGroupLayoutEntry entries[3] = {};
		entries[0].binding = kParamsBinding;
		entries[0].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
		entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
		entries[0].buffer.hasDynamicOffset = false;
		entries[0].buffer.minBindingSize = kParamsSize;

		entries[1].binding = kTextureBinding;
		entries[1].visibility = wgpu::ShaderStage::Fragment;
		entries[1].texture.sampleType = wgpu::TextureSampleType::Float;
		entries[1].texture.viewDimension = wgpu::TextureViewDimension::e2D;

		entries[2].binding = kSamplerBinding;
		entries[2].visibility = wgpu::ShaderStage::Fragment;
		entries[2].sampler.type = wgpu::SamplerBindingType::Filtering;

		wgpu::BindGroupLayoutDescriptor descriptor{};
		descriptor.label = "slang gate bind group layout";
		descriptor.entryCount = 3;
		descriptor.entries = entries;
		bindGroupLayout_ = device_.CreateBindGroupLayout(&descriptor);

		wgpu::BindGroupLayoutDescriptor emptyDescriptor{};
		emptyDescriptor.label = "slang gate empty group";
		emptyDescriptor.entryCount = 0;
		emptyLayout_ = device_.CreateBindGroupLayout(&emptyDescriptor);

		const wgpu::BindGroupLayout layouts[3] = {emptyLayout_, emptyLayout_, bindGroupLayout_};
		wgpu::PipelineLayoutDescriptor pipelineDescriptor{};
		pipelineDescriptor.label = "slang gate pipeline layout";
		pipelineDescriptor.bindGroupLayoutCount = 3;
		pipelineDescriptor.bindGroupLayouts = layouts;
		pipelineLayout_ = device_.CreatePipelineLayout(&pipelineDescriptor);
	}

	{
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = "slang gate params";
		descriptor.size = kParamsSize;
		descriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
		paramsBuffer_ = device_.CreateBuffer(&descriptor);

		std::array<uint8_t, kParamsSize> data{};

		// viewProj: identity, column-major.
		constexpr float identity[16] = {
			1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
		std::memcpy(data.data() + kViewProjOffset, identity, sizeof(identity));

		putVec3(data, kKeyDirectionOffset, 0.3f, 0.7f, 0.6f);
		putVec3(data, kKeyColorOffset, 1.0f, 0.9f, 0.8f);
		putFloat(data, kKeyIntensityOffset, 1.0f);
		putVec4(data, kBaseColorOffset, 0.1f, 0.1f, 0.12f, 1.0f);
		putFloat(data, kResolutionOffset + 0, 256.0f);
		putFloat(data, kResolutionOffset + 4, 256.0f);
		putFloat(data, kTimeOffset, 0.0f);
		const uint32_t mode = 0;
		std::memcpy(data.data() + kModeOffset, &mode, sizeof(mode));

		queue_.WriteBuffer(paramsBuffer_, 0, data.data(), data.size());
	}

	{
		constexpr uint32_t kSize = 4;
		std::array<uint8_t, kSize * kSize * 4> pixels{};
		for (uint32_t y = 0; y < kSize; ++y) {
			for (uint32_t x = 0; x < kSize; ++x) {
				const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
				pixels[index + 0] = static_cast<uint8_t>(x * 64 + 32);
				pixels[index + 1] = static_cast<uint8_t>(y * 64 + 32);
				pixels[index + 2] = static_cast<uint8_t>(((x + y) % 2) * 128 + 64);
				pixels[index + 3] = 255;
			}
		}

		wgpu::TextureDescriptor descriptor{};
		descriptor.label = "slang gate texture";
		descriptor.size = {kSize, kSize, 1};
		descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
		descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
		texture_ = device_.CreateTexture(&descriptor);

		wgpu::TexelCopyTextureInfo destination{};
		destination.texture = texture_;
		destination.aspect = wgpu::TextureAspect::All;
		wgpu::TexelCopyBufferLayout layout{};
		layout.bytesPerRow = kSize * 4;
		layout.rowsPerImage = kSize;
		wgpu::Extent3D extent{kSize, kSize, 1};
		queue_.WriteTexture(&destination, pixels.data(), pixels.size(), &layout, &extent);
	}

	{
		wgpu::SamplerDescriptor descriptor{};
		descriptor.label = "slang gate sampler";
		descriptor.addressModeU = wgpu::AddressMode::ClampToEdge;
		descriptor.addressModeV = wgpu::AddressMode::ClampToEdge;
		descriptor.addressModeW = wgpu::AddressMode::ClampToEdge;
		descriptor.magFilter = wgpu::FilterMode::Nearest;
		descriptor.minFilter = wgpu::FilterMode::Nearest;
		descriptor.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
		descriptor.lodMinClamp = 0.0f;
		descriptor.lodMaxClamp = 0.0f;
		sampler_ = device_.CreateSampler(&descriptor);
	}

	{
		wgpu::BindGroupEntry entries[3] = {};
		entries[0].binding = kParamsBinding;
		entries[0].buffer = paramsBuffer_;
		entries[0].offset = 0;
		entries[0].size = kParamsSize;

		entries[1].binding = kTextureBinding;
		entries[1].textureView = texture_.CreateView();

		entries[2].binding = kSamplerBinding;
		entries[2].sampler = sampler_;

		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "slang gate bind group";
		descriptor.layout = bindGroupLayout_;
		descriptor.entryCount = 3;
		descriptor.entries = entries;
		bindGroup_ = device_.CreateBindGroup(&descriptor);
	}

	EOS_LOG_INFO(kLogger, "initialized (params {} bytes, group {})", kParamsSize, kBindGroup);
	return {};
}

Result<void> GateRenderer::ensurePipelines(wgpu::TextureFormat format, float gainValue) {
	if (pipelineFormat_ == format && pipelineGain_ == gainValue && pipelines_[0]) {
		return {};
	}

	// Slang emits `@id(0) override kGain_0`; WebGPU keys an override with @id
	// by its decimal id, not by the mangled WGSL name.
	const std::string gainKey = std::to_string(kGainOverrideId);
	wgpu::ConstantEntry gain{};
	gain.key = std::string_view(gainKey);
	gain.value = gainValue;

	for (uint32_t variant = 0; variant < 2; ++variant) {
		wgpu::ColorTargetState target{};
		target.format = format;

		wgpu::FragmentState fragment{};
		fragment.module = fragmentModules_[variant];
		fragment.entryPoint = "fsMain";
		fragment.constantCount = 1;
		fragment.constants = &gain;
		fragment.targetCount = 1;
		fragment.targets = &target;

		wgpu::RenderPipelineDescriptor descriptor{};
		descriptor.label = "slang gate pipeline";
		descriptor.layout = pipelineLayout_;
		descriptor.vertex.module = vertexModules_[variant];
		descriptor.vertex.entryPoint = "vsMain";
		descriptor.vertex.bufferCount = 0;
		descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
		descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
		descriptor.primitive.cullMode = wgpu::CullMode::None;
		descriptor.multisample.count = 1;
		descriptor.fragment = &fragment;
		pipelines_[variant] = device_.CreateRenderPipeline(&descriptor);
	}
	pipelineFormat_ = format;
	pipelineGain_ = gainValue;
	return {};
}

Result<void> GateRenderer::render(
	uint32_t variant,
	const wgpu::TextureView& target,
	wgpu::TextureFormat format,
	uint32_t width,
	uint32_t height,
	float gain) {
	(void)width;
	(void)height;
	if (!device_ || !target) {
		return makeError("gate renderer is not initialized", "eos.slang_gate");
	}
	if (variant > 1) {
		return makeError("gate variant must be 0 or 1", "eos.slang_gate");
	}
	if (auto result = ensurePipelines(format, gain); !result) {
		return result;
	}

	wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
	wgpu::RenderPassColorAttachment attachment{};
	attachment.view = target;
	attachment.loadOp = wgpu::LoadOp::Clear;
	attachment.storeOp = wgpu::StoreOp::Store;
	attachment.clearValue = {0.0, 0.0, 0.0, 1.0};

	wgpu::RenderPassDescriptor passDescriptor{};
	passDescriptor.label = "slang gate pass";
	passDescriptor.colorAttachmentCount = 1;
	passDescriptor.colorAttachments = &attachment;

	wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDescriptor);
	pass.SetPipeline(pipelines_[variant]);
	pass.SetBindGroup(kBindGroup, bindGroup_);
	pass.Draw(3);
	pass.End();

	wgpu::CommandBuffer commands = encoder.Finish();
	queue_.Submit(1, &commands);
	return {};
}

} // namespace eos::slang_gate
