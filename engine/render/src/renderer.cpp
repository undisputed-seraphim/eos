#include "eos/render/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <sstream>
#include <utility>

#include "eos/core/log.h"

namespace eos::render {
namespace {

constexpr const char* kLogger = "eos.render";

struct ViewParams {
	eos::math::Mat4f viewProj;
	eos::math::Mat4f view;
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

static_assert(sizeof(ViewParams) == 192);
static_assert(sizeof(OutputParams) == 16);

[[nodiscard]] uint64_t materialUniformSize(const eos::material::MaterialDesc& material) noexcept {
	uint64_t size = 0;
	for (const eos::material::BindingDesc& binding : material.bindings) {
		if (binding.group == 2 && binding.kind == eos::material::BindingKind::UniformBuffer)
			size = std::max(size, binding.minBindingSize);
	}
	return std::max<uint64_t>(size, sizeof(eos::math::Vec4f));
}

[[nodiscard]] Result<wgpu::Buffer>
createBuffer(const wgpu::Device& device, uint64_t size, wgpu::BufferUsage usage, const char* label) {
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = label;
	descriptor.size = size;
	descriptor.usage = usage;
	wgpu::Buffer buffer = device.CreateBuffer(&descriptor);
	if (!buffer)
		return makeError("failed to create buffer", "eos.render");
	return buffer;
}

} // namespace

Result<void> Renderer::initialize(const gpu::Context& context, const RendererConfig& config) {
	if (!context.ready())
		return makeError("cannot initialize a renderer without a ready context", "eos.render");

	device_ = context.device();
	queue_ = context.queue();
	upload_ = eos::gpu::UploadRing(queue_, &stats_);
	frameGraph_ = eos::render::FrameGraph(device_);

	auto materialLibrary = eos::material::Library::fromJson(config.materialJson);
	if (!materialLibrary)
		return makeError(materialLibrary.error().message, materialLibrary.error().code);
	materialLibrary_ = std::move(*materialLibrary);

	auto outputLibrary = eos::material::Library::fromJson(config.outputJson);
	if (!outputLibrary)
		return makeError(outputLibrary.error().message, outputLibrary.error().code);
	outputLibrary_ = std::move(*outputLibrary);

	auto prepassLibrary = eos::material::Library::fromJson(config.prepassJson);
	if (!prepassLibrary)
		return makeError(prepassLibrary.error().message, prepassLibrary.error().code);
	prepassLibrary_ = std::move(*prepassLibrary);

	material_ = materialLibrary_.find(config.materialName);
	output_ = outputLibrary_.find(config.outputName);
	prepass_ = prepassLibrary_.find(config.prepassName);
	if (material_ == nullptr || output_ == nullptr || prepass_ == nullptr)
		return makeError("material pack is missing a required material", "eos.render");
	materialName_ = material_->name;
	if (auto result = eos::material::validateSharedLayouts(*material_, *prepass_); !result)
		return makeError(result.error().message, result.error().code);
	if (material_->renderState.queue != 2000) {
		EOS_LOG_WARN(
			kLogger,
			"material '{}' declares queue {}; M1 sorts by material/depth and consumes queues in M2",
			material_->name,
			material_->renderState.queue);
	}

	uint32_t variantCount = 0;
	for (const eos::material::VariantDesc& variant : material_->variants)
		variantCount = std::max(variantCount, variant.key + 1);
	if (variantCount == 0)
		return makeError("material pack has no variants", "eos.render");
	materialVertexModules_.resize(variantCount);
	materialFragmentModules_.resize(variantCount);
	for (const eos::material::VariantDesc& variant : material_->variants) {
		auto vertexModule = eos::material::createShaderModule(device_, "material vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "material fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		materialVertexModules_[variant.key] = std::move(*vertexModule);
		materialFragmentModules_[variant.key] = std::move(*fragmentModule);
	}

	if (output_->variants.empty() || prepass_->variants.empty())
		return makeError("output or prepass pack has no variant", "eos.render");
	{
		const eos::material::VariantDesc& variant = output_->variants[0];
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
		const eos::material::VariantDesc& variant = prepass_->variants[0];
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
	auto prepassViewLayout = createLayout(*prepass_, 0);
	if (!prepassViewLayout)
		return makeError(prepassViewLayout.error().message, prepassViewLayout.error().code);
	prepassViewLayout_ = *prepassViewLayout;
	auto prepassMaterialLayout = createLayout(*prepass_, 2);
	if (!prepassMaterialLayout)
		return makeError(prepassMaterialLayout.error().message, prepassMaterialLayout.error().code);
	prepassMaterialLayout_ = *prepassMaterialLayout;
	auto prepassObjectLayout = createLayout(*prepass_, 3);
	if (!prepassObjectLayout)
		return makeError(prepassObjectLayout.error().message, prepassObjectLayout.error().code);
	prepassObjectLayout_ = *prepassObjectLayout;
	auto outputGroup0 = createLayout(*output_, 0);
	if (!outputGroup0)
		return makeError(outputGroup0.error().message, outputGroup0.error().code);
	outputGroup0Layout_ = *outputGroup0;
	auto outputGroup1 = createLayout(*output_, 1);
	if (!outputGroup1)
		return makeError(outputGroup1.error().message, outputGroup1.error().code);
	outputGroup1Layout_ = *outputGroup1;

	{
		wgpu::BindGroupLayout layouts[4] = {viewLayout_, emptyLayout_, materialLayout_, objectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "material pipeline layout";
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		materialPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayout layouts[4] = {
			prepassViewLayout_, emptyLayout_, prepassMaterialLayout_, prepassObjectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "prepass pipeline layout";
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		prepassPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayout layouts[2] = {outputGroup0Layout_, outputGroup1Layout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "output pipeline layout";
		descriptor.bindGroupLayoutCount = 2;
		descriptor.bindGroupLayouts = layouts;
		outputPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	if (!materialPipelineLayout_ || !prepassPipelineLayout_ || !outputPipelineLayout_)
		return makeError("failed to create pipeline layouts", "eos.render");

	auto viewBuffer =
		createBuffer(device_, sizeof(ViewParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "view");
	if (!viewBuffer)
		return makeError(viewBuffer.error().message, viewBuffer.error().code);
	viewBuffer_ = *viewBuffer;

	auto outputBuffer = createBuffer(
		device_, sizeof(OutputParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "output params");
	if (!outputBuffer)
		return makeError(outputBuffer.error().message, outputBuffer.error().code);
	outputBuffer_ = *outputBuffer;

	if (auto result = ensureObjectBuffer(1); !result)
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

	if (!viewBindGroup_ || !objectBindGroup_ || !outputParamsBindGroup_ || !baseColorSampler_ || !hdrSampler_)
		return makeError("failed to create renderer state", "eos.render");

	EOS_LOG_INFO(kLogger, "initialized renderer for material {}", materialName_);
	return {};
}

Result<void> Renderer::ensureObjectBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= objectCapacity_ && objectBindGroup_)
		return {};

	uint32_t capacity = std::max(required, objectCapacity_ * 2);
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "objects";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(ObjectData);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	objectBuffer_ = device_.CreateBuffer(&descriptor);
	if (!objectBuffer_)
		return makeError("failed to grow the object buffer", "eos.render");
	objectCapacity_ = capacity;

	wgpu::BindGroupEntry entry{};
	entry.binding = 0;
	entry.buffer = objectBuffer_;
	entry.size = wgpu::kWholeSize;
	wgpu::BindGroupDescriptor bindGroupDescriptor{};
	bindGroupDescriptor.label = "object bind group";
	bindGroupDescriptor.layout = objectLayout_;
	bindGroupDescriptor.entryCount = 1;
	bindGroupDescriptor.entries = &entry;
	objectBindGroup_ = device_.CreateBindGroup(&bindGroupDescriptor);
	if (!objectBindGroup_)
		return makeError("failed to create object bind group", "eos.render");
	return {};
}

Result<MeshHandle> Renderer::addMesh(std::span<const Vertex> vertices, std::span<const uint32_t> indices) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (vertices.empty() || indices.empty())
		return makeError("mesh has no vertices or indices", "eos.render");

	Mesh mesh;
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "mesh vertices";
	descriptor.size = vertices.size_bytes();
	descriptor.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
	mesh.vertexBuffer = device_.CreateBuffer(&descriptor);
	if (!mesh.vertexBuffer)
		return makeError("failed to create vertex buffer", "eos.render");
	if (auto result = upload_.write(mesh.vertexBuffer, 0, vertices.data(), vertices.size_bytes()); !result)
		return makeError(result.error().message, result.error().code);

	descriptor.label = "mesh indices";
	descriptor.size = indices.size_bytes();
	descriptor.usage = wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst;
	mesh.indexBuffer = device_.CreateBuffer(&descriptor);
	if (!mesh.indexBuffer)
		return makeError("failed to create index buffer", "eos.render");
	if (auto result = upload_.write(mesh.indexBuffer, 0, indices.data(), indices.size_bytes()); !result)
		return makeError(result.error().message, result.error().code);

	mesh.indexCount = static_cast<uint32_t>(indices.size());
	meshes_.push_back(std::move(mesh));
	return MeshHandle{static_cast<uint32_t>(meshes_.size() - 1)};
}

Result<MaterialHandle> Renderer::addMaterial(const MaterialDesc& desc) {
	if (!device_ || material_ == nullptr)
		return makeError("renderer is not initialized", "eos.render");
	if (desc.variant >= materialVertexModules_.size() || !materialVertexModules_[desc.variant] ||
		!materialFragmentModules_[desc.variant])
		return makeError("material variant is not available", "eos.render");
	if (desc.levels.empty() || desc.levels.front().data == nullptr || desc.levels.front().width == 0 ||
		desc.levels.front().height == 0)
		return makeError("material has no base color texture", "eos.render");

	MaterialInstance material;
	material.variant = desc.variant;
	material.doubleSided = desc.doubleSided;
	material.renderState = material_->renderState;
	if (desc.doubleSided)
		material.renderState.cull = wgpu::CullMode::None;
	material.baseColor = desc.baseColor;
	material.alphaCutoff = desc.alphaCutoff;
	material.uniformSize = materialUniformSize(*material_);

	{
		wgpu::BufferDescriptor bufferDescriptor{};
		bufferDescriptor.label = "material params";
		bufferDescriptor.size = material.uniformSize;
		bufferDescriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
		material.uniformBuffer = device_.CreateBuffer(&bufferDescriptor);
		if (!material.uniformBuffer)
			return makeError("failed to create material uniform buffer", "eos.render");
	}

	const uint32_t width = desc.levels.front().width;
	const uint32_t height = desc.levels.front().height;
	for (uint32_t index = 0; index < desc.levels.size(); ++index) {
		const TextureLevelView& level = desc.levels[index];
		const uint32_t expectedWidth = std::max(1u, width >> index);
		const uint32_t expectedHeight = std::max(1u, height >> index);
		if (level.data == nullptr || level.width != expectedWidth || level.height != expectedHeight)
			return makeError("invalid base color mip chain", "eos.render");
	}

	wgpu::TextureDescriptor textureDescriptor{};
	textureDescriptor.label = "base color";
	textureDescriptor.size = {width, height, 1};
	textureDescriptor.mipLevelCount = static_cast<uint32_t>(desc.levels.size());
	textureDescriptor.format = desc.srgb ? wgpu::TextureFormat::RGBA8UnormSrgb : wgpu::TextureFormat::RGBA8Unorm;
	textureDescriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
	material.texture = device_.CreateTexture(&textureDescriptor);
	if (!material.texture)
		return makeError("failed to create base color texture", "eos.render");
	material.view = material.texture.CreateView();

	for (uint32_t index = 0; index < desc.levels.size(); ++index) {
		const TextureLevelView& level = desc.levels[index];
		wgpu::TexelCopyTextureInfo destination{};
		destination.texture = material.texture;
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

	if (auto result = uploadMaterialUniform(material); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = createMaterialBindGroup(material); !result)
		return makeError(result.error().message, result.error().code);
	materials_.push_back(std::move(material));

	if (auto result = requestMaterialPipeline(materials_.back()); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = requestPrepassPipeline(materials_.back().renderState); !result)
		return makeError(result.error().message, result.error().code);

	return MaterialHandle{static_cast<uint32_t>(materials_.size() - 1)};
}

Result<void> Renderer::uploadMaterialUniform(const MaterialInstance& material) {
	eos::material::ParameterBlock parameters(*material_);
	if (!parameters.set("baseColor", material.baseColor))
		return makeError("material parameter baseColor is missing", "eos.render");
	if (!parameters.set("alphaCutoff", material.alphaCutoff))
		return makeError("material parameter alphaCutoff is missing", "eos.render");
	if (parameters.bytes().size() > material.uniformSize)
		return makeError("material parameter block exceeds its uniform buffer", "eos.render");
	return upload_.write(material.uniformBuffer, 0, parameters.bytes().data(), parameters.bytes().size());
}

Result<void> Renderer::createMaterialBindGroup(MaterialInstance& material) {
	std::vector<wgpu::BindGroupEntry> entries;
	for (const eos::material::BindingDesc& binding : material_->bindings) {
		if (binding.group != 2)
			continue;
		wgpu::BindGroupEntry entry{};
		entry.binding = binding.binding;
		switch (binding.kind) {
		case eos::material::BindingKind::UniformBuffer:
			entry.buffer = material.uniformBuffer;
			entry.size = wgpu::kWholeSize;
			break;
		case eos::material::BindingKind::Texture:
			entry.textureView = material.view;
			break;
		case eos::material::BindingKind::Sampler:
			entry.sampler = baseColorSampler_;
			break;
		case eos::material::BindingKind::StorageBuffer:
			return makeError("material storage bindings are not supported", "eos.render");
		}
		entries.push_back(entry);
	}
	if (entries.empty())
		return makeError("material has no group-2 bindings", "eos.render");

	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "material bind group";
	descriptor.layout = materialLayout_;
	descriptor.entryCount = static_cast<uint32_t>(entries.size());
	descriptor.entries = entries.data();
	material.bindGroup = device_.CreateBindGroup(&descriptor);
	if (!material.bindGroup)
		return makeError("failed to create material bind group", "eos.render");
	return {};
}

Result<void> Renderer::setMaterialBaseColor(MaterialHandle handle, const eos::math::Vec4f& color) {
	if (handle.index >= materials_.size())
		return makeError("invalid material handle", "eos.render");
	materials_[handle.index].baseColor = color;
	return uploadMaterialUniform(materials_[handle.index]);
}

Result<void> Renderer::setMaterialAlphaCutoff(MaterialHandle handle, float cutoff) {
	if (handle.index >= materials_.size())
		return makeError("invalid material handle", "eos.render");
	materials_[handle.index].alphaCutoff = cutoff;
	return uploadMaterialUniform(materials_[handle.index]);
}

Result<void> Renderer::setOverride(std::string_view name, double value) {
	if (!device_ || material_ == nullptr)
		return makeError("renderer is not initialized", "eos.render");

	const auto declaration =
		std::find_if(material_->overrides.begin(), material_->overrides.end(), [&](const auto& override) {
			return override.name == name;
		});
	if (declaration == material_->overrides.end())
		return makeError("material does not declare override " + std::string(name), "eos.render");

	const auto existing = std::find_if(
		overrideValues_.begin(), overrideValues_.end(), [&](const auto& entry) { return entry.first == name; });
	if (existing != overrideValues_.end())
		existing->second = value;
	else
		overrideValues_.emplace_back(std::string(name), value);

	for (const MaterialInstance& material : materials_)
		pipelines_.erase(materialPipelineKey(material.variant, material.renderState));
	return {};
}

Result<void> Renderer::requestMaterialPipeline(const MaterialInstance& material) {
	const uint64_t key = materialPipelineKey(material.variant, material.renderState);
	if (pipelines_.get(key) || pipelines_.pending(key))
		return {};
	if (pipelines_.failed(key))
		return makeError("material pipeline failed to compile", "eos.render");

	wgpu::VertexAttribute attributes[3]{};
	attributes[0].format = wgpu::VertexFormat::Float32x3;
	attributes[0].offset = offsetof(Vertex, position);
	attributes[0].shaderLocation = 0;
	attributes[1].format = wgpu::VertexFormat::Float32x3;
	attributes[1].offset = offsetof(Vertex, normal);
	attributes[1].shaderLocation = 1;
	attributes[2].format = wgpu::VertexFormat::Float32x2;
	attributes[2].offset = offsetof(Vertex, uv);
	attributes[2].shaderLocation = 2;

	wgpu::VertexBufferLayout vertexLayout{};
	vertexLayout.arrayStride = sizeof(Vertex);
	vertexLayout.stepMode = wgpu::VertexStepMode::Vertex;
	vertexLayout.attributeCount = 3;
	vertexLayout.attributes = attributes;

	wgpu::ColorTargetState target{};
	target.format = wgpu::TextureFormat::RGBA16Float;

	wgpu::FragmentState fragment{};
	fragment.module = materialFragmentModules_[material.variant];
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
	depth.depthWriteEnabled = material.renderState.depthWrite;
	depth.depthCompare =
		material.renderState.depthTest ? wgpu::CompareFunction::Greater : wgpu::CompareFunction::Always;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "material pipeline";
	descriptor.layout = materialPipelineLayout_;
	descriptor.vertex.module = materialVertexModules_[material.variant];
	descriptor.vertex.entryPoint = "vsMain";
	descriptor.vertex.bufferCount = 1;
	descriptor.vertex.buffers = &vertexLayout;
	if (!vertexConstants.empty()) {
		descriptor.vertex.constantCount = static_cast<uint32_t>(vertexConstants.size());
		descriptor.vertex.constants = vertexConstants.data();
	}
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = material.renderState.cull;
	descriptor.depthStencil = &depth;
	descriptor.multisample.count = 4;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, key, descriptor);
	return {};
}

Result<void> Renderer::requestPrepassPipeline(const eos::material::RenderState& state) {
	const uint64_t key = prepassPipelineKey(state);
	if (pipelines_.get(key) || pipelines_.pending(key))
		return {};
	if (pipelines_.failed(key))
		return makeError("prepass pipeline failed to compile", "eos.render");

	wgpu::VertexAttribute attributes[3]{};
	attributes[0].format = wgpu::VertexFormat::Float32x3;
	attributes[0].offset = offsetof(Vertex, position);
	attributes[0].shaderLocation = 0;
	attributes[1].format = wgpu::VertexFormat::Float32x3;
	attributes[1].offset = offsetof(Vertex, normal);
	attributes[1].shaderLocation = 1;
	attributes[2].format = wgpu::VertexFormat::Float32x2;
	attributes[2].offset = offsetof(Vertex, uv);
	attributes[2].shaderLocation = 2;

	wgpu::VertexBufferLayout vertexLayout{};
	vertexLayout.arrayStride = sizeof(Vertex);
	vertexLayout.stepMode = wgpu::VertexStepMode::Vertex;
	vertexLayout.attributeCount = 3;
	vertexLayout.attributes = attributes;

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
	depth.depthWriteEnabled = state.depthWrite;
	depth.depthCompare = state.depthTest ? wgpu::CompareFunction::Greater : wgpu::CompareFunction::Always;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "prepass pipeline";
	descriptor.layout = prepassPipelineLayout_;
	descriptor.vertex.module = prepassVertexModule_;
	descriptor.vertex.entryPoint = "vsMain";
	descriptor.vertex.bufferCount = 1;
	descriptor.vertex.buffers = &vertexLayout;
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = state.cull;
	descriptor.depthStencil = &depth;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, key, descriptor);
	return {};
}

Result<void> Renderer::requestOutputPipeline(wgpu::TextureFormat format) {
	const uint64_t key = outputPipelineKey(format);
	if (pipelines_.get(key) || pipelines_.pending(key))
		return {};
	if (pipelines_.failed(key))
		return makeError("output pipeline failed to compile", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = format;

	wgpu::FragmentState fragment{};
	fragment.module = outputFragmentModule_;
	fragment.entryPoint = "fsMain";
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "output pipeline";
	descriptor.layout = outputPipelineLayout_;
	descriptor.vertex.module = outputVertexModule_;
	descriptor.vertex.entryPoint = "vsMain";
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, key, descriptor);
	return {};
}

Result<void> Renderer::requestAllPipelines(wgpu::TextureFormat format) {
	if (auto result = requestOutputPipeline(format); !result)
		return result;
	for (const MaterialInstance& material : materials_) {
		if (auto result = requestMaterialPipeline(material); !result)
			return result;
		if (auto result = requestPrepassPipeline(material.renderState); !result)
			return result;
	}
	return {};
}

Result<void> Renderer::prepare(wgpu::TextureFormat targetFormat) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	return requestAllPipelines(targetFormat);
}

bool Renderer::ready(wgpu::TextureFormat targetFormat) const {
	if (!initialized() || !pipelines_.get(outputPipelineKey(targetFormat)))
		return false;
	for (const MaterialInstance& material : materials_) {
		if (!pipelines_.get(materialPipelineKey(material.variant, material.renderState)))
			return false;
		if (!pipelines_.get(prepassPipelineKey(material.renderState)))
			return false;
	}
	return true;
}

void Renderer::buildBatches() {
	batches_.clear();
	for (uint32_t index = 0; index < renderItems_.size(); ++index) {
		const RenderItem& item = renderItems_[index];
		if (item.mesh >= meshes_.size() || item.material >= materials_.size())
			continue;
		if (!batches_.empty() && batches_.back().mesh == item.mesh && batches_.back().material == item.material) {
			++batches_.back().instanceCount;
		} else {
			batches_.push_back({item.mesh, item.material, index, 1});
		}
	}
}

Result<void> Renderer::updateFrameData(const Scene& scene, const View& view, uint32_t width, uint32_t height) {
	const Camera& camera = view.camera;
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	const float exposure = camera.exposure();
	const eos::math::Vec3f lightDirection = eos::math::normalize(scene.light.direction);
	const float ambientFraction = std::max(0.0f, view.ambientFraction);

	const eos::math::Mat4f viewMatrix = camera.view();
	ViewParams viewParams{};
	viewParams.viewProj = camera.projection(aspect) * viewMatrix;
	viewParams.view = viewMatrix;
	viewParams.lightDirIntensity = {lightDirection, scene.light.illuminance};
	viewParams.lightColor = {scene.light.color, 1.0f};
	viewParams.cameraPosExposure = {camera.position, exposure};
	viewParams.ambient = {scene.light.color * (scene.light.illuminance * ambientFraction), 0.0f};
	if (auto result = upload_.write(viewBuffer_, 0, &viewParams, sizeof(viewParams)); !result)
		return result;

	objectData_.resize(renderItems_.size());
	for (size_t index = 0; index < renderItems_.size(); ++index) {
		const RenderItem& item = renderItems_[index];
		ObjectData& object = objectData_[index];
		object.model = item.transform;
		object.normalMatrix = eos::math::normalMatrix4(item.transform);
		object.id = item.objectId;
	}
	if (!objectData_.empty()) {
		if (auto result = upload_.write(objectBuffer_, 0, objectData_.data(), objectData_.size() * sizeof(ObjectData));
			!result)
			return result;
	}

	OutputParams output{};
	output.exposure = 1.0f;
	output.tonemap = view.outputTransform;
	if (auto result = upload_.write(outputBuffer_, 0, &output, sizeof(output)); !result)
		return result;
	return {};
}

Result<void> Renderer::render(
	Scene& scene,
	const View& view,
	const wgpu::TextureView& target,
	wgpu::TextureFormat targetFormat,
	uint32_t width,
	uint32_t height) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!target)
		return makeError("render target is null", "eos.render");
	if (width == 0 || height == 0)
		return makeError("render target has zero size", "eos.render");
	if (meshes_.empty())
		return makeError("no meshes were added", "eos.render");
	if (materials_.empty())
		return makeError("no materials were added", "eos.render");

	const std::span<const RenderItem> items = scene.buildRenderItems();
	renderItems_.assign(items.begin(), items.end());
	buildBatches();
	if (batches_.empty())
		return makeError("no drawable render items", "eos.render");

	if (auto result = prepare(targetFormat); !result)
		return result;
	const wgpu::RenderPipeline outputPipeline = pipelines_.get(outputPipelineKey(targetFormat));
	if (!outputPipeline)
		return makeError("output pipeline is not ready", "eos.render");
	if (auto result = ensureObjectBuffer(static_cast<uint32_t>(renderItems_.size())); !result)
		return result;
	if (auto result = updateFrameData(scene, view, width, height); !result)
		return result;
	frameGraph_.beginFrame();

	const auto createTexture = [&](uint64_t key,
								   wgpu::TextureFormat format,
								   uint32_t textureWidth,
								   uint32_t textureHeight,
								   uint32_t samples,
								   wgpu::TextureUsage usage,
								   const char* label) {
		eos::render::TextureDesc descriptor{};
		descriptor.label = label;
		descriptor.format = format;
		descriptor.width = textureWidth;
		descriptor.height = textureHeight;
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

	frameGraph_.addPass("prepass")
		.write(prepassDepth)
		.write(prepassNormal)
		.write(prepassId)
		.execute([this, prepassNormal, prepassId, prepassDepth](eos::render::PassContext& context) {
			renderPrepass(context, prepassNormal, prepassId, prepassDepth);
		});
	frameGraph_.addPass("forward")
		.write(hdrMsaa)
		.write(hdrResolved)
		.write(depthMsaa)
		.execute([this, hdrMsaa, hdrResolved, depthMsaa](eos::render::PassContext& context) {
			renderForward(context, hdrMsaa, hdrResolved, depthMsaa);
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

	wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
	frameGraph_.execute(encoder);
	wgpu::CommandBuffer commands = encoder.Finish();
	queue_.Submit(1, &commands);
	return {};
}

void Renderer::renderPrepass(
	eos::render::PassContext& context,
	eos::render::TextureHandle normal,
	eos::render::TextureHandle id,
	eos::render::TextureHandle depth) {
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
	descriptor.label = "prepass";
	descriptor.colorAttachmentCount = 2;
	descriptor.colorAttachments = colorAttachments;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetBindGroup(0, viewBindGroup_);
	pass.SetBindGroup(3, objectBindGroup_);
	++stats_.passes;
	for (const Batch& batch : batches_) {
		const MaterialInstance& material = materials_[batch.material];
		const Mesh& mesh = meshes_[batch.mesh];
		if (!mesh.indexCount)
			continue;
		const wgpu::RenderPipeline prepassPipeline = pipelines_.get(prepassPipelineKey(material.renderState));
		const wgpu::RenderPipeline colorPipeline =
			pipelines_.get(materialPipelineKey(material.variant, material.renderState));
		if (!prepassPipeline || !colorPipeline)
			continue;
		pass.SetPipeline(prepassPipeline);
		pass.SetBindGroup(2, material.bindGroup);
		pass.SetVertexBuffer(0, mesh.vertexBuffer);
		pass.SetIndexBuffer(mesh.indexBuffer, wgpu::IndexFormat::Uint32);
		pass.DrawIndexed(mesh.indexCount, batch.instanceCount, 0, 0, batch.firstInstance);
		++stats_.draws;
		stats_.instances += batch.instanceCount;
		stats_.bindGroups += 3;
		++stats_.pipelineBinds;
	}
	pass.End();
}

void Renderer::renderForward(
	eos::render::PassContext& context,
	eos::render::TextureHandle color,
	eos::render::TextureHandle resolved,
	eos::render::TextureHandle depth) {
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
	descriptor.label = "forward";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetBindGroup(0, viewBindGroup_);
	pass.SetBindGroup(3, objectBindGroup_);
	++stats_.passes;
	for (const Batch& batch : batches_) {
		const MaterialInstance& material = materials_[batch.material];
		const Mesh& mesh = meshes_[batch.mesh];
		if (!mesh.indexCount)
			continue;
		const wgpu::RenderPipeline prepassPipeline = pipelines_.get(prepassPipelineKey(material.renderState));
		const wgpu::RenderPipeline colorPipeline =
			pipelines_.get(materialPipelineKey(material.variant, material.renderState));
		if (!prepassPipeline || !colorPipeline)
			continue;
		pass.SetPipeline(colorPipeline);
		pass.SetBindGroup(2, material.bindGroup);
		pass.SetVertexBuffer(0, mesh.vertexBuffer);
		pass.SetIndexBuffer(mesh.indexBuffer, wgpu::IndexFormat::Uint32);
		pass.DrawIndexed(mesh.indexCount, batch.instanceCount, 0, 0, batch.firstInstance);
		++stats_.draws;
		stats_.instances += batch.instanceCount;
		stats_.bindGroups += 3;
		++stats_.pipelineBinds;
	}
	pass.End();
}

void Renderer::renderOutput(
	eos::render::PassContext& context,
	eos::render::TextureHandle target,
	const wgpu::RenderPipeline& pipeline) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 1.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "output";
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

Result<void> Renderer::ensureHdrBindGroup(const wgpu::TextureView& view) {
	if (!view)
		return makeError("resolved HDR view is null", "eos.render");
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
		return makeError("failed to create HDR bind group", "eos.render");
	return {};
}

Result<void> Renderer::reloadMaterial(std::string_view json) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");

	auto library = eos::material::Library::fromJson(json);
	if (!library)
		return makeError(library.error().message, library.error().code);
	const eos::material::MaterialDesc* material = library->find(materialName_);
	if (material == nullptr)
		return makeError("reloaded pack is missing " + materialName_, "eos.render");

	uint32_t variantCount = 0;
	for (const eos::material::VariantDesc& variant : material->variants)
		variantCount = std::max(variantCount, variant.key + 1);
	if (variantCount == 0)
		return makeError("reloaded pack has no variants", "eos.render");
	if (auto result = eos::material::validateSharedLayouts(*material, *prepass_); !result)
		return makeError(result.error().message, result.error().code);
	if (material->renderState.queue != 2000) {
		EOS_LOG_WARN(
			kLogger,
			"material '{}' declares queue {}; M1 sorts by material/depth and consumes queues in M2",
			material->name,
			material->renderState.queue);
	}

	std::vector<wgpu::ShaderModule> vertexModules(variantCount);
	std::vector<wgpu::ShaderModule> fragmentModules(variantCount);
	for (const eos::material::VariantDesc& variant : material->variants) {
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

	auto layout = eos::material::createBindGroupLayout(device_, *material, 2);
	if (!layout)
		return makeError(layout.error().message, layout.error().code);

	wgpu::BindGroupLayout layouts[4] = {viewLayout_, emptyLayout_, *layout, objectLayout_};
	wgpu::PipelineLayoutDescriptor layoutDescriptor{};
	layoutDescriptor.label = "reloaded material pipeline layout";
	layoutDescriptor.bindGroupLayoutCount = 4;
	layoutDescriptor.bindGroupLayouts = layouts;
	wgpu::PipelineLayout pipelineLayout = device_.CreatePipelineLayout(&layoutDescriptor);
	if (!pipelineLayout)
		return makeError("failed to create reloaded pipeline layout", "eos.render");

	const uint64_t uniformSize = materialUniformSize(*material);
	std::vector<wgpu::Buffer> uniforms(materials_.size());
	std::vector<wgpu::BindGroup> bindGroups(materials_.size());
	for (size_t index = 0; index < materials_.size(); ++index) {
		MaterialInstance& instance = materials_[index];
		wgpu::BufferDescriptor bufferDescriptor{};
		bufferDescriptor.label = "material params";
		bufferDescriptor.size = uniformSize;
		bufferDescriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
		uniforms[index] = device_.CreateBuffer(&bufferDescriptor);
		if (!uniforms[index])
			return makeError("failed to create reloaded material buffer", "eos.render");

		std::vector<wgpu::BindGroupEntry> entries;
		for (const eos::material::BindingDesc& binding : material->bindings) {
			if (binding.group != 2)
				continue;
			wgpu::BindGroupEntry entry{};
			entry.binding = binding.binding;
			switch (binding.kind) {
			case eos::material::BindingKind::UniformBuffer:
				entry.buffer = uniforms[index];
				entry.size = wgpu::kWholeSize;
				break;
			case eos::material::BindingKind::Texture:
				entry.textureView = instance.view;
				break;
			case eos::material::BindingKind::Sampler:
				entry.sampler = baseColorSampler_;
				break;
			case eos::material::BindingKind::StorageBuffer:
				return makeError("material storage bindings are not supported", "eos.render");
			}
			entries.push_back(entry);
		}
		wgpu::BindGroupDescriptor bindGroupDescriptor{};
		bindGroupDescriptor.label = "reloaded material bind group";
		bindGroupDescriptor.layout = *layout;
		bindGroupDescriptor.entryCount = static_cast<uint32_t>(entries.size());
		bindGroupDescriptor.entries = entries.data();
		bindGroups[index] = device_.CreateBindGroup(&bindGroupDescriptor);
		if (!bindGroups[index])
			return makeError("failed to create reloaded material bind group", "eos.render");
	}

	materialLibrary_ = std::move(*library);
	material_ = materialLibrary_.find(materialName_);
	materialVertexModules_ = std::move(vertexModules);
	materialFragmentModules_ = std::move(fragmentModules);
	materialLayout_ = *layout;
	materialPipelineLayout_ = pipelineLayout;

	for (size_t index = 0; index < materials_.size(); ++index) {
		MaterialInstance& instance = materials_[index];
		const eos::material::RenderState oldState = instance.renderState;
		for (uint32_t variant = 0; variant < materialVertexModules_.size(); ++variant)
			pipelines_.erase(materialPipelineKey(variant, oldState));
		pipelines_.erase(prepassPipelineKey(oldState));

		instance.uniformBuffer = uniforms[index];
		instance.uniformSize = uniformSize;
		instance.bindGroup = bindGroups[index];
		instance.renderState = material_->renderState;
		if (instance.doubleSided)
			instance.renderState.cull = wgpu::CullMode::None;
		if (auto result = uploadMaterialUniform(instance); !result)
			return result;
	}

	for (const MaterialInstance& instance : materials_) {
		if (auto result = requestMaterialPipeline(instance); !result)
			return result;
		if (auto result = requestPrepassPipeline(instance.renderState); !result)
			return result;
	}
	return {};
}

Result<void> Renderer::reloadMaterialFromFile(const std::string& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return makeError("could not open material JSON: " + path, "eos.render");
	std::ostringstream buffer;
	buffer << file.rdbuf();
	return reloadMaterial(buffer.str());
}

void Renderer::shutdown() {
	pipelines_.clear();
	frameGraph_ = eos::render::FrameGraph{};
	viewBindGroup_ = {};
	objectBindGroup_ = {};
	outputParamsBindGroup_ = {};
	hdrBindGroup_ = {};
	hdrView_ = {};
	baseColorSampler_ = {};
	hdrSampler_ = {};
	viewBuffer_ = {};
	objectBuffer_ = {};
	outputBuffer_ = {};
	materialVertexModules_.clear();
	materialFragmentModules_.clear();
	outputVertexModule_ = {};
	outputFragmentModule_ = {};
	prepassVertexModule_ = {};
	prepassFragmentModule_ = {};
	viewLayout_ = {};
	emptyLayout_ = {};
	materialLayout_ = {};
	objectLayout_ = {};
	prepassViewLayout_ = {};
	prepassMaterialLayout_ = {};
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
	output_ = nullptr;
	prepass_ = nullptr;
	materialName_.clear();
	requestedOutputFormats_.clear();
	meshes_.clear();
	materials_.clear();
	batches_.clear();
	renderItems_.clear();
	objectData_.clear();
	objectCapacity_ = 0;
	overrideValues_.clear();
	stats_.reset();
	upload_ = {};
	queue_ = nullptr;
	device_ = nullptr;
}

} // namespace eos::render
