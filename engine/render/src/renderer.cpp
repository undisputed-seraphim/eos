#include "eos/render/renderer.h"

#include "eos/render/render_passes.h"
#include "renderer_internal.h"

#include "eos/builtin_materials/materials.h"
#include "eos/world/scene.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

#include "eos/core/log.h"
#include "eos/core/profile.h"
#include "eos/core/timing.h"
#include "eos/render/engine_layouts.h"
#include "eos/render/frame_data.h"

namespace eos::render {
namespace {

constexpr const char* kLogger = "eos.render";

static_assert(kEngineGroup0Bindings[0].minBindingSize == sizeof(ViewParams));
static_assert(kEngineGroup1Bindings[0].minBindingSize == sizeof(PassParams));
static_assert(kEngineGroup3Bindings[0].minBindingSize == sizeof(ObjectData));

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

[[nodiscard]] bool isWebBackend(const eos::gpu::Capabilities& capabilities) noexcept {
	return capabilities.backend == wgpu::BackendType::Undefined || capabilities.backend == wgpu::BackendType::WebGPU;
}

[[nodiscard]] bool hasQualcommVendor(const eos::gpu::Capabilities& capabilities) noexcept {
	const std::string& vendor = capabilities.adapterVendor;
	constexpr std::string_view needle = "qualcomm";
	if (vendor.size() < needle.size())
		return false;
	for (size_t offset = 0; offset + needle.size() <= vendor.size(); ++offset) {
		bool matches = true;
		for (size_t index = 0; index < needle.size(); ++index) {
			const unsigned char character = static_cast<unsigned char>(vendor[offset + index]);
			if (static_cast<char>(std::tolower(character)) != needle[index]) {
				matches = false;
				break;
			}
		}
		if (matches)
			return true;
	}
	return false;
}

[[nodiscard]] bool isQualcomm24BitDepthPath(const eos::gpu::Capabilities& capabilities) noexcept {
	// Native D3D12 keys on the ACPI vendor id Dawn uses for its own Qualcomm
	// workaround. Android Vulkan reports 0x5143 for Adreno but keeps the
	// 32-bit path. The web backend does not reliably report a backend type, so
	// it keys on the vendor string instead.
	if (capabilities.backend == wgpu::BackendType::D3D12)
		return capabilities.adapterVendorID == 0x4D4F4351;
	return isWebBackend(capabilities) && hasQualcommVendor(capabilities);
}

[[nodiscard]] const eos::material::BindingDesc*
findBinding(const eos::material::MaterialDesc& material, uint32_t group, std::string_view name) {
	for (const eos::material::BindingDesc& binding : material.bindings) {
		if (binding.group == group && binding.name == name)
			return &binding;
	}
	return nullptr;
}

[[nodiscard]] bool
group2Compatible(const eos::material::MaterialDesc& oldMaterial, const eos::material::MaterialDesc& newMaterial) {
	const auto byBinding = [](const eos::material::BindingDesc* a, const eos::material::BindingDesc* b) {
		return a->binding < b->binding;
	};
	std::vector<const eos::material::BindingDesc*> left;
	std::vector<const eos::material::BindingDesc*> right;
	for (const auto& binding : oldMaterial.bindings) {
		if (binding.group == 2)
			left.push_back(&binding);
	}
	for (const auto& binding : newMaterial.bindings) {
		if (binding.group == 2)
			right.push_back(&binding);
	}
	std::sort(left.begin(), left.end(), byBinding);
	std::sort(right.begin(), right.end(), byBinding);
	if (left.size() != right.size())
		return false;
	for (size_t index = 0; index < left.size(); ++index) {
		const auto& a = *left[index];
		const auto& b = *right[index];
		if (a.name != b.name || a.binding != b.binding || a.kind != b.kind || a.minBindingSize != b.minBindingSize ||
			a.visibility != b.visibility || a.readOnly != b.readOnly || a.sampleType != b.sampleType ||
			a.viewDimension != b.viewDimension || a.multisampled != b.multisampled || a.samplerType != b.samplerType) {
			return false;
		}
	}

	if (oldMaterial.parameters.size() != newMaterial.parameters.size())
		return false;
	for (size_t index = 0; index < oldMaterial.parameters.size(); ++index) {
		const auto& a = oldMaterial.parameters[index];
		const auto& b = newMaterial.parameters[index];
		if (a.name != b.name || a.offset != b.offset || a.size != b.size || a.type != b.type)
			return false;
	}
	return true;
}

[[nodiscard]] Result<void>
validatePrepassResources(const eos::material::MaterialDesc& material, const eos::material::MaterialDesc& prepass) {
	for (const eos::material::BindingDesc& binding : prepass.bindings) {
		if (binding.group != 2)
			continue;
		const eos::material::BindingDesc* resource = findBinding(material, 2, binding.name);
		if (resource == nullptr) {
			return makeError(
				"material '" + material.name + "' does not provide prepass resource '" + binding.name + "'",
				"eos.render");
		}
		if (resource->kind != binding.kind) {
			return makeError(
				"material '" + material.name + "' prepass resource '" + binding.name + "' has the wrong kind",
				"eos.render");
		}
		if (binding.kind == eos::material::BindingKind::Texture &&
			(resource->sampleType != binding.sampleType || resource->viewDimension != binding.viewDimension ||
			 resource->multisampled != binding.multisampled)) {
			return makeError(
				"material '" + material.name + "' prepass texture '" + binding.name + "' has the wrong texture type",
				"eos.render");
		}
		if (binding.kind == eos::material::BindingKind::Sampler && resource->samplerType != binding.samplerType) {
			return makeError(
				"material '" + material.name + "' prepass sampler '" + binding.name + "' has the wrong sampler type",
				"eos.render");
		}
		if (binding.kind == eos::material::BindingKind::UniformBuffer &&
			binding.minBindingSize > materialUniformSize(material)) {
			return makeError(
				"material '" + material.name + "' uniform buffer is too small for the prepass", "eos.render");
		}
	}
	for (const eos::material::ParameterDesc& prepassParameter : prepass.parameters) {
		const eos::material::ParameterDesc* parameter = nullptr;
		for (const eos::material::ParameterDesc& candidate : material.parameters) {
			if (candidate.name == prepassParameter.name) {
				parameter = &candidate;
				break;
			}
		}
		if (parameter == nullptr || parameter->offset != prepassParameter.offset ||
			parameter->size != prepassParameter.size || parameter->type != prepassParameter.type) {
			return makeError(
				"material '" + material.name + "' prepass parameter '" + prepassParameter.name +
					"' does not match the material block",
				"eos.render");
		}
	}
	return {};
}

} // namespace

uint32_t resolveMaterialSpecializations(
	std::span<const std::byte> bytes,
	const eos::material::MaterialDesc& material,
	bool receiveShadowFallback) noexcept {
	return materialInstanceSpecializations(bytes, material, receiveShadowFallback);
}

ShadowFlags resolveShadowFlags(const eos::material::MaterialDesc& pack, const MaterialDesc& instance) noexcept {
	return {
		instance.castShadow.value_or(pack.shadow.cast),
		instance.receiveShadow.value_or(pack.shadow.receive),
		instance.selfShadow.value_or(pack.shadow.self),
	};
}

wgpu::CullMode resolvePassCull(bool doubleSided, eos::material::PassKind kind, wgpu::CullMode authored) noexcept {
	if (!doubleSided || kind == eos::material::PassKind::Outline)
		return authored;
	return wgpu::CullMode::None;
}

uint32_t resolveFeatureMask(uint32_t required, uint32_t declared, uint32_t specializations) noexcept {
	return required | (specializations & declared);
}

uint32_t resolvePassFeatureMask(uint32_t required, uint32_t specializations, uint32_t variantMask) noexcept {
	return required | (specializations & variantMask);
}

std::string featureMaskLabel(uint32_t mask) {
	if (mask == 0)
		return "none";
	std::string text;
	const auto append = [&](uint32_t bit, std::string_view name) {
		if ((mask & bit) == 0)
			return;
		if (!text.empty())
			text += " | ";
		text += name;
	};
	append(eos::material::featureBit(eos::material::Feature::Skinning), "skinning");
	append(eos::material::featureBit(eos::material::Feature::Morph), "morph");
	append(eos::material::featureBit(eos::material::Feature::AlphaMask), "alphaMask");
	append(eos::material::featureBit(eos::material::Feature::ShadowReceive), "shadowReceive");
	if (text.empty()) {
		constexpr char kHex[] = "0123456789abcdef";
		text = "0x";
		for (int shift = 28; shift >= 0; shift -= 4)
			text += kHex[(mask >> shift) & 0xF];
	}
	return text;
}

Result<void> validateMeshDeformationAttributes(bool hasJoints, bool hasWeights) {
	if (hasJoints != hasWeights)
		return makeError("mesh must provide joints and weights together", "eos.render");
	return {};
}

bool hasInvariantClipPosition(std::string_view vertexWgsl) noexcept {
	const auto isSpace = [](char character) {
		return character == ' ' || character == '\t' || character == '\n' || character == '\r';
	};
	constexpr std::string_view kBuiltin = "@builtin";
	constexpr std::string_view kInvariant = "@invariant";
	constexpr std::string_view kPosition = "position";
	bool foundPosition = false;
	size_t offset = 0;
	while ((offset = vertexWgsl.find(kBuiltin, offset)) != std::string_view::npos) {
		size_t cursor = offset + kBuiltin.size();
		while (cursor < vertexWgsl.size() && isSpace(vertexWgsl[cursor]))
			++cursor;
		if (cursor >= vertexWgsl.size() || vertexWgsl[cursor] != '(') {
			offset = cursor;
			continue;
		}
		++cursor;
		while (cursor < vertexWgsl.size() && isSpace(vertexWgsl[cursor]))
			++cursor;
		if (vertexWgsl.substr(cursor, kPosition.size()) != kPosition) {
			offset = cursor;
			continue;
		}
		cursor += kPosition.size();
		while (cursor < vertexWgsl.size() && isSpace(vertexWgsl[cursor]))
			++cursor;
		if (cursor >= vertexWgsl.size() || vertexWgsl[cursor] != ')') {
			offset = cursor;
			continue;
		}
		foundPosition = true;
		size_t before = offset;
		while (before > 0 && isSpace(vertexWgsl[before - 1]))
			--before;
		const bool prefixed = before >= kInvariant.size() &&
							  vertexWgsl.substr(before - kInvariant.size(), kInvariant.size()) == kInvariant;
		if (!prefixed) {
			size_t after = cursor + 1;
			while (after < vertexWgsl.size() && isSpace(vertexWgsl[after]))
				++after;
			if (vertexWgsl.substr(after, kInvariant.size()) != kInvariant)
				return false;
		}
		offset = cursor + 1;
	}
	return foundPosition;
}

ForwardDepthStencilSelection selectForwardDepthStencilPath(const eos::gpu::Capabilities& capabilities) noexcept {
	// Qualcomm D3D12 (and the same vendor on the web, where the backend type is
	// not reliable) uses the portable 24-bit depth-stencil format.
	if (isQualcomm24BitDepthPath(capabilities)) {
		const bool nativeD3D12 =
			capabilities.backend == wgpu::BackendType::D3D12 && capabilities.adapterVendorID == 0x4D4F4351;
		return {wgpu::TextureFormat::Depth24PlusStencil8, nativeD3D12 ? "qualcomm-d3d12" : "qualcomm-web"};
	}
	if (capabilities.depth32FloatStencil8)
		return {wgpu::TextureFormat::Depth32FloatStencil8, "depth32float-stencil8"};
	return {wgpu::TextureFormat::Depth24PlusStencil8, "depth24plus-stencil8-fallback"};
}

wgpu::TextureFormat Renderer::selectForwardDepthStencil(const eos::gpu::Capabilities& capabilities) noexcept {
	return selectForwardDepthStencilPath(capabilities).format;
}

const char* forwardDepthStencilPathName(const eos::gpu::Capabilities& capabilities) noexcept {
	return selectForwardDepthStencilPath(capabilities).path;
}

[[nodiscard]] uint32_t declaredPipelinesFor(const MaterialDefinition& definition) noexcept {
	uint32_t count = 0;
	for (const PassModules& pass : definition.passes)
		count += static_cast<uint32_t>(pass.variants.size());
	return count;
}

namespace {

[[nodiscard]] std::optional<std::vector<std::byte>>
encodeParameterValue(eos::material::ParameterType type, uint32_t size, const MaterialParameterValue& value) {
	const auto write = [&](const auto& typed) -> std::optional<std::vector<std::byte>> {
		if (size < sizeof(typed))
			return std::nullopt;
		std::vector<std::byte> bytes(size, std::byte{0});
		std::memcpy(bytes.data(), &typed, sizeof(typed));
		return bytes;
	};

	switch (type) {
	case eos::material::ParameterType::Float: {
		float typed = 0.0f;
		if (const auto* floatValue = std::get_if<float>(&value))
			typed = *floatValue;
		else if (const auto* intValue = std::get_if<int>(&value))
			typed = static_cast<float>(*intValue);
		else if (const auto* boolValue = std::get_if<bool>(&value))
			typed = *boolValue ? 1.0f : 0.0f;
		else
			return std::nullopt;
		return write(typed);
	}
	case eos::material::ParameterType::Int: {
		int32_t typed = 0;
		if (const auto* intValue = std::get_if<int>(&value))
			typed = static_cast<int32_t>(*intValue);
		else if (const auto* boolValue = std::get_if<bool>(&value))
			typed = *boolValue ? 1 : 0;
		else if (const auto* floatValue = std::get_if<float>(&value)) {
			const double asDouble = static_cast<double>(*floatValue);
			if (!std::isfinite(asDouble) || std::floor(asDouble) != asDouble || asDouble < INT32_MIN ||
				asDouble > INT32_MAX)
				return std::nullopt;
			typed = static_cast<int32_t>(asDouble);
		} else {
			return std::nullopt;
		}
		return write(typed);
	}
	case eos::material::ParameterType::Uint: {
		uint32_t typed = 0;
		if (const auto* intValue = std::get_if<int>(&value)) {
			if (*intValue < 0)
				return std::nullopt;
			typed = static_cast<uint32_t>(*intValue);
		} else if (const auto* boolValue = std::get_if<bool>(&value)) {
			typed = *boolValue ? 1u : 0u;
		} else if (const auto* floatValue = std::get_if<float>(&value)) {
			const double asDouble = static_cast<double>(*floatValue);
			if (!std::isfinite(asDouble) || std::floor(asDouble) != asDouble || asDouble < 0.0 || asDouble > UINT32_MAX)
				return std::nullopt;
			typed = static_cast<uint32_t>(asDouble);
		} else {
			return std::nullopt;
		}
		return write(typed);
	}
	case eos::material::ParameterType::Bool: {
		uint32_t typed = 0;
		if (const auto* boolValue = std::get_if<bool>(&value))
			typed = *boolValue ? 1u : 0u;
		else if (const auto* intValue = std::get_if<int>(&value))
			typed = *intValue != 0 ? 1u : 0u;
		else if (const auto* floatValue = std::get_if<float>(&value))
			typed = *floatValue != 0.0f ? 1u : 0u;
		else
			return std::nullopt;
		return write(typed);
	}
	case eos::material::ParameterType::Vec2:
		if (const auto* vec2Value = std::get_if<eos::math::Vec2f>(&value))
			return write(*vec2Value);
		return std::nullopt;
	case eos::material::ParameterType::Vec3:
		if (const auto* vec3Value = std::get_if<eos::math::Vec3f>(&value))
			return write(*vec3Value);
		return std::nullopt;
	case eos::material::ParameterType::Vec4:
		if (const auto* vec4Value = std::get_if<eos::math::Vec4f>(&value))
			return write(*vec4Value);
		return std::nullopt;
	case eos::material::ParameterType::Unknown:
		break;
	}

	// Hand-written packs without a reflected type keep the old variant-based
	// behaviour. Generated packs always carry a type.
	if (const auto* floatValue = std::get_if<float>(&value))
		return write(*floatValue);
	if (const auto* intValue = std::get_if<int>(&value))
		return write(*intValue);
	if (const auto* boolValue = std::get_if<bool>(&value)) {
		const float typed = *boolValue ? 1.0f : 0.0f;
		return write(typed);
	}
	if (const auto* vec2Value = std::get_if<eos::math::Vec2f>(&value))
		return write(*vec2Value);
	if (const auto* vec3Value = std::get_if<eos::math::Vec3f>(&value))
		return write(*vec3Value);
	if (const auto* vec4Value = std::get_if<eos::math::Vec4f>(&value))
		return write(*vec4Value);
	return std::nullopt;
}

} // namespace

Result<void>
applyMaterialParameters(std::span<const MaterialParameter> parameters, eos::material::ParameterBlock& block) {
	for (const MaterialParameter& parameter : parameters) {
		const eos::material::ParameterDesc* description = block.find(parameter.name);
		if (description == nullptr)
			return makeError("material parameter '" + parameter.name + "' is not declared", "eos.render");
		const auto bytes = encodeParameterValue(description->type, description->size, parameter.value);
		if (!bytes)
			return makeError(
				"material parameter '" + parameter.name + "' has a value that does not match its reflected type",
				"eos.render");
		if (!block.setBytes(parameter.name, bytes->data(), bytes->size()))
			return makeError("material parameter '" + parameter.name + "' has the wrong size", "eos.render");
	}
	return {};
}

Result<void> Renderer::initialize(const gpu::Context& context, const RendererConfig& config) {
	if (!context.ready())
		return makeError("cannot initialize a renderer without a ready context", "eos.render");

	device_ = context.device();
	queue_ = context.queue();
	textureRegistry_.initialize(device_, queue_);
	capabilities_ = context.capabilities();
	debugDisableCulling_ = config.debugDisableCulling;
	meshes_.initialize(device_, capabilities_.maxStorageBufferBindingSize);
	const ForwardDepthStencilSelection depthSelection = selectForwardDepthStencilPath(capabilities_);
	depthStencilFormat_ = depthSelection.format;
	EOS_LOG_INFO(
		kLogger,
		"forward depth-stencil: format={} path={} 32-bit-depth={} depth32float-stencil8-feature={}",
		static_cast<uint32_t>(depthStencilFormat_),
		depthSelection.path,
		uses32BitDepth(),
		capabilities_.depth32FloatStencil8);
	upload_ = eos::gpu::UploadRing(queue_, &stats_);
	frameGraph_ = eos::render::FrameGraph(device_);
	frameGraph_.setStats(&stats_);
	if (auto result = timestamps_.initialize(device_, capabilities_.timestampQuery); !result) {
		EOS_LOG_WARN(kLogger, "timestamp queries unavailable: {}", result.error().message);
		timestamps_.release();
	}
	frameGraph_.setTimestampQueries(&timestamps_);

	const eos::builtin::MaterialAssets& builtins = eos::builtin::materialAssets();
	const std::string_view prepassJson = config.prepassJson.empty() ? builtins.prepassJson : config.prepassJson;
	const std::string_view shadowJson = config.shadowJson.empty() ? builtins.shadowJson : config.shadowJson;

	auto prepassLibrary = eos::material::Library::fromJson(prepassJson);
	if (!prepassLibrary)
		return makeError(prepassLibrary.error().message, prepassLibrary.error().code);
	prepassLibrary_ = std::move(*prepassLibrary);
	prepass_ = prepassLibrary_.find(config.prepassName);
	if (prepass_ == nullptr || prepass_->passes.empty()) {
		return makeError("prepass pack is missing the requested material or pass", "eos.render");
	}
	prepassPass_ = &prepass_->passes.front();
	if (prepassPass_->variants.empty())
		return makeError("prepass pass has no variant", "eos.render");

	if (shadowJson.empty())
		return makeError("renderer config has no shadow pack", "eos.render");
	auto shadowLibrary = eos::material::Library::fromJson(shadowJson);
	if (!shadowLibrary)
		return makeError(shadowLibrary.error().message, shadowLibrary.error().code);
	shadowLibrary_ = std::move(*shadowLibrary);
	shadow_ = shadowLibrary_.find(config.shadowName);
	if (shadow_ == nullptr || shadow_->passes.empty())
		return makeError("shadow pack is missing the requested material or pass", "eos.render");
	shadowPass_ = &shadow_->passes.front();
	if (shadowPass_->variants.empty())
		return makeError("shadow pass has no variant", "eos.render");

	if (auto result = createEngineLayouts(); !result)
		return result;

	const std::span<const eos::material::LayoutBinding> group0 = engineGroup0Bindings();
	const std::span<const eos::material::LayoutBinding> group1 = engineGroup1Bindings();
	const std::span<const eos::material::LayoutBinding> group3 = engineGroup3Bindings();
	if (auto result = eos::material::validateGroupLayout(*prepass_, 0, group0); !result)
		return result;
	if (auto result = eos::material::validateGroupLayout(*prepass_, 1, group1); !result)
		return result;
	if (auto result = eos::material::validateGroupLayout(*prepass_, 3, group3); !result)
		return result;
	if (auto result = eos::material::validateGroupLayout(*shadow_, 0, group0); !result)
		return result;
	if (auto result = eos::material::validateGroupLayout(*shadow_, 1, group1); !result)
		return result;
	if (auto result = eos::material::validateGroupLayout(*shadow_, 2, prepassGroup2Bindings()); !result)
		return result;
	if (auto result = eos::material::validateGroupLayout(*shadow_, 3, group3); !result)
		return result;

	materialLibraries_.clear();
	definitions_.clear();
	if (auto result = loadMaterialPacks(config); !result)
		return result;

	{
		const eos::material::VariantDesc& variant = prepassPass_->variants.front();
		auto slots = detail::vertexStreamSlots(variant);
		if (!slots)
			return makeError(slots.error().message, slots.error().code);
		prepassStreamSlots_ = *slots;
		auto vertexModule = eos::material::createShaderModule(device_, "prepass vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "prepass fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		prepassVertexModules_.push_back(std::move(*vertexModule));
		prepassFragmentModules_.push_back(std::move(*fragmentModule));
	}
	{
		const eos::material::VariantDesc& variant = shadowPass_->variants.front();
		auto slots = detail::vertexStreamSlots(variant);
		if (!slots)
			return makeError(slots.error().message, slots.error().code);
		shadowStreamSlots_ = *slots;
		auto vertexModule = eos::material::createShaderModule(device_, "shadow vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "shadow fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		shadowVertexModules_.push_back(std::move(*vertexModule));
		shadowFragmentModules_.push_back(std::move(*fragmentModule));
	}
	auto prepassMaterialLayout = eos::material::createBindGroupLayout(device_, *prepass_, 2);
	if (!prepassMaterialLayout)
		return makeError(prepassMaterialLayout.error().message, prepassMaterialLayout.error().code);
	prepassMaterialLayout_ = *prepassMaterialLayout;

	materials_.initialize(
		device_, queue_, &upload_, &textureRegistry_, &definitions_, prepassMaterialLayout_, prepass_, shadow_);

	{
		wgpu::BindGroupLayout layouts[4] = {viewLayout_, passLayout_, prepassMaterialLayout_, objectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "prepass pipeline layout";
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		prepassPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayout layouts[4] = {viewLayout_, passLayout_, prepassMaterialLayout_, objectLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "shadow pipeline layout";
		descriptor.bindGroupLayoutCount = 4;
		descriptor.bindGroupLayouts = layouts;
		shadowPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
	if (!prepassPipelineLayout_ || !shadowPipelineLayout_)
		return makeError("failed to create pipeline layouts", "eos.render");

	auto viewBuffer =
		createBuffer(device_, sizeof(ViewParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "view");
	if (!viewBuffer)
		return makeError(viewBuffer.error().message, viewBuffer.error().code);
	viewBuffer_ = *viewBuffer;

	passParamsStride_ =
		capabilities_.minUniformBufferOffsetAlignment != 0 ? capabilities_.minUniformBufferOffsetAlignment : 256u;
	{
		auto passParams = createBuffer(
			device_,
			static_cast<uint64_t>(passParamsStride_) * kPassParamsSlotCount,
			wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
			"pass params");
		if (!passParams)
			return makeError(passParams.error().message, passParams.error().code);
		passParamsBuffer_ = *passParams;
		for (uint32_t slot = 0; slot < kPassParamsSlotCount; ++slot)
			passParamsOffsets_[slot] = slot * passParamsStride_;

		wgpu::BindGroupEntry entry{};
		entry.binding = 0;
		entry.buffer = passParamsBuffer_;
		entry.offset = 0;
		entry.size = sizeof(PassParams);
		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "pass params bind group";
		descriptor.layout = passLayout_;
		descriptor.entryCount = 1;
		descriptor.entries = &entry;
		passParamsBindGroup_ = device_.CreateBindGroup(&descriptor);
		if (!passParamsBindGroup_)
			return makeError("failed to create pass params bind group", "eos.render");
	}

	if (auto result = ensureObjectBuffer(1); !result)
		return result;
	if (auto result = ensureSkinBuffer(1); !result)
		return result;
	if (auto result = meshes_.ensureMorphBuffer(1); !result)
		return result;
	if (auto result = ensureMorphWeightBuffer(1); !result)
		return result;
	if (auto result = ensureCharacterBuffer(1); !result)
		return result;
	if (auto result = ensureInstanceIndexBuffer(1); !result)
		return result;
	rebuildObjectBindGroup();
	if (!objectBindGroup_)
		return makeError("failed to create object bind group", "eos.render");

	if (auto result = shadowSystem_.initialize(device_, viewLayout_, viewBuffer_); !result)
		return result;
	if (auto result = post_.initialize(device_, config, passParamsStride_); !result)
		return result;

	{
		wgpu::BindGroupEntry entries[3]{};
		entries[0].binding = 0;
		entries[0].buffer = viewBuffer_;
		entries[0].size = sizeof(ViewParams);
		entries[1].binding = 1;
		entries[1].textureView = shadowSystem_.arrayView();
		entries[2].binding = 2;
		entries[2].sampler = shadowSystem_.sampler();
		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "view bind group";
		descriptor.layout = viewLayout_;
		descriptor.entryCount = 3;
		descriptor.entries = entries;
		viewBindGroup_ = device_.CreateBindGroup(&descriptor);
	}
	if (!viewBindGroup_ || !objectBindGroup_)
		return makeError("failed to create renderer state", "eos.render");

	EOS_LOG_INFO(kLogger, "initialized renderer with {} material definition(s)", definitions_.size());
	return {};
}

Result<void> Renderer::createEngineLayouts() {
	{
		wgpu::BindGroupLayoutEntry entries[3]{};
		entries[0].binding = 0;
		entries[0].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
		entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
		entries[0].buffer.minBindingSize = sizeof(ViewParams);
		entries[1].binding = 1;
		entries[1].visibility = wgpu::ShaderStage::Fragment;
		entries[1].texture.sampleType = wgpu::TextureSampleType::Depth;
		entries[1].texture.viewDimension = wgpu::TextureViewDimension::e2DArray;
		entries[2].binding = 2;
		entries[2].visibility = wgpu::ShaderStage::Fragment;
		entries[2].sampler.type = wgpu::SamplerBindingType::Comparison;
		wgpu::BindGroupLayoutDescriptor descriptor{};
		descriptor.label = "engine view layout";
		descriptor.entryCount = 3;
		descriptor.entries = entries;
		viewLayout_ = device_.CreateBindGroupLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayoutEntry entry{};
		entry.binding = 0;
		entry.visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
		entry.buffer.type = wgpu::BufferBindingType::Uniform;
		entry.buffer.hasDynamicOffset = true;
		entry.buffer.minBindingSize = sizeof(PassParams);
		wgpu::BindGroupLayoutDescriptor descriptor{};
		descriptor.label = "engine pass layout";
		descriptor.entryCount = 1;
		descriptor.entries = &entry;
		passLayout_ = device_.CreateBindGroupLayout(&descriptor);
	}
	{
		wgpu::BindGroupLayoutEntry entries[6]{};
		entries[0].binding = 0;
		entries[0].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
		entries[0].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
		entries[0].buffer.minBindingSize = sizeof(ObjectData);
		entries[1].binding = 1;
		entries[1].visibility = wgpu::ShaderStage::Vertex;
		entries[1].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
		entries[1].buffer.minBindingSize = sizeof(eos::math::Mat4f);
		entries[2].binding = 2;
		entries[2].visibility = wgpu::ShaderStage::Vertex;
		entries[2].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
		entries[2].buffer.minBindingSize = sizeof(MorphDeltaVertex);
		entries[3].binding = 3;
		entries[3].visibility = wgpu::ShaderStage::Vertex;
		entries[3].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
		entries[3].buffer.minBindingSize = sizeof(float);
		entries[4].binding = 4;
		entries[4].visibility = wgpu::ShaderStage::Vertex;
		entries[4].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
		entries[4].buffer.minBindingSize = sizeof(uint32_t);
		entries[5].binding = 5;
		entries[5].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
		entries[5].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
		entries[5].buffer.minBindingSize = sizeof(CharacterData);
		wgpu::BindGroupLayoutDescriptor descriptor{};
		descriptor.label = "engine object layout";
		descriptor.entryCount = 6;
		descriptor.entries = entries;
		objectLayout_ = device_.CreateBindGroupLayout(&descriptor);
	}
	if (!viewLayout_ || !passLayout_ || !objectLayout_)
		return makeError("failed to create engine bind-group layouts", "eos.render");
	return {};
}

Result<void> Renderer::loadMaterialPacks(const RendererConfig& config) {
	const std::span<const eos::material::LayoutBinding> group0 = engineGroup0Bindings();
	const std::span<const eos::material::LayoutBinding> group1 = engineGroup1Bindings();
	const std::span<const eos::material::LayoutBinding> group3 = engineGroup3Bindings();

	const auto loadPack = [&](std::string_view sourceName, std::string_view sourceJson) -> Result<void> {
		if (sourceName.empty())
			return makeError("material pack source has no name", "eos.render");
		auto library = eos::material::Library::fromJson(sourceJson);
		if (!library)
			return makeError(library.error().message, library.error().code);
		if (library->name() != sourceName) {
			return makeError(
				"material pack name mismatch: source '" + std::string(sourceName) + "' contains '" +
					std::string(library->name()) + "'",
				"eos.render");
		}

		auto owned = std::make_shared<eos::material::Library>(std::move(*library));
		const size_t libraryIndex = materialLibraries_.size();
		materialLibraries_.push_back(owned);

		for (const eos::material::MaterialDesc& material : owned->materials()) {
			if (definitions_.size() >= 4096)
				return makeError("too many material definitions (limit 4096)", "eos.render");
			for (const MaterialDefinition& existing : definitions_) {
				if (existing.name == material.name)
					return makeError("duplicate material definition '" + material.name + "'", "eos.render");
			}
			if (auto result = eos::material::validateGroupLayout(material, 0, group0); !result)
				return result;
			if (auto result = eos::material::validateGroupLayout(material, 1, group1); !result)
				return result;
			if (auto result = eos::material::validateGroupLayout(material, 3, group3); !result)
				return result;
			if (material.findPass(eos::material::PassKind::Prepass) == nullptr) {
				if (auto result = validatePrepassResources(material, *prepass_); !result)
					return result;
			}
			auto definition = buildDefinition(libraryIndex, material);
			if (!definition)
				return makeError(definition.error().message, definition.error().code);
			EOS_LOG_INFO(
				kLogger,
				"material '{}': {} pass(es), {} declared variant(s)",
				definition->name,
				definition->passes.size(),
				declaredPipelinesFor(*definition));
			definitions_.push_back(std::move(*definition));
		}
		return {};
	};

	const eos::builtin::MaterialAssets& builtins = eos::builtin::materialAssets();
	for (const eos::builtin::MaterialPack& pack : builtins.materialPacks) {
		if (auto result = loadPack(pack.name, pack.json); !result)
			return makeError(result.error().message, result.error().code);
	}
	for (const MaterialPackSource& source : config.materialPacks) {
		if (auto result = loadPack(source.name, source.json); !result)
			return makeError(result.error().message, result.error().code);
	}
	if (definitions_.empty())
		return makeError("no material definitions were loaded", "eos.render");
	return {};
}

std::vector<DefinitionPipelineSummary> Renderer::pipelineSummaries() const {
	std::vector<DefinitionPipelineSummary> summaries;
	summaries.reserve(definitions_.size());
	for (uint32_t index = 0; index < definitions_.size(); ++index) {
		const MaterialDefinition& definition = definitions_[index];
		const PipelineRegistry::CountSummary counts = pipelineRegistry_.countForDefinition(index);
		summaries.push_back(
			{definition.name, declaredPipelinesFor(definition), counts.variants, counts.statePermutations});
	}
	return summaries;
}

const eos::material::RenderState&
Renderer::stateFor(const MaterialInstance& material, eos::material::PassKind kind) const noexcept {
	switch (kind) {
	case eos::material::PassKind::Outline:
		return material.outlineState;
	case eos::material::PassKind::Overlay:
		return material.overlayState;
	case eos::material::PassKind::Eyebrow:
		return material.eyebrowState;
	case eos::material::PassKind::Prepass:
		return material.prepassState;
	case eos::material::PassKind::Shadow:
		return material.shadowState;
	default:
		return material.renderState;
	}
}

Result<void> Renderer::ensureObjectBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= objectCapacity_ && objectBindGroup_)
		return {};

	const uint32_t capacity = std::max(required, objectCapacity_ * 2);
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "objects";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(ObjectData);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	objectBuffer_ = device_.CreateBuffer(&descriptor);
	if (!objectBuffer_)
		return makeError("failed to grow the object buffer", "eos.render");
	objectCapacity_ = capacity;
	rebuildObjectBindGroup();
	return {};
}

Result<void> Renderer::ensureSkinBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= skinCapacity_ && skinBuffer_ && objectBindGroup_)
		return {};

	const uint32_t capacity = std::max(required, skinCapacity_ * 2);
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "skin palette";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(eos::math::Mat4f);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	skinBuffer_ = device_.CreateBuffer(&descriptor);
	if (!skinBuffer_)
		return makeError("failed to grow the skin palette buffer", "eos.render");
	skinCapacity_ = capacity;
	rebuildObjectBindGroup();
	return {};
}

Result<void> Renderer::ensureInstanceIndexBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= instanceIndexCapacity_ && instanceIndexBuffer_ && objectBindGroup_)
		return {};

	const uint32_t capacity = std::max(required, instanceIndexCapacity_ * 2);
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "instance object indices";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(uint32_t);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	instanceIndexBuffer_ = device_.CreateBuffer(&descriptor);
	if (!instanceIndexBuffer_)
		return makeError("failed to grow the instance index buffer", "eos.render");
	instanceIndexCapacity_ = capacity;
	rebuildObjectBindGroup();
	return {};
}

Result<void> Renderer::ensureMorphWeightBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= morphWeightCapacity_ && morphWeightBuffer_)
		return {};
	const uint32_t capacity = std::max(required, morphWeightCapacity_ * 2);
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "morph weights";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(float);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	morphWeightBuffer_ = device_.CreateBuffer(&descriptor);
	if (!morphWeightBuffer_)
		return makeError("failed to grow the morph weight buffer", "eos.render");
	morphWeightCapacity_ = capacity;
	rebuildObjectBindGroup();
	return {};
}

