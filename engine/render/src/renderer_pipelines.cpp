#include "eos/render/renderer.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "eos/core/log.h"
#include "eos/render/engine_layouts.h"
#include "renderer_internal.h"

namespace eos::render {
namespace {

std::string featureMaskHex(uint32_t mask) {
	constexpr char kHex[] = "0123456789ABCDEF";
	std::string text = "0x";
	bool started = false;
	for (int shift = 28; shift >= 0; shift -= 4) {
		const uint32_t digit = (mask >> shift) & 0xF;
		if (!started && digit == 0 && shift != 0)
			continue;
		started = true;
		text += kHex[digit];
	}
	return text;
}

} // namespace

namespace detail {

struct SemanticStreamLayout {
	uint32_t stream = 0;
	uint32_t offset = 0;
	wgpu::VertexFormat format = wgpu::VertexFormat::Float32x3;
};

[[nodiscard]] std::optional<SemanticStreamLayout> semanticStreamLayout(std::string_view semantic) {
	if (semantic == "POSITION" || semantic == "POSITION0")
		return SemanticStreamLayout{0, 0, wgpu::VertexFormat::Float32x3};
	if (semantic == "NORMAL" || semantic == "NORMAL0")
		return SemanticStreamLayout{1, 0, wgpu::VertexFormat::Float32x3};
	if (semantic == "TANGENT" || semantic == "TANGENT0")
		return SemanticStreamLayout{1, 12, wgpu::VertexFormat::Float32x4};
	if (semantic == "UV" || semantic == "TEXCOORD_0" || semantic == "TEXCOORD0")
		return SemanticStreamLayout{1, 28, wgpu::VertexFormat::Float32x2};
	if (semantic == "UV1" || semantic == "TEXCOORD_1" || semantic == "TEXCOORD1")
		return SemanticStreamLayout{1, 36, wgpu::VertexFormat::Float32x2};
	if (semantic == "JOINTS" || semantic == "JOINTS_0" || semantic == "JOINTS0")
		return SemanticStreamLayout{2, 0, wgpu::VertexFormat::Uint16x4};
	if (semantic == "WEIGHTS" || semantic == "WEIGHTS_0" || semantic == "WEIGHTS0")
		return SemanticStreamLayout{2, 8, wgpu::VertexFormat::Unorm16x4};
	if (semantic == "OUTLINE_NORMAL" || semantic == "OUTLINE_NORMAL0")
		return SemanticStreamLayout{3, 0, wgpu::VertexFormat::Float32x3};
	if (semantic == "COLOR" || semantic == "COLOR0" || semantic == "COLOR_0")
		return SemanticStreamLayout{3, 12, wgpu::VertexFormat::Float32x4};
	return std::nullopt;
}

struct MeshStream1Vertex {
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec4f tangent{0.0f, 0.0f, 0.0f, 1.0f};
	eos::math::Vec2f uv{};
	eos::math::Vec2f uv1{};
};
static_assert(sizeof(MeshStream1Vertex) == kAttributeStreamStride);

struct MeshStream2Vertex {
	std::array<uint16_t, 4> joints{};
	std::array<uint16_t, 4> weights{};
};
static_assert(sizeof(MeshStream2Vertex) == kSkinStreamStride);

struct MeshStream3Vertex {
	eos::math::Vec3f outlineNormal{};
	eos::math::Vec4f color{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(MeshStream3Vertex) == kOutlineStreamStride);

[[nodiscard]] uint32_t vertexStreamStride(uint32_t stream) noexcept {
	switch (stream) {
	case 0:
		return kPositionStreamStride;
	case 1:
		return kAttributeStreamStride;
	case 2:
		return kSkinStreamStride;
	case 3:
		return kOutlineStreamStride;
	default:
		return 0;
	}
}

[[nodiscard]] Result<std::array<int8_t, kVertexStreamCount>>
vertexStreamSlots(const eos::material::VariantDesc& variant) {
	std::array<bool, kVertexStreamCount> used{};
	for (const eos::material::VertexInputDesc& input : variant.inputs) {
		if (input.semantic.rfind("SV_", 0) == 0)
			continue;
		const auto layout = semanticStreamLayout(input.semantic);
		if (!layout)
			return makeError(
				"vertex input '" + input.name + "' has unknown semantic '" + input.semantic + "'", "eos.render");
		used[layout->stream] = true;
	}
	std::array<int8_t, kVertexStreamCount> slots{};
	slots.fill(-1);
	int8_t next = 0;
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		if (used[stream])
			slots[stream] = next++;
	}
	return slots;
}

[[nodiscard]] Result<void> buildVertexLayouts(
	const eos::material::VariantDesc& variant,
	const std::array<int8_t, kVertexStreamCount>& slots,
	VertexLayoutStorage& out) {
	out.counts.fill(0);
	out.key = {};
	for (const eos::material::VertexInputDesc& input : variant.inputs) {
		if (input.semantic.rfind("SV_", 0) == 0)
			continue;
		const auto layout = semanticStreamLayout(input.semantic);
		if (!layout)
			return makeError(
				"vertex input '" + input.name + "' has unknown semantic '" + input.semantic + "'", "eos.render");
		if (slots[layout->stream] < 0)
			return makeError("vertex stream is missing from the pipeline layout", "eos.render");
		uint32_t& count = out.counts[layout->stream];
		if (count >= kMaxVertexStreamAttributes)
			return makeError("too many vertex attributes in one stream", "eos.render");
		wgpu::VertexAttribute& attribute = out.attributes[layout->stream][count++];
		attribute.format = layout->format;
		attribute.offset = layout->offset;
		attribute.shaderLocation = input.location;
		if (out.key.count >= kPipelineVertexAttributeLimit)
			return makeError("too many vertex attributes for one pipeline", "eos.render");
		out.key.attributes[out.key.count++] = {layout->stream, input.location, layout->offset, layout->format};
	}
	std::sort(
		out.key.attributes.begin(),
		out.key.attributes.begin() + out.key.count,
		[](const PipelineVertexAttribute& a, const PipelineVertexAttribute& b) {
			if (a.stream != b.stream)
				return a.stream < b.stream;
			if (a.location != b.location)
				return a.location < b.location;
			return a.offset < b.offset;
		});
	out.bufferCount = 0;
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		if (slots[stream] < 0)
			continue;
		wgpu::VertexBufferLayout& buffer = out.buffers[out.bufferCount++];
		buffer.arrayStride = vertexStreamStride(stream);
		buffer.stepMode = wgpu::VertexStepMode::Vertex;
		buffer.attributeCount = out.counts[stream];
		buffer.attributes = out.attributes[stream].data();
	}
	return {};
}

} // namespace detail

