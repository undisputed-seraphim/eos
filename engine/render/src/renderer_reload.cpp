#include "eos/render/renderer.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "eos/core/log.h"
#include "eos/render/engine_layouts.h"
#include "renderer_internal.h"

namespace eos::render {
namespace {

constexpr const char* kLogger = "eos.render";

[[nodiscard]] bool isDefaultStencil(const eos::material::StencilState& stencil) noexcept {
	const auto defaultFace = [](const eos::material::StencilFaceState& face) {
		return face.compare == wgpu::CompareFunction::Always && face.failOp == wgpu::StencilOperation::Keep &&
			   face.depthFailOp == wgpu::StencilOperation::Keep && face.passOp == wgpu::StencilOperation::Keep;
	};
	return stencil.readMask == 0xFF && stencil.writeMask == 0xFF && stencil.reference == 0 &&
		   defaultFace(stencil.front) && defaultFace(stencil.back);
}

} // namespace

Result<void> Renderer::reloadMaterialPack(std::string_view json) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	sceneSnapshotValid_ = false;

	auto library = eos::material::Library::fromJson(json);
	if (!library)
		return makeError(library.error().message, library.error().code);

	if (post_.ownsLibrary(library->name())) {
		reportedStateBudget_.clear();
		if (auto result = post_.replaceLibrary(std::move(*library), pipelineRegistry_, pipelines_, preparedFormat_);
			!result) {
			return result;
		}
		if (auto budget = reportPipelineBudgets(); !budget)
			return budget;
		return {};
	}

	size_t libraryIndex = SIZE_MAX;
	for (size_t index = 0; index < materialLibraries_.size(); ++index) {
		if (materialLibraries_[index] && materialLibraries_[index]->name() == library->name()) {
			libraryIndex = index;
			break;
		}
	}
	if (libraryIndex == SIZE_MAX)
		return makeError("reloaded pack '" + std::string(library->name()) + "' is not loaded", "eos.render");

	std::vector<size_t> affected;
	for (size_t index = 0; index < definitions_.size(); ++index) {
		if (definitions_[index].libraryIndex == libraryIndex)
			affected.push_back(index);
	}
	if (affected.empty())
		return makeError("reloaded pack has no loaded definitions", "eos.render");

	for (size_t index : affected) {
		if (library->find(definitions_[index].name) == nullptr) {
			return makeError("reloaded pack is missing material '" + definitions_[index].name + "'", "eos.render");
		}
	}
	if (library->materials().size() != affected.size())
		return makeError("hot reload cannot add or remove definitions; restart the renderer", "eos.render");

	const std::span<const eos::material::LayoutBinding> group0 = engineGroup0Bindings();
	const std::span<const eos::material::LayoutBinding> group1 = engineGroup1Bindings();
	const std::span<const eos::material::LayoutBinding> group3 = engineGroup3Bindings();
	for (const eos::material::MaterialDesc& material : library->materials()) {
		if (auto result = eos::material::validateGroupLayout(material, 0, group0); !result)
			return result;
		if (auto result = eos::material::validateGroupLayout(material, 1, group1); !result)
			return result;
		if (auto result = eos::material::validateGroupLayout(material, 3, group3); !result)
			return result;
	}

	auto newLibrary = std::make_shared<eos::material::Library>(std::move(*library));
	struct PendingDefinition {
		size_t index = 0;
		MaterialDefinition definition;
	};
	std::vector<PendingDefinition> pending;
	pending.reserve(affected.size());
	for (size_t index : affected) {
		const eos::material::MaterialDesc* description = newLibrary->find(definitions_[index].name);
		if (description == nullptr)
			return makeError("reloaded pack lost a material", "eos.render");
		auto rebuilt = rebuildDefinition(definitions_[index], *description);
		if (!rebuilt)
			return makeError(rebuilt.error().message, rebuilt.error().code);
		pending.push_back({index, std::move(*rebuilt)});
	}

	std::vector<MaterialDefinition*> pendingByIndex(definitions_.size(), nullptr);
	for (PendingDefinition& entry : pending)
		pendingByIndex[entry.index] = &entry.definition;