Result<void> Renderer::ensureCharacterBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= characterCapacity_ && characterBuffer_)
		return {};
	const uint32_t capacity = std::max(required, characterCapacity_ * 2);
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "characters";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(CharacterData);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	characterBuffer_ = device_.CreateBuffer(&descriptor);
	if (!characterBuffer_)
		return makeError("failed to grow the character buffer", "eos.render");
	characterCapacity_ = capacity;
	rebuildObjectBindGroup();
	return {};
}

void Renderer::rebuildObjectBindGroup() {
	if (!objectLayout_ || !objectBuffer_ || !skinBuffer_ || !meshes_.morphBuffer() || !morphWeightBuffer_ ||
		!characterBuffer_ || !instanceIndexBuffer_) {
		return;
	}
	wgpu::BindGroupEntry entries[6]{};
	entries[0].binding = 0;
	entries[0].buffer = objectBuffer_;
	entries[0].size = wgpu::kWholeSize;
	entries[1].binding = 1;
	entries[1].buffer = skinBuffer_;
	entries[1].size = wgpu::kWholeSize;
	entries[2].binding = 2;
	entries[2].buffer = meshes_.morphBuffer();
	entries[2].size = wgpu::kWholeSize;
	entries[3].binding = 3;
	entries[3].buffer = morphWeightBuffer_;
	entries[3].size = wgpu::kWholeSize;
	entries[4].binding = 4;
	entries[4].buffer = instanceIndexBuffer_;
	entries[4].size = wgpu::kWholeSize;
	entries[5].binding = 5;
	entries[5].buffer = characterBuffer_;
	entries[5].size = wgpu::kWholeSize;
	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "object bind group";
	descriptor.layout = objectLayout_;
	descriptor.entryCount = 6;
	descriptor.entries = entries;
	objectBindGroup_ = device_.CreateBindGroup(&descriptor);
}