Result<MaterialDefinition>
Renderer::buildDefinition(size_t libraryIndex, const eos::material::MaterialDesc& description) {
	MaterialDefinition definition;
	definition.name = description.name;
	definition.libraryIndex = libraryIndex;
	definition.desc = &description;

	uint32_t uniformBindings = 0;
	for (const eos::material::BindingDesc& binding : description.bindings) {
		if (binding.group == 2 && binding.kind == eos::material::BindingKind::UniformBuffer)
			++uniformBindings;
		if (binding.group == 2 && binding.kind == eos::material::BindingKind::StorageBuffer) {
			return makeError(
				"material '" + description.name + "' uses a group-2 storage buffer, which is not supported",
				"eos.render");
		}
	}
	if (uniformBindings > 1)
		return makeError(
			"material '" + description.name + "' declares more than one group-2 uniform buffer", "eos.render");
	if (description.passes.size() > 16)
		return makeError("material '" + description.name + "' has too many passes (limit 16)", "eos.render");
	for (const eos::material::PassDesc& pass : description.passes) {
		PassModules modules;
		modules.desc = &pass;
		if (pass.variants.size() > 16)
			return makeError(
				"material '" + description.name + "' pass '" + pass.name + "' has too many variants (limit 16)",
				"eos.render");
		modules.variants.reserve(pass.variants.size());
		for (const eos::material::VariantDesc& variant : pass.variants) {
			auto slots = detail::vertexStreamSlots(variant);
			if (!slots)
				return makeError(slots.error().message, slots.error().code);
			auto vertexModule = eos::material::createShaderModule(device_, "material vertex", variant.vertexWgsl);
			if (!vertexModule)
				return makeError(vertexModule.error().message, vertexModule.error().code);
			auto fragmentModule = eos::material::createShaderModule(device_, "material fragment", variant.fragmentWgsl);
			if (!fragmentModule)
				return makeError(fragmentModule.error().message, fragmentModule.error().code);
			modules.variants.push_back({variant.key, std::move(*vertexModule), std::move(*fragmentModule), *slots});
		}
		std::sort(
			modules.variants.begin(), modules.variants.end(), [](const CompiledVariant& a, const CompiledVariant& b) {
				return a.featureMask < b.featureMask;
			});
		definition.passes.push_back(std::move(modules));
	}

	if (description.findForwardPass() == nullptr)
		return makeError("material '" + description.name + "' has no forward pass", "eos.render");

	auto materialLayout = eos::material::createBindGroupLayout(device_, description, 2);
	if (!materialLayout)
		return makeError(materialLayout.error().message, materialLayout.error().code);
	definition.materialLayout = *materialLayout;

	{
		wgpu::BindGroupLayout layouts[4] = {viewLayout_, passLayout_, definition.materialLayout, objectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		const std::string label = "material pipeline layout: " + description.name;
		descriptor.label = wgpu::StringView(label);
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		definition.pipelineLayout = device_.CreatePipelineLayout(&descriptor);
		if (!definition.pipelineLayout)
			return makeError("failed to create pipeline layout for '" + description.name + "'", "eos.render");
	}

	if (description.findPass(eos::material::PassKind::Shadow) != nullptr) {
		wgpu::BindGroupLayout layouts[4] = {viewLayout_, passLayout_, definition.materialLayout, objectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		const std::string label = "material shadow pipeline layout: " + description.name;
		descriptor.label = wgpu::StringView(label);
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		definition.shadowPipelineLayout = device_.CreatePipelineLayout(&descriptor);
		if (!definition.shadowPipelineLayout)
			return makeError("failed to create shadow pipeline layout for '" + description.name + "'", "eos.render");
	}
	return definition;
}

std::string Renderer::meshDiagnostic(const Mesh* mesh, uint32_t meshIndex) {
	if (mesh == nullptr || meshIndex == UINT32_MAX)
		return {};
	if (!mesh->name.empty())
		return "'" + mesh->name + "' (#" + std::to_string(meshIndex) + ")";
	return "#" + std::to_string(meshIndex);
}

Result<void> Renderer::validatePassRequirement(
	const MaterialDefinition& definition,
	eos::material::PassKind kind,
	uint32_t featureMask,
	const Mesh* mesh,
	uint32_t meshIndex) const {
	const uint32_t index = materialPassIndex(definition, kind);
	const bool declared = index != UINT32_MAX;
	const bool fallbackPrepass = kind == eos::material::PassKind::Prepass && !declared;
	const bool fallbackShadow = kind == eos::material::PassKind::Shadow && !declared;

	const std::string meshText = meshDiagnostic(mesh, meshIndex);
	const std::string prefix = "material '" + definition.name + "'" + (meshText.empty() ? "" : ", mesh " + meshText);
	if (!declared && !fallbackPrepass && !fallbackShadow)
		return makeError(prefix + ": material definition has no requested pass", "eos.render");
	if ((fallbackPrepass || fallbackShadow) && featureMask != 0) {
		return makeError(
			prefix + ", pass '" + (fallbackPrepass ? "prepass" : "shadow") + "': missing variant " +
				featureMaskHex(featureMask) + " (" + featureMaskLabel(featureMask) + ")",
			"eos.render");
	}
	if (!declared)
		return {};

	const eos::material::PassDesc* passDesc = definition.passes[index].desc;
	if (passDesc == nullptr)
		return makeError(prefix + ": material pass is missing its description", "eos.render");
	if (definition.passes[index].find(featureMask) == nullptr) {
		return makeError(
			prefix + ", pass '" + passDesc->name + "': missing variant " + featureMaskHex(featureMask) + " (" +
				featureMaskLabel(featureMask) + ")",
			"eos.render");
	}
	const eos::material::VariantDesc* variant = passDesc->findVariant(featureMask);
	if (variant == nullptr || variant->vertexEntry.empty() || variant->fragmentEntry.empty())
		return makeError(prefix + ", pass '" + passDesc->name + "': variant has no entry point names", "eos.render");
	return {};
}

Result<uint32_t> Renderer::resolveDrawFeatureMask(
	const MaterialDefinition& definition,
	const MaterialInstance& material,
	uint32_t required,
	const Mesh* mesh,
	uint32_t meshIndex) const {
	const uint32_t declared = definition.desc->declaredFeatureMask;
	const uint32_t unsupported = required & ~declared;
	if (unsupported != 0) {
		const std::string meshText = meshDiagnostic(mesh, meshIndex);
		return makeError(
			"material '" + definition.name + "' does not support " + featureMaskLabel(unsupported) +
				" required by mesh " + (meshText.empty() ? "an unregistered mesh" : meshText) +
				": required=" + featureMaskHex(required) + ", declared=" + featureMaskHex(declared),
			"eos.render");
	}
	return resolveFeatureMask(required, declared, material.specializations);
}

std::vector<eos::material::PassKind>
Renderer::requiredPasses(const MaterialDefinition& definition, const MaterialInstance& material) const {
	std::vector<eos::material::PassKind> passes;
	passes.push_back(eos::material::PassKind::Forward);
	if (prepassEligible(material))
		passes.push_back(eos::material::PassKind::Prepass);
	if (material.castShadow)
		passes.push_back(eos::material::PassKind::Shadow);
	if (material.hasOutline && material.outlineWidth > 0.0f)
		passes.push_back(eos::material::PassKind::Outline);
	if (materialPassIndex(definition, eos::material::PassKind::Overlay) != UINT32_MAX)
		passes.push_back(eos::material::PassKind::Overlay);
	if (materialPassIndex(definition, eos::material::PassKind::Eyebrow) != UINT32_MAX)
		passes.push_back(eos::material::PassKind::Eyebrow);
	return passes;
}

Result<PipelineRef> Renderer::requestPassPipeline(
	MaterialInstance& material,
	eos::material::PassKind kind,
	uint32_t featureMask,
	const Mesh* mesh,
	uint32_t meshIndex) {
	if (material.definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	MaterialDefinition& definition = definitions_[material.definition];

	// The material instance is the write-through cache. Validate the cached
	// generation and cache status before rebuilding layouts, bindings and the
	// canonical pipeline descriptor for every render item.
	const PassVariantKey key{kind, featureMask};
	const auto cached = material.passes.find(key);
	if (cached != material.passes.end() && cached->second) {
		const PipelineRef ref = cached->second;
		if (pipelineRegistry_.generation(ref.pipelineId) == ref.generation) {
			if (pipelines_.get(ref.pipelineId) || pipelines_.pending(ref.pipelineId))
				return ref;
			if (pipelines_.failed(ref.pipelineId))
				return makeError("material pipeline failed to compile", "eos.render");
		}
	}

	if (auto result = validatePassRequirement(definition, kind, featureMask, mesh, meshIndex); !result)
		return makeError(result.error().message, result.error().code);

	const uint32_t index = materialPassIndex(definition, kind);
	const bool declared = index != UINT32_MAX;
	const bool fallbackPrepass = kind == eos::material::PassKind::Prepass && !declared;

	const eos::material::PassDesc* passDesc = nullptr;
	const eos::material::VariantDesc* variant = nullptr;
	const CompiledVariant* compiled = nullptr;
	wgpu::ShaderModule vertexModule;
	wgpu::ShaderModule fragmentModule;
	std::array<int8_t, kVertexStreamCount> slots{};
	wgpu::PipelineLayout layout = definition.pipelineLayout;
	wgpu::BindGroup bindGroup = material.bindGroup;

	if (declared) {
		passDesc = definition.passes[index].desc;
		compiled = definition.passes[index].find(featureMask);
		variant = passDesc->findVariant(featureMask);
		vertexModule = compiled->vertex;
		fragmentModule = compiled->fragment;
		slots = compiled->streamSlots;
	} else if (fallbackPrepass) {
		passDesc = prepassPass_;
		variant = passDesc->findVariant(0);
		vertexModule = prepassVertexModules_.front();
		fragmentModule = prepassFragmentModules_.front();
		slots = prepassStreamSlots_;
		layout = prepassPipelineLayout_;
		bindGroup = material.prepassBindGroup;
	} else {
		passDesc = shadowPass_;
		variant = passDesc->findVariant(0);
		vertexModule = shadowVertexModules_.front();
		fragmentModule = shadowFragmentModules_.front();
		slots = shadowStreamSlots_;
		layout = shadowPipelineLayout_;
		bindGroup = material.shadowBindGroup;
	}
	if (variant == nullptr || variant->vertexEntry.empty() || variant->fragmentEntry.empty())
		return makeError("material variant has no entry point names", "eos.render");

	detail::VertexLayoutStorage vertexLayout;
	if (auto result = detail::buildVertexLayouts(*variant, slots, vertexLayout); !result)
		return makeError(result.error().message, result.error().code);

	eos::material::RenderState adjustedState;
	const eos::material::RenderState* state = &stateFor(material, kind);
	if (kind == eos::material::PassKind::Prepass || kind == eos::material::PassKind::Shadow) {
		adjustedState = *state;
		adjustedState.blend = eos::material::BlendMode::Opaque;
		adjustedState.stencil = {};
		if (kind == eos::material::PassKind::Shadow) {
			adjustedState.depthTest = true;
			adjustedState.depthWrite = true;
		}
		state = &adjustedState;
	}

	const RenderPassType renderPass =
		kind == eos::material::PassKind::Shadow
			? RenderPassType::Shadow
			: (kind == eos::material::PassKind::Prepass ? RenderPassType::Prepass : RenderPassType::Forward);
	const wgpu::TextureFormat colorFormat =
		kind == eos::material::PassKind::Shadow ? wgpu::TextureFormat::Undefined : wgpu::TextureFormat::RGBA16Float;
	const wgpu::TextureFormat depthFormat =
		(kind == eos::material::PassKind::Prepass || kind == eos::material::PassKind::Shadow)
			? wgpu::TextureFormat::Depth32Float
			: depthStencilFormat_;
	const uint32_t sampleCount =
		(kind == eos::material::PassKind::Prepass || kind == eos::material::PassKind::Shadow) ? 1u : 4u;

	PipelineDesc pipelineDesc;
	pipelineDesc.definition = declared ? material.definition : UINT32_MAX;
	pipelineDesc.owner = PipelineOwner::Material;
	pipelineDesc.passKind = kind;
	pipelineDesc.featureMask = featureMask;
	pipelineDesc.shader =
		shaderContentHash(variant->vertexEntry, variant->vertexWgsl, variant->fragmentEntry, variant->fragmentWgsl);
	pipelineDesc.renderPass = renderPass;
	pipelineDesc.colorFormat = colorFormat;
	pipelineDesc.depthFormat = depthFormat;
	pipelineDesc.sampleCount = sampleCount;
	pipelineDesc.vertexLayout = vertexLayout.key;
	pipelineDesc.cull = state->cull;
	pipelineDesc.depthTest = state->depthTest;
	pipelineDesc.depthWrite = state->depthWrite;
	pipelineDesc.blend = state->blend;
	pipelineDesc.stencil = state->stencil;
	if (declared)
		pipelineDesc.overrideRevision = definition.overrideRevision;

	const PipelineRegistry::Entry pipeline = pipelineRegistry_.intern(pipelineDesc);
	const PipelineRef ref{pipeline.id, pipeline.generation};
	material.passes[{kind, featureMask}] = ref;
	if (pipelines_.get(pipeline.id) || pipelines_.pending(pipeline.id))
		return ref;
	if (pipelines_.failed(pipeline.id))
		return makeError("material pipeline failed to compile", "eos.render");

	wgpu::ColorTargetState targets[2]{};
	uint32_t targetCount = 0;
	wgpu::BlendState blend{};
	if (kind == eos::material::PassKind::Prepass) {
		targets[0].format = wgpu::TextureFormat::RGBA16Float;
		targets[1].format = wgpu::TextureFormat::R32Uint;
		targetCount = 2;
	} else if (kind != eos::material::PassKind::Shadow) {
		targets[0].format = colorFormat;
		switch (state->blend) {
		case eos::material::BlendMode::Alpha:
			blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha};
			blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
			targets[0].blend = &blend;
			break;
		case eos::material::BlendMode::Additive:
			blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::One};
			blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::One};
			targets[0].blend = &blend;
			break;
		case eos::material::BlendMode::Premultiplied:
			blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
			blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
			targets[0].blend = &blend;
			break;
		case eos::material::BlendMode::Opaque:
			break;
		}
		targetCount = 1;
	}

	wgpu::FragmentState fragment{};
	fragment.module = fragmentModule;
	fragment.entryPoint = wgpu::StringView(variant->fragmentEntry);
	fragment.targetCount = targetCount;
	fragment.targets = targetCount == 0 ? nullptr : targets;

	std::vector<std::string> vertexKeys;
	std::vector<std::string> fragmentKeys;
	std::vector<wgpu::ConstantEntry> vertexConstants;
	std::vector<wgpu::ConstantEntry> fragmentConstants;
	if (declared) {
		vertexKeys.reserve(definition.desc->overrides.size());
		fragmentKeys.reserve(definition.desc->overrides.size());
		for (const eos::material::OverrideDesc& override : definition.desc->overrides) {
			if (override.pass != UINT32_MAX && override.pass != index)
				continue;
			if (override.variant != UINT32_MAX && override.variant != featureMask)
				continue;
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
	}
	if (!fragmentConstants.empty()) {
		fragment.constantCount = static_cast<uint32_t>(fragmentConstants.size());
		fragment.constants = fragmentConstants.data();
	}

	wgpu::DepthStencilState depth{};
	depth.format = depthFormat;
	depth.depthWriteEnabled = state->depthWrite;
	depth.depthCompare = pipelineDesc.depthCompareEqual
							 ? wgpu::CompareFunction::Equal
							 : (state->depthTest ? wgpu::CompareFunction::Greater : wgpu::CompareFunction::Always);
	depth.depthBias = 0;
	depth.depthBiasSlopeScale = 0.0f;
	depth.stencilFront = {
		state->stencil.front.compare,
		state->stencil.front.failOp,
		state->stencil.front.depthFailOp,
		state->stencil.front.passOp};
	depth.stencilBack = {
		state->stencil.back.compare,
		state->stencil.back.failOp,
		state->stencil.back.depthFailOp,
		state->stencil.back.passOp};
	depth.stencilReadMask = state->stencil.readMask;
	depth.stencilWriteMask = state->stencil.writeMask;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "material pipeline";
	descriptor.layout = layout;
	descriptor.vertex.module = vertexModule;
	descriptor.vertex.entryPoint = wgpu::StringView(variant->vertexEntry);
	descriptor.vertex.bufferCount = vertexLayout.bufferCount;
	descriptor.vertex.buffers = vertexLayout.buffers.data();
	if (!vertexConstants.empty()) {
		descriptor.vertex.constantCount = static_cast<uint32_t>(vertexConstants.size());
		descriptor.vertex.constants = vertexConstants.data();
	}
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = state->cull;
	descriptor.depthStencil = &depth;
	descriptor.multisample.count = sampleCount;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, pipeline.id, descriptor);
	return ref;
}