	struct PendingMaterial {
		size_t index = 0;
		ShadowFlags shadow;
		MaterialInstance instance;
		wgpu::BindGroup bindGroup;
		wgpu::BindGroup prepassBindGroup;
		wgpu::BindGroup shadowBindGroup;
	};
	std::vector<PendingMaterial> pendingMaterials;
	pendingMaterials.reserve(materials_.size());
	std::vector<PendingMaterial*> pendingByMaterial(materials_.slotCount(), nullptr);
	for (size_t materialIndex = 0; materialIndex < materials_.slotCount(); ++materialIndex) {
		if (!materials_.occupied(static_cast<uint32_t>(materialIndex)))
			continue;
		const MaterialInstance& material = materials_[materialIndex];
		if (material.definition >= definitions_.size())
			continue;
		if (definitions_[material.definition].libraryIndex != libraryIndex)
			continue;
		const MaterialDefinition& definition = *pendingByIndex[material.definition];
		const eos::material::PassDesc* forward = materialForwardPass(definition);
		if (forward == nullptr)
			return makeError("reloaded material has no forward pass", "eos.render");

		MaterialDesc instanceOverrides;
		instanceOverrides.castShadow = material.castShadowOverride;
		instanceOverrides.receiveShadow = material.receiveShadowOverride;
		instanceOverrides.selfShadow = material.selfShadowOverride;
		ShadowFlags shadowFlags = resolveShadowFlags(*definition.desc, instanceOverrides);
		if (material.overrideBlend && material.blend != eos::material::BlendMode::Opaque &&
			!material.castShadowOverride.has_value()) {
			shadowFlags.cast = false;
		}
		MaterialInstance candidate = material;
		candidate.castShadow = shadowFlags.cast;
		candidate.receiveShadow = shadowFlags.receive;
		candidate.selfShadow = shadowFlags.self;
		candidate = resolveMaterialInstanceState(definition, std::move(candidate));
		if (!isDefaultStencil(candidate.prepassState.stencil))
			return makeError("stencil state is forward-only and cannot be used on the prepass", "eos.render");

		const eos::material::MaterialDesc& description = *definition.desc;
		const auto writeFlag = [&](std::string_view name, bool value) {
			const auto found =
				std::find_if(description.parameters.begin(), description.parameters.end(), [&](const auto& parameter) {
					return parameter.name == name;
				});
			if (found == description.parameters.end() || found->size < sizeof(float) ||
				static_cast<size_t>(found->offset) + sizeof(float) > candidate.parameters.size()) {
				return;
			}
			const float floatValue = value ? 1.0f : 0.0f;
			std::memcpy(candidate.parameters.data() + found->offset, &floatValue, sizeof(floatValue));
		};
		writeFlag("receiveShadow", candidate.receiveShadow);
		writeFlag("selfShadow", candidate.selfShadow);
		const eos::material::PassDesc* outlinePass = description.findPass(eos::material::PassKind::Outline);
		candidate.hasOutline = outlinePass != nullptr;
		candidate.outlineEnableParameter = outlinePass != nullptr ? outlinePass->enableParameter : std::string{};
		candidate.outlineWidth =
			candidate.outlineEnableParameter.empty()
				? (outlinePass != nullptr ? 1.0f : 0.0f)
				: materialFloatParameter(candidate.parameters, description, candidate.outlineEnableParameter, 0.0f);
		candidate.specializations =
			materialInstanceSpecializations(candidate.parameters, description, candidate.receiveShadow);

		PendingMaterial entry;
		entry.index = materialIndex;
		entry.shadow = shadowFlags;
		entry.instance = std::move(candidate);
		if (auto result = materials_.bindMaterial(definition, entry.instance); !result)
			return makeError(result.error().message, result.error().code);
		entry.bindGroup = entry.instance.bindGroup;
		entry.prepassBindGroup = entry.instance.prepassBindGroup;
		entry.shadowBindGroup = entry.instance.shadowBindGroup;
		pendingMaterials.push_back(std::move(entry));
		pendingByMaterial[materialIndex] = &pendingMaterials.back();
	}