void SkinnedBoundsCache::advanceFrame() noexcept {
	++frame_;
	if (frame_ == 0)
		frame_ = 1;
	entries_.clear();
}

eos::math::AABB SkinnedBoundsCache::query(
	uint32_t skin,
	uint32_t mesh,
	const eos::math::AABB& meshBounds,
	std::span<const eos::math::Mat4f> palette) noexcept {
	const uint64_t key = (static_cast<uint64_t>(skin) << 32) | mesh;
	for (const auto& entry : entries_) {
		if (entry.first == key)
			return entry.second;
	}
	eos::math::AABB bounds = eos::math::AABB::empty();
	for (const eos::math::Mat4f& joint : palette)
		bounds = bounds.merged(eos::math::transformed(meshBounds, joint));
	entries_.emplace_back(key, bounds);
	return bounds;
}

void SkinnedBoundsCache::clear() noexcept {
	frame_ = 0;
	entries_.clear();
}

bool Renderer::meshAlive(uint32_t index) const noexcept { return meshes_.occupied(index); }

bool Renderer::materialAlive(uint32_t index) const noexcept { return materials_.occupied(index); }

Mesh* Renderer::findMesh(MeshHandle handle) noexcept { return meshes_.get(handle); }

const Mesh* Renderer::findMesh(MeshHandle handle) const noexcept { return meshes_.get(handle); }