bool Renderer::depthPrepassEligible(const MaterialInstance& material, uint32_t featureMask) noexcept {
	if (material.renderState.blend != eos::material::BlendMode::Opaque || !material.renderState.depthTest ||
		!material.renderState.depthWrite) {
		return false;
	}
	if ((featureMask & eos::material::featureBit(eos::material::Feature::AlphaMask)) != 0)
		return false;
	const eos::material::StencilState& stencil = material.renderState.stencil;
	const auto defaultFace = [](const eos::material::StencilFaceState& face) {
		return face.compare == wgpu::CompareFunction::Always && face.failOp == wgpu::StencilOperation::Keep &&
			   face.depthFailOp == wgpu::StencilOperation::Keep && face.passOp == wgpu::StencilOperation::Keep;
	};
	return stencil.readMask == 0xFF && stencil.writeMask == 0xFF && stencil.reference == 0 &&
		   defaultFace(stencil.front) && defaultFace(stencil.back);
}

Result<PipelineRef> Renderer::requestDepthPrepassPipeline(
	MaterialInstance& material,
	uint32_t featureMask,
	const Mesh* mesh,
	uint32_t meshIndex,
	bool equalForward) {
	if (material.definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	MaterialDefinition& definition = definitions_[material.definition];
	auto& cache = equalForward ? material.depthEqualForwardPipelines : material.depthPrepassPipelines;
	const auto cached = cache.find(featureMask);
	if (cached != cache.end() && cached->second) {
		const PipelineRef ref = cached->second;
		if (pipelineRegistry_.generation(ref.pipelineId) == ref.generation) {
			if (pipelines_.get(ref.pipelineId) || pipelines_.pending(ref.pipelineId))
				return ref;
			if (pipelines_.failed(ref.pipelineId))
				return makeError("material depth pipeline failed to compile", "eos.render");
		}
	}

	if (auto result =
			validatePassRequirement(definition, eos::material::PassKind::Forward, featureMask, mesh, meshIndex);
		!result) {
		return makeError(result.error().message, result.error().code);
	}
	const uint32_t index = materialPassIndex(definition, eos::material::PassKind::Forward);
	if (index == UINT32_MAX)
		return makeError("material definition has no forward pass", "eos.render");
	const CompiledVariant* compiled = definition.passes[index].find(featureMask);
	const eos::material::VariantDesc* variant = definition.passes[index].desc->findVariant(featureMask);
	if (compiled == nullptr || variant == nullptr || variant->vertexEntry.empty())
		return makeError("material forward variant is incomplete", "eos.render");

	detail::VertexLayoutStorage vertexLayout;
	if (auto result = detail::buildVertexLayouts(*variant, compiled->streamSlots, vertexLayout); !result)
		return makeError(result.error().message, result.error().code);

	const eos::material::RenderState& forwardState = material.renderState;
	const wgpu::TextureFormat colorFormat =
		equalForward ? wgpu::TextureFormat::RGBA16Float : wgpu::TextureFormat::Undefined;

	PipelineDesc pipelineDesc;
	pipelineDesc.definition = material.definition;
	pipelineDesc.owner = PipelineOwner::Material;
	pipelineDesc.passKind = eos::material::PassKind::Forward;
	pipelineDesc.featureMask = featureMask;
	pipelineDesc.shader =
		shaderContentHash(variant->vertexEntry, variant->vertexWgsl, variant->fragmentEntry, variant->fragmentWgsl);
	pipelineDesc.renderPass = equalForward ? RenderPassType::Forward : RenderPassType::DepthPrepass;
	pipelineDesc.colorFormat = colorFormat;
	pipelineDesc.depthFormat = depthStencilFormat_;
	pipelineDesc.sampleCount = 4;
	pipelineDesc.vertexLayout = vertexLayout.key;
	pipelineDesc.cull = forwardState.cull;
	pipelineDesc.depthTest = true;
	pipelineDesc.depthWrite = !equalForward;
	pipelineDesc.depthCompareEqual = equalForward;
	pipelineDesc.blend = eos::material::BlendMode::Opaque;
	pipelineDesc.overrideRevision = definition.overrideRevision;

	const PipelineRegistry::Entry pipeline = pipelineRegistry_.intern(pipelineDesc);
	const PipelineRef ref{pipeline.id, pipeline.generation};
	cache[featureMask] = ref;
	if (pipelines_.get(pipeline.id) || pipelines_.pending(pipeline.id))
		return ref;
	if (pipelines_.failed(pipeline.id))
		return makeError("material depth pipeline failed to compile", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = colorFormat;
	wgpu::FragmentState fragment{};
	uint32_t targetCount = 0;
	if (equalForward) {
		targetCount = 1;
		fragment.module = compiled->fragment;
		fragment.entryPoint = wgpu::StringView(variant->fragmentEntry);
		fragment.targetCount = targetCount;
		fragment.targets = &target;
	}

	std::vector<std::string> vertexKeys;
	std::vector<std::string> fragmentKeys;
	std::vector<wgpu::ConstantEntry> vertexConstants;
	std::vector<wgpu::ConstantEntry> fragmentConstants;
	vertexKeys.reserve(definition.desc->overrides.size());
	fragmentKeys.reserve(definition.desc->overrides.size());
	for (const eos::material::OverrideDesc& override : definition.desc->overrides) {
		if (override.pass != UINT32_MAX && override.pass != index)
			continue;
		if (override.variant != UINT32_MAX && override.variant != featureMask)
			continue;
		const auto value = std::find_if(overrideValues_.begin(), overrideValues_.end(), [&](const auto& entry) {
			return entry.first == override.name;
		});
		if (value == overrideValues_.end())
			continue;
		const bool inVertex = override.stage == "vertex" || override.stage == "both";
		const bool inFragment = equalForward && (override.stage == "fragment" || override.stage == "both");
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
	depth.format = depthStencilFormat_;
	depth.depthWriteEnabled = pipelineDesc.depthWrite;
	depth.depthCompare = equalForward ? wgpu::CompareFunction::Equal : wgpu::CompareFunction::Greater;
	depth.stencilReadMask = 0xFF;
	depth.stencilWriteMask = 0x00;
	depth.stencilFront = {
		wgpu::CompareFunction::Always,
		wgpu::StencilOperation::Keep,
		wgpu::StencilOperation::Keep,
		wgpu::StencilOperation::Keep};
	depth.stencilBack = depth.stencilFront;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = equalForward ? "forward equal-depth pipeline" : "depth prepass pipeline";
	descriptor.layout = definition.pipelineLayout;
	descriptor.vertex.module = compiled->vertex;
	descriptor.vertex.entryPoint = wgpu::StringView(variant->vertexEntry);
	descriptor.vertex.bufferCount = vertexLayout.bufferCount;
	descriptor.vertex.buffers = vertexLayout.buffers.data();
	if (!vertexConstants.empty()) {
		descriptor.vertex.constantCount = static_cast<uint32_t>(vertexConstants.size());
		descriptor.vertex.constants = vertexConstants.data();
	}
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = forwardState.cull;
	descriptor.depthStencil = &depth;
	descriptor.multisample.count = 4;
	descriptor.fragment = equalForward ? &fragment : nullptr;
	pipelines_.request(device_, pipeline.id, descriptor);
	return ref;
}

Result<void> Renderer::ensureDepthPrepassPipelines() {
	depthPrepassError_.clear();
	FlatSet<uint64_t> seen;
	for (const DrawListEntry& entry : drawList_.entries()) {
		if (!entry.item.drawable || !entry.pass(eos::material::PassKind::Forward).eligible)
			continue;
		const RenderItem& item = entry.item;
		MaterialInstance* material = findMaterial(item.material);
		const Mesh* mesh = findMesh(item.mesh);
		if (material == nullptr || mesh == nullptr)
			continue;
		const uint32_t featureMask = entry.pass(eos::material::PassKind::Forward).featureMask;
		if (!depthPrepassEligible(*material, featureMask))
			continue;
		const uint64_t key = (static_cast<uint64_t>(item.material.index) << 32) | featureMask;
		if (!seen.insert(key).second)
			continue;
		for (const bool equalForward : {false, true}) {
			if (auto result = requestDepthPrepassPipeline(*material, featureMask, mesh, item.mesh.index, equalForward);
				!result) {
				depthPrepassError_ = result.error().message;
				return makeError(result.error().message, result.error().code);
			}
		}
	}
	return {};
}

bool Renderer::depthPrepassPipelinesReady() const {
	for (const DrawListEntry& entry : drawList_.entries()) {
		if (!entry.item.drawable || !entry.pass(eos::material::PassKind::Forward).eligible)
			continue;
		const RenderItem& item = entry.item;
		const MaterialInstance* material = findMaterial(item.material);
		if (material == nullptr)
			continue;
		const uint32_t featureMask = entry.pass(eos::material::PassKind::Forward).featureMask;
		if (!depthPrepassEligible(*material, featureMask))
			continue;
		const auto check = [&](const FlatMap<uint32_t, PipelineRef>& cache) {
			const auto found = cache.find(featureMask);
			if (found == cache.end() || !found->second ||
				pipelineRegistry_.generation(found->second.pipelineId) != found->second.generation ||
				!pipelines_.get(found->second.pipelineId)) {
				return false;
			}
			return true;
		};
		if (!check(material->depthPrepassPipelines) || !check(material->depthEqualForwardPipelines))
			return false;
	}
	return true;
}

} // namespace eos::render
