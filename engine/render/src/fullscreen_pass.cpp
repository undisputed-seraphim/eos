#include "eos/render/fullscreen_pass.h"

#include <algorithm>
#include <utility>

namespace eos::render {
namespace {

[[nodiscard]] bool matchesKind(FullscreenBindingKind kind, eos::material::BindingKind materialKind) noexcept {
	switch (kind) {
	case FullscreenBindingKind::UniformBuffer:
		return materialKind == eos::material::BindingKind::UniformBuffer;
	case FullscreenBindingKind::StorageBuffer:
		return materialKind == eos::material::BindingKind::StorageBuffer;
	case FullscreenBindingKind::Texture:
		return materialKind == eos::material::BindingKind::Texture;
	case FullscreenBindingKind::Sampler:
		return materialKind == eos::material::BindingKind::Sampler;
	}
	return false;
}

[[nodiscard]] const eos::material::BindingDesc*
findBinding(const eos::material::MaterialDesc& material, uint32_t group, uint32_t binding) {
	for (const eos::material::BindingDesc& desc : material.bindings) {
		if (desc.group == group && desc.binding == binding)
			return &desc;
	}
	return nullptr;
}

} // namespace

Result<void> FullscreenPass::initialize(wgpu::Device device, std::string_view json, FullscreenPassConfig config) {
	auto library = eos::material::Library::fromJson(json);
	if (!library)
		return makeError(library.error().message, library.error().code);
	return build(device, std::move(*library), config);
}

Result<void> FullscreenPass::replaceLibrary(wgpu::Device device, eos::material::Library library) {
	if (libraryName_.empty())
		return makeError("fullscreen pass is not initialized", "eos.render");
	if (library.name() != libraryName_) {
		return makeError(
			"fullscreen pack name mismatch: expected '" + libraryName_ + "', got '" + std::string(library.name()) + "'",
			"eos.render");
	}
	return build(device, std::move(library), config_);
}

Result<void> FullscreenPass::reload(wgpu::Device device, std::string_view json) {
	auto library = eos::material::Library::fromJson(json);
	if (!library)
		return makeError(library.error().message, library.error().code);
	return replaceLibrary(device, std::move(*library));
}

Result<void>
FullscreenPass::build(wgpu::Device device, eos::material::Library library, const FullscreenPassConfig& config) {
	if (config.label.empty())
		return makeError("fullscreen pass has no label", "eos.render");
	if (config.materialName.empty())
		return makeError("fullscreen pass has no material name", "eos.render");
	if (config.groupCount == 0 || config.groupCount > config.groups.size())
		return makeError("fullscreen pass has an invalid group count", "eos.render");
	const eos::material::MaterialDesc* material = library.find(config.materialName);
	if (material == nullptr || material->passes.empty())
		return makeError(config.label + " pack is missing the requested material or pass", "eos.render");
	if (material->passes.front().variants.empty())
		return makeError(config.label + " pass has no variant", "eos.render");
	for (uint32_t group = 0; group < config.groupCount; ++group) {
		const FullscreenPassGroupSpec& groupSpec = config.groups[group];
		for (uint32_t index = 0; index < groupSpec.bindingCount; ++index) {
			const FullscreenPassBindingSpec& spec = groupSpec.bindings[index];
			const eos::material::BindingDesc* binding = findBinding(*material, group, spec.binding);
			if (binding == nullptr || !matchesKind(spec.kind, binding->kind)) {
				return makeError(
					config.label + " pack does not declare the expected binding " + std::to_string(group) + ":" +
						std::to_string(spec.binding),
					"eos.render");
			}
			if (spec.kind == FullscreenBindingKind::UniformBuffer && spec.size != 0 &&
				binding->minBindingSize > spec.size) {
				return makeError(config.label + " uniform binding is larger than the supplied data", "eos.render");
			}
		}
	}

	const eos::material::VariantDesc& variant = material->passes.front().variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError(config.label + " variant has no entry point names", "eos.render");

	auto vertexModule =
		eos::material::createShaderModule(device, (config.label + " vertex").c_str(), variant.vertexWgsl);
	if (!vertexModule)
		return makeError(vertexModule.error().message, vertexModule.error().code);
	auto fragmentModule =
		eos::material::createShaderModule(device, (config.label + " fragment").c_str(), variant.fragmentWgsl);
	if (!fragmentModule)
		return makeError(fragmentModule.error().message, fragmentModule.error().code);

	std::array<wgpu::BindGroupLayout, 2> groupLayouts{};
	for (uint32_t group = 0; group < config.groupCount; ++group) {
		auto layout = eos::material::createBindGroupLayout(device, *material, group);
		if (!layout)
			return makeError(layout.error().message, layout.error().code);
		groupLayouts[group] = *layout;
	}
	const std::string layoutLabel = config.label + " pipeline layout";
	wgpu::PipelineLayoutDescriptor layoutDescriptor{};
	layoutDescriptor.label = layoutLabel.c_str();
	layoutDescriptor.bindGroupLayoutCount = config.groupCount;
	layoutDescriptor.bindGroupLayouts = groupLayouts.data();
	wgpu::PipelineLayout pipelineLayout = device.CreatePipelineLayout(&layoutDescriptor);
	if (!pipelineLayout)
		return makeError("failed to create the " + config.label + " pipeline layout", "eos.render");

	PipelineDesc pipelineTemplate;
	pipelineTemplate.definition = UINT32_MAX;
	pipelineTemplate.owner = config.owner;
	pipelineTemplate.passKind = eos::material::PassKind::Custom;
	pipelineTemplate.shader =
		shaderContentHash(variant.vertexEntry, variant.vertexWgsl, variant.fragmentEntry, variant.fragmentWgsl);
	pipelineTemplate.renderPass = config.renderPass;
	pipelineTemplate.depthFormat = wgpu::TextureFormat::Undefined;
	pipelineTemplate.sampleCount = 1;
	pipelineTemplate.cull = wgpu::CullMode::None;
	pipelineTemplate.depthTest = false;
	pipelineTemplate.depthWrite = false;
	pipelineTemplate.blend = config.blend;

	// Commit only after every GPU object and descriptor check succeeded so a
	// failed reload leaves the previous pass intact.
	library_ = std::move(library);
	libraryName_ = std::string(library_->name());
	config_ = config;
	material_ = library_->find(config_.materialName);
	pass_ = material_ != nullptr && !material_->passes.empty() ? &material_->passes.front() : nullptr;
	vertexModule_ = std::move(*vertexModule);
	fragmentModule_ = std::move(*fragmentModule);
	groupLayouts_ = groupLayouts;
	pipelineLayout_ = std::move(pipelineLayout);
	pipelineTemplate_ = pipelineTemplate;
	for (auto& cache : bindGroupCaches_)
		cache.clear();
	return {};
}

void FullscreenPass::release() noexcept {
	config_ = {};
	library_.reset();
	libraryName_.clear();
	material_ = nullptr;
	pass_ = nullptr;
	vertexModule_ = {};
	fragmentModule_ = {};
	groupLayouts_ = {};
	pipelineLayout_ = {};
	pipelineTemplate_ = {};
	for (auto& cache : bindGroupCaches_)
		cache.clear();
	frame_ = 0;
}

Result<PipelineRef> FullscreenPass::requestPipeline(
	wgpu::Device device,
	PipelineRegistry& registry,
	eos::gpu::PipelineCache& pipelines,
	wgpu::TextureFormat colorFormat) const {
	if (!configured())
		return makeError(config_.label + " pass is not configured", "eos.render");
	if (pass_->variants.empty())
		return makeError(config_.label + " pass has no variant", "eos.render");
	const eos::material::VariantDesc& variant = pass_->variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError(config_.label + " variant has no entry point names", "eos.render");

	PipelineDesc desc = pipelineTemplate_;
	desc.colorFormat = colorFormat;
	const PipelineRegistry::Entry entry = registry.intern(desc);
	const PipelineRef ref{entry.id, entry.generation};
	if (pipelines.get(entry.id) || pipelines.pending(entry.id))
		return ref;
	if (pipelines.failed(entry.id))
		return makeError(config_.label + " pipeline failed to compile", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = colorFormat;
	wgpu::BlendState blend{};
	switch (config_.blend) {
	case eos::material::BlendMode::Alpha:
		blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha};
		blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
		target.blend = &blend;
		break;
	case eos::material::BlendMode::Additive:
		blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::One};
		blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::One};
		target.blend = &blend;
		break;
	case eos::material::BlendMode::Premultiplied:
		blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
		blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
		target.blend = &blend;
		break;
	case eos::material::BlendMode::Opaque:
		break;
	}

	wgpu::FragmentState fragment{};
	fragment.module = fragmentModule_;
	fragment.entryPoint = wgpu::StringView(variant.fragmentEntry);
	fragment.targetCount = 1;
	fragment.targets = &target;

	const std::string pipelineLabel = config_.label + " pipeline";
	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = pipelineLabel.c_str();
	descriptor.layout = pipelineLayout_;
	descriptor.vertex.module = vertexModule_;
	descriptor.vertex.entryPoint = wgpu::StringView(variant.vertexEntry);
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines.request(device, entry.id, descriptor);
	return ref;
}