MaterialInstance* Renderer::findMaterial(MaterialHandle handle) noexcept { return materials_.get(handle); }

const MaterialInstance* Renderer::findMaterial(MaterialHandle handle) const noexcept { return materials_.get(handle); }

Result<TextureHandle> Renderer::addTexture(const MaterialTexture& texture) { return textureRegistry_.add(texture); }

Result<void> Renderer::retainTexture(TextureHandle handle) { return textureRegistry_.retain(handle); }

Result<void> Renderer::releaseTexture(TextureHandle handle) { return textureRegistry_.release(handle); }

uint32_t Renderer::textureRefCount(TextureHandle handle) const noexcept { return textureRegistry_.refCount(handle); }

Result<MeshHandle> Renderer::addMesh(std::span<const Vertex> vertices, std::span<const uint32_t> indices) {
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	positions.reserve(vertices.size());
	normals.reserve(vertices.size());
	tangents.reserve(vertices.size());
	uvs.reserve(vertices.size());
	for (const Vertex& vertex : vertices) {
		positions.push_back(vertex.position);
		normals.push_back(vertex.normal);
		tangents.push_back(vertex.tangent);
		uvs.push_back(vertex.uv);
	}
	MeshDesc desc;
	desc.positions = positions;
	desc.normals = normals;
	desc.tangents = tangents;
	desc.uvs = uvs;
	desc.indices = indices;
	return addMesh(desc);
}

