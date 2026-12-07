#include "triangle_renderer.h"

#include <array>
#include <cstddef>

#include "eos/core/log.h"

namespace eos::samples {
namespace {

constexpr const char* kLogger = "eos.samples.triangle";

struct Vertex {
	float position[2];
	float color[3];
};

constexpr std::array<Vertex, 3> kVertices{{
	{{0.0f, 0.65f}, {0.90f, 0.22f, 0.18f}},
	{{0.65f, -0.55f}, {0.18f, 0.86f, 0.28f}},
	{{-0.65f, -0.55f}, {0.18f, 0.30f, 0.90f}},
}};

constexpr const char* kSceneWgsl = R"wgsl(
struct VertexOut {
  @builtin(position) position: vec4<f32>,
  @location(0) color: vec3<f32>,
};

@vertex
fn vs_main(@location(0) position: vec2<f32>, @location(1) color: vec3<f32>) -> VertexOut {
  var out: VertexOut;
  out.position = vec4<f32>(position, 0.0, 1.0);
  out.color = color;
  return out;
}

@fragment
fn fs_main(in: VertexOut) -> @location(0) vec4<f32> {
  return vec4<f32>(in.color, 1.0);
}
)wgsl";

constexpr const char* kOutputWgsl = R"wgsl(
struct VertexOut {
  @builtin(position) position: vec4<f32>,
};

@vertex
fn vs_main(@builtin(vertex_index) index: u32) -> VertexOut {
  var positions = array<vec2<f32>, 3>(
    vec2<f32>(-1.0, -1.0),
    vec2<f32>( 3.0, -1.0),
    vec2<f32>(-1.0,  3.0));
  var out: VertexOut;
  out.position = vec4<f32>(positions[index], 0.0, 1.0);
  return out;
}

@group(0) @binding(0) var scene: texture_2d<f32>;

fn srgb_encode(c: vec3<f32>) -> vec3<f32> {
  let low = c * 12.92;
  let high = 1.055 * pow(max(c, vec3<f32>(0.0)), vec3<f32>(1.0 / 2.4)) - 0.055;
  return select(high, low, c <= vec3<f32>(0.0031308));
}

@fragment
fn fs_main(in: VertexOut) -> @location(0) vec4<f32> {
  let coord = vec2<i32>(floor(in.position.xy));
  let linear = textureLoad(scene, coord, 0).rgb;
  return vec4<f32>(srgb_encode(linear), 1.0);
}
)wgsl";