Result<wgpu::BindGroup> FullscreenPass::ensureBindGroup(
	wgpu::Device device,
	uint32_t group,
	const FullscreenPassBindings& inputs,
	bool* created) {
	if (created != nullptr)
		*created = false;
	if (!configured())
		return makeError(config_.label + " pass is not configured", "eos.render");
	if (group >= config_.groupCount || group >= groupLayouts_.size())
		return makeError(config_.label + " bind group index is out of range", "eos.render");

	BindGroupKey key;
	for (size_t index = 0; index < inputs.views.size(); ++index)
		key.views[index] = reinterpret_cast<uintptr_t>(inputs.views[index].Get());
	for (size_t index = 0; index < inputs.buffers.size(); ++index) {
		key.buffers[index] = reinterpret_cast<uintptr_t>(inputs.buffers[index].Get());
		key.offsets[index] = inputs.bufferOffsets[index];
	}
	key.sampler = reinterpret_cast<uintptr_t>(inputs.sampler.Get());
	auto& cache = bindGroupCaches_[group];
	for (CachedBindGroup& entry : cache) {
		if (entry.key == key) {
			entry.lastUsedFrame = frame_;
			return entry.group;
		}
	}

	const FullscreenPassGroupSpec& groupSpec = config_.groups[group];
	if (groupSpec.bindingCount == 0)
		return makeError(config_.label + " bind group has no bindings", "eos.render");
	std::array<wgpu::BindGroupEntry, 6> entries{};
	for (uint32_t index = 0; index < groupSpec.bindingCount; ++index) {
		const FullscreenPassBindingSpec& spec = groupSpec.bindings[index];
		wgpu::BindGroupEntry& entry = entries[index];
		entry.binding = spec.binding;
		switch (spec.kind) {
		case FullscreenBindingKind::UniformBuffer: {
			if (spec.resource >= inputs.buffers.size() || !inputs.buffers[spec.resource])
				return makeError(config_.label + " uniform buffer is null", "eos.render");
			entry.buffer = inputs.buffers[spec.resource];
			entry.offset = inputs.bufferOffsets[spec.resource];
			entry.size = spec.size != 0 ? spec.size : wgpu::kWholeSize;
			break;
		}
		case FullscreenBindingKind::StorageBuffer: {
			if (spec.resource >= inputs.buffers.size() || !inputs.buffers[spec.resource])
				return makeError(config_.label + " storage buffer is null", "eos.render");
			entry.buffer = inputs.buffers[spec.resource];
			entry.size = spec.size != 0 ? spec.size : wgpu::kWholeSize;
			break;
		}
		case FullscreenBindingKind::Texture: {
			if (spec.resource >= inputs.views.size() || !inputs.views[spec.resource])
				return makeError(config_.label + " input view is null", "eos.render");
			entry.textureView = inputs.views[spec.resource];
			break;
		}
		case FullscreenBindingKind::Sampler: {
			if (!inputs.sampler)
				return makeError(config_.label + " sampler is null", "eos.render");
			entry.sampler = inputs.sampler;
			break;
		}
		}
	}

	const std::string descriptorLabel = config_.label + " bind group";
	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = descriptorLabel.c_str();
	descriptor.layout = groupLayouts_[group];
	descriptor.entryCount = groupSpec.bindingCount;
	descriptor.entries = entries.data();
	wgpu::BindGroup bindGroup = device.CreateBindGroup(&descriptor);
	if (!bindGroup)
		return makeError("failed to create the " + config_.label + " bind group", "eos.render");
	if (created != nullptr)
		*created = true;
	const uint32_t capacity =
		config_.maxCachedBindGroupsPerGroup != 0 ? config_.maxCachedBindGroupsPerGroup : kMaxCachedBindGroupsPerGroup;
	if (cache.size() >= capacity) {
		auto oldest = cache.end();
		for (auto it = cache.begin(); it != cache.end(); ++it) {
			if (it->lastUsedFrame == frame_)
				continue;
			if (oldest == cache.end() || it->lastUsedFrame < oldest->lastUsedFrame)
				oldest = it;
		}
		if (oldest != cache.end())
			cache.erase(oldest);
	}
	cache.push_back({key, bindGroup, frame_});
	return bindGroup;
}

void FullscreenPass::beginFrame() noexcept {
	++frame_;
	for (auto& cache : bindGroupCaches_) {
		std::erase_if(cache, [&](const CachedBindGroup& entry) { return entry.lastUsedFrame + 1 < frame_; });
	}
}

size_t FullscreenPass::cachedBindGroupCount(uint32_t group) const noexcept {
	if (group >= bindGroupCaches_.size())
		return 0;
	return bindGroupCaches_[group].size();
}

} // namespace eos::render