Result<MeshHandle> Renderer::addMesh(const MeshDesc& desc) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	auto added = meshes_.add(desc, upload_);
	if (!added)
		return makeError(added.error().message, added.error().code);
	sceneSnapshotValid_ = false;
	if (auto result = ensureDefaultVertexBuffer(static_cast<uint32_t>(desc.positions.size())); !result) {
		(void)meshes_.destroy(*added);
		return makeError(result.error().message, result.error().code);
	}
	return *added;
}

Result<void> Renderer::destroyMesh(MeshHandle handle) {
	if (!meshes_.destroy(handle))
		return makeError("invalid mesh handle", "eos.render");
	sceneSnapshotValid_ = false;
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	preparedRequirements_.clear();
	return {};
}

Result<void> Renderer::ensureDefaultVertexBuffer(uint32_t vertexCount) {
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		const uint32_t stride = detail::vertexStreamStride(stream);
		const uint64_t required = std::max<uint64_t>(stride, static_cast<uint64_t>(vertexCount) * stride);
		if (defaultVertexBuffers_[stream] && required <= defaultVertexBufferSizes_[stream])
			continue;
		const uint64_t capacity = std::max(required, defaultVertexBufferSizes_[stream] * 2);
		auto buffer = createBuffer(
			device_, capacity, wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst, "default vertex stream");
		if (!buffer)
			return makeError(buffer.error().message, buffer.error().code);
		std::vector<std::byte> data(static_cast<size_t>(capacity), std::byte{0});
		if (stream == 3) {
			// Missing vertex colour defaults to white; the outline normal stays
			// zero so the shader falls back to the shading normal.
			for (uint32_t index = 0; index < vertexCount; ++index) {
				const size_t base = static_cast<size_t>(index) * stride;
				const float white = 1.0f;
				std::memcpy(data.data() + base + 12, &white, sizeof(float));
				std::memcpy(data.data() + base + 16, &white, sizeof(float));
				std::memcpy(data.data() + base + 20, &white, sizeof(float));
				std::memcpy(data.data() + base + 24, &white, sizeof(float));
			}
		}
		queue_.WriteBuffer(*buffer, 0, data.data(), data.size());
		defaultVertexBuffers_[stream] = *buffer;
		defaultVertexBufferSizes_[stream] = capacity;
	}
	return {};
}

const std::array<int8_t, kVertexStreamCount>* Renderer::streamSlotsFor(
	const MaterialInstance& material,
	eos::material::PassKind kind,
	uint32_t featureMask) const noexcept {
	if (material.definition >= definitions_.size())
		return nullptr;
	const MaterialDefinition& definition = definitions_[material.definition];
	const uint32_t index = materialPassIndex(definition, kind);
	if (index != UINT32_MAX) {
		const CompiledVariant* variant = definition.passes[index].find(featureMask);
		return variant != nullptr ? &variant->streamSlots : nullptr;
	}
	if (kind == eos::material::PassKind::Prepass && featureMask == 0)
		return &prepassStreamSlots_;
	if (kind == eos::material::PassKind::Shadow && featureMask == 0)
		return &shadowStreamSlots_;
	return nullptr;
}

const PipelineRef* Renderer::pipelineFor(
	const MaterialInstance& material,
	eos::material::PassKind kind,
	uint32_t featureMask) const noexcept {
	const auto found = material.passes.find({kind, featureMask});
	return found != material.passes.end() ? &found->second : nullptr;
}

Result<MaterialHandle> Renderer::addMaterial(const MaterialDesc& desc) {
	if (!device_ || definitions_.empty())
		return makeError("renderer is not initialized", "eos.render");
	auto added = materials_.add(desc);
	if (!added)
		return makeError(added.error().message, added.error().code);
	return *added;
}

Result<MaterialHandle> Renderer::cloneMaterial(MaterialHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	auto cloned = materials_.clone(handle);
	if (!cloned)
		return makeError(cloned.error().message, cloned.error().code);
	return *cloned;
}

Result<void> Renderer::destroyMaterial(MaterialHandle handle) {
	if (findMaterial(handle) == nullptr)
		return makeError("invalid material handle", "eos.render");
	if (auto result = materials_.destroy(handle); !result)
		return result;
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	preparedRequirements_.clear();
	return {};
}

