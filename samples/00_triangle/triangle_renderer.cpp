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
	scenePipelineLayout_ = {};
	scenePipeline_ = {};
	outputModule_ = {};
	sceneModule_ = {};
	vertexBuffer_ = {};
	frameGraph_ = eos::render::FrameGraph{};
	queue_ = nullptr;
	device_ = nullptr;
}

Result<void> TriangleRenderer::initialize(const gpu::Context& context) {
	if (!context.ready()) {
		return makeError("cannot initialize a renderer without a ready context", "eos.samples.triangle");
	}
	device_ = context.device();
	queue_ = context.queue();
	frameGraph_ = eos::render::FrameGraph(device_);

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

Result<void> TriangleRenderer::ensureSceneBindGroup(const wgpu::TextureView& view) {
	if (!view)
		return makeError("triangle scene view is null", "eos.samples.triangle");
	if (sceneBindGroup_ && sceneView_.Get() == view.Get())
		return {};

	sceneView_ = view;
	wgpu::BindGroupEntry entry{};
	entry.binding = 0;
	entry.textureView = sceneView_;

	wgpu::BindGroupDescriptor bindGroupDescriptor{};
	bindGroupDescriptor.label = "triangle output bind group";
	bindGroupDescriptor.layout = outputBindGroupLayout_;
	bindGroupDescriptor.entryCount = 1;
	bindGroupDescriptor.entries = &entry;
	sceneBindGroup_ = device_.CreateBindGroup(&bindGroupDescriptor);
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
	if (width == 0 || height == 0) {
		return makeError("triangle target has zero size", "eos.samples.triangle");
	}
	if (auto result = ensureOutputPipeline(targetFormat); !result) {
		return result;
	}

	frameGraph_.beginFrame();

	eos::render::TextureDesc sceneDescriptor{};
	sceneDescriptor.label = "triangle linear color";
	sceneDescriptor.format = wgpu::TextureFormat::RGBA16Float;
	sceneDescriptor.width = width;
	sceneDescriptor.height = height;
	const eos::render::FrameTextureHandle scene = frameGraph_.createTexture(1, sceneDescriptor);
	const eos::render::FrameTextureHandle output = frameGraph_.importTexture(2, {}, target, "triangle output");

	frameGraph_.addPass("triangle scene").write(scene).execute([this, scene](eos::render::PassContext& context) {
		wgpu::RenderPassColorAttachment attachment{};
		attachment.view = context.view(scene);
		attachment.loadOp = wgpu::LoadOp::Clear;
		attachment.storeOp = wgpu::StoreOp::Store;
		attachment.clearValue = {0.01, 0.01, 0.012, 1.0};

		wgpu::RenderPassDescriptor passDescriptor{};
		passDescriptor.label = "triangle scene pass";
		passDescriptor.colorAttachmentCount = 1;
		passDescriptor.colorAttachments = &attachment;

		wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&passDescriptor);
		pass.SetPipeline(scenePipeline_);
		pass.SetVertexBuffer(0, vertexBuffer_);
		pass.Draw(3);
		pass.End();
	});

	frameGraph_.addPass("triangle output")
		.read(scene)
		.write(output)
		.execute([this, output](eos::render::PassContext& context) {
			wgpu::RenderPassColorAttachment attachment{};
			attachment.view = context.view(output);
			attachment.loadOp = wgpu::LoadOp::Clear;
			attachment.storeOp = wgpu::StoreOp::Store;
			attachment.clearValue = {0.0, 0.0, 0.0, 1.0};

			wgpu::RenderPassDescriptor passDescriptor{};
			passDescriptor.label = "triangle output pass";
			passDescriptor.colorAttachmentCount = 1;
			passDescriptor.colorAttachments = &attachment;

			wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&passDescriptor);
			pass.SetPipeline(outputPipeline_);
			pass.SetBindGroup(0, sceneBindGroup_);
			pass.Draw(3);
			pass.End();
		});

	frameGraph_.compile();
	if (auto result = ensureSceneBindGroup(frameGraph_.textureView(scene)); !result) {
		return result;
	}
	wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
	frameGraph_.execute(encoder);
	wgpu::CommandBuffer commands = encoder.Finish();
	queue_.Submit(1, &commands);
	return {};
}

} // namespace eos::samples