	// Resolve the replacement against the same render items and feature rules as
	// normal preparation. The old prepared set is only a fallback for materials
	// outside this pack; it must never decide which variants a reload requests.
	std::vector<PreparedRequirement> nextRequirements;
	FlatMap<uint32_t, FlatSet<PassVariantKey>> requirementKeys;
	for (const DrawListEntry& entry : drawList_.entries()) {
		const RenderItem& item = entry.item;
		const Mesh* mesh = findMesh(item.mesh);
		const MaterialInstance* foundMaterial = findMaterial(item.material);
		if (!item.drawable || mesh == nullptr || foundMaterial == nullptr)
			continue;
		const uint32_t materialIndex = item.material.index;
		const MaterialInstance& instance =
			pendingByMaterial[materialIndex] != nullptr ? pendingByMaterial[materialIndex]->instance : *foundMaterial;
		if (instance.definition >= definitions_.size())
			continue;
		const MaterialDefinition& definition = pendingByIndex[instance.definition] != nullptr
												   ? *pendingByIndex[instance.definition]
												   : definitions_[instance.definition];
		auto featureMask = resolveDrawFeatureMask(definition, instance, mesh->featureMask, mesh, item.mesh.index);
		if (!featureMask)
			return makeError(featureMask.error().message, featureMask.error().code);
		for (const eos::material::PassKind kind : requiredPasses(definition, instance)) {
			const uint32_t passMask = resolvePassFeatureMask(
				mesh->featureMask & ~eos::material::kDeformationFeatureMask,
				instance.specializations,
				materialVariantMaskFor(definition, kind));
			if (auto result = validatePassRequirement(definition, kind, passMask, mesh, item.mesh.index); !result)
				return makeError(result.error().message, result.error().code);
			const PassVariantKey key{kind, passMask};
			if (requirementKeys[materialIndex].insert(key).second)
				nextRequirements.push_back({materialIndex, key});
		}
	}

	// All replacement bind groups, states and requirements are ready; only now
	// commit the definition swap so a mid-reload failure leaves the old set
	// intact.
	for (size_t index : affected)
		eraseDefinitionPipelines(static_cast<uint32_t>(index));
	materialLibraries_[libraryIndex] = std::move(newLibrary);
	for (PendingDefinition& entry : pending) {
		definitions_[entry.index] = std::move(entry.definition);
		const MaterialDefinition& reloaded = definitions_[entry.index];
		EOS_LOG_INFO(
			kLogger,
			"material '{}': {} pass(es), {} declared variant(s)",
			reloaded.name,
			reloaded.passes.size(),
			declaredPipelinesFor(reloaded));
	}

	for (PendingMaterial& entry : pendingMaterials) {
		MaterialInstance& material = materials_[entry.index];
		material.castShadow = entry.shadow.cast;
		material.receiveShadow = entry.shadow.receive;
		material.selfShadow = entry.shadow.self;
		material.renderState = entry.instance.renderState;
		material.prepassState = entry.instance.prepassState;
		material.shadowState = entry.instance.shadowState;
		material.outlineState = entry.instance.outlineState;
		material.overlayState = entry.instance.overlayState;
		material.eyebrowState = entry.instance.eyebrowState;
		material.hasOutline = entry.instance.hasOutline;
		material.outlineEnableParameter = std::move(entry.instance.outlineEnableParameter);
		material.outlineWidth = entry.instance.outlineWidth;
		material.specializations = entry.instance.specializations;
		material.parameters = std::move(entry.instance.parameters);
		material.bindGroup = entry.bindGroup;
		material.prepassBindGroup = entry.prepassBindGroup;
		material.shadowBindGroup = entry.shadowBindGroup;
		material.passes.clear();
		material.depthPrepassPipelines.clear();
		material.depthEqualForwardPipelines.clear();

		if (auto result = materials_.uploadUniform(material); !result)
			return result;
	}
	preparedRequirements_ = std::move(nextRequirements);
	reportedInvalidPairs_.clear();
	reportedDepthPrepassErrors_.clear();
	reportedStaleRenderables_.clear();
	return requestPreparedPipelines();
}

Result<void> Renderer::reloadMaterialPackFromFile(const std::string& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return makeError("could not open material JSON: " + path, "eos.render");
	std::ostringstream buffer;
	buffer << file.rdbuf();
	return reloadMaterialPack(buffer.str());
}

} // namespace eos::render