Result<MaterialParameterAddress>
Renderer::resolveMaterialParameter(MaterialHandle handle, std::string_view name) const {
	const MaterialInstance* material = findMaterial(handle);
	if (material == nullptr)
		return makeError("invalid material handle", "eos.render");
	if (material->definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	const eos::material::MaterialDesc& description = *definitions_[material->definition].desc;
	const eos::material::ParameterDesc* parameter = nullptr;
	for (const eos::material::ParameterDesc& candidate : description.parameters) {
		if (candidate.name == name) {
			parameter = &candidate;
			break;
		}
	}
	if (parameter == nullptr)
		return makeError(
			"material '" + description.name + "' has no parameter '" + std::string(name) + "'", "eos.render");
	MaterialParameterAddress address;
	address.offset = parameter->offset;
	address.size = parameter->size;
	address.type = parameter->type;
	address.outlineEnable =
		material->hasOutline && !material->outlineEnableParameter.empty() && name == material->outlineEnableParameter;
	return address;
}

Result<void> Renderer::setMaterialParameter(
	MaterialHandle handle,
	const MaterialParameterAddress& address,
	const MaterialParameterValue& value) {
	MaterialInstance* materialPtr = findMaterial(handle);
	if (materialPtr == nullptr)
		return makeError("invalid material handle", "eos.render");
	MaterialInstance& material = *materialPtr;
	if (material.definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	const auto bytes = encodeParameterValue(address.type, address.size, value);
	if (!bytes)
		return makeError("material parameter has a value that does not match its reflected type", "eos.render");
	if (static_cast<size_t>(address.offset) + bytes->size() > material.parameters.size())
		return makeError("material parameter exceeds the parameter block", "eos.render");
	std::memcpy(material.parameters.data() + address.offset, bytes->data(), bytes->size());
	if (address.outlineEnable && bytes->size() >= sizeof(float)) {
		float width = 0.0f;
		std::memcpy(&width, bytes->data(), sizeof(width));
		material.outlineWidth = width;
	}
	material.specializations = materialInstanceSpecializations(
		material.parameters, *definitions_[material.definition].desc, material.receiveShadow);
	reportedInvalidPairs_.clear();
	return materials_.uploadUniform(material);
}

Result<void>
Renderer::setMaterialParameter(MaterialHandle handle, std::string_view name, const MaterialParameterValue& value) {
	auto address = resolveMaterialParameter(handle, name);
	if (!address)
		return makeError(address.error().message, address.error().code);
	return setMaterialParameter(handle, *address, value);
}

Result<MaterialParameterValue> Renderer::getMaterialParameter(MaterialHandle handle, std::string_view name) const {
	const MaterialInstance* material = findMaterial(handle);
	if (material == nullptr)
		return makeError("invalid material handle", "eos.render");
	if (material->definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	const eos::material::MaterialDesc& description = *definitions_[material->definition].desc;
	const eos::material::ParameterDesc* parameter = nullptr;
	for (const eos::material::ParameterDesc& candidate : description.parameters) {
		if (candidate.name == name) {
			parameter = &candidate;
			break;
		}
	}
	if (parameter == nullptr)
		return makeError(
			"material '" + description.name + "' has no parameter '" + std::string(name) + "'", "eos.render");
	if (static_cast<size_t>(parameter->offset) + parameter->size > material->parameters.size())
		return makeError("material parameter '" + std::string(name) + "' exceeds the parameter block", "eos.render");
	const std::byte* bytes = material->parameters.data() + parameter->offset;
	switch (parameter->type) {
	case eos::material::ParameterType::Float: {
		float value = 0.0f;
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{value};
	}
	case eos::material::ParameterType::Int: {
		int32_t value = 0;
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{static_cast<int>(value)};
	}
	case eos::material::ParameterType::Uint: {
		uint32_t value = 0;
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{static_cast<int>(value)};
	}
	case eos::material::ParameterType::Bool: {
		uint32_t value = 0;
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{value != 0};
	}
	case eos::material::ParameterType::Vec2: {
		eos::math::Vec2f value{};
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{value};
	}
	case eos::material::ParameterType::Vec3: {
		eos::math::Vec3f value{};
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{value};
	}
	case eos::material::ParameterType::Vec4: {
		eos::math::Vec4f value{};
		std::memcpy(&value, bytes, sizeof(value));
		return MaterialParameterValue{value};
	}
	case eos::material::ParameterType::Unknown:
		break;
	}
	return makeError("material parameter '" + std::string(name) + "' has an unknown reflected type", "eos.render");
}

Result<void> Renderer::setMaterialBaseColor(MaterialHandle handle, const eos::math::Vec4f& color) {
	if (auto result = setMaterialParameter(handle, "baseColor", color); !result)
		return result;
	MaterialInstance* material = findMaterial(handle);
	if (material == nullptr)
		return makeError("invalid material handle", "eos.render");
	material->baseColor = color;
	return {};
}

Result<void> Renderer::setMaterialAlphaCutoff(MaterialHandle handle, float cutoff) {
	return setMaterialParameter(handle, "alphaCutoff", cutoff);
}

Result<void> Renderer::setOverride(std::string_view name, double value) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");

	bool declared = false;
	std::vector<uint32_t> affected;
	for (uint32_t index = 0; index < definitions_.size(); ++index) {
		MaterialDefinition& definition = definitions_[index];
		const auto found = std::find_if(
			definition.desc->overrides.begin(), definition.desc->overrides.end(), [&](const auto& override) {
				return override.name == name;
			});
		if (found == definition.desc->overrides.end())
			continue;
		declared = true;
		affected.push_back(index);
		++definition.overrideRevision;
		eraseDefinitionPipelines(index);
	}
	if (!declared)
		return makeError("no loaded material declares override " + std::string(name), "eos.render");

	const auto existing = std::find_if(
		overrideValues_.begin(), overrideValues_.end(), [&](const auto& entry) { return entry.first == name; });
	if (existing != overrideValues_.end())
		existing->second = value;
	else
		overrideValues_.emplace_back(std::string(name), value);

	materials_.forEach([&](MaterialHandle, MaterialInstance& material) {
		if (std::find(affected.begin(), affected.end(), material.definition) != affected.end()) {
			material.passes.clear();
			material.depthPrepassPipelines.clear();
			material.depthEqualForwardPipelines.clear();
		}
	});
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	return requestPreparedPipelines();
}

Result<void> Renderer::validateRenderable(const eos::world::RenderableDesc& desc) const {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	const Mesh* mesh = findMesh(desc.mesh);
	if (mesh == nullptr)
		return makeError(
			"renderable references an unknown or stale mesh #" + std::to_string(desc.mesh.index), "eos.render");
	const MaterialInstance* material = findMaterial(desc.material);
	if (material == nullptr)
		return makeError(
			"renderable references an unknown or stale material #" + std::to_string(desc.material.index), "eos.render");
	if (material->definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	const MaterialDefinition& definition = definitions_[material->definition];
	auto featureMask = resolveDrawFeatureMask(definition, *material, mesh->featureMask, mesh, desc.mesh.index);
	if (!featureMask)
		return makeError(featureMask.error().message, featureMask.error().code);
	for (const eos::material::PassKind kind : requiredPasses(definition, *material)) {
		const uint32_t passMask = resolvePassFeatureMask(
			mesh->featureMask, material->specializations, materialVariantMaskFor(definition, kind));
		if (auto result = validatePassRequirement(definition, kind, passMask, mesh, desc.mesh.index); !result)
			return makeError(result.error().message, result.error().code);
	}
	return {};
}

void Renderer::eraseDefinitionPipelines(uint32_t definition) {
	const std::vector<uint32_t> ids = pipelineRegistry_.takeDefinition(definition);
	for (const uint32_t id : ids)
		pipelines_.erase(id);
}

Result<EdgeGroupHandle> Renderer::createEdgeGroup() {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!post_.edgesConfigured())
		return makeError("renderer has no edge pass configured", "eos.render");
	return edgeGroups_.create();
}

Result<void> Renderer::configureEdgeGroup(EdgeGroupHandle handle, const EdgeGroupDesc& desc) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	EdgeGroupDesc* group = edgeGroups_.get(handle);
	if (group == nullptr)
		return makeError("invalid edge group handle", "eos.render");
	*group = desc;
	return {};
}

Result<void> Renderer::destroyEdgeGroup(EdgeGroupHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!edgeGroups_.destroy(handle))
		return makeError("invalid edge group handle", "eos.render");
	return {};
}

Result<SkinHandle> Renderer::createSkin() {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	return deform_.create();
}

Result<void> Renderer::setSkinPalette(SkinHandle handle, std::span<const eos::math::Mat4f> palette) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (palette.size() > 65535)
		return makeError("skin palette has too many joints (limit 65535)", "eos.render");
	return deform_.setPalette(handle, palette);
}

Result<void> Renderer::destroySkin(SkinHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!deform_.destroy(handle))
		return makeError("invalid skin handle", "eos.render");
	return {};
}

Result<CharacterHandle> Renderer::createCharacter() {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	return characters_.create();
}

Result<void> Renderer::configureCharacter(CharacterHandle handle, const CharacterDesc& desc) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	CharacterResource* character = characters_.get(handle);
	if (character == nullptr)
		return makeError("invalid character handle", "eos.render");
	character->desc = desc;
	return {};
}

Result<void> Renderer::destroyCharacter(CharacterHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!characters_.destroy(handle))
		return makeError("invalid character handle", "eos.render");
	return {};
}

