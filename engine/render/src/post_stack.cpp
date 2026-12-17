#include "eos/render/post_stack.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "eos/builtin_materials/materials.h"
#include "eos/core/log.h"
#include "eos/gpu/upload_ring.h"
#include "eos/render/render_passes.h"

namespace eos::render {
namespace {

// Intensity is calibrated at the five-level 256px bloom look; effective
// intensity scales inversely with the resolution-derived level count.
constexpr float kBloomIntensityReferenceLevels = 5.0f;

struct OutputParams {
	float exposure = 0.0f;
	uint32_t tonemap = 1;
	float pad0 = 0.0f;
	float pad1 = 0.0f;
};

static_assert(sizeof(OutputParams) == 16);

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

uint32_t bloomLevelCount(uint32_t width, uint32_t height) noexcept {
	const uint32_t minimum = std::min(width, height);
	if (minimum < 2)
		return 0;
	uint32_t log2 = 0;
	for (uint32_t value = minimum; value > 1; value >>= 1)
		++log2;
	const uint32_t levels = log2 > 3 ? log2 - 3 : 1;
	return std::min(levels, kBloomMaxLevels);
}

Result<void> PostStack::initialize(wgpu::Device device, const RendererConfig& config, uint32_t passParamsStride) {
	device_ = std::move(device);
	const eos::builtin::MaterialAssets& builtins = eos::builtin::materialAssets();
	const std::string_view outputJson = config.outputJson.empty() ? builtins.outputJson : config.outputJson;
	const std::string_view edgeJson = config.edgeJson.empty() ? builtins.edgeJson : config.edgeJson;
	const std::string_view edgeMaskJson = config.edgeMaskJson.empty() ? builtins.edgeMaskJson : config.edgeMaskJson;
	const std::string_view bloomDownJson = config.bloomDownJson.empty() ? builtins.bloomDownJson : config.bloomDownJson;
	const std::string_view bloomUpJson = config.bloomUpJson.empty() ? builtins.bloomUpJson : config.bloomUpJson;

	auto initPostPass =
		[&](FullscreenPassId id, std::string_view json, FullscreenPassConfig passConfig) -> Result<void> {
		return postPasses_[static_cast<size_t>(id)].initialize(device_, json, std::move(passConfig));
	};
	const auto uniformBinding = [](uint32_t binding, uint32_t buffer, uint64_t size) {
		return FullscreenPassBindingSpec{binding, FullscreenBindingKind::UniformBuffer, buffer, size};
	};
	const auto storageBinding = [](uint32_t binding, uint32_t buffer) {
		return FullscreenPassBindingSpec{binding, FullscreenBindingKind::StorageBuffer, buffer, 0};
	};
	const auto textureBinding = [](uint32_t binding, uint32_t view) {
		return FullscreenPassBindingSpec{binding, FullscreenBindingKind::Texture, view, 0};
	};
	const auto samplerBinding = [](uint32_t binding) {
		return FullscreenPassBindingSpec{binding, FullscreenBindingKind::Sampler, 0, 0};
	};
	const auto makeGroup = [](std::initializer_list<FullscreenPassBindingSpec> bindings) {
		FullscreenPassGroupSpec group;
		for (const FullscreenPassBindingSpec& binding : bindings)
			group.bindings[group.bindingCount++] = binding;
		return group;
	};

	{
		FullscreenPassConfig outputConfig;
		outputConfig.label = "output";
		outputConfig.owner = PipelineOwner::Output;
		outputConfig.renderPass = RenderPassType::Output;
		outputConfig.blend = eos::material::BlendMode::Opaque;
		outputConfig.materialName = std::string(config.outputName);
		outputConfig.groupCount = 2;
		outputConfig.groups[0] = makeGroup({textureBinding(0, 0), samplerBinding(1)});
		outputConfig.groups[1] = makeGroup({uniformBinding(0, 0, sizeof(OutputParams))});
		if (auto result = initPostPass(FullscreenPassId::Output, outputJson, std::move(outputConfig)); !result)
			return result;
	}

	if (!edgeJson.empty()) {
		FullscreenPassConfig edgeConfig;
		edgeConfig.label = "edge";
		edgeConfig.owner = PipelineOwner::Edge;
		edgeConfig.renderPass = RenderPassType::Edges;
		edgeConfig.blend = eos::material::BlendMode::Alpha;
		edgeConfig.materialName = std::string(config.edgeName);
		edgeConfig.groupCount = 1;
		edgeConfig.groups[0] = makeGroup({
			uniformBinding(0, 0, sizeof(EdgeParams)),
			textureBinding(1, 0),
			storageBinding(2, 1),
		});
		if (auto result = initPostPass(FullscreenPassId::Edges, edgeJson, std::move(edgeConfig)); !result)
			return result;

		if (edgeMaskJson.empty())
			return makeError("edge pass requires an edge mask pack", "eos.render");
		FullscreenPassConfig edgeMaskConfig;
		edgeMaskConfig.label = "edge mask";
		edgeMaskConfig.owner = PipelineOwner::EdgeMask;
		edgeMaskConfig.renderPass = RenderPassType::Edges;
		edgeMaskConfig.blend = eos::material::BlendMode::Opaque;
		edgeMaskConfig.materialName = std::string(config.edgeMaskName);
		edgeMaskConfig.groupCount = 1;
		edgeMaskConfig.groups[0] = makeGroup({
			uniformBinding(0, 0, sizeof(EdgeParams)),
			textureBinding(1, 0),
			textureBinding(2, 1),
			textureBinding(3, 2),
			storageBinding(4, 1),
		});
		if (auto result = initPostPass(FullscreenPassId::EdgeMask, edgeMaskJson, std::move(edgeMaskConfig)); !result)
			return result;
	}

	{
		FullscreenPassConfig bloomDownConfig;
		bloomDownConfig.label = "bloom down";
		bloomDownConfig.owner = PipelineOwner::BloomDown;
		bloomDownConfig.renderPass = RenderPassType::Bloom;
		bloomDownConfig.blend = eos::material::BlendMode::Opaque;
		bloomDownConfig.materialName = std::string(config.bloomDownName);
		bloomDownConfig.groupCount = 1;
		bloomDownConfig.groups[0] =
			makeGroup({uniformBinding(0, 0, sizeof(BloomParams)), textureBinding(1, 0), samplerBinding(2)});
		if (auto result = initPostPass(FullscreenPassId::BloomDown, bloomDownJson, std::move(bloomDownConfig));
			!result) {
			return result;
		}

		FullscreenPassConfig bloomUpConfig;
		bloomUpConfig.label = "bloom up";
		bloomUpConfig.owner = PipelineOwner::BloomUp;
		bloomUpConfig.renderPass = RenderPassType::Bloom;
		bloomUpConfig.blend = eos::material::BlendMode::Additive;
		bloomUpConfig.materialName = std::string(config.bloomUpName);
		bloomUpConfig.groupCount = 1;
		bloomUpConfig.groups[0] =
			makeGroup({uniformBinding(0, 0, sizeof(BloomParams)), textureBinding(1, 0), samplerBinding(2)});
		if (auto result = initPostPass(FullscreenPassId::BloomUp, bloomUpJson, std::move(bloomUpConfig)); !result)
			return result;
	}

	{
		wgpu::SamplerDescriptor descriptor{};
		descriptor.label = "hdr sampler";
		descriptor.addressModeU = wgpu::AddressMode::ClampToEdge;
		descriptor.addressModeV = wgpu::AddressMode::ClampToEdge;
		descriptor.addressModeW = wgpu::AddressMode::ClampToEdge;
		descriptor.magFilter = wgpu::FilterMode::Linear;
		descriptor.minFilter = wgpu::FilterMode::Linear;
		descriptor.mipmapFilter = wgpu::MipmapFilterMode::Linear;
		hdrSampler_ = device_.CreateSampler(&descriptor);
		if (!hdrSampler_)
			return makeError("failed to create hdr sampler", "eos.render");
	}

	auto bloomParams = createBuffer(
		device_,
		static_cast<uint64_t>(passParamsStride) * 2 * kBloomMaxLevels,
		wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
		"bloom params");
	if (!bloomParams)
		return makeError(bloomParams.error().message, bloomParams.error().code);
	bloomParamsBuffer_ = *bloomParams;
	bloomParamsStride_ = passParamsStride;

	auto outputBuffer = createBuffer(
		device_, sizeof(OutputParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "output params");
	if (!outputBuffer)
		return makeError(outputBuffer.error().message, outputBuffer.error().code);
	outputBuffer_ = *outputBuffer;

	if (postPasses_[static_cast<size_t>(FullscreenPassId::Edges)].configured()) {
		auto edgeParams = createBuffer(
			device_, sizeof(EdgeParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "edge params");
		if (!edgeParams)
			return makeError(edgeParams.error().message, edgeParams.error().code);
		edgeParamsBuffer_ = *edgeParams;

		auto edgeGroups = createBuffer(
			device_, sizeof(EdgeGroupParams), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst, "edge groups");
		if (!edgeGroups)
			return makeError(edgeGroups.error().message, edgeGroups.error().code);
		edgeGroupBuffer_ = *edgeGroups;
		edgeGroupCapacity_ = 1;
	}
	return {};
}

void PostStack::release() noexcept {
	for (FullscreenPass& pass : postPasses_)
		pass.release();
	preparedPostPipelines_ = {};
	hdrSampler_ = {};
	outputBuffer_ = {};
	bloomParamsBuffer_ = {};
	bloomParamsStride_ = 0;
	edgeParamsBuffer_ = {};
	edgeGroupBuffer_ = {};
	edgeGroupCapacity_ = 0;
	edgeGroupData_.clear();
	device_ = nullptr;
}

void PostStack::beginFrame() noexcept {
	for (FullscreenPass& pass : postPasses_)
		pass.beginFrame();
}

bool PostStack::ownsLibrary(std::string_view name) const noexcept {
	for (const FullscreenPass& pass : postPasses_) {
		if (pass.configured() && pass.libraryName() == name)
			return true;
	}
	return false;
}

Result<void> PostStack::replaceLibrary(
	eos::material::Library library,
	PipelineRegistry& registry,
	eos::gpu::PipelineCache& pipelines,
	wgpu::TextureFormat preparedFormat) {
	const std::string name(library.name());
	for (FullscreenPass& pass : postPasses_) {
		if (!pass.configured() || pass.libraryName() != name)
			continue;
		const PipelineOwner owner = pass.owner();
		if (auto result = pass.replaceLibrary(device_, std::move(library)); !result)
			return result;
		const std::vector<uint32_t> ids = registry.takeOwner(owner);
		for (const uint32_t id : ids)
			pipelines.erase(id);
		preparedPostPipelines_ = {};
		if (preparedFormat != wgpu::TextureFormat::Undefined) {
			if (auto result = requestPipelines(preparedFormat, registry, pipelines); !result)
				return result;
		}
		return {};
	}
	return makeError("reloaded pack '" + name + "' is not a loaded post pass", "eos.render");
}

Result<void> PostStack::requestPipeline(
	FullscreenPassId id,
	wgpu::TextureFormat format,
	PipelineRegistry& registry,
	eos::gpu::PipelineCache& pipelines) {
	FullscreenPass& pass = postPasses_[static_cast<size_t>(id)];
	PipelineRef& out = preparedPostPipelines_[static_cast<size_t>(id)];
	if (!pass.configured()) {
		out = {};
		return {};
	}
	auto requested = pass.requestPipeline(device_, registry, pipelines, format);
	if (!requested)
		return makeError(requested.error().message, requested.error().code);
	out = *requested;
	return {};
}

Result<void> PostStack::requestPipelines(
	wgpu::TextureFormat format,
	PipelineRegistry& registry,
	eos::gpu::PipelineCache& pipelines) {
	for (PipelineRef& ref : preparedPostPipelines_)
		ref = {};
	if (auto result = requestPipeline(FullscreenPassId::Output, format, registry, pipelines); !result)
		return result;
	if (edgesConfigured()) {
		if (auto result =
				requestPipeline(FullscreenPassId::Edges, wgpu::TextureFormat::RGBA16Float, registry, pipelines);
			!result)
			return result;
		if (auto result =
				requestPipeline(FullscreenPassId::EdgeMask, wgpu::TextureFormat::R32Uint, registry, pipelines);
			!result)
			return result;
	}
	if (postPasses_[static_cast<size_t>(FullscreenPassId::BloomDown)].configured() &&
		postPasses_[static_cast<size_t>(FullscreenPassId::BloomUp)].configured()) {
		if (auto result =
				requestPipeline(FullscreenPassId::BloomDown, wgpu::TextureFormat::RGBA16Float, registry, pipelines);
			!result)
			return result;
		if (auto result =
				requestPipeline(FullscreenPassId::BloomUp, wgpu::TextureFormat::RGBA16Float, registry, pipelines);
			!result)
			return result;
	}
	return {};
}

bool PostStack::ready(wgpu::TextureFormat targetFormat, const eos::gpu::PipelineCache& pipelines, bool requireEdges)
	const noexcept {
	(void)targetFormat;
	const auto postReady = [&](FullscreenPassId id) {
		const size_t index = static_cast<size_t>(id);
		if (!postPasses_[index].configured())
			return true;
		const PipelineRef ref = preparedPostPipelines_[index];
		return static_cast<bool>(ref) && static_cast<bool>(pipelines.get(ref.pipelineId));
	};
	if (!postReady(FullscreenPassId::Output))
		return false;
	if (edgesConfigured() && requireEdges &&
		(!postReady(FullscreenPassId::Edges) || !postReady(FullscreenPassId::EdgeMask))) {
		return false;
	}
	return true;
}

bool PostStack::ready(
	const View& view,
	wgpu::TextureFormat targetFormat,
	const eos::gpu::PipelineCache& pipelines,
	bool requireEdges) const noexcept {
	if (!ready(targetFormat, pipelines, requireEdges))
		return false;
	if (!view.bloom.enabled)
		return true;
	const size_t down = static_cast<size_t>(FullscreenPassId::BloomDown);
	const size_t up = static_cast<size_t>(FullscreenPassId::BloomUp);
	if (!postPasses_[down].configured() || !postPasses_[up].configured())
		return false;
	return preparedPostPipelines_[down] && pipelines.get(preparedPostPipelines_[down].pipelineId) &&
		   preparedPostPipelines_[up] && pipelines.get(preparedPostPipelines_[up].pipelineId);
}

bool PostStack::edgesConfigured() const noexcept {
	return postPasses_[static_cast<size_t>(FullscreenPassId::Edges)].configured();
}

bool PostStack::edgesActive(const EdgeGroupRegistry& edgeGroups) const noexcept {
	return edgesConfigured() && edgeGroups.anyEnabled();
}

Result<void> PostStack::updateFrameData(
	const View& view,
	uint32_t width,
	uint32_t height,
	const EdgeGroupRegistry& edgeGroups,
	eos::gpu::UploadRing& upload) {
	OutputParams output{};
	output.exposure = 1.0f;
	output.tonemap = view.outputTransform;
	if (auto result = upload.write(outputBuffer_, 0, &output, sizeof(output)); !result)
		return result;

	if (edgesConfigured() && !edgeGroups.empty()) {
		const size_t groupSlots = edgeGroups.slotCount();
		EdgeParams edges{};
		float maxRadiusPixels = 0.0f;
		edgeGroups.forEach([&](eos::world::EdgeGroupHandle, const EdgeGroupDesc& group) {
			if (!group.enabled)
				return;
			const float thickness = std::max(1.0f, std::round(group.width * static_cast<float>(height) * 0.5f));
			maxRadiusPixels = std::max(maxRadiusPixels, std::floor((thickness - 1.0f) * 0.5f));
		});
		edges.viewport = {
			static_cast<float>(width),
			static_cast<float>(height),
			std::min(maxRadiusPixels, 31.0f),
			1.0f / static_cast<float>(height)};
		edges.groupCount = static_cast<uint32_t>(groupSlots);
		if (auto result = upload.write(edgeParamsBuffer_, 0, &edges, sizeof(edges)); !result)
			return result;

		if (auto result = ensureEdgeGroupBuffer(edges.groupCount); !result)
			return result;
		edgeGroupData_.assign(groupSlots, EdgeGroupParams{});
		for (size_t index = 0; index < groupSlots; ++index) {
			if (!edgeGroups.occupied(index)) {
				edgeGroupData_[index].settings = {0.0f, 0.01f, 0.02f, 0.0f};
				continue;
			}
			const EdgeGroupDesc& group = edgeGroups[index];
			EdgeGroupParams& packed = edgeGroupData_[index];
			packed.color = group.color;
			packed.settings = {
				group.enabled ? 1.0f : 0.0f, std::max(group.width, 0.0f), std::max(group.threshold, 1.0e-4f), 0.0f};
		}
		if (auto result = upload.write(
				edgeGroupBuffer_, 0, edgeGroupData_.data(), edgeGroupData_.size() * sizeof(EdgeGroupParams));
			!result)
			return result;
	}

	if (view.bloom.enabled && bloomParamsBuffer_ && bloomParamsStride_ != 0) {
		const uint32_t levels = bloomLevelCount(width, height);
		if (levels > 0) {
			const auto nonNegative = [](float value, float fallback) {
				return std::isfinite(value) ? std::max(value, 0.0f) : fallback;
			};
			const float threshold = nonNegative(view.bloom.threshold, 1.0f);
			const float knee = nonNegative(view.bloom.knee, 0.5f);
			const float intensity = nonNegative(view.bloom.intensity, 0.5f);
			const float finalIntensity = intensity * (kBloomIntensityReferenceLevels / static_cast<float>(levels));
			std::array<uint32_t, kBloomMaxLevels> bloomWidths{};
			std::array<uint32_t, kBloomMaxLevels> bloomHeights{};
			uint32_t bloomWidth = width / 2;
			uint32_t bloomHeight = height / 2;
			for (uint32_t level = 0; level < levels; ++level) {
				bloomWidths[level] = std::max(1u, bloomWidth);
				bloomHeights[level] = std::max(1u, bloomHeight);
				bloomWidth = std::max(1u, bloomWidth / 2);
				bloomHeight = std::max(1u, bloomHeight / 2);
			}
			for (uint32_t level = 0; level < levels; ++level) {
				const uint32_t sourceWidth = level == 0 ? width : bloomWidths[level - 1];
				const uint32_t sourceHeight = level == 0 ? height : bloomHeights[level - 1];
				BloomParams params{};
				params.settings = {threshold, knee, 1.0f, level == 0 ? 1.0f : 0.0f};
				params.texel = {
					1.0f / static_cast<float>(sourceWidth), 1.0f / static_cast<float>(sourceHeight), 0.0f, 0.0f};
				if (auto result = upload.write(
						bloomParamsBuffer_, static_cast<uint64_t>(level) * bloomParamsStride_, &params, sizeof(params));
					!result) {
					return result;
				}
			}
			for (uint32_t index = 0; index < levels; ++index) {
				const uint32_t sourceIndex = levels - 1 - index;
				const uint32_t slot = kBloomMaxLevels + index;
				BloomParams params{};
				params.settings = {0.0f, 0.0f, index == levels - 1 ? finalIntensity : 1.0f, 0.0f};
				params.texel = {
					1.0f / static_cast<float>(bloomWidths[sourceIndex]),
					1.0f / static_cast<float>(bloomHeights[sourceIndex]),
					0.0f,
					0.0f};
				if (auto result = upload.write(
						bloomParamsBuffer_, static_cast<uint64_t>(slot) * bloomParamsStride_, &params, sizeof(params));
					!result) {
					return result;
				}
			}
		}
	}
	return {};
}

Result<wgpu::RenderPipeline>
PostStack::requirePipeline(FullscreenPassId id, const char* name, const eos::gpu::PipelineCache& pipelines) const {
	const size_t index = static_cast<size_t>(id);
	const PipelineRef ref = preparedPostPipelines_[index];
	if (!ref)
		return makeError(std::string(name) + " pipeline is not ready", "eos.render");
	if (pipelines.failed(ref.pipelineId))
		return makeError(std::string(name) + " pipeline failed to compile", "eos.render");
	wgpu::RenderPipeline pipeline = pipelines.get(ref.pipelineId);
	if (!pipeline)
		return makeError(std::string(name) + " pipeline is not ready", "eos.render");
	return pipeline;
}

Result<wgpu::BindGroup> PostStack::configuredBindGroup(
	FullscreenPassId id,
	uint32_t group,
	const FullscreenPassBindings& bindings,
	eos::gpu::FrameStats* stats) {
	bool created = false;
	auto result = postPasses_[static_cast<size_t>(id)].ensureBindGroup(device_, group, bindings, &created);
	if (!result)
		return makeError(result.error().message, result.error().code);
	if (created && stats != nullptr) {
		++stats->wgpuCalls;
		++stats->bindGroupsCreated;
	}
	return *result;
}

Result<void>
PostStack::addPasses(FrameGraph& graph, const PostFrameInputs& inputs, const eos::gpu::PipelineCache& pipelines) {
	const View& view = *inputs.view;
	const uint32_t width = inputs.width;
	const uint32_t height = inputs.height;

	auto outputPipelineResult = requirePipeline(FullscreenPassId::Output, "output", pipelines);
	if (!outputPipelineResult)
		return makeError(outputPipelineResult.error().message, outputPipelineResult.error().code);
	const wgpu::RenderPipeline outputPipeline = *outputPipelineResult;

	const bool edgesActive = edgesConfigured() && inputs.edgeGroups != nullptr && inputs.edgeGroups->anyEnabled();
	wgpu::RenderPipeline edgePipeline;
	wgpu::RenderPipeline edgeMaskPipeline;
	if (edgesActive) {
		auto edge = requirePipeline(FullscreenPassId::Edges, "edge", pipelines);
		if (!edge)
			return makeError(edge.error().message, edge.error().code);
		auto mask = requirePipeline(FullscreenPassId::EdgeMask, "edge mask", pipelines);
		if (!mask)
			return makeError(mask.error().message, mask.error().code);
		edgePipeline = *edge;
		edgeMaskPipeline = *mask;
	}

	const uint32_t requestedBloomLevels = view.bloom.enabled ? bloomLevelCount(width, height) : 0;
	const bool bloomRequested = requestedBloomLevels > 0;
	wgpu::RenderPipeline bloomDownPipeline;
	wgpu::RenderPipeline bloomUpPipeline;
	if (bloomRequested) {
		if (!postPasses_[static_cast<size_t>(FullscreenPassId::BloomDown)].configured() ||
			!postPasses_[static_cast<size_t>(FullscreenPassId::BloomUp)].configured()) {
			return makeError("bloom pipeline is not ready", "eos.render");
		}
		auto down = requirePipeline(FullscreenPassId::BloomDown, "bloom down", pipelines);
		if (!down)
			return makeError(down.error().message, down.error().code);
		auto up = requirePipeline(FullscreenPassId::BloomUp, "bloom up", pipelines);
		if (!up)
			return makeError(up.error().message, up.error().code);
		bloomDownPipeline = *down;
		bloomUpPipeline = *up;
	}

	graph.prepareTexture(inputs.hdrResolved);
	FullscreenPassBindings outputBindings;
	outputBindings.views[0] = graph.textureView(inputs.hdrResolved);
	outputBindings.sampler = hdrSampler_;
	auto hdrGroup = configuredBindGroup(FullscreenPassId::Output, 0, outputBindings, inputs.stats);
	if (!hdrGroup)
		return makeError(hdrGroup.error().message, hdrGroup.error().code);
	FullscreenPassBindings outputParamBindings;
	outputParamBindings.buffers[0] = outputBuffer_;
	auto paramsGroup = configuredBindGroup(FullscreenPassId::Output, 1, outputParamBindings, inputs.stats);
	if (!paramsGroup)
		return makeError(paramsGroup.error().message, paramsGroup.error().code);

	const auto createTexture = [&](wgpu::TextureFormat format,
								   uint32_t textureWidth,
								   uint32_t textureHeight,
								   wgpu::TextureUsage usage,
								   const char* label) {
		TextureDesc descriptor{};
		descriptor.label = label;
		descriptor.format = format;
		descriptor.width = textureWidth;
		descriptor.height = textureHeight;
		descriptor.usage = usage;
		return graph.createTexture(descriptor);
	};

	FrameTextureHandle edgeMask;
	wgpu::BindGroup edgeMaskBindGroup;
	wgpu::BindGroup edgeBindGroup;
	if (edgesActive) {
		edgeMask = createTexture(
			wgpu::TextureFormat::R32Uint,
			width,
			height,
			wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
			"edge mask");
		graph.prepareTexture(inputs.prepassDepth);
		graph.prepareTexture(inputs.prepassNormal);
		graph.prepareTexture(inputs.prepassId);
		graph.prepareTexture(edgeMask);
		FullscreenPassBindings maskBindings;
		maskBindings.views[0] = graph.textureView(inputs.prepassDepth);
		maskBindings.views[1] = graph.textureView(inputs.prepassNormal);
		maskBindings.views[2] = graph.textureView(inputs.prepassId);
		maskBindings.buffers[0] = edgeParamsBuffer_;
		maskBindings.buffers[1] = edgeGroupBuffer_;
		auto maskGroup = configuredBindGroup(FullscreenPassId::EdgeMask, 0, maskBindings, inputs.stats);
		if (!maskGroup)
			return makeError(maskGroup.error().message, maskGroup.error().code);
		edgeMaskBindGroup = *maskGroup;

		FullscreenPassBindings edgeBindings;
		edgeBindings.views[0] = graph.textureView(edgeMask);
		edgeBindings.buffers[0] = edgeParamsBuffer_;
		edgeBindings.buffers[1] = edgeGroupBuffer_;
		auto edgeGroup = configuredBindGroup(FullscreenPassId::Edges, 0, edgeBindings, inputs.stats);
		if (!edgeGroup)
			return makeError(edgeGroup.error().message, edgeGroup.error().code);
		edgeBindGroup = *edgeGroup;
	}

	const uint32_t bloomLevels = bloomRequested ? requestedBloomLevels : 0;
	const bool bloomActive = bloomLevels > 0;
	std::array<FrameTextureHandle, kBloomMaxLevels> bloomHandles{};
	std::array<uint32_t, kBloomMaxLevels> bloomWidths{};
	std::array<uint32_t, kBloomMaxLevels> bloomHeights{};
	std::array<wgpu::BindGroup, kBloomMaxLevels> bloomDownGroups{};
	std::array<wgpu::BindGroup, kBloomMaxLevels> bloomUpGroups{};
	if (bloomActive) {
		uint32_t bloomWidth = width / 2;
		uint32_t bloomHeight = height / 2;
		for (uint32_t level = 0; level < bloomLevels; ++level) {
			bloomWidths[level] = std::max(1u, bloomWidth);
			bloomHeights[level] = std::max(1u, bloomHeight);
			bloomHandles[level] = createTexture(
				wgpu::TextureFormat::RGBA16Float,
				bloomWidths[level],
				bloomHeights[level],
				wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
				"bloom level");
			bloomWidth = std::max(1u, bloomWidth / 2);
			bloomHeight = std::max(1u, bloomHeight / 2);
		}
		for (uint32_t level = 0; level < bloomLevels; ++level)
			graph.prepareTexture(bloomHandles[level]);
		for (uint32_t level = 0; level < bloomLevels; ++level) {
			const FrameTextureHandle sourceHandle = level == 0 ? inputs.hdrResolved : bloomHandles[level - 1];
			FullscreenPassBindings bindings;
			bindings.views[0] = graph.textureView(sourceHandle);
			bindings.buffers[0] = bloomParamsBuffer_;
			bindings.bufferOffsets[0] = static_cast<uint64_t>(level) * bloomParamsStride_;
			bindings.sampler = hdrSampler_;
			auto group = configuredBindGroup(FullscreenPassId::BloomDown, 0, bindings, inputs.stats);
			if (!group)
				return makeError(group.error().message, group.error().code);
			bloomDownGroups[level] = *group;
		}
		for (uint32_t index = 0; index < bloomLevels; ++index) {
			const uint32_t sourceIndex = bloomLevels - 1 - index;
			const uint32_t slot = kBloomMaxLevels + index;
			graph.prepareTexture(bloomHandles[sourceIndex]);
			FullscreenPassBindings bindings;
			bindings.views[0] = graph.textureView(bloomHandles[sourceIndex]);
			bindings.buffers[0] = bloomParamsBuffer_;
			bindings.bufferOffsets[0] = static_cast<uint64_t>(slot) * bloomParamsStride_;
			bindings.sampler = hdrSampler_;
			auto group = configuredBindGroup(FullscreenPassId::BloomUp, 0, bindings, inputs.stats);
			if (!group)
				return makeError(group.error().message, group.error().code);
			bloomUpGroups[index] = *group;
		}
	}

	if (edgesActive) {
		EdgeMaskPassInputs maskInputs;
		maskInputs.depth = inputs.prepassDepth;
		maskInputs.normal = inputs.prepassNormal;
		maskInputs.id = inputs.prepassId;
		maskInputs.target = edgeMask;
		maskInputs.bindGroup = edgeMaskBindGroup;
		maskInputs.pipeline = edgeMaskPipeline;
		maskInputs.stats = inputs.stats;
		EdgeMaskPass{}.addToFrameGraph(graph, std::move(maskInputs));

		EdgePassInputs edgeInputs;
		edgeInputs.target = inputs.hdrResolved;
		edgeInputs.mask = edgeMask;
		edgeInputs.bindGroup = edgeBindGroup;
		edgeInputs.pipeline = edgePipeline;
		edgeInputs.stats = inputs.stats;
		EdgePass{}.addToFrameGraph(graph, std::move(edgeInputs));
	}
	if (bloomActive) {
		for (uint32_t level = 0; level < bloomLevels; ++level) {
			BloomDownPassInputs passInputs;
			passInputs.index = level;
			passInputs.source = level == 0 ? inputs.hdrResolved : bloomHandles[level - 1];
			passInputs.target = bloomHandles[level];
			passInputs.bindGroup = bloomDownGroups[level];
			passInputs.pipeline = bloomDownPipeline;
			passInputs.stats = inputs.stats;
			BloomDownPass{}.addToFrameGraph(graph, std::move(passInputs));
		}
		for (uint32_t index = 0; index < bloomLevels; ++index) {
			const uint32_t sourceIndex = bloomLevels - 1 - index;
			const FrameTextureHandle source = bloomHandles[sourceIndex];
			const FrameTextureHandle bloomTarget =
				index == bloomLevels - 1 ? inputs.hdrResolved : bloomHandles[sourceIndex - 1];
			BloomUpPassInputs passInputs;
			passInputs.index = index;
			passInputs.source = source;
			passInputs.target = bloomTarget;
			passInputs.bindGroup = bloomUpGroups[index];
			passInputs.pipeline = bloomUpPipeline;
			passInputs.stats = inputs.stats;
			BloomUpPass{}.addToFrameGraph(graph, std::move(passInputs));
		}
	}
	OutputPassInputs outputInputs;
	outputInputs.resolved = inputs.hdrResolved;
	outputInputs.target = inputs.finalTarget;
	outputInputs.hdrBindGroup = *hdrGroup;
	outputInputs.outputParamsBindGroup = *paramsGroup;
	outputInputs.pipeline = outputPipeline;
	outputInputs.stats = inputs.stats;
	OutputPass{}.addToFrameGraph(graph, std::move(outputInputs));
	return {};
}

Result<void> PostStack::ensureEdgeGroupBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (edgeGroupBuffer_ && required <= edgeGroupCapacity_)
		return {};
	const uint32_t capacity = std::max(required, edgeGroupCapacity_ * 2);
	auto buffer = createBuffer(
		device_,
		static_cast<uint64_t>(capacity) * sizeof(EdgeGroupParams),
		wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst,
		"edge groups");
	if (!buffer)
		return makeError(buffer.error().message, buffer.error().code);
	edgeGroupBuffer_ = *buffer;
	edgeGroupCapacity_ = capacity;
	return {};
}

} // namespace eos::render