constexpr wgpu::BufferUsage operator|(wgpu::BufferUsage a, wgpu::BufferUsage b) {
	return static_cast<wgpu::BufferUsage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

constexpr wgpu::TextureUsage operator|(wgpu::TextureUsage a, wgpu::TextureUsage b) {
	return static_cast<wgpu::TextureUsage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

} // namespace

wgpu::ShaderModule TriangleRenderer::makeModule(const char* label, const char* wgsl) const {
	wgpu::ShaderSourceWGSL source{};
	source.code = wgsl;
	wgpu::ShaderModuleDescriptor descriptor{};
	descriptor.label = label;
	descriptor.nextInChain = &source;
	return device_.CreateShaderModule(&descriptor);
}

void TriangleRenderer::shutdown() {
	outputBindGroupLayout_ = {};
	outputPipelineLayout_ = {};
	outputPipeline_ = {};
	outputFormat_ = wgpu::TextureFormat::Undefined;
	sceneBindGroup_ = {};
	sceneView_ = {};
	sceneTexture_ = {};
	scenePipelineLayout_ = {};
	scenePipeline_ = {};
	outputModule_ = {};
	sceneModule_ = {};
	vertexBuffer_ = {};
	width_ = 0;
	height_ = 0;
	queue_ = nullptr;
	device_ = nullptr;
}

Result<void> TriangleRenderer::initialize(const gpu::Context& context) {
	if (!context.ready()) {
		return makeError("cannot initialize a renderer without a ready context", "eos.samples.triangle");
	}
	device_ = context.device();
	queue_ = context.queue();

	wgpu::BufferDescriptor bufferDescriptor{};
	bufferDescriptor.label = "triangle vertices";
	bufferDescriptor.size = sizeof(kVertices);
	bufferDescriptor.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
	vertexBuffer_ = device_.CreateBuffer(&bufferDescriptor);
	queue_.WriteBuffer(vertexBuffer_, 0, kVertices.data(), sizeof(kVertices));

	sceneModule_ = makeModule("triangle scene", kSceneWgsl);
	outputModule_ = makeModule("triangle output transform", kOutputWgsl);

	{
		wgpu::PipelineLayoutDescriptor layoutDescriptor{};
		layoutDescriptor.label = "triangle scene layout";
		scenePipelineLayout_ = device_.CreatePipelineLayout(&layoutDescriptor);
	}

	{
		wgpu::VertexAttribute attributes[2] = {};
		attributes[0].format = wgpu::VertexFormat::Float32x2;
		attributes[0].offset = offsetof(Vertex, position);
		attributes[0].shaderLocation = 0;
		attributes[1].format = wgpu::VertexFormat::Float32x3;
		attributes[1].offset = offsetof(Vertex, color);
		attributes[1].shaderLocation = 1;

		wgpu::VertexBufferLayout vertexLayout{};
		vertexLayout.stepMode = wgpu::VertexStepMode::Vertex;
		vertexLayout.arrayStride = sizeof(Vertex);
		vertexLayout.attributeCount = 2;
		vertexLayout.attributes = attributes;

		wgpu::ColorTargetState target{};
		target.format = wgpu::TextureFormat::RGBA16Float;

		wgpu::FragmentState fragment{};
		fragment.module = sceneModule_;
		fragment.entryPoint = "fs_main";
		fragment.targetCount = 1;
		fragment.targets = &target;

		wgpu::RenderPipelineDescriptor descriptor{};
		descriptor.label = "triangle scene pipeline";
		descriptor.layout = scenePipelineLayout_;
		descriptor.vertex.module = sceneModule_;
		descriptor.vertex.entryPoint = "vs_main";
		descriptor.vertex.bufferCount = 1;
		descriptor.vertex.buffers = &vertexLayout;
		descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
		descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
		descriptor.primitive.cullMode = wgpu::CullMode::None;
		descriptor.multisample.count = 1;
		descriptor.fragment = &fragment;
		scenePipeline_ = device_.CreateRenderPipeline(&descriptor);
	}

	{
		wgpu::BindGroupLayoutEntry entry{};
		entry.binding = 0;
		entry.visibility = wgpu::ShaderStage::Fragment;
		entry.texture.sampleType = wgpu::TextureSampleType::UnfilterableFloat;
		entry.texture.viewDimension = wgpu::TextureViewDimension::e2D;

		wgpu::BindGroupLayoutDescriptor layoutDescriptor{};
		layoutDescriptor.label = "triangle output bind group layout";
		layoutDescriptor.entryCount = 1;
		layoutDescriptor.entries = &entry;
		outputBindGroupLayout_ = device_.CreateBindGroupLayout(&layoutDescriptor);

		wgpu::PipelineLayoutDescriptor pipelineDescriptor{};
		pipelineDescriptor.label = "triangle output pipeline layout";
		pipelineDescriptor.bindGroupLayoutCount = 1;
		pipelineDescriptor.bindGroupLayouts = &outputBindGroupLayout_;
		outputPipelineLayout_ = device_.CreatePipelineLayout(&pipelineDescriptor);
	}

	EOS_LOG_DEBUG(kLogger, "initialized ({} bytes of vertex data)", sizeof(kVertices));
	return {};
}

Result<void> TriangleRenderer::ensureSize(uint32_t width, uint32_t height) {
	if (width == 0 || height == 0) {
		return makeError("triangle target has zero size", "eos.samples.triangle");
	}
	if (sceneTexture_ && width == width_ && height == height_) {
		return {};
	}

	wgpu::TextureDescriptor descriptor{};
	descriptor.label = "triangle linear color";
	descriptor.size = {width, height, 1};
	descriptor.format = wgpu::TextureFormat::RGBA16Float;
	descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
	sceneTexture_ = device_.CreateTexture(&descriptor);
	sceneView_ = sceneTexture_.CreateView();

	wgpu::BindGroupEntry entry{};
	entry.binding = 0;
	entry.textureView = sceneView_;

	wgpu::BindGroupDescriptor bindGroupDescriptor{};
	bindGroupDescriptor.label = "triangle output bind group";
	bindGroupDescriptor.layout = outputBindGroupLayout_;
	bindGroupDescriptor.entryCount = 1;
	bindGroupDescriptor.entries = &entry;
	sceneBindGroup_ = device_.CreateBindGroup(&bindGroupDescriptor);

	width_ = width;
	height_ = height;
	return {};
}

Result<void> TriangleRenderer::ensureOutputPipeline(wgpu::TextureFormat format) {
	if (outputPipeline_ && outputFormat_ == format) {
		return {};
	}

	wgpu::ColorTargetState target{};
	target.format = format;

	wgpu::FragmentState fragment{};
	fragment.module = outputModule_;
	fragment.entryPoint = "fs_main";
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "triangle output pipeline";
	descriptor.layout = outputPipelineLayout_;
	descriptor.vertex.module = outputModule_;
	descriptor.vertex.entryPoint = "vs_main";
	descriptor.vertex.bufferCount = 0;
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;

	outputPipeline_ = device_.CreateRenderPipeline(&descriptor);
	outputFormat_ = format;
	EOS_LOG_DEBUG(kLogger, "created output pipeline for format {}", static_cast<int>(format));
	return {};
}

Result<void> TriangleRenderer::render(
	const wgpu::TextureView& target,
	wgpu::TextureFormat targetFormat,
	uint32_t width,
	uint32_t height) {
	if (!device_) {
		return makeError("renderer is not initialized", "eos.samples.triangle");
	}
	if (!target) {
		return makeError("render target is null", "eos.samples.triangle");
	}
	if (auto result = ensureSize(width, height); !result) {
		return result;
	}
	if (auto result = ensureOutputPipeline(targetFormat); !result) {
		return result;
	}

	wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();

	{
		wgpu::RenderPassColorAttachment attachment{};
		attachment.view = sceneView_;
		attachment.loadOp = wgpu::LoadOp::Clear;
		attachment.storeOp = wgpu::StoreOp::Store;
		attachment.clearValue = {0.01, 0.01, 0.012, 1.0};

		wgpu::RenderPassDescriptor passDescriptor{};
		passDescriptor.label = "triangle scene pass";
		passDescriptor.colorAttachmentCount = 1;
		passDescriptor.colorAttachments = &attachment;

		wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDescriptor);
		pass.SetPipeline(scenePipeline_);
		pass.SetVertexBuffer(0, vertexBuffer_);
		pass.Draw(3);
		pass.End();
	}

	{
		wgpu::RenderPassColorAttachment attachment{};
		attachment.view = target;
		attachment.loadOp = wgpu::LoadOp::Clear;
		attachment.storeOp = wgpu::StoreOp::Store;
		attachment.clearValue = {0.0, 0.0, 0.0, 1.0};

		wgpu::RenderPassDescriptor passDescriptor{};
		passDescriptor.label = "triangle output pass";
		passDescriptor.colorAttachmentCount = 1;
		passDescriptor.colorAttachments = &attachment;

		wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDescriptor);
		pass.SetPipeline(outputPipeline_);
		pass.SetBindGroup(0, sceneBindGroup_);
		pass.Draw(3);
		pass.End();
	}

	wgpu::CommandBuffer commands = encoder.Finish();
	queue_.Submit(1, &commands);
	return {};
}

} // namespace eos::samples