Result<bool> Renderer::resolveDrawItem(
	const RenderItem& source,
	DrawListEntry& entry,
	bool failFast,
	ResolvedMaterialMap& resolved,
	MaterialPassCache& materialPasses,
	ResolveMemo& memo) {
	const uint32_t stencil = resolvedStencilReference(source);
	const float outlineScale = characterOutlineScale(source);
	uint32_t outlineScaleBits = 0;
	std::memcpy(&outlineScaleBits, &outlineScale, sizeof(outlineScaleBits));
	const ResolveMemoKey memoKey{
		source.mesh.index,
		source.material.index,
		source.queue,
		source.priority,
		stencil,
		outlineScaleBits,
	};
	const auto cached = memo.find(memoKey);
	if (cached != memo.end()) {
		const ResolveMemoValue& value = cached->second;
		entry.mesh = value.mesh;
		entry.passes = value.passes;
		entry.transparent = value.transparent;
		entry.depthWrite = value.depthWrite;
		entry.cullPadding = value.cullPadding;
		entry.cullNdcPadding = value.cullNdcPadding;
		RenderItem& item = entry.item;
		item.featureMask = value.featureMask;
		item.requiredFeatureMask = value.requiredFeatureMask;
		item.specializationMask = value.specializationMask;
		item.forwardPipeline = value.forwardPipeline;
		item.drawable = true;
		entry.stencilReference = stencil;
		return true;
	}

	RenderItem& item = entry.item;
	Mesh* mesh = findMesh(item.mesh);
	MaterialInstance* material = findMaterial(item.material);
	if (mesh == nullptr || material == nullptr) {
		if (reportedStaleRenderables_.insert(item.objectId).second) {
			EOS_LOG_ERROR(
				"eos.render",
				"render item {} references a stale {} handle; skipping",
				item.objectId,
				mesh == nullptr ? "mesh" : "material");
		}
		return false;
	}
	const uint32_t meshIndex = item.mesh.index;
	const uint32_t materialIndex = item.material.index;
	const MaterialDefinition& definition = definitions_[material->definition];
	auto featureMask = resolveDrawFeatureMask(definition, *material, mesh->featureMask, mesh, meshIndex);
	if (!featureMask) {
		if (failFast)
			return makeError(featureMask.error().message, featureMask.error().code);
		const uint64_t pair = (static_cast<uint64_t>(materialIndex) << 32) | meshIndex;
		if (reportedInvalidPairs_.insert(pair).second)
			EOS_LOG_ERROR("eos.render", "{}", featureMask.error().message);
		return false;
	}
	item.featureMask = *featureMask;
	item.requiredFeatureMask = mesh->featureMask;
	item.specializationMask = material->specializations;
	item.drawable = true;
	entry.mesh = mesh;
	entry.transparent = transparent(*material);
	entry.depthWrite = material->renderState.depthWrite;
	entry.stencilReference = stencil;

	auto foundPasses = materialPasses.find(materialIndex);
	if (foundPasses == materialPasses.end()) {
		foundPasses = materialPasses.emplace(materialIndex, requiredPasses(definition, *material)).first;
	}
	auto& materialRefs = resolved[materialIndex];

	const auto fillState = [&](eos::material::PassKind kind, bool transparentPass, uint32_t passMask, PipelineRef ref) {
		DrawPassState& state = entry.pass(kind);
		state.eligible = true;
		state.featureMask = passMask;
		state.pipeline = ref;
		const eos::material::RenderState& forward = stateFor(*material, eos::material::PassKind::Forward);
		const eos::material::RenderState& passState =
			(transparentPass && kind == eos::material::PassKind::Outline && entry.transparent)
				? forward
				: stateFor(*material, kind);
		if (item.queue != UINT32_MAX) {
			state.queue = offsetOrderValue(item.queue, passState.queue, forward.queue);
		} else {
			uint32_t base = passState.queue;
			if (transparentPass && entry.transparent && material->overrideBlend &&
				material->blend != eos::material::BlendMode::Opaque && base == 2000) {
				base = 3000u;
			}
			state.queue = applyQueueOffset(base, material->queueOffset);
		}
		if (item.priority != UINT32_MAX)
			state.priority = offsetOrderValue(item.priority, passState.priority, forward.priority);
		else
			state.priority = passState.priority;
	};

	const auto request = [&](eos::material::PassKind kind) -> Result<PipelineRef> {
		const uint32_t passMask = resolvePassFeatureMask(
			item.requiredFeatureMask, item.specializationMask, materialVariantMaskFor(definition, kind));
		const PassVariantKey key{kind, passMask};
		const auto found = materialRefs.find(key);
		if (found != materialRefs.end())
			return found->second;
		auto requested = requestPassPipeline(*material, kind, passMask, mesh, meshIndex);
		if (!requested)
			return makeError(requested.error().message, requested.error().code);
		const PipelineRef ref = *requested;
		materialRefs.emplace(key, ref);
		preparedRequirements_.push_back({materialIndex, key});
		return ref;
	};

	for (const eos::material::PassKind kind : foundPasses->second) {
		auto ref = request(kind);
		if (!ref) {
			if (failFast)
				return makeError(ref.error().message, ref.error().code);
			const uint64_t pair = (static_cast<uint64_t>(materialIndex) << 32) | meshIndex;
			if (reportedInvalidPairs_.insert(pair).second)
				EOS_LOG_ERROR("eos.render", "{}", ref.error().message);
			return false;
		}
		if (kind == eos::material::PassKind::Forward)
			item.forwardPipeline = ref->pipelineId;
		const uint32_t passMask = resolvePassFeatureMask(
			item.requiredFeatureMask, item.specializationMask, materialVariantMaskFor(definition, kind));
		const bool transparentPass =
			kind == eos::material::PassKind::Forward || kind == eos::material::PassKind::Outline;
		fillState(kind, transparentPass, passMask, *ref);
		if (kind == eos::material::PassKind::Forward && depthPrepassRequested_ && definition.depthPrepassCapable &&
			depthPrepassEligible(*material)) {
			auto depthRef =
				requestPassPipeline(*material, kind, passMask, mesh, meshIndex, ForwardDepthMode::DepthPrepass);
			auto equalRef =
				requestPassPipeline(*material, kind, passMask, mesh, meshIndex, ForwardDepthMode::ForwardEqual);
			if (depthRef && equalRef) {
				DrawPassState& forward = entry.pass(eos::material::PassKind::Forward);
				forward.depthPrepassPipeline = *depthRef;
				forward.depthEqualForwardPipeline = *equalRef;
			} else {
				const Error& error = !depthRef ? depthRef.error() : equalRef.error();
				const uint64_t pair = (static_cast<uint64_t>(materialIndex) << 32) | meshIndex;
				if (reportedDepthPrepassErrors_.insert(pair).second)
					EOS_LOG_WARN(kLogger, "depth prepass disabled for item: {}", error.message);
			}
		}
	}
	if (entry.pass(eos::material::PassKind::Outline).eligible) {
		const float width = std::max(0.0f, material->outlineWidth) * outlineScale;
		const bool screenSpace =
			materialFloatParameter(material->parameters, *definition.desc, "outlineWidthMode", 0.0f) > 0.5f;
		if (screenSpace)
			entry.cullNdcPadding = width;
		else
			entry.cullPadding = width;
	}
	ResolveMemoValue& value = memo[memoKey];
	value.passes = entry.passes;
	value.mesh = mesh;
	value.transparent = entry.transparent;
	value.depthWrite = entry.depthWrite;
	value.cullPadding = entry.cullPadding;
	value.cullNdcPadding = entry.cullNdcPadding;
	value.featureMask = item.featureMask;
	value.requiredFeatureMask = item.requiredFeatureMask;
	value.specializationMask = item.specializationMask;
	value.forwardPipeline = item.forwardPipeline;
	return true;
}

Result<void> Renderer::requestPreparedPipelines() {
	for (const PreparedRequirement& requirement : preparedRequirements_) {
		if (!materialAlive(requirement.material))
			continue;
		auto ref =
			requestPassPipeline(materials_[requirement.material], requirement.key.kind, requirement.key.featureMask);
		if (!ref)
			return makeError(ref.error().message, ref.error().code);
	}
	return reportPipelineBudgets();
}

Result<void> Renderer::reportPipelineBudgets() {
	for (uint32_t index = 0; index < definitions_.size(); ++index) {
		const MaterialDefinition& definition = definitions_[index];
		const PipelineRegistry::CountSummary counts = pipelineRegistry_.countForDefinition(index);
		const uint32_t declared = declaredPipelinesFor(definition);
		if (counts.variants > declared) {
			return makeError(
				"material '" + definition.name + "' exceeded its declared variant budget: cached=" +
					std::to_string(counts.variants) + " declared=" + std::to_string(declared),
				"eos.render");
		}
		if (counts.statePermutations > kPipelineStatePermutationSoftBudget &&
			reportedStateBudget_.insert(index).second) {
			EOS_LOG_WARN(
				kLogger,
				"pipeline state permutations for '{}' exceed soft budget: {} > {}",
				definition.name,
				counts.statePermutations,
				kPipelineStatePermutationSoftBudget);
		}
	}
	return {};
}

void Renderer::eraseOwnerPipelines(PipelineOwner owner) {
	const std::vector<uint32_t> ids = pipelineRegistry_.takeOwner(owner);
	for (const uint32_t id : ids)
		pipelines_.erase(id);
}

