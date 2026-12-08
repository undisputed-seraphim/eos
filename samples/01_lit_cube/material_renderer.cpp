#include "material_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

#include "eos/core/log.h"
#include "eos/core/math.h"
#include "lit_default_material.h"
#include "lit_output_material.h"
#include "lit_prepass_material.h"

namespace eos::samples {

namespace {

constexpr const char* kLogger = "eos.samples.lit_cube";

constexpr MeshVertex kCubeVertices[] = {
	// +Z
	{{-0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
	{{0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
	{{0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
	{{-0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}},
	// -Z
	{{0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}},
	{{-0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}},
	{{-0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}},
	{{0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}},
	// +X
	{{0.5f, -0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}},
	{{0.5f, -0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}},
	{{0.5f, 0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f}},
	{{0.5f, 0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f}},
	// -X
	{{-0.5f, -0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}},
	{{-0.5f, -0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}},
	{{-0.5f, 0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 1.0f}},
	{{-0.5f, 0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f}},
	// +Y
	{{-0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
	{{0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}},
	{{0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}},
	{{-0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}},
	// -Y
	{{-0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}},
	{{0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f}},
	{{0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}, {1.0f, 1.0f}},
	{{-0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
};

constexpr uint16_t kCubeIndices[] = {
	0,	1,	2,	0,	2,	3,	4,	5,	6,	4,	6,	7,	8,	9,	10, 8,	10, 11,
	12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23,
};

struct ViewParams {
	eos::math::Mat4f viewProj;
	eos::math::Vec4f lightDirIntensity;
	eos::math::Vec4f lightColor;
	eos::math::Vec4f cameraPosExposure;
	eos::math::Vec4f ambient;
};

struct OutputParams {
	float exposure = 0.0f;
	uint32_t tonemap = 1;
	float pad0 = 0.0f;
	float pad1 = 0.0f;
};

static_assert(sizeof(ViewParams) == 128);

[[nodiscard]] uint64_t materialUniformSize(const eos::material::MaterialDesc& material) noexcept {
	uint64_t size = 0;
	for (const eos::material::BindingDesc& binding : material.bindings) {
		if (binding.group == 2 && binding.kind == eos::material::BindingKind::UniformBuffer)
			size = std::max(size, binding.minBindingSize);
	}
	return std::max<uint64_t>(size, sizeof(eos::math::Vec4f));
}
static_assert(sizeof(OutputParams) == 16);
static_assert(offsetof(ViewParams, lightDirIntensity) == 64);
static_assert(offsetof(ViewParams, lightColor) == 80);
static_assert(offsetof(ViewParams, cameraPosExposure) == 96);
static_assert(offsetof(ViewParams, ambient) == 112);

} // namespace

MeshData makeCubeMesh() {
	MeshData mesh;
	mesh.vertices.assign(std::begin(kCubeVertices), std::end(kCubeVertices));
	mesh.indices.assign(std::begin(kCubeIndices), std::end(kCubeIndices));
	return mesh;
}

std::vector<uint8_t> makeCheckerTexture() {
	constexpr uint32_t kSize = 16;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const bool light = ((x / 2) + (y / 2)) % 2 == 0;
			const uint8_t value = light ? 220 : 120;
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = value;
			pixels[index + 1] = value;
			pixels[index + 2] = value;
			pixels[index + 3] = 255;
		}
	}
	return pixels;
}

void configureCubeScene(eos::render::Scene& scene) {
	scene.clear();
	scene.camera.position = {1.9f, 1.3f, 2.4f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(60.0f);
	scene.camera.ev100 = 14.0f;
	scene.light.direction = {0.6f, 0.8f, 0.5f};
	scene.light.color = {1.0f, 0.96f, 0.9f};
	scene.light.illuminance = 100000.0f;

	const eos::render::Entity cube = scene.create();
	scene.transforms().setLocal(cube, eos::math::rotationMatrix(eos::math::fromEuler(0.55f, 0.25f, 0.0f)));
	scene.renderables().add(cube, {.mesh = 0, .material = 0});
}

Result<void> MaterialRenderer::initialize(const gpu::Context& context) {
	if (!context.ready())
		return makeError("cannot initialize a renderer without a ready context", "eos.samples.lit_cube");

	device_ = context.device();
	queue_ = context.queue();
	upload_ = eos::gpu::UploadRing(queue_, &stats_);
	frameGraph_ = eos::render::FrameGraph(device_);

	auto materialLibrary = eos::material::Library::fromJson(eos::generated::kLitDefaultMaterialJson);
	if (!materialLibrary)
		return makeError(materialLibrary.error().message, materialLibrary.error().code);
	materialLibrary_ = std::move(*materialLibrary);

	auto outputLibrary = eos::material::Library::fromJson(eos::generated::kLitOutputMaterialJson);
	if (!outputLibrary)
		return makeError(outputLibrary.error().message, outputLibrary.error().code);
	outputLibrary_ = std::move(*outputLibrary);

	auto prepassLibrary = eos::material::Library::fromJson(eos::generated::kLitPrepassMaterialJson);
	if (!prepassLibrary)
		return makeError(prepassLibrary.error().message, prepassLibrary.error().code);
	prepassLibrary_ = std::move(*prepassLibrary);

	material_ = materialLibrary_.find("lit_default");
	if (material_ != nullptr)
		materialName_ = material_->name;
	const eos::material::MaterialDesc* output = outputLibrary_.find("lit_output");
	const eos::material::MaterialDesc* prepass = prepassLibrary_.find("lit_prepass");
	if (material_ == nullptr || output == nullptr || prepass == nullptr)
		return makeError("generated material packs are missing their material", "eos.samples.lit_cube");

	for (const eos::material::VariantDesc& variant : material_->variants) {
		if (variant.key >= materialVertexModules_.size())
			continue;
		auto vertexModule = eos::material::createShaderModule(device_, "lit cube material vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule =
			eos::material::createShaderModule(device_, "lit cube material fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		materialVertexModules_[variant.key] = std::move(*vertexModule);
		materialFragmentModules_[variant.key] = std::move(*fragmentModule);
	}
	if (!materialVertexModules_[0] || !materialVertexModules_[1] || !materialFragmentModules_[0] ||
		!materialFragmentModules_[1])
		return makeError("material pack does not contain both variants", "eos.samples.lit_cube");

	if (output->variants.empty() || prepass->variants.empty())
		return makeError("output or prepass pack has no variant", "eos.samples.lit_cube");

	{
		const auto& variant = output->variants[0];
		auto vertexModule = eos::material::createShaderModule(device_, "output vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "output fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		outputVertexModule_ = std::move(*vertexModule);
		outputFragmentModule_ = std::move(*fragmentModule);
	}
	{
		const auto& variant = prepass->variants[0];
		auto vertexModule = eos::material::createShaderModule(device_, "prepass vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "prepass fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		prepassVertexModule_ = std::move(*vertexModule);
		prepassFragmentModule_ = std::move(*fragmentModule);
	}

	auto createLayout = [&](const eos::material::MaterialDesc& desc, uint32_t group) -> Result<wgpu::BindGroupLayout> {
		return eos::material::createBindGroupLayout(device_, desc, group);
	};
	auto viewLayout = createLayout(*material_, 0);
	if (!viewLayout)
		return makeError(viewLayout.error().message, viewLayout.error().code);
	viewLayout_ = *viewLayout;
	auto emptyLayout = createLayout(*material_, 1);
	if (!emptyLayout)
		return makeError(emptyLayout.error().message, emptyLayout.error().code);
	emptyLayout_ = *emptyLayout;
	auto materialLayout = createLayout(*material_, 2);
	if (!materialLayout)
		return makeError(materialLayout.error().message, materialLayout.error().code);
	materialLayout_ = *materialLayout;
	auto objectLayout = createLayout(*material_, 3);
	if (!objectLayout)
		return makeError(objectLayout.error().message, objectLayout.error().code);
	objectLayout_ = *objectLayout;
	auto prepassViewLayout = createLayout(*prepass, 0);
	if (!prepassViewLayout)
		return makeError(prepassViewLayout.error().message, prepassViewLayout.error().code);
	prepassViewLayout_ = *prepassViewLayout;
	auto prepassObjectLayout = createLayout(*prepass, 3);
	if (!prepassObjectLayout)
		return makeError(prepassObjectLayout.error().message, prepassObjectLayout.error().code);
	prepassObjectLayout_ = *prepassObjectLayout;
	auto outputGroup0 = createLayout(*output, 0);
	if (!outputGroup0)
		return makeError(outputGroup0.error().message, outputGroup0.error().code);
	outputGroup0Layout_ = *outputGroup0;
	auto outputGroup1 = createLayout(*output, 1);
	if (!outputGroup1)
		return makeError(outputGroup1.error().message, outputGroup1.error().code);
	outputGroup1Layout_ = *outputGroup1;

	{
		wgpu::BindGroupLayout layouts[4] = {viewLayout_, emptyLayout_, materialLayout_, objectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "lit cube material pipeline layout";
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		materialPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayout layouts[4] = {prepassViewLayout_, emptyLayout_, emptyLayout_, prepassObjectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "lit cube prepass pipeline layout";
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		prepassPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayout layouts[2] = {outputGroup0Layout_, outputGroup1Layout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "lit cube output pipeline layout";
		descriptor.bindGroupLayoutCount = 2;
		descriptor.bindGroupLayouts = layouts;
		outputPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	if (!materialPipelineLayout_ || !prepassPipelineLayout_ || !outputPipelineLayout_)
		return makeError("failed to create pipeline layouts", "eos.samples.lit_cube");

	auto createBuffer = [&](uint64_t size, wgpu::BufferUsage usage, const char* label) -> Result<wgpu::Buffer> {
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = label;
		descriptor.size = size;
		descriptor.usage = usage;
		wgpu::Buffer buffer = device_.CreateBuffer(&descriptor);
		if (!buffer)
			return makeError("failed to create buffer", "eos.samples.lit_cube");
		return buffer;
	};

	auto viewBuffer = createBuffer(sizeof(ViewParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "view");
	if (!viewBuffer)
		return makeError(viewBuffer.error().message, viewBuffer.error().code);
	viewBuffer_ = *viewBuffer;

	materialBufferSize_ = materialUniformSize(*material_);
	auto materialBuffer =
		createBuffer(materialBufferSize_, wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "material");
	if (!materialBuffer)
		return makeError(materialBuffer.error().message, materialBuffer.error().code);
	materialBuffer_ = *materialBuffer;

	objectCapacity_ = 1;
	auto objectBuffer = createBuffer(
		static_cast<uint64_t>(objectCapacity_) * sizeof(ObjectData),
		wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst,
		"objects");
	if (!objectBuffer)
		return makeError(objectBuffer.error().message, objectBuffer.error().code);
	objectBuffer_ = *objectBuffer;

	auto outputBuffer =
		createBuffer(sizeof(OutputParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "output params");
	if (!outputBuffer)
		return makeError(outputBuffer.error().message, outputBuffer.error().code);
	outputBuffer_ = *outputBuffer;

	eos::material::ParameterBlock materialParameters(*material_);
	if (!materialParameters.set("baseColor", eos::math::Vec4f{1.0f, 0.6f, 0.45f, 1.0f}))
		return makeError("material parameter baseColor is missing", "eos.samples.lit_cube");
	if (auto result =
			upload_.write(materialBuffer_, 0, materialParameters.bytes().data(), materialParameters.bytes().size());
		!result)
		return result;

	{
		wgpu::SamplerDescriptor descriptor{};
		descriptor.label = "base color sampler";
		descriptor.addressModeU = wgpu::AddressMode::Repeat;
		descriptor.addressModeV = wgpu::AddressMode::Repeat;
		descriptor.addressModeW = wgpu::AddressMode::Repeat;
		descriptor.magFilter = wgpu::FilterMode::Linear;
		descriptor.minFilter = wgpu::FilterMode::Linear;
		descriptor.mipmapFilter = wgpu::MipmapFilterMode::Linear;
		baseColorSampler_ = device_.CreateSampler(&descriptor);

		descriptor.label = "hdr sampler";
		descriptor.addressModeU = wgpu::AddressMode::ClampToEdge;
		descriptor.addressModeV = wgpu::AddressMode::ClampToEdge;
		descriptor.addressModeW = wgpu::AddressMode::ClampToEdge;
		hdrSampler_ = device_.CreateSampler(&descriptor);
	}

	{
		wgpu::BindGroupEntry entry{};
		entry.binding = 0;
		entry.buffer = viewBuffer_;
		entry.size = sizeof(ViewParams);
		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "view bind group";
		descriptor.layout = viewLayout_;
		descriptor.entryCount = 1;
		descriptor.entries = &entry;
		viewBindGroup_ = device_.CreateBindGroup(&descriptor);
	}
	if (auto result = createObjectBindGroup(); !result)
		return result;
	{
		wgpu::BindGroupEntry entry{};
		entry.binding = 0;
		entry.buffer = outputBuffer_;
		entry.size = sizeof(OutputParams);
		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "output params bind group";
		descriptor.layout = outputGroup1Layout_;
		descriptor.entryCount = 1;
		descriptor.entries = &entry;
		outputParamsBindGroup_ = device_.CreateBindGroup(&descriptor);
	}

	if (!viewBindGroup_ || !objectBindGroup_ || !outputParamsBindGroup_)
		return makeError("failed to create bind groups", "eos.samples.lit_cube");

	if (auto result = prepare(wgpu::TextureFormat::RGBA8Unorm); !result)
		return result;

	EOS_LOG_INFO(kLogger, "initialized material renderer");
	return {};
}

Result<void> MaterialRenderer::setMesh(std::span<const MeshVertex> vertices, std::span<const uint32_t> indices) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.material");
	if (vertices.empty() || indices.empty())
		return makeError("mesh has no vertices or indices", "eos.samples.material");

	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "mesh vertices";
	descriptor.size = vertices.size_bytes();
	descriptor.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
	vertexBuffer_ = device_.CreateBuffer(&descriptor);
	if (!vertexBuffer_)
		return makeError("failed to create vertex buffer", "eos.samples.material");
	if (auto result = upload_.write(vertexBuffer_, 0, vertices.data(), vertices.size_bytes()); !result)
		return result;

	descriptor.label = "mesh indices";
	descriptor.size = indices.size_bytes();
	descriptor.usage = wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst;
	indexBuffer_ = device_.CreateBuffer(&descriptor);
	if (!indexBuffer_)
		return makeError("failed to create index buffer", "eos.samples.material");
	if (auto result = upload_.write(indexBuffer_, 0, indices.data(), indices.size_bytes()); !result)
		return result;

	indexCount_ = static_cast<uint32_t>(indices.size());
	EOS_LOG_INFO(kLogger, "mesh: {} vertices, {} indices", vertices.size(), indices.size());
	return {};
}

Result<void> MaterialRenderer::setRenderItems(std::span<const eos::render::RenderItem> items) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.material");

	renderItems_.assign(items.begin(), items.end());
	std::stable_sort(
		renderItems_.begin(), renderItems_.end(), [](const auto& a, const auto& b) { return a.sortKey < b.sortKey; });
	instanceCount_ = static_cast<uint32_t>(renderItems_.size());

	const uint32_t required = std::max(1u, instanceCount_);
	if (required > objectCapacity_) {
		const uint32_t capacity = std::max(required, objectCapacity_ * 2);
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = "objects";
		descriptor.size = static_cast<uint64_t>(capacity) * sizeof(ObjectData);
		descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
		objectBuffer_ = device_.CreateBuffer(&descriptor);
		if (!objectBuffer_)
			return makeError("failed to grow the object buffer", "eos.samples.material");
		objectCapacity_ = capacity;
		if (auto result = createObjectBindGroup(); !result)
			return result;
	}

	EOS_LOG_DEBUG(kLogger, "render items: {}", instanceCount_);
	return {};
}

Result<void> MaterialRenderer::setMaterialVariant(uint32_t variant) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.material");
	if (variant >= materialVertexModules_.size() || !materialVertexModules_[variant] ||
		!materialFragmentModules_[variant])
		return makeError("material variant is not available", "eos.samples.material");
	if (variant == materialVariant_)
		return {};

	materialVariant_ = variant;
	pipelines_.erase(materialPipelineKey());
	materialPipelinesRequested_ = false;
	return {};
}

Result<void> MaterialRenderer::setOverride(std::string_view name, double value) {
	if (!device_ || material_ == nullptr)
		return makeError("renderer is not initialized", "eos.samples.material");

	const auto declaration =
		std::find_if(material_->overrides.begin(), material_->overrides.end(), [&](const auto& override) {
			return override.name == name;
		});
	if (declaration == material_->overrides.end())
		return makeError("material does not declare override " + std::string(name), "eos.samples.material");

	const auto existing = std::find_if(
		overrideValues_.begin(), overrideValues_.end(), [&](const auto& entry) { return entry.first == name; });
	if (existing != overrideValues_.end())
		existing->second = value;
	else
		overrideValues_.emplace_back(std::string(name), value);

	pipelines_.erase(materialPipelineKey());
	materialPipelinesRequested_ = false;
	return {};
}

Result<void> MaterialRenderer::setBaseColorTexture(std::span<const TextureLevelView> levels, bool srgb) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.material");
	if (levels.empty() || levels.front().data == nullptr || levels.front().width == 0 || levels.front().height == 0)
		return makeError("invalid base color texture", "eos.samples.material");

	const uint32_t width = levels.front().width;
	const uint32_t height = levels.front().height;
	for (uint32_t index = 0; index < levels.size(); ++index) {
		const TextureLevelView& level = levels[index];
		const uint32_t expectedWidth = std::max(1u, width >> index);
		const uint32_t expectedHeight = std::max(1u, height >> index);
		if (level.data == nullptr || level.width != expectedWidth || level.height != expectedHeight)
			return makeError("invalid base color mip chain", "eos.samples.material");
	}

	wgpu::TextureDescriptor descriptor{};
	descriptor.label = "base color";
	descriptor.size = {width, height, 1};
	descriptor.mipLevelCount = static_cast<uint32_t>(levels.size());
	descriptor.format = srgb ? wgpu::TextureFormat::RGBA8UnormSrgb : wgpu::TextureFormat::RGBA8Unorm;
	descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
	baseColorTexture_ = device_.CreateTexture(&descriptor);
	if (!baseColorTexture_)
		return makeError("failed to create base color texture", "eos.samples.material");
	baseColorView_ = baseColorTexture_.CreateView();

	for (uint32_t index = 0; index < levels.size(); ++index) {
		const TextureLevelView& level = levels[index];
		wgpu::TexelCopyTextureInfo destination{};
		destination.texture = baseColorTexture_;
		destination.mipLevel = index;
		destination.origin = {0, 0, 0};
		destination.aspect = wgpu::TextureAspect::All;
		wgpu::TexelCopyBufferLayout layout{};
		layout.offset = 0;
		layout.bytesPerRow = level.width * 4;
		layout.rowsPerImage = level.height;
		wgpu::Extent3D writeSize{level.width, level.height, 1};
		queue_.WriteTexture(
			&destination, level.data, static_cast<size_t>(level.width) * level.height * 4, &layout, &writeSize);
	}

	return createMaterialBindGroup();
}

Result<void> MaterialRenderer::setBaseColorTexture(const uint8_t* rgba8, uint32_t width, uint32_t height, bool srgb) {
	const TextureLevelView level{rgba8, width, height};
	return setBaseColorTexture(std::span<const TextureLevelView>(&level, 1), srgb);
}

Result<void> MaterialRenderer::setBaseColor(const eos::math::Vec4f& color) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.material");
	eos::material::ParameterBlock parameters(*material_);
	if (!parameters.set("baseColor", color))
		return makeError("material parameter baseColor is missing", "eos.samples.material");
	return upload_.write(materialBuffer_, 0, parameters.bytes().data(), parameters.bytes().size());
}

Result<void> MaterialRenderer::createMaterialBindGroup() {
	if (!baseColorView_ || !materialBuffer_)
		return makeError("material resources are not ready", "eos.samples.material");
	wgpu::BindGroupEntry entries[3]{};
	entries[0].binding = 0;
	entries[0].buffer = materialBuffer_;
	entries[0].size = wgpu::kWholeSize;
	entries[1].binding = 1;
	entries[1].textureView = baseColorView_;
	entries[2].binding = 2;
	entries[2].sampler = baseColorSampler_;
	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "material bind group";
	descriptor.layout = materialLayout_;
	descriptor.entryCount = 3;
	descriptor.entries = entries;
	materialBindGroup_ = device_.CreateBindGroup(&descriptor);
	if (!materialBindGroup_)
		return makeError("failed to create material bind group", "eos.samples.material");
	return {};
}

Result<void> MaterialRenderer::createObjectBindGroup() {
	if (!objectBuffer_)
		return makeError("object buffer is not ready", "eos.samples.material");
	wgpu::BindGroupEntry entry{};
	entry.binding = 0;
	entry.buffer = objectBuffer_;
	entry.size = wgpu::kWholeSize;
	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "object bind group";
	descriptor.layout = objectLayout_;
	descriptor.entryCount = 1;
	descriptor.entries = &entry;
	objectBindGroup_ = device_.CreateBindGroup(&descriptor);
	if (!objectBindGroup_)
		return makeError("failed to create object bind group", "eos.samples.material");
	return {};
}

Result<void> MaterialRenderer::reloadMaterial(std::string_view json) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.material");

	auto library = eos::material::Library::fromJson(json);
	if (!library)
		return makeError(library.error().message, library.error().code);
	const eos::material::MaterialDesc* material = library->find(materialName_);
	if (material == nullptr)
		return makeError("reloaded pack is missing " + materialName_, "eos.samples.material");

	std::array<wgpu::ShaderModule, 2> vertexModules{};
	std::array<wgpu::ShaderModule, 2> fragmentModules{};
	for (const eos::material::VariantDesc& variant : material->variants) {
		if (variant.key >= vertexModules.size())
			continue;
		auto vertexModule = eos::material::createShaderModule(device_, "reloaded material vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule =
			eos::material::createShaderModule(device_, "reloaded material fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		vertexModules[variant.key] = std::move(*vertexModule);
		fragmentModules[variant.key] = std::move(*fragmentModule);
	}
	if (!vertexModules[0] || !vertexModules[1] || !fragmentModules[0] || !fragmentModules[1])
		return makeError("reloaded material does not contain both variants", "eos.samples.material");

	const uint64_t newMaterialSize = materialUniformSize(*material);
	materialLibrary_ = std::move(*library);
	material_ = materialLibrary_.find(materialName_);
	materialVertexModules_ = std::move(vertexModules);
	materialFragmentModules_ = std::move(fragmentModules);

	if (newMaterialSize > materialBufferSize_) {
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = "material";
		descriptor.size = newMaterialSize;
		descriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
		materialBuffer_ = device_.CreateBuffer(&descriptor);
		if (!materialBuffer_)
			return makeError("failed to resize the material buffer", "eos.samples.material");
		materialBufferSize_ = newMaterialSize;
	}

	auto layout = eos::material::createBindGroupLayout(device_, *material_, 2);
	if (!layout)
		return makeError(layout.error().message, layout.error().code);
	materialLayout_ = *layout;

	wgpu::BindGroupLayout layouts[4] = {viewLayout_, emptyLayout_, materialLayout_, objectLayout_};
	wgpu::PipelineLayoutDescriptor layoutDescriptor{};
	layoutDescriptor.label = "reloaded material pipeline layout";
	layoutDescriptor.bindGroupLayoutCount = 4;
	layoutDescriptor.bindGroupLayouts = layouts;
	materialPipelineLayout_ = device_.CreatePipelineLayout(&layoutDescriptor);
	if (!materialPipelineLayout_)
		return makeError("failed to create reloaded pipeline layout", "eos.samples.material");

	if (auto result = createMaterialBindGroup(); !result)
		return result;

	pipelines_.erase(materialPipelineKey());
	if (auto result = requestMaterialPipelines(); !result)
		return result;

	EOS_LOG_INFO(kLogger, "reloaded material {}", materialName_);
	return {};
}

Result<void> MaterialRenderer::reloadMaterialFromFile(const std::string& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return makeError("could not open material JSON: " + path, "eos.samples.material");
	std::ostringstream buffer;
	buffer << file.rdbuf();
	return reloadMaterial(buffer.str());
}

void MaterialRenderer::shutdown() {
	pipelines_.clear();
	frameGraph_ = eos::render::FrameGraph{};
	materialBindGroup_ = {};
	viewBindGroup_ = {};
	objectBindGroup_ = {};
	outputParamsBindGroup_ = {};
	hdrBindGroup_ = {};
	hdrView_ = {};
	baseColorView_ = {};
	baseColorTexture_ = {};
	baseColorSampler_ = {};
	hdrSampler_ = {};
	viewBuffer_ = {};
	objectBuffer_ = {};
	materialBuffer_ = {};
	outputBuffer_ = {};
	vertexBuffer_ = {};
	indexBuffer_ = {};
	materialVertexModules_ = {};
	materialFragmentModules_ = {};
	outputVertexModule_ = {};
	outputFragmentModule_ = {};
	prepassVertexModule_ = {};
	prepassFragmentModule_ = {};
	viewLayout_ = {};
	emptyLayout_ = {};
	materialLayout_ = {};
	objectLayout_ = {};
	prepassViewLayout_ = {};
	prepassObjectLayout_ = {};
	outputGroup0Layout_ = {};
	outputGroup1Layout_ = {};
	materialPipelineLayout_ = {};
	prepassPipelineLayout_ = {};
	outputPipelineLayout_ = {};
	materialLibrary_ = {};
	outputLibrary_ = {};
	prepassLibrary_ = {};
	material_ = nullptr;
	materialName_.clear();
	requestedOutputFormats_.clear();
	materialPipelinesRequested_ = false;
	indexCount_ = 0;
	instanceCount_ = 0;
	objectCapacity_ = 0;
	materialBufferSize_ = 0;
	materialVariant_ = 1;
	outputTransform_ = 1;
	ambientFraction_ = 0.05f;
	renderItems_.clear();
	objectData_.clear();
	overrideValues_.clear();
	stats_.reset();
	upload_ = {};
	queue_ = nullptr;
	device_ = nullptr;
}

Result<void> MaterialRenderer::prepare(wgpu::TextureFormat targetFormat) {
	if (!materialPipelinesRequested_) {
		if (auto result = requestMaterialPipelines(); !result)
			return result;
		materialPipelinesRequested_ = true;
	}
	if (std::find(requestedOutputFormats_.begin(), requestedOutputFormats_.end(), targetFormat) ==
		requestedOutputFormats_.end()) {
		if (auto result = requestOutputPipeline(targetFormat); !result)
			return result;
		requestedOutputFormats_.push_back(targetFormat);
	}
	return {};
}

bool MaterialRenderer::ready(wgpu::TextureFormat targetFormat) const {
	return initialized() && pipelines_.get(materialPipelineKey()) && pipelines_.get(kPrepassPipelineKey) &&
		   pipelines_.get(outputPipelineKey(targetFormat));
}

Result<void> MaterialRenderer::requestMaterialPipelines() {
	const uint32_t variant = materialVariant_;
	wgpu::VertexAttribute attributes[3]{};
	attributes[0].format = wgpu::VertexFormat::Float32x3;
	attributes[0].offset = offsetof(MeshVertex, position);
	attributes[0].shaderLocation = 0;
	attributes[1].format = wgpu::VertexFormat::Float32x3;
	attributes[1].offset = offsetof(MeshVertex, normal);
	attributes[1].shaderLocation = 1;
	attributes[2].format = wgpu::VertexFormat::Float32x2;
	attributes[2].offset = offsetof(MeshVertex, uv);
	attributes[2].shaderLocation = 2;

	wgpu::VertexBufferLayout vertexLayout{};
	vertexLayout.arrayStride = sizeof(MeshVertex);
	vertexLayout.stepMode = wgpu::VertexStepMode::Vertex;
	vertexLayout.attributeCount = 3;
	vertexLayout.attributes = attributes;

	{
		wgpu::ColorTargetState target{};
		target.format = wgpu::TextureFormat::RGBA16Float;

		wgpu::FragmentState fragment{};
		fragment.module = materialFragmentModules_[variant];
		fragment.entryPoint = "fsMain";
		fragment.targetCount = 1;
		fragment.targets = &target;

		std::vector<std::string> vertexKeys;
		std::vector<std::string> fragmentKeys;
		std::vector<wgpu::ConstantEntry> vertexConstants;
		std::vector<wgpu::ConstantEntry> fragmentConstants;
		vertexKeys.reserve(material_->overrides.size());
		fragmentKeys.reserve(material_->overrides.size());
		for (const eos::material::OverrideDesc& override : material_->overrides) {
			const auto value = std::find_if(overrideValues_.begin(), overrideValues_.end(), [&](const auto& entry) {
				return entry.first == override.name;
			});
			if (value == overrideValues_.end())
				continue;
			const bool inVertex = override.stage == "vertex" || override.stage == "both";
			const bool inFragment = override.stage == "fragment" || override.stage == "both";
			if (inVertex) {
				vertexKeys.push_back(std::to_string(override.id));
				wgpu::ConstantEntry entry{};
				entry.key = std::string_view(vertexKeys.back());
				entry.value = value->second;
				vertexConstants.push_back(entry);
			}
			if (inFragment) {
				fragmentKeys.push_back(std::to_string(override.id));
				wgpu::ConstantEntry entry{};
				entry.key = std::string_view(fragmentKeys.back());
				entry.value = value->second;
				fragmentConstants.push_back(entry);
			}
		}
		if (!fragmentConstants.empty()) {
			fragment.constantCount = static_cast<uint32_t>(fragmentConstants.size());
			fragment.constants = fragmentConstants.data();
		}

		wgpu::DepthStencilState depth{};
		depth.format = wgpu::TextureFormat::Depth32Float;
		depth.depthWriteEnabled = true;
		depth.depthCompare = wgpu::CompareFunction::Greater;

		wgpu::RenderPipelineDescriptor descriptor{};
		descriptor.label = "lit cube material pipeline";
		descriptor.layout = materialPipelineLayout_;
		descriptor.vertex.module = materialVertexModules_[variant];
		descriptor.vertex.entryPoint = "vsMain";
		descriptor.vertex.bufferCount = 1;
		descriptor.vertex.buffers = &vertexLayout;
		if (!vertexConstants.empty()) {
			descriptor.vertex.constantCount = static_cast<uint32_t>(vertexConstants.size());
			descriptor.vertex.constants = vertexConstants.data();
		}
		descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
		descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
		descriptor.primitive.cullMode = material_->renderState.cull;
		descriptor.depthStencil = &depth;
		descriptor.multisample.count = 4;
		descriptor.fragment = &fragment;
		pipelines_.request(device_, materialPipelineKey(), descriptor);
	}

	{
		wgpu::ColorTargetState targets[2]{};
		targets[0].format = wgpu::TextureFormat::RGBA16Float;
		targets[1].format = wgpu::TextureFormat::R32Uint;

		wgpu::FragmentState fragment{};
		fragment.module = prepassFragmentModule_;
		fragment.entryPoint = "fsMain";
		fragment.targetCount = 2;
		fragment.targets = targets;

		wgpu::DepthStencilState depth{};
		depth.format = wgpu::TextureFormat::Depth32Float;
		depth.depthWriteEnabled = true;
		depth.depthCompare = wgpu::CompareFunction::Greater;

		wgpu::RenderPipelineDescriptor descriptor{};
		descriptor.label = "lit cube prepass pipeline";
		descriptor.layout = prepassPipelineLayout_;
		descriptor.vertex.module = prepassVertexModule_;
		descriptor.vertex.entryPoint = "vsMain";
		descriptor.vertex.bufferCount = 1;
		descriptor.vertex.buffers = &vertexLayout;
		descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
		descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
		descriptor.primitive.cullMode = wgpu::CullMode::Back;
		descriptor.depthStencil = &depth;
		descriptor.multisample.count = 1;
		descriptor.fragment = &fragment;
		pipelines_.request(device_, kPrepassPipelineKey, descriptor);
	}

	return {};
}

Result<void> MaterialRenderer::requestOutputPipeline(wgpu::TextureFormat targetFormat) {
	wgpu::ColorTargetState target{};
	target.format = targetFormat;

	wgpu::FragmentState fragment{};
	fragment.module = outputFragmentModule_;
	fragment.entryPoint = "fsMain";
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "lit cube output pipeline";
	descriptor.layout = outputPipelineLayout_;
	descriptor.vertex.module = outputVertexModule_;
	descriptor.vertex.entryPoint = "vsMain";
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, outputPipelineKey(targetFormat), descriptor);
	return {};
}

Result<void> MaterialRenderer::updateFrameData(uint32_t width, uint32_t height) {
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	const eos::math::Vec3f lightDirection = eos::math::normalize(lightDirection_);
	const float exposure = 1.0f / (1.2f * std::exp2(cameraEv100_));

	ViewParams view{};
	view.viewProj = eos::math::perspectiveReverseZ(cameraFovY_, aspect, 0.1f) *
					eos::math::lookAt(cameraEye_, cameraTarget_, {0.0f, 1.0f, 0.0f});
	view.lightDirIntensity = {lightDirection, lightIlluminance_};
	view.lightColor = {lightColor_, 1.0f};
	view.cameraPosExposure = {cameraEye_, exposure};
	view.ambient = {lightColor_ * (lightIlluminance_ * ambientFraction_), 0.0f};
	if (auto result = upload_.write(viewBuffer_, 0, &view, sizeof(view)); !result)
		return result;

	objectData_.resize(instanceCount_);
	for (uint32_t index = 0; index < instanceCount_; ++index) {
		const eos::render::RenderItem& item = renderItems_[index];
		ObjectData& object = objectData_[index];
		object.model = item.transform;
		object.normalMatrix = eos::math::normalMatrix4(item.transform);
		object.id = item.objectId;
	}
	if (instanceCount_ != 0) {
		if (auto result = upload_.write(
				objectBuffer_, 0, objectData_.data(), static_cast<size_t>(instanceCount_) * sizeof(ObjectData));
			!result)
			return result;
	}

	// The lit pass is already pre-exposed, so the output pass only applies the
	// selected transform and the sRGB encode.
	OutputParams output{};
	output.exposure = 1.0f;
	output.tonemap = outputTransform_;
	if (auto result = upload_.write(outputBuffer_, 0, &output, sizeof(output)); !result)
		return result;

	return {};
}

Result<void> MaterialRenderer::ensureHdrBindGroup(const wgpu::TextureView& view) {
	if (!view)
		return makeError("resolved HDR view is null", "eos.samples.lit_cube");
	if (hdrBindGroup_ && hdrView_.Get() == view.Get())
		return {};

	hdrView_ = view;
	wgpu::BindGroupEntry entries[2]{};
	entries[0].binding = 0;
	entries[0].textureView = hdrView_;
	entries[1].binding = 1;
	entries[1].sampler = hdrSampler_;

	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "hdr bind group";
	descriptor.layout = outputGroup0Layout_;
	descriptor.entryCount = 2;
	descriptor.entries = entries;
	hdrBindGroup_ = device_.CreateBindGroup(&descriptor);
	if (!hdrBindGroup_)
		return makeError("failed to create HDR bind group", "eos.samples.lit_cube");
	return {};
}

Result<void> MaterialRenderer::render(
	const wgpu::TextureView& target,
	wgpu::TextureFormat targetFormat,
	uint32_t width,
	uint32_t height) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.samples.lit_cube");
	if (!target)
		return makeError("render target is null", "eos.samples.lit_cube");
	if (width == 0 || height == 0)
		return makeError("render target has zero size", "eos.samples.lit_cube");
	if (indexCount_ == 0)
		return makeError("mesh is not set", "eos.samples.lit_cube");
	if (instanceCount_ == 0)
		return makeError("no render items", "eos.samples.lit_cube");
	if (!materialBindGroup_)
		return makeError("material texture is not set", "eos.samples.lit_cube");
	if (auto result = prepare(targetFormat); !result)
		return result;
	if (!ready(targetFormat))
		return makeError("pipelines are not ready", "eos.samples.lit_cube");
	if (auto result = updateFrameData(width, height); !result)
		return result;

	frameGraph_.beginFrame();

	const auto createTexture = [&](uint64_t key,
								   wgpu::TextureFormat format,
								   uint32_t widthValue,
								   uint32_t heightValue,
								   uint32_t samples,
								   wgpu::TextureUsage usage,
								   const char* label) {
		eos::render::TextureDesc descriptor{};
		descriptor.label = label;
		descriptor.format = format;
		descriptor.width = widthValue;
		descriptor.height = heightValue;
		descriptor.sampleCount = samples;
		descriptor.usage = usage;
		return frameGraph_.createTexture(key, descriptor);
	};

	const auto prepassDepth = createTexture(
		1, wgpu::TextureFormat::Depth32Float, width, height, 1, wgpu::TextureUsage::RenderAttachment, "prepass depth");
	const auto prepassNormal = createTexture(
		2,
		wgpu::TextureFormat::RGBA16Float,
		width,
		height,
		1,
		wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
		"prepass normal");
	const auto prepassId = createTexture(
		3,
		wgpu::TextureFormat::R32Uint,
		width,
		height,
		1,
		wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
		"prepass id");
	const auto hdrMsaa = createTexture(
		4, wgpu::TextureFormat::RGBA16Float, width, height, 4, wgpu::TextureUsage::RenderAttachment, "hdr msaa");
	const auto hdrResolved = createTexture(
		5,
		wgpu::TextureFormat::RGBA16Float,
		width,
		height,
		1,
		wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
		"hdr resolved");
	const auto depthMsaa = createTexture(
		6, wgpu::TextureFormat::Depth32Float, width, height, 4, wgpu::TextureUsage::RenderAttachment, "depth msaa");
	const auto finalTarget = frameGraph_.importTexture(7, {}, target, "final");

	frameGraph_.preserve(prepassNormal);
	frameGraph_.preserve(prepassId);

	const wgpu::RenderPipeline materialPipeline = pipelines_.get(materialPipelineKey());
	const wgpu::RenderPipeline prepassPipeline = pipelines_.get(kPrepassPipelineKey);
	const wgpu::RenderPipeline outputPipeline = pipelines_.get(outputPipelineKey(targetFormat));

	frameGraph_.addPass("prepass")
		.write(prepassDepth)
		.write(prepassNormal)
		.write(prepassId)
		.execute([this, prepassNormal, prepassId, prepassDepth, prepassPipeline](eos::render::PassContext& context) {
			renderPrepass(context, prepassNormal, prepassId, prepassDepth, prepassPipeline);
		});

	frameGraph_.addPass("forward")
		.write(hdrMsaa)
		.write(hdrResolved)
		.write(depthMsaa)
		.execute([this, hdrMsaa, hdrResolved, depthMsaa, materialPipeline](eos::render::PassContext& context) {
			renderForward(context, hdrMsaa, hdrResolved, depthMsaa, materialPipeline);
		});

	frameGraph_.addPass("output")
		.read(hdrResolved)
		.write(finalTarget)
		.execute([this, finalTarget, outputPipeline](eos::render::PassContext& context) {
			renderOutput(context, finalTarget, outputPipeline);
		});

	frameGraph_.compile();
	if (auto result = ensureHdrBindGroup(frameGraph_.textureView(hdrResolved)); !result)
		return result;

	EOS_LOG_DEBUG(kLogger, "frame graph:\n{}", frameGraph_.dumpJson());

	wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
	frameGraph_.execute(encoder);
	wgpu::CommandBuffer commands = encoder.Finish();
	queue_.Submit(1, &commands);
	return {};
}

void MaterialRenderer::renderPrepass(
	eos::render::PassContext& context,
	eos::render::TextureHandle normal,
	eos::render::TextureHandle id,
	eos::render::TextureHandle depth,
	const wgpu::RenderPipeline& pipeline) {
	wgpu::RenderPassColorAttachment colorAttachments[2]{};
	colorAttachments[0].view = context.view(normal);
	colorAttachments[0].loadOp = wgpu::LoadOp::Clear;
	colorAttachments[0].storeOp = wgpu::StoreOp::Store;
	colorAttachments[0].clearValue = {0.5, 0.5, 1.0, 1.0};
	colorAttachments[1].view = context.view(id);
	colorAttachments[1].loadOp = wgpu::LoadOp::Clear;
	colorAttachments[1].storeOp = wgpu::StoreOp::Store;
	colorAttachments[1].clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
	depthAttachment.depthClearValue = 0.0f;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "lit cube prepass";
	descriptor.colorAttachmentCount = 2;
	descriptor.colorAttachments = colorAttachments;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, viewBindGroup_);
	pass.SetBindGroup(3, objectBindGroup_);
	pass.SetVertexBuffer(0, vertexBuffer_);
	pass.SetIndexBuffer(indexBuffer_, wgpu::IndexFormat::Uint32);
	pass.DrawIndexed(indexCount_, instanceCount_);
	pass.End();

	++stats_.passes;
	++stats_.draws;
	stats_.instances += instanceCount_;
	stats_.bindGroups += 2;
	++stats_.pipelineBinds;
}

void MaterialRenderer::renderForward(
	eos::render::PassContext& context,
	eos::render::TextureHandle color,
	eos::render::TextureHandle resolved,
	eos::render::TextureHandle depth,
	const wgpu::RenderPipeline& pipeline) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(color);
	colorAttachment.resolveTarget = context.view(resolved);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.01, 0.01, 0.012, 1.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
	depthAttachment.depthClearValue = 0.0f;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "lit cube forward";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, viewBindGroup_);
	pass.SetBindGroup(2, materialBindGroup_);
	pass.SetBindGroup(3, objectBindGroup_);
	pass.SetVertexBuffer(0, vertexBuffer_);
	pass.SetIndexBuffer(indexBuffer_, wgpu::IndexFormat::Uint32);
	pass.DrawIndexed(indexCount_, instanceCount_);
	pass.End();

	++stats_.passes;
	++stats_.draws;
	stats_.instances += instanceCount_;
	stats_.bindGroups += 3;
	++stats_.pipelineBinds;
}

void MaterialRenderer::renderOutput(
	eos::render::PassContext& context,
	eos::render::TextureHandle target,
	const wgpu::RenderPipeline& pipeline) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 1.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "lit cube output";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, hdrBindGroup_);
	pass.SetBindGroup(1, outputParamsBindGroup_);
	pass.Draw(3);
	pass.End();

	++stats_.passes;
	++stats_.draws;
	stats_.bindGroups += 2;
	++stats_.pipelineBinds;
}

} // namespace eos::samples