Result<void> Renderer::prepareScene(world::Scene& scene, wgpu::TextureFormat format, bool failFast) {
	preparedFormat_ = format;
	if (applicationFrameCaching_ && sceneSnapshotValid_ && sceneSnapshotFrame_ == applicationFrame_ &&
		sceneSnapshotScene_ == &scene && sceneSnapshotFormat_ == format) {
		stats_.preparedItems = static_cast<uint32_t>(drawList_.entries().size());
		stats_.preparedRequirements = static_cast<uint32_t>(preparedRequirements_.size());
		return {};
	}
	(void)sceneExtractor_.extract(scene);
	for (const world::SkeletonUpdate& update : sceneExtractor_.skeletonUpdates()) {
		if (auto result = setSkinPalette(update.skin, update.palette); !result)
			return makeError(result.error().message, result.error().code);
	}
	preparedRequirements_.clear();
	if (auto result = post_.requestPipelines(format, pipelineRegistry_, pipelines_); !result)
		return result;
	skinBoundsCache_.clear();
	resolvedMaterialCache_.clear();
	materialPassCache_.clear();
	resolveMemo_.clear();
	resolveMemo_.reserve(std::min<size_t>(sceneExtractor_.items().size(), 1024));
	DrawListResolver resolver;
	resolver.resolveItem = [&](const RenderItem& source, DrawListEntry& entry) -> Result<bool> {
		return resolveDrawItem(source, entry, failFast, resolvedMaterialCache_, materialPassCache_, resolveMemo_);
	};
	resolver.worldBounds = [this](const RenderItem& item, const Mesh* mesh) { return worldBoundsFor(item, mesh); };
	resolver.stencilReference = [this](const RenderItem& item) { return resolvedStencilReference(item); };
	resolver.isStatic = [](const RenderItem&, const Mesh* mesh) {
		if (mesh == nullptr)
			return false;
		return (mesh->featureMask & (eos::material::featureBit(eos::material::Feature::Skinning) |
									 eos::material::featureBit(eos::material::Feature::Morph))) == 0;
	};
	resolver.pipelineRevision = pipelineRegistry_.revision();
	if (auto result =
			drawList_.resolve(sceneExtractor_.items(), sceneExtractor_.camera(), scene.id(), resolver, failFast);
		!result) {
		return result;
	}
	if (auto result = reportPipelineBudgets(); !result)
		return result;
	stats_.preparedItems = static_cast<uint32_t>(drawList_.entries().size());
	stats_.preparedRequirements = static_cast<uint32_t>(preparedRequirements_.size());
	sceneSnapshotFrame_ = applicationFrame_;
	sceneSnapshotScene_ = &scene;
	sceneSnapshotFormat_ = format;
	sceneSnapshotValid_ = true;
	return {};
}

Result<void> Renderer::prepare(world::Scene& scene, wgpu::TextureFormat targetFormat) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	return prepareScene(scene, targetFormat);
}

bool Renderer::ready(wgpu::TextureFormat targetFormat) const {
	if (!initialized() || preparedFormat_ != targetFormat)
		return false;
	if (!post_.ready(targetFormat, pipelines_, edgeGroups_.anyEnabled()))
		return false;
	for (const PreparedRequirement& requirement : preparedRequirements_) {
		if (!materialAlive(requirement.material))
			continue;
		const auto found = materials_[requirement.material].passes.find(requirement.key);
		if (found == materials_[requirement.material].passes.end() || !pipelines_.get(found->second.pipelineId))
			return false;
	}
	return true;
}

bool Renderer::ready(const View& view, wgpu::TextureFormat targetFormat) const {
	if (!ready(targetFormat))
		return false;
	if (!post_.ready(view, targetFormat, pipelines_, edgeGroups_.anyEnabled()))
		return false;
	if (view.depthPrepass) {
		for (const ForwardDraw& draw : drawList_.forwardDraws()) {
			if (draw.kind != eos::material::PassKind::Forward || !draw.batch.depthPrepassPipeline)
				continue;
			const PipelineRef& depth = draw.batch.depthPrepassPipeline;
			const PipelineRef& equal = draw.batch.depthEqualForwardPipeline;
			if (pipelineRegistry_.generation(depth.pipelineId) != depth.generation ||
				pipelineRegistry_.generation(equal.pipelineId) != equal.generation ||
				!pipelines_.get(depth.pipelineId) || !pipelines_.get(equal.pipelineId)) {
				return false;
			}
		}
	}
	return true;
}

float Renderer::characterOutlineScale(const RenderItem& item) const noexcept {
	if (const CharacterResource* character = characters_.get(item.character); character != nullptr)
		return std::max(0.0f, character->desc.outlineWidthScale);
	return 1.0f;
}

uint32_t Renderer::resolvedStencilReference(const RenderItem& item) const noexcept {
	if (item.stencilReference != UINT32_MAX)
		return item.stencilReference;
	if (const CharacterResource* character = characters_.get(item.character);
		character != nullptr && character->desc.stencilReference != UINT32_MAX) {
		return character->desc.stencilReference;
	}
	return UINT32_MAX;
}

Result<MaterialDefinition>
Renderer::rebuildDefinition(const MaterialDefinition& definition, const eos::material::MaterialDesc& description) {
	if (definition.desc == nullptr)
		return makeError("cannot reload a definition without a current description", "eos.render");
	if (!group2Compatible(*definition.desc, description)) {
		return makeError(
			"hot reload cannot change group-2 bindings or parameters for '" + definition.name +
				"'; restart the renderer",
			"eos.render");
	}
	if (description.findPass(eos::material::PassKind::Prepass) == nullptr) {
		if (auto result = validatePrepassResources(description, *prepass_); !result)
			return makeError(result.error().message, result.error().code);
	}
	return buildDefinition(definition.libraryIndex, description);
}

void Renderer::debugAdjustInstanceResources(
	int32_t materials,
	int32_t skins,
	int32_t characters,
	int32_t edgeGroups) noexcept {
	debugInstanceMaterials_ += materials;
	debugInstanceSkins_ += skins;
	debugInstanceCharacters_ += characters;
	debugInstanceEdgeGroups_ += edgeGroups;
}

void Renderer::shutdown() {
#ifndef NDEBUG
	assert(debugInstanceMaterials_ == 0);
	assert(debugInstanceSkins_ == 0);
	assert(debugInstanceCharacters_ == 0);
	assert(debugInstanceEdgeGroups_ == 0);
#endif
	pipelines_.clear();
	frameGraph_ = eos::render::FrameGraph{};
	viewBindGroup_ = {};
	objectBindGroup_ = {};
	post_.release();
	shadowSystem_.release();
	drawList_.clear();
	viewBuffer_ = {};
	objectBuffer_ = {};
	prepassVertexModules_.clear();
	prepassFragmentModules_.clear();
	shadowVertexModules_.clear();
	shadowFragmentModules_.clear();
	viewLayout_ = {};
	passLayout_ = {};
	objectLayout_ = {};
	prepassMaterialLayout_ = {};
	shadowPipelineLayout_ = {};
	passParamsBuffer_ = {};
	passParamsBindGroup_ = {};
	passParamsStride_ = 0;
	passParamsOffsets_ = {};
	pipelineRegistry_ = PipelineRegistry{};
	prepassPipelineLayout_ = {};
	materialLibraries_.clear();
	definitions_.clear();
	prepassLibrary_ = {};
	shadowLibrary_ = {};
	prepass_ = nullptr;
	shadow_ = nullptr;
	prepassPass_ = nullptr;
	shadowPass_ = nullptr;
	edgeGroups_.clear();
	deform_.clear();
	skinBuffer_ = {};
	skinCapacity_ = 0;
	instanceIndices_.clear();
	instanceIndexBuffer_ = {};
	instanceIndexCapacity_ = 0;
	morphWeightBuffer_ = {};
	morphWeightCapacity_ = 0;
	characterData_.clear();
	characterBuffer_ = {};
	characterCapacity_ = 0;
	characters_.clear();
	objectSlots_.clear();
	objectSlotKeys_.clear();
	objectSlotLastFrame_.clear();
	freeObjectSlots_.clear();
	objectFrame_ = 0;
	skinBoundsCache_.clear();
	requestedOutputFormats_.clear();
	meshes_.clear();
	materials_.clear();
	textureRegistry_.clear();
	objectData_.clear();
	objectCapacity_ = 0;
	overrideValues_.clear();
	reportedInvalidPairs_.clear();
	reportedDepthPrepassErrors_.clear();
	reportedStaleRenderables_.clear();
	reportedStateBudget_.clear();
	depthPrepassRequested_ = false;
	debugInstanceMaterials_ = 0;
	debugInstanceSkins_ = 0;
	debugInstanceCharacters_ = 0;
	debugInstanceEdgeGroups_ = 0;
	stats_.reset();
	timestamps_.release();
	sceneExtractor_ = SceneExtractor{};
	sceneSnapshotValid_ = false;
	sceneSnapshotScene_ = nullptr;
	applicationFrameCaching_ = false;
	upload_ = {};
	queue_ = nullptr;
	device_ = nullptr;
}

} // namespace eos::render
