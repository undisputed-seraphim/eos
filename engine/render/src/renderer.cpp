#include "eos/render/renderer.h"

#include "eos/render/render_passes.h"

#include "eos/builtin_materials/materials.h"
#include "eos/world/scene.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

#include "eos/core/log.h"
#include "eos/render/engine_layouts.h"
#include "eos/render/frame_data.h"

namespace eos::render {
namespace {

constexpr const char* kLogger = "eos.render";
// Intensity is calibrated at the five-level 256px bloom look; effective
// intensity scales inversely with the resolution-derived level count.
constexpr float kBloomIntensityReferenceLevels = 5.0f;

struct OutputParams {
	float exposure = 0.0f;
	uint32_t tonemap = 1;
	float pad0 = 0.0f;
	float pad1 = 0.0f;
};

static_assert(kEngineGroup0Bindings[0].minBindingSize == sizeof(ViewParams));
static_assert(kEngineGroup1Bindings[0].minBindingSize == sizeof(PassParams));
static_assert(kEngineGroup3Bindings[0].minBindingSize == sizeof(ObjectData));
static_assert(sizeof(OutputParams) == 16);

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

struct VertexLayoutStorage {
	std::array<std::array<wgpu::VertexAttribute, kMaxVertexStreamAttributes>, kVertexStreamCount> attributes{};
	std::array<uint32_t, kVertexStreamCount> counts{};
	std::array<wgpu::VertexBufferLayout, kVertexStreamCount> buffers{};
	uint32_t bufferCount = 0;
	PipelineVertexLayout key;
};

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

[[nodiscard]] bool isDefaultStencil(const eos::material::StencilState& stencil) noexcept {
	const auto defaultFace = [](const eos::material::StencilFaceState& face) {
		return face.compare == wgpu::CompareFunction::Always && face.failOp == wgpu::StencilOperation::Keep &&
			   face.depthFailOp == wgpu::StencilOperation::Keep && face.passOp == wgpu::StencilOperation::Keep;
	};
	return stencil.readMask == 0xFF && stencil.writeMask == 0xFF && stencil.reference == 0 &&
		   defaultFace(stencil.front) && defaultFace(stencil.back);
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

[[nodiscard]] static std::string featureMaskHex(uint32_t mask) {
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

Result<void> validateMeshDeformationAttributes(bool hasJoints, bool hasWeights) {
	if (hasJoints != hasWeights)
		return makeError("mesh must provide joints and weights together", "eos.render");
	return {};
}

bool forwardSortLess(const ForwardSortKey& a, const ForwardSortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.transparent != b.transparent)
		return !a.transparent;
	if (a.transparent) {
		if (a.depth != b.depth)
			return a.depth > b.depth;
		if (a.item != b.item)
			return a.item < b.item;
		return a.passOrder < b.passOrder;
	}
	return false;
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

	const eos::builtin::MaterialAssets& builtins = eos::builtin::materialAssets();
	const std::string_view outputJson = config.outputJson.empty() ? builtins.outputJson : config.outputJson;
	const std::string_view prepassJson = config.prepassJson.empty() ? builtins.prepassJson : config.prepassJson;
	const std::string_view shadowJson = config.shadowJson.empty() ? builtins.shadowJson : config.shadowJson;
	const std::string_view edgeJson = config.edgeJson.empty() ? builtins.edgeJson : config.edgeJson;
	const std::string_view edgeMaskJson = config.edgeMaskJson.empty() ? builtins.edgeMaskJson : config.edgeMaskJson;
	const std::string_view bloomDownJson = config.bloomDownJson.empty() ? builtins.bloomDownJson : config.bloomDownJson;
	const std::string_view bloomUpJson = config.bloomUpJson.empty() ? builtins.bloomUpJson : config.bloomUpJson;

	auto outputLibrary = eos::material::Library::fromJson(outputJson);
	if (!outputLibrary)
		return makeError(outputLibrary.error().message, outputLibrary.error().code);
	outputLibrary_ = std::move(*outputLibrary);
	output_ = outputLibrary_.find(config.outputName);
	if (output_ == nullptr || output_->passes.empty()) {
		return makeError("output pack is missing the requested material or pass", "eos.render");
	}
	outputPass_ = &output_->passes.front();
	if (outputPass_->variants.empty())
		return makeError("output pass has no variant", "eos.render");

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

	if (!edgeJson.empty()) {
		auto edgeLibrary = eos::material::Library::fromJson(edgeJson);
		if (!edgeLibrary)
			return makeError(edgeLibrary.error().message, edgeLibrary.error().code);
		edgeLibrary_ = std::move(*edgeLibrary);
		edge_ = edgeLibrary_.find(config.edgeName);
		if (edge_ == nullptr || edge_->passes.empty())
			return makeError("edge pack is missing the requested material or pass", "eos.render");
		edgePass_ = &edge_->passes.front();
		if (edgePass_->variants.empty())
			return makeError("edge pass has no variant", "eos.render");

		if (edgeMaskJson.empty())
			return makeError("edge pass requires an edge mask pack", "eos.render");
		auto edgeMaskLibrary = eos::material::Library::fromJson(edgeMaskJson);
		if (!edgeMaskLibrary)
			return makeError(edgeMaskLibrary.error().message, edgeMaskLibrary.error().code);
		edgeMaskLibrary_ = std::move(*edgeMaskLibrary);
		edgeMask_ = edgeMaskLibrary_.find(config.edgeMaskName);
		if (edgeMask_ == nullptr || edgeMask_->passes.empty())
			return makeError("edge mask pack is missing the requested material or pass", "eos.render");
		edgeMaskPass_ = &edgeMask_->passes.front();
		if (edgeMaskPass_->variants.empty())
			return makeError("edge mask pass has no variant", "eos.render");
	}

	auto bloomDownLibrary = eos::material::Library::fromJson(bloomDownJson);
	if (!bloomDownLibrary)
		return makeError(bloomDownLibrary.error().message, bloomDownLibrary.error().code);
	bloomDownLibrary_ = std::move(*bloomDownLibrary);
	bloomDown_ = bloomDownLibrary_.find(config.bloomDownName);
	if (bloomDown_ == nullptr || bloomDown_->passes.empty())
		return makeError("bloom down pack is missing the requested material or pass", "eos.render");
	bloomDownPass_ = &bloomDown_->passes.front();
	if (bloomDownPass_->variants.empty())
		return makeError("bloom down pass has no variant", "eos.render");

	auto bloomUpLibrary = eos::material::Library::fromJson(bloomUpJson);
	if (!bloomUpLibrary)
		return makeError(bloomUpLibrary.error().message, bloomUpLibrary.error().code);
	bloomUpLibrary_ = std::move(*bloomUpLibrary);
	bloomUp_ = bloomUpLibrary_.find(config.bloomUpName);
	if (bloomUp_ == nullptr || bloomUp_->passes.empty())
		return makeError("bloom up pack is missing the requested material or pass", "eos.render");
	bloomUpPass_ = &bloomUp_->passes.front();
	if (bloomUpPass_->variants.empty())
		return makeError("bloom up pass has no variant", "eos.render");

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
		const eos::material::VariantDesc& variant = outputPass_->variants.front();
		auto vertexModule = eos::material::createShaderModule(device_, "output vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "output fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		outputVertexModules_.push_back(std::move(*vertexModule));
		outputFragmentModules_.push_back(std::move(*fragmentModule));
	}
	{
		const eos::material::VariantDesc& variant = prepassPass_->variants.front();
		auto slots = vertexStreamSlots(variant);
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
		auto slots = vertexStreamSlots(variant);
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
	if (edge_ != nullptr) {
		const eos::material::VariantDesc& variant = edgePass_->variants.front();
		auto vertexModule = eos::material::createShaderModule(device_, "edge vertex", variant.vertexWgsl);
		if (!vertexModule)
			return makeError(vertexModule.error().message, vertexModule.error().code);
		auto fragmentModule = eos::material::createShaderModule(device_, "edge fragment", variant.fragmentWgsl);
		if (!fragmentModule)
			return makeError(fragmentModule.error().message, fragmentModule.error().code);
		edgeVertexModules_.push_back(std::move(*vertexModule));
		edgeFragmentModules_.push_back(std::move(*fragmentModule));

		const eos::material::VariantDesc& maskVariant = edgeMaskPass_->variants.front();
		auto maskVertexModule = eos::material::createShaderModule(device_, "edge mask vertex", maskVariant.vertexWgsl);
		if (!maskVertexModule)
			return makeError(maskVertexModule.error().message, maskVertexModule.error().code);
		auto maskFragmentModule =
			eos::material::createShaderModule(device_, "edge mask fragment", maskVariant.fragmentWgsl);
		if (!maskFragmentModule)
			return makeError(maskFragmentModule.error().message, maskFragmentModule.error().code);
		edgeMaskVertexModules_.push_back(std::move(*maskVertexModule));
		edgeMaskFragmentModules_.push_back(std::move(*maskFragmentModule));
	}
	{
		const eos::material::VariantDesc& downVariant = bloomDownPass_->variants.front();
		auto downVertex = eos::material::createShaderModule(device_, "bloom down vertex", downVariant.vertexWgsl);
		if (!downVertex)
			return makeError(downVertex.error().message, downVertex.error().code);
		auto downFragment = eos::material::createShaderModule(device_, "bloom down fragment", downVariant.fragmentWgsl);
		if (!downFragment)
			return makeError(downFragment.error().message, downFragment.error().code);
		bloomDownVertexModules_.push_back(std::move(*downVertex));
		bloomDownFragmentModules_.push_back(std::move(*downFragment));

		const eos::material::VariantDesc& upVariant = bloomUpPass_->variants.front();
		auto upVertex = eos::material::createShaderModule(device_, "bloom up vertex", upVariant.vertexWgsl);
		if (!upVertex)
			return makeError(upVertex.error().message, upVertex.error().code);
		auto upFragment = eos::material::createShaderModule(device_, "bloom up fragment", upVariant.fragmentWgsl);
		if (!upFragment)
			return makeError(upFragment.error().message, upFragment.error().code);
		bloomUpVertexModules_.push_back(std::move(*upVertex));
		bloomUpFragmentModules_.push_back(std::move(*upFragment));
	}

	auto outputGroup0 = eos::material::createBindGroupLayout(device_, *output_, 0);
	if (!outputGroup0)
		return makeError(outputGroup0.error().message, outputGroup0.error().code);
	outputGroup0Layout_ = *outputGroup0;
	auto outputGroup1 = eos::material::createBindGroupLayout(device_, *output_, 1);
	if (!outputGroup1)
		return makeError(outputGroup1.error().message, outputGroup1.error().code);
	outputGroup1Layout_ = *outputGroup1;

	auto prepassMaterialLayout = eos::material::createBindGroupLayout(device_, *prepass_, 2);
	if (!prepassMaterialLayout)
		return makeError(prepassMaterialLayout.error().message, prepassMaterialLayout.error().code);
	prepassMaterialLayout_ = *prepassMaterialLayout;

	materials_.initialize(
		device_, queue_, &upload_, &textureRegistry_, &definitions_, prepassMaterialLayout_, prepass_, shadow_);

	if (edge_ != nullptr) {
		auto edgeGroup = eos::material::createBindGroupLayout(device_, *edge_, 0);
		if (!edgeGroup)
			return makeError(edgeGroup.error().message, edgeGroup.error().code);
		edgeGroupLayout_ = *edgeGroup;
		wgpu::BindGroupLayout layouts[1] = {edgeGroupLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "edge pipeline layout";
		descriptor.bindGroupLayoutCount = 1;
		descriptor.bindGroupLayouts = layouts;
		edgePipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
		if (!edgePipelineLayout_)
			return makeError("failed to create the edge pipeline layout", "eos.render");

		auto edgeMaskGroup = eos::material::createBindGroupLayout(device_, *edgeMask_, 0);
		if (!edgeMaskGroup)
			return makeError(edgeMaskGroup.error().message, edgeMaskGroup.error().code);
		edgeMaskGroupLayout_ = *edgeMaskGroup;
		wgpu::BindGroupLayout maskLayouts[1] = {edgeMaskGroupLayout_};
		wgpu::PipelineLayoutDescriptor maskDescriptor{};
		maskDescriptor.label = "edge mask pipeline layout";
		maskDescriptor.bindGroupLayoutCount = 1;
		maskDescriptor.bindGroupLayouts = maskLayouts;
		edgeMaskPipelineLayout_ = device_.CreatePipelineLayout(&maskDescriptor);
		if (!edgeMaskPipelineLayout_)
			return makeError("failed to create the edge mask pipeline layout", "eos.render");
	}

	{
		auto bloomDownGroup = eos::material::createBindGroupLayout(device_, *bloomDown_, 0);
		if (!bloomDownGroup)
			return makeError(bloomDownGroup.error().message, bloomDownGroup.error().code);
		bloomDownGroupLayout_ = *bloomDownGroup;
		wgpu::BindGroupLayout layouts[1] = {bloomDownGroupLayout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "bloom down pipeline layout";
		descriptor.bindGroupLayoutCount = 1;
		descriptor.bindGroupLayouts = layouts;
		bloomDownPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
		if (!bloomDownPipelineLayout_)
			return makeError("failed to create the bloom down pipeline layout", "eos.render");

		auto bloomUpGroup = eos::material::createBindGroupLayout(device_, *bloomUp_, 0);
		if (!bloomUpGroup)
			return makeError(bloomUpGroup.error().message, bloomUpGroup.error().code);
		bloomUpGroupLayout_ = *bloomUpGroup;
		wgpu::BindGroupLayout upLayouts[1] = {bloomUpGroupLayout_};
		wgpu::PipelineLayoutDescriptor upDescriptor{};
		upDescriptor.label = "bloom up pipeline layout";
		upDescriptor.bindGroupLayoutCount = 1;
		upDescriptor.bindGroupLayouts = upLayouts;
		bloomUpPipelineLayout_ = device_.CreatePipelineLayout(&upDescriptor);
		if (!bloomUpPipelineLayout_)
			return makeError("failed to create the bloom up pipeline layout", "eos.render");
	}

	{
		wgpu::BindGroupLayout layouts[2] = {outputGroup0Layout_, outputGroup1Layout_};
		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.label = "output pipeline layout";
		descriptor.bindGroupLayoutCount = 2;
		descriptor.bindGroupLayouts = layouts;
		outputPipelineLayout_ = device_.CreatePipelineLayout(&descriptor);
	}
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
	if (!outputPipelineLayout_ || !prepassPipelineLayout_ || !shadowPipelineLayout_)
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

	auto bloomParams = createBuffer(
		device_,
		static_cast<uint64_t>(passParamsStride_) * 2 * kBloomMaxLevels,
		wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
		"bloom params");
	if (!bloomParams)
		return makeError(bloomParams.error().message, bloomParams.error().code);
	bloomParamsBuffer_ = *bloomParams;
	bloomParamsStride_ = passParamsStride_;

	auto outputBuffer = createBuffer(
		device_, sizeof(OutputParams), wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, "output params");
	if (!outputBuffer)
		return makeError(outputBuffer.error().message, outputBuffer.error().code);
	outputBuffer_ = *outputBuffer;

	if (edge_ != nullptr) {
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
	}

	{
		wgpu::TextureDescriptor descriptor{};
		descriptor.label = "shadow cascades";
		descriptor.size = {kShadowMapSize, kShadowMapSize, kShadowCascadeCount};
		descriptor.format = wgpu::TextureFormat::Depth32Float;
		descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
		descriptor.dimension = wgpu::TextureDimension::e2D;
		descriptor.mipLevelCount = 1;
		descriptor.sampleCount = 1;
		shadowTexture_ = device_.CreateTexture(&descriptor);
		if (!shadowTexture_)
			return makeError("failed to create the shadow map", "eos.render");

		wgpu::TextureViewDescriptor arrayView{};
		arrayView.label = "shadow array view";
		arrayView.format = wgpu::TextureFormat::Depth32Float;
		arrayView.dimension = wgpu::TextureViewDimension::e2DArray;
		arrayView.baseMipLevel = 0;
		arrayView.mipLevelCount = 1;
		arrayView.baseArrayLayer = 0;
		arrayView.arrayLayerCount = kShadowCascadeCount;
		shadowArrayView_ = shadowTexture_.CreateView(&arrayView);
		for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
			wgpu::TextureViewDescriptor layerView{};
			layerView.label = "shadow cascade view";
			layerView.format = wgpu::TextureFormat::Depth32Float;
			layerView.dimension = wgpu::TextureViewDimension::e2D;
			layerView.baseMipLevel = 0;
			layerView.mipLevelCount = 1;
			layerView.baseArrayLayer = cascade;
			layerView.arrayLayerCount = 1;
			shadowCascadeViews_[cascade] = shadowTexture_.CreateView(&layerView);
		}

		wgpu::SamplerDescriptor sampler{};
		sampler.label = "shadow comparison sampler";
		sampler.addressModeU = wgpu::AddressMode::ClampToEdge;
		sampler.addressModeV = wgpu::AddressMode::ClampToEdge;
		sampler.addressModeW = wgpu::AddressMode::ClampToEdge;
		sampler.magFilter = wgpu::FilterMode::Linear;
		sampler.minFilter = wgpu::FilterMode::Linear;
		sampler.mipmapFilter = wgpu::MipmapFilterMode::Linear;
		sampler.compare = wgpu::CompareFunction::Greater;
		shadowSampler_ = device_.CreateSampler(&sampler);
		if (!shadowArrayView_ || !shadowSampler_)
			return makeError("failed to create shadow resources", "eos.render");

		wgpu::TextureDescriptor placeholderDescriptor{};
		placeholderDescriptor.label = "shadow casting placeholder";
		placeholderDescriptor.size = {1, 1, 1};
		placeholderDescriptor.format = wgpu::TextureFormat::Depth32Float;
		placeholderDescriptor.usage = wgpu::TextureUsage::TextureBinding;
		placeholderDescriptor.dimension = wgpu::TextureDimension::e2D;
		placeholderDescriptor.mipLevelCount = 1;
		placeholderDescriptor.sampleCount = 1;
		shadowPlaceholderTexture_ = device_.CreateTexture(&placeholderDescriptor);
		if (!shadowPlaceholderTexture_)
			return makeError("failed to create the shadow-casting placeholder", "eos.render");
		wgpu::TextureViewDescriptor placeholderView{};
		placeholderView.label = "shadow casting placeholder view";
		placeholderView.format = wgpu::TextureFormat::Depth32Float;
		placeholderView.dimension = wgpu::TextureViewDimension::e2DArray;
		placeholderView.baseMipLevel = 0;
		placeholderView.mipLevelCount = 1;
		placeholderView.baseArrayLayer = 0;
		placeholderView.arrayLayerCount = 1;
		shadowPlaceholderView_ = shadowPlaceholderTexture_.CreateView(&placeholderView);
		if (!shadowPlaceholderView_)
			return makeError("failed to create the shadow-casting placeholder view", "eos.render");
	}

	{
		wgpu::BindGroupEntry entries[3]{};
		entries[0].binding = 0;
		entries[0].buffer = viewBuffer_;
		entries[0].size = sizeof(ViewParams);
		entries[1].binding = 1;
		entries[1].textureView = shadowArrayView_;
		entries[2].binding = 2;
		entries[2].sampler = shadowSampler_;
		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "view bind group";
		descriptor.layout = viewLayout_;
		descriptor.entryCount = 3;
		descriptor.entries = entries;
		viewBindGroup_ = device_.CreateBindGroup(&descriptor);
	}
	{
		wgpu::BindGroupEntry entries[3]{};
		entries[0].binding = 0;
		entries[0].buffer = viewBuffer_;
		entries[0].size = sizeof(ViewParams);
		entries[1].binding = 1;
		entries[1].textureView = shadowPlaceholderView_;
		entries[2].binding = 2;
		entries[2].sampler = shadowSampler_;
		wgpu::BindGroupDescriptor descriptor{};
		descriptor.label = "shadow-casting bind group";
		descriptor.layout = viewLayout_;
		descriptor.entryCount = 3;
		descriptor.entries = entries;
		shadowCastingBindGroup_ = device_.CreateBindGroup(&descriptor);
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

	if (!viewBindGroup_ || !shadowCastingBindGroup_ || !objectBindGroup_ || !outputParamsBindGroup_ || !hdrSampler_)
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
			auto slots = vertexStreamSlots(variant);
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
	if (auto result = ensureDefaultVertexBuffer(static_cast<uint32_t>(desc.positions.size())); !result) {
		(void)meshes_.destroy(*added);
		return makeError(result.error().message, result.error().code);
	}
	return *added;
}

Result<void> Renderer::destroyMesh(MeshHandle handle) {
	if (!meshes_.destroy(handle))
		return makeError("invalid mesh handle", "eos.render");
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	preparedRequirements_.clear();
	return {};
}

Result<void> Renderer::ensureDefaultVertexBuffer(uint32_t vertexCount) {
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		const uint32_t stride = vertexStreamStride(stream);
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

void Renderer::bindVertexStreams(
	wgpu::RenderPassEncoder& pass,
	const Mesh& mesh,
	const std::array<int8_t, kVertexStreamCount>& streamSlots) const {
	for (uint32_t stream = 0; stream < kVertexStreamCount; ++stream) {
		const int8_t slot = streamSlots[stream];
		if (slot < 0)
			continue;
		const VertexStream& vertexStream = mesh.streams[stream];
		if (vertexStream.buffer) {
			pass.SetVertexBuffer(static_cast<uint32_t>(slot), vertexStream.buffer);
		} else {
			pass.SetVertexBuffer(
				static_cast<uint32_t>(slot), defaultVertexBuffers_[stream], 0, defaultVertexBufferSizes_[stream]);
		}
	}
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
		if (std::find(affected.begin(), affected.end(), material.definition) != affected.end())
			material.passes.clear();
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
	if (edge_ == nullptr)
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

Result<void> Renderer::requestOutputPipeline(wgpu::TextureFormat format, PipelineRef& out) {
	PipelineDesc desc;
	desc.definition = UINT32_MAX;
	desc.owner = PipelineOwner::Output;
	desc.passKind = eos::material::PassKind::Custom;
	desc.renderPass = RenderPassType::Output;
	desc.colorFormat = format;
	desc.depthFormat = wgpu::TextureFormat::Undefined;
	desc.sampleCount = 1;
	desc.cull = wgpu::CullMode::None;
	desc.depthTest = false;
	desc.depthWrite = false;
	const PipelineRegistry::Entry entry = pipelineRegistry_.intern(desc);
	out = {entry.id, entry.generation};
	if (pipelines_.get(entry.id) || pipelines_.pending(entry.id))
		return {};
	if (pipelines_.failed(entry.id))
		return makeError("output pipeline failed to compile", "eos.render");

	const eos::material::VariantDesc& variant = outputPass_->variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError("output variant has no entry point names", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = format;

	wgpu::FragmentState fragment{};
	fragment.module = outputFragmentModules_.front();
	fragment.entryPoint = wgpu::StringView(variant.fragmentEntry);
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "output pipeline";
	descriptor.layout = outputPipelineLayout_;
	descriptor.vertex.module = outputVertexModules_.front();
	descriptor.vertex.entryPoint = wgpu::StringView(variant.vertexEntry);
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, entry.id, descriptor);
	return {};
}

Result<void> Renderer::requestEdgePipeline(wgpu::TextureFormat format, PipelineRef& out) {
	if (edge_ == nullptr || edgePass_ == nullptr) {
		out = {};
		return {};
	}
	PipelineDesc desc;
	desc.definition = UINT32_MAX;
	desc.owner = PipelineOwner::Edges;
	desc.passKind = eos::material::PassKind::Custom;
	desc.renderPass = RenderPassType::Edges;
	desc.colorFormat = format;
	desc.depthFormat = wgpu::TextureFormat::Undefined;
	desc.sampleCount = 1;
	desc.cull = wgpu::CullMode::None;
	desc.depthTest = false;
	desc.depthWrite = false;
	desc.blend = eos::material::BlendMode::Alpha;
	const PipelineRegistry::Entry entry = pipelineRegistry_.intern(desc);
	out = {entry.id, entry.generation};
	if (pipelines_.get(entry.id) || pipelines_.pending(entry.id))
		return {};
	if (pipelines_.failed(entry.id))
		return makeError("edge pipeline failed to compile", "eos.render");

	const eos::material::VariantDesc& variant = edgePass_->variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError("edge variant has no entry point names", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = format;
	wgpu::BlendState blend{};
	blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha};
	blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
	target.blend = &blend;

	wgpu::FragmentState fragment{};
	fragment.module = edgeFragmentModules_.front();
	fragment.entryPoint = wgpu::StringView(variant.fragmentEntry);
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "edge pipeline";
	descriptor.layout = edgePipelineLayout_;
	descriptor.vertex.module = edgeVertexModules_.front();
	descriptor.vertex.entryPoint = wgpu::StringView(variant.vertexEntry);
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, entry.id, descriptor);
	return {};
}

Result<void> Renderer::requestEdgeMaskPipeline(wgpu::TextureFormat format, PipelineRef& out) {
	if (edgeMask_ == nullptr || edgeMaskPass_ == nullptr) {
		out = {};
		return {};
	}
	PipelineDesc desc;
	desc.definition = UINT32_MAX;
	desc.owner = PipelineOwner::Edges;
	desc.passKind = eos::material::PassKind::Custom;
	desc.renderPass = RenderPassType::Edges;
	desc.colorFormat = format;
	desc.depthFormat = wgpu::TextureFormat::Undefined;
	desc.sampleCount = 1;
	desc.cull = wgpu::CullMode::None;
	desc.depthTest = false;
	desc.depthWrite = false;
	desc.blend = eos::material::BlendMode::Opaque;
	const PipelineRegistry::Entry entry = pipelineRegistry_.intern(desc);
	out = {entry.id, entry.generation};
	if (pipelines_.get(entry.id) || pipelines_.pending(entry.id))
		return {};
	if (pipelines_.failed(entry.id))
		return makeError("edge mask pipeline failed to compile", "eos.render");

	const eos::material::VariantDesc& variant = edgeMaskPass_->variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError("edge mask variant has no entry point names", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = format;
	wgpu::FragmentState fragment{};
	fragment.module = edgeMaskFragmentModules_.front();
	fragment.entryPoint = wgpu::StringView(variant.fragmentEntry);
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "edge mask pipeline";
	descriptor.layout = edgeMaskPipelineLayout_;
	descriptor.vertex.module = edgeMaskVertexModules_.front();
	descriptor.vertex.entryPoint = wgpu::StringView(variant.vertexEntry);
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, entry.id, descriptor);
	return {};
}

Result<void> Renderer::requestBloomDownPipeline(wgpu::TextureFormat format, PipelineRef& out) {
	if (bloomDown_ == nullptr || bloomDownPass_ == nullptr) {
		out = {};
		return {};
	}
	PipelineDesc desc;
	desc.definition = UINT32_MAX;
	desc.owner = PipelineOwner::Bloom;
	desc.passKind = eos::material::PassKind::Custom;
	desc.renderPass = RenderPassType::Bloom;
	desc.colorFormat = format;
	desc.depthFormat = wgpu::TextureFormat::Undefined;
	desc.sampleCount = 1;
	desc.cull = wgpu::CullMode::None;
	desc.depthTest = false;
	desc.depthWrite = false;
	desc.blend = eos::material::BlendMode::Opaque;
	const PipelineRegistry::Entry entry = pipelineRegistry_.intern(desc);
	out = {entry.id, entry.generation};
	if (pipelines_.get(entry.id) || pipelines_.pending(entry.id))
		return {};
	if (pipelines_.failed(entry.id))
		return makeError("bloom down pipeline failed to compile", "eos.render");

	const eos::material::VariantDesc& variant = bloomDownPass_->variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError("bloom down variant has no entry point names", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = format;

	wgpu::FragmentState fragment{};
	fragment.module = bloomDownFragmentModules_.front();
	fragment.entryPoint = wgpu::StringView(variant.fragmentEntry);
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "bloom down pipeline";
	descriptor.layout = bloomDownPipelineLayout_;
	descriptor.vertex.module = bloomDownVertexModules_.front();
	descriptor.vertex.entryPoint = wgpu::StringView(variant.vertexEntry);
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, entry.id, descriptor);
	return {};
}

Result<void> Renderer::requestBloomUpPipeline(wgpu::TextureFormat format, PipelineRef& out) {
	if (bloomUp_ == nullptr || bloomUpPass_ == nullptr) {
		out = {};
		return {};
	}
	PipelineDesc desc;
	desc.definition = UINT32_MAX;
	desc.owner = PipelineOwner::Bloom;
	desc.passKind = eos::material::PassKind::Custom;
	desc.renderPass = RenderPassType::Bloom;
	desc.colorFormat = format;
	desc.depthFormat = wgpu::TextureFormat::Undefined;
	desc.sampleCount = 1;
	desc.cull = wgpu::CullMode::None;
	desc.depthTest = false;
	desc.depthWrite = false;
	desc.blend = eos::material::BlendMode::Additive;
	const PipelineRegistry::Entry entry = pipelineRegistry_.intern(desc);
	out = {entry.id, entry.generation};
	if (pipelines_.get(entry.id) || pipelines_.pending(entry.id))
		return {};
	if (pipelines_.failed(entry.id))
		return makeError("bloom up pipeline failed to compile", "eos.render");

	const eos::material::VariantDesc& variant = bloomUpPass_->variants.front();
	if (variant.vertexEntry.empty() || variant.fragmentEntry.empty())
		return makeError("bloom up variant has no entry point names", "eos.render");

	wgpu::ColorTargetState target{};
	target.format = format;
	wgpu::BlendState blend{};
	blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::One};
	blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::One};
	target.blend = &blend;

	wgpu::FragmentState fragment{};
	fragment.module = bloomUpFragmentModules_.front();
	fragment.entryPoint = wgpu::StringView(variant.fragmentEntry);
	fragment.targetCount = 1;
	fragment.targets = &target;

	wgpu::RenderPipelineDescriptor descriptor{};
	descriptor.label = "bloom up pipeline";
	descriptor.layout = bloomUpPipelineLayout_;
	descriptor.vertex.module = bloomUpVertexModules_.front();
	descriptor.vertex.entryPoint = wgpu::StringView(variant.vertexEntry);
	descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
	descriptor.primitive.frontFace = wgpu::FrontFace::CCW;
	descriptor.primitive.cullMode = wgpu::CullMode::None;
	descriptor.multisample.count = 1;
	descriptor.fragment = &fragment;
	pipelines_.request(device_, entry.id, descriptor);
	return {};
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

	VertexLayoutStorage vertexLayout;
	if (auto result = buildVertexLayouts(*variant, slots, vertexLayout); !result)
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
	depth.depthCompare = state->depthTest ? wgpu::CompareFunction::Greater : wgpu::CompareFunction::Always;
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

Result<void> Renderer::resolvePreparedItems(bool failFast) {
	const std::span<const RenderItem> items = sceneExtractor_.items();
	preparedItems_.assign(items.begin(), items.end());
	// Unique requirements per material and pass variant. Every additional render
	// item that shares a variant only needs the cached reference and a draw.
	FlatMap<uint32_t, FlatMap<PassVariantKey, PipelineRef>> resolved;
	FlatMap<uint32_t, std::vector<eos::material::PassKind>> materialPasses;
	for (RenderItem& item : preparedItems_) {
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
			item.drawable = false;
			continue;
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
			item.drawable = false;
			continue;
		}
		item.featureMask = *featureMask;
		item.requiredFeatureMask = mesh->featureMask;
		item.specializationMask = material->specializations;

		auto foundPasses = materialPasses.find(materialIndex);
		if (foundPasses == materialPasses.end()) {
			foundPasses = materialPasses.emplace(materialIndex, requiredPasses(definition, *material)).first;
		}
		auto& materialRefs = resolved[materialIndex];
		const auto request = [&](eos::material::PassKind kind) -> Result<void> {
			const uint32_t passMask = resolvePassFeatureMask(
				item.requiredFeatureMask, item.specializationMask, materialVariantMaskFor(definition, kind));
			const PassVariantKey key{kind, passMask};
			PipelineRef ref;
			const auto found = materialRefs.find(key);
			if (found != materialRefs.end()) {
				ref = found->second;
			} else {
				auto requested = requestPassPipeline(*material, kind, passMask, mesh, meshIndex);
				if (!requested)
					return makeError(requested.error().message, requested.error().code);
				ref = *requested;
				materialRefs.emplace(key, ref);
				preparedRequirements_.push_back({materialIndex, key});
			}
			if (kind == eos::material::PassKind::Forward)
				item.forwardPipeline = ref.pipelineId;
			return {};
		};

		for (const eos::material::PassKind kind : foundPasses->second) {
			if (auto result = request(kind); !result) {
				if (failFast)
					return result;
				const uint64_t pair = (static_cast<uint64_t>(materialIndex) << 32) | meshIndex;
				if (reportedInvalidPairs_.insert(pair).second)
					EOS_LOG_ERROR("eos.render", "{}", result.error().message);
				item.drawable = false;
				break;
			}
		}
	}
	return {};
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
	return {};
}

Result<void> Renderer::prepareScene(world::Scene& scene, wgpu::TextureFormat format, bool failFast) {
	preparedFormat_ = format;
	(void)sceneExtractor_.extract(scene);
	for (const world::SkeletonUpdate& update : sceneExtractor_.skeletonUpdates()) {
		if (auto result = setSkinPalette(update.skin, update.palette); !result)
			return makeError(result.error().message, result.error().code);
	}
	preparedItems_.clear();
	preparedRequirements_.clear();
	preparedOutput_ = {};
	preparedEdge_ = {};
	preparedEdgeMask_ = {};
	preparedBloomDown_ = {};
	preparedBloomUp_ = {};
	if (auto result = requestOutputPipeline(format, preparedOutput_); !result)
		return result;
	if (edge_ != nullptr) {
		if (auto result = requestEdgePipeline(wgpu::TextureFormat::RGBA16Float, preparedEdge_); !result)
			return result;
		if (auto result = requestEdgeMaskPipeline(wgpu::TextureFormat::R32Uint, preparedEdgeMask_); !result)
			return result;
	}
	if (bloomDown_ != nullptr && bloomUp_ != nullptr) {
		if (auto result = requestBloomDownPipeline(wgpu::TextureFormat::RGBA16Float, preparedBloomDown_); !result)
			return result;
		if (auto result = requestBloomUpPipeline(wgpu::TextureFormat::RGBA16Float, preparedBloomUp_); !result)
			return result;
	}
	if (auto result = resolvePreparedItems(failFast); !result)
		return result;
	stats_.preparedItems = static_cast<uint32_t>(preparedItems_.size());
	stats_.preparedRequirements = static_cast<uint32_t>(preparedRequirements_.size());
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
	if (!preparedOutput_ || !pipelines_.get(preparedOutput_.pipelineId))
		return false;
	if (edge_ != nullptr && (!preparedEdge_ || !pipelines_.get(preparedEdge_.pipelineId) || !preparedEdgeMask_ ||
							 !pipelines_.get(preparedEdgeMask_.pipelineId)))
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
	if (!view.bloom.enabled)
		return true;
	return preparedBloomDown_ && pipelines_.get(preparedBloomDown_.pipelineId) && preparedBloomUp_ &&
		   pipelines_.get(preparedBloomUp_.pipelineId);
}

eos::math::AABB Renderer::worldBoundsFor(const RenderItem& item) const noexcept {
	const Mesh* mesh = findMesh(item.mesh);
	if (mesh == nullptr)
		return eos::math::AABB::empty();
	const uint32_t skin = deform_.resolve(item.skin);
	const SkinResource* skinResource = deform_.get(item.skin);
	const bool skinned = skin != 0 && skinResource != nullptr && !skinResource->palette.empty() &&
						 mesh->maxJointIndex < skinResource->palette.size();
	if (!skinned)
		return eos::math::transformed(mesh->bounds, item.transform);
	return skinBoundsCache_.query(skin, item.mesh.index, mesh->bounds, skinResource->palette);
}

void Renderer::sortRenderItems(std::span<const RenderItem> items, const world::Camera& camera) {
	struct Sortable {
		size_t index = 0;
		SortKey key;
	};

	std::vector<Sortable> opaque;
	std::vector<Sortable> transparentItems;
	opaque.reserve(items.size());
	transparentItems.reserve(items.size());
	for (size_t index = 0; index < items.size(); ++index) {
		const RenderItem& item = items[index];
		if (!item.drawable || findMaterial(item.material) == nullptr || findMesh(item.mesh) == nullptr)
			continue;
		const MaterialInstance& material = *findMaterial(item.material);
		const float depth = sortDepth(worldBoundsFor(item), eos::math::Mat4f::identity(), camera.position);
		const uint32_t baseQueue =
			item.queue != UINT32_MAX ? item.queue : applyQueueOffset(material.renderState.queue, material.queueOffset);
		const SortKey key{
			baseQueue,
			item.priority != UINT32_MAX ? item.priority : material.renderState.priority,
			item.forwardPipeline,
			item.material.index,
			item.mesh.index,
			depth,
		};
		if (transparent(material))
			transparentItems.push_back({index, key});
		else
			opaque.push_back({index, key});
	}

	std::stable_sort(
		opaque.begin(), opaque.end(), [](const Sortable& a, const Sortable& b) { return opaqueLess(a.key, b.key); });
	std::stable_sort(transparentItems.begin(), transparentItems.end(), [](const Sortable& a, const Sortable& b) {
		return transparentLess(a.key, b.key);
	});

	renderItems_.clear();
	renderItems_.reserve(opaque.size() + transparentItems.size());
	for (const Sortable& entry : opaque)
		renderItems_.push_back(items[entry.index]);
	for (const Sortable& entry : transparentItems)
		renderItems_.push_back(items[entry.index]);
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

void Renderer::buildBatches(const world::Camera& camera) {
	prepassBatches_.clear();
	forwardDraws_.clear();
	shadowBatches_.clear();

	const auto addBatches = [&](std::vector<Batch>& out, eos::material::PassKind kind, const auto& eligible) {
		bool haveLast = false;
		uint32_t lastMesh = UINT32_MAX;
		uint32_t lastMaterial = UINT32_MAX;
		uint32_t lastMask = 0;
		uint32_t lastStencil = UINT32_MAX;
		for (size_t index = 0; index < renderItems_.size(); ++index) {
			const RenderItem& item = renderItems_[index];
			const Mesh* mesh = findMesh(item.mesh);
			const MaterialInstance* material = findMaterial(item.material);
			if (mesh == nullptr || material == nullptr) {
				haveLast = false;
				continue;
			}
			if (!item.drawable || !eligible(*material)) {
				haveLast = false;
				continue;
			}
			const MaterialDefinition& definition = definitions_[material->definition];
			const uint32_t mask = resolvePassFeatureMask(
				item.requiredFeatureMask, item.specializationMask, materialVariantMaskFor(definition, kind));
			const uint32_t stencilReference = resolvedStencilReference(item);
			const uint32_t meshIndex = item.mesh.index;
			const uint32_t materialIndex = item.material.index;
			if (haveLast && lastMesh == meshIndex && lastMaterial == materialIndex && lastMask == mask &&
				lastStencil == stencilReference) {
				++out.back().instanceCount;
			} else {
				out.push_back({meshIndex, materialIndex, static_cast<uint32_t>(index), 1, mask, stencilReference});
				haveLast = true;
				lastMesh = meshIndex;
				lastMaterial = materialIndex;
				lastMask = mask;
				lastStencil = stencilReference;
			}
		}
	};

	addBatches(prepassBatches_, eos::material::PassKind::Prepass, [](const MaterialInstance& material) {
		return prepassEligible(material);
	});
	addBatches(shadowBatches_, eos::material::PassKind::Shadow, [](const MaterialInstance& material) {
		return material.castShadow;
	});

	const auto sortState = [this](const MaterialInstance& material, eos::material::PassKind kind, bool transparentDraw)
		-> const eos::material::RenderState& {
		if (transparentDraw && kind == eos::material::PassKind::Outline)
			return stateFor(material, eos::material::PassKind::Forward);
		return stateFor(material, kind);
	};
	const auto queueFor = [this, &sortState](
							  const RenderItem& item,
							  const MaterialInstance& material,
							  eos::material::PassKind kind,
							  bool transparentDraw) {
		const eos::material::RenderState& forward = stateFor(material, eos::material::PassKind::Forward);
		const eos::material::RenderState& state = sortState(material, kind, transparentDraw);
		if (item.queue != UINT32_MAX)
			return offsetOrderValue(item.queue, state.queue, forward.queue);
		uint32_t base = state.queue;
		if (transparentDraw && material.overrideBlend && material.blend != eos::material::BlendMode::Opaque &&
			base == 2000) {
			base = 3000u;
		}
		return applyQueueOffset(base, material.queueOffset);
	};
	const auto priorityFor = [this, &sortState](
								 const RenderItem& item,
								 const MaterialInstance& material,
								 eos::material::PassKind kind,
								 bool transparentDraw) {
		const eos::material::RenderState& forward = stateFor(material, eos::material::PassKind::Forward);
		const eos::material::RenderState& state = sortState(material, kind, transparentDraw);
		if (item.priority != UINT32_MAX)
			return offsetOrderValue(item.priority, state.priority, forward.priority);
		return state.priority;
	};

	const auto appendPass = [&](eos::material::PassKind kind, const auto& eligible, bool transparentPass) {
		bool haveLast = false;
		uint32_t lastMesh = UINT32_MAX;
		uint32_t lastMaterial = UINT32_MAX;
		uint32_t lastQueue = 0;
		uint32_t lastPriority = 0;
		uint32_t lastMask = 0;
		uint32_t lastStencil = UINT32_MAX;
		for (size_t index = 0; index < renderItems_.size(); ++index) {
			const RenderItem& item = renderItems_[index];
			const Mesh* mesh = findMesh(item.mesh);
			const MaterialInstance* material = findMaterial(item.material);
			if (mesh == nullptr || material == nullptr) {
				haveLast = false;
				continue;
			}
			if (!eligible(*material) || !item.drawable) {
				haveLast = false;
				continue;
			}
			const MaterialDefinition& definition = definitions_[material->definition];
			const uint32_t mask = resolvePassFeatureMask(
				item.requiredFeatureMask, item.specializationMask, materialVariantMaskFor(definition, kind));
			const bool transparentDraw = transparentPass && transparent(*material);
			const uint32_t queue = queueFor(item, *material, kind, transparentDraw);
			const uint32_t priority = priorityFor(item, *material, kind, transparentDraw);

			const uint32_t meshIndex = item.mesh.index;
			const uint32_t materialIndex = item.material.index;
			// Opaque draws batch while their sort key is unchanged. Transparent
			// draws stay one instance per batch so their depth order survives.
			const uint32_t stencilReference = resolvedStencilReference(item);
			if (!transparentDraw && haveLast && lastMesh == meshIndex && lastMaterial == materialIndex &&
				lastQueue == queue && lastPriority == priority && lastMask == mask && lastStencil == stencilReference) {
				++forwardDraws_.back().batch.instanceCount;
				continue;
			}

			ForwardDraw draw;
			draw.batch = {meshIndex, materialIndex, static_cast<uint32_t>(index), 1, mask, stencilReference};
			draw.kind = kind;
			uint32_t passOrder = kind == eos::material::PassKind::Outline ? 1u : 0u;
			if (transparentDraw && !material->renderState.depthWrite)
				passOrder = kind == eos::material::PassKind::Forward ? 1u : 0u;
			draw.key = {
				queue,
				priority,
				sortDepth(worldBoundsFor(item), eos::math::Mat4f::identity(), camera.position),
				static_cast<uint32_t>(index),
				passOrder,
				transparentDraw,
			};
			forwardDraws_.push_back(draw);
			haveLast = !transparentDraw;
			lastMesh = meshIndex;
			lastMaterial = materialIndex;
			lastQueue = queue;
			lastPriority = priority;
			lastMask = mask;
			lastStencil = stencilReference;
		}
	};

	appendPass(eos::material::PassKind::Forward, [](const MaterialInstance&) { return true; }, true);
	appendPass(
		eos::material::PassKind::Outline,
		[](const MaterialInstance& material) { return material.hasOutline && material.outlineWidth > 0.0f; },
		true);
	appendPass(
		eos::material::PassKind::Overlay,
		[this](const MaterialInstance& material) {
			return material.definition < definitions_.size() &&
				   materialPassIndex(definitions_[material.definition], eos::material::PassKind::Overlay) != UINT32_MAX;
		},
		false);
	appendPass(
		eos::material::PassKind::Eyebrow,
		[this](const MaterialInstance& material) {
			return material.definition < definitions_.size() &&
				   materialPassIndex(definitions_[material.definition], eos::material::PassKind::Eyebrow) != UINT32_MAX;
		},
		false);

	std::stable_sort(forwardDraws_.begin(), forwardDraws_.end(), [](const ForwardDraw& a, const ForwardDraw& b) {
		return forwardSortLess(a.key, b.key);
	});
}

Result<void> Renderer::updateFrameData(const View& view, uint32_t width, uint32_t height) {
	const world::Camera& camera = sceneExtractor_.camera();
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	const world::DirectionalLight& light = sceneExtractor_.lights().keyLight();
	if (!view.shadows)
		shadowBatches_.clear();

	std::vector<eos::math::AABB> casterBounds;
	casterBounds.reserve(renderItems_.size());
	for (const RenderItem& item : renderItems_) {
		if (!view.shadows)
			break;
		const MaterialInstance* material = findMaterial(item.material);
		const Mesh* mesh = findMesh(item.mesh);
		if (!item.drawable || material == nullptr || mesh == nullptr || !material->castShadow)
			continue;
		if (!mesh->bounds.valid())
			continue;
		casterBounds.push_back(worldBoundsFor(item));
	}

	const ShadowCascades cascades =
		computeShadowCascades(camera, light, aspect, kShadowCascadeCount, kShadowMapSize, casterBounds);
	ViewParams viewParams =
		packViewParams(camera, light, sceneExtractor_.lights().ambientFraction(), cascades, width, height);
	if (!view.shadows)
		viewParams.shadowParams.z = 0.0f;
	if (auto result = upload_.write(viewBuffer_, 0, &viewParams, sizeof(viewParams)); !result)
		return result;

	const float proj11 = camera.projection(aspect)(1, 1);
	const auto writePassParams = [&](uint32_t slot, const eos::math::Mat4f& viewProj, uint32_t cascade) {
		PassParams params{};
		params.passViewProj = viewProj;
		params.viewport = {
			static_cast<float>(width),
			static_cast<float>(height),
			1.0f / static_cast<float>(width),
			1.0f / static_cast<float>(height)};
		params.outline = {proj11, 1.0f, 0.0f, 0.0f};
		params.cascadeIndex = cascade;
		return upload_.write(passParamsBuffer_, passParamsOffsets_[slot], &params, sizeof(params));
	};
	// 0: prepass, 1: forward, 2: outline, 3: overlay/eyebrow.
	for (uint32_t slot = 0; slot < 4; ++slot) {
		if (auto result = writePassParams(slot, viewParams.viewProj, 0); !result)
			return result;
	}
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
		if (auto result = writePassParams(4 + index, cascades.cascades[index].lightViewProjection, index); !result)
			return result;
	}

	characterData_.clear();
	characterData_.reserve(characters_.size());
	const world::DirectionalLight& keyLight = sceneExtractor_.lights().keyLight();
	characters_.forEach([&](CharacterHandle, const CharacterResource& character) {
		const CharacterDesc& source = character.desc;
		CharacterData data;
		if (source.overrideKeyLight) {
			data.lightDirIntensity = {source.lightDirection, source.illuminance};
			data.lightColor = {source.lightColor, 1.0f};
		} else {
			data.lightDirIntensity = {eos::math::normalize(keyLight.direction), keyLight.illuminance};
			data.lightColor = {keyLight.color, 0.0f};
		}
		data.settings = {
			source.keyLightNormalization,
			source.eyebrowDepthPush,
			source.outlineWidthScale,
			source.overrideKeyLight ? 1.0f : 0.0f};
		characterData_.push_back(data);
	});
	if (auto result = ensureCharacterBuffer(static_cast<uint32_t>(characterData_.size())); !result)
		return result;
	if (!characterData_.empty()) {
		if (auto result = upload_.write(
				characterBuffer_, 0, characterData_.data(), characterData_.size() * sizeof(CharacterData));
			!result) {
			return result;
		}
	}

	// Persistent object slots are keyed by the scene object id. The sorted draw
	// list changes between frames, so draw instances go through a per-frame
	// instance-index table instead of using their list position as the storage
	// index.
	++objectFrame_;
	instanceIndices_.resize(renderItems_.size());
	// Palette 0 is always the identity matrix. A missing or stale skin handle
	// points here, so a skinned draw can never read an unrelated character.
	deform_.beginFrame();
	FlatMap<uint32_t, uint32_t> skinOffsets;
	for (size_t index = 0; index < renderItems_.size(); ++index) {
		const RenderItem& item = renderItems_[index];
		uint32_t slot = 0;
		const auto found = objectSlots_.find(item.objectId);
		if (found == objectSlots_.end()) {
			if (!freeObjectSlots_.empty()) {
				slot = freeObjectSlots_.back();
				freeObjectSlots_.pop_back();
			} else {
				slot = static_cast<uint32_t>(objectSlotKeys_.size());
				objectSlotKeys_.push_back(0);
				objectSlotLastFrame_.push_back(0);
			}
			objectSlots_.emplace(item.objectId, slot);
			if (objectData_.size() <= slot)
				objectData_.resize(slot + 1);
		} else {
			slot = found->second;
		}
		objectSlotKeys_[slot] = item.objectId;
		objectSlotLastFrame_[slot] = objectFrame_;
		instanceIndices_[index] = slot;

		ObjectData& object = objectData_[slot];
		const uint32_t skin = deform_.resolve(item.skin);
		const SkinResource* skinResource = deform_.get(item.skin);
		const Mesh* itemMesh = findMesh(item.mesh);
		const bool meshSkinned =
			itemMesh != nullptr &&
			(itemMesh->featureMask & eos::material::featureBit(eos::material::Feature::Skinning)) != 0;
		const bool paletteUsable = skin != 0 && skinResource != nullptr && !skinResource->palette.empty() &&
								   itemMesh != nullptr && itemMesh->maxJointIndex < skinResource->palette.size();
		const bool skinned = meshSkinned && paletteUsable;
		// Joint palettes already contain the full scene transform, matching the
		// glTF rule that a skinned node's own transform is ignored.
		object.model = skinned ? eos::math::Mat4f::identity() : item.transform;
		object.normalMatrix = skinned ? eos::math::Mat4f::identity() : eos::math::normalMatrix4(item.transform);
		object.id = item.objectId;
		object.edgeGroup = edgeGroups_.resolve(item.edgeGroup);
		object.characterIndex = characters_.resolve(item.character);
		if (skinned) {
			const auto existing = skinOffsets.find(skin);
			if (existing != skinOffsets.end()) {
				object.skinOffset = existing->second;
			} else {
				const uint32_t offset = deform_.appendSkinPalette(skinResource->palette);
				skinOffsets.emplace(skin, offset);
				object.skinOffset = offset;
			}
		} else {
			object.skinOffset = 0;
		}

		object.morphOffset = 0;
		object.morphWeightOffset = 0;
		object.morphVertexCount = 0;
		object.morphTargetCount = 0;
		if (itemMesh != nullptr) {
			const Mesh& mesh = *itemMesh;
			if (mesh.morphTargetCount != 0) {
				const std::span<const float> weights =
					item.morphWeights.empty() ? std::span<const float>(mesh.morphWeights) : item.morphWeights;
				const uint32_t targetCount = std::min(mesh.morphTargetCount, static_cast<uint32_t>(weights.size()));
				object.morphOffset = mesh.morphOffset;
				object.morphVertexCount = mesh.morphVertexCount;
				object.morphTargetCount = targetCount;
				object.morphWeightOffset =
					deform_.appendMorphWeights(std::span<const float>(weights.data(), targetCount));
			}
		}
	}
	for (size_t slot = 0; slot < objectSlotKeys_.size(); ++slot) {
		if (objectSlotKeys_[slot] == 0 || objectSlotLastFrame_[slot] == objectFrame_)
			continue;
		objectSlots_.erase(objectSlotKeys_[slot]);
		objectSlotKeys_[slot] = 0;
		objectData_[slot] = {};
		freeObjectSlots_.push_back(static_cast<uint32_t>(slot));
	}
	if (objectData_.empty())
		objectData_.emplace_back();
	if (auto result = ensureObjectBuffer(static_cast<uint32_t>(objectData_.size())); !result)
		return result;
	const std::span<const eos::math::Mat4f> skinData = deform_.skinData();
	const std::span<const float> morphWeightData = deform_.morphWeightData();
	if (auto result = ensureSkinBuffer(static_cast<uint32_t>(skinData.size())); !result)
		return result;
	if (auto result = ensureMorphWeightBuffer(static_cast<uint32_t>(morphWeightData.size())); !result)
		return result;
	if (auto result = ensureInstanceIndexBuffer(static_cast<uint32_t>(instanceIndices_.size())); !result)
		return result;
	if (!skinData.empty()) {
		if (auto result = upload_.write(skinBuffer_, 0, skinData.data(), skinData.size() * sizeof(eos::math::Mat4f));
			!result)
			return result;
	}
	if (!morphWeightData.empty()) {
		if (auto result =
				upload_.write(morphWeightBuffer_, 0, morphWeightData.data(), morphWeightData.size() * sizeof(float));
			!result) {
			return result;
		}
	}
	if (!instanceIndices_.empty()) {
		if (auto result = upload_.write(
				instanceIndexBuffer_, 0, instanceIndices_.data(), instanceIndices_.size() * sizeof(uint32_t));
			!result)
			return result;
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

	if (edge_ != nullptr && !edgeGroups_.empty()) {
		const size_t groupSlots = edgeGroups_.slotCount();
		EdgeParams edges{};
		float maxRadiusPixels = 0.0f;
		edgeGroups_.forEach([&](EdgeGroupHandle, const EdgeGroupDesc& group) {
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
		if (auto result = upload_.write(edgeParamsBuffer_, 0, &edges, sizeof(edges)); !result)
			return result;

		if (auto result = ensureEdgeGroupBuffer(edges.groupCount); !result)
			return result;
		edgeGroupData_.assign(groupSlots, EdgeGroupParams{});
		for (size_t index = 0; index < groupSlots; ++index) {
			if (!edgeGroups_.occupied(index)) {
				edgeGroupData_[index].settings = {0.0f, 0.01f, 0.02f, 0.0f};
				continue;
			}
			const EdgeGroupDesc& group = edgeGroups_[index];
			EdgeGroupParams& packed = edgeGroupData_[index];
			packed.color = group.color;
			packed.settings = {
				group.enabled ? 1.0f : 0.0f, std::max(group.width, 0.0f), std::max(group.threshold, 1.0e-4f), 0.0f};
		}
		if (auto result = upload_.write(
				edgeGroupBuffer_, 0, edgeGroupData_.data(), edgeGroupData_.size() * sizeof(EdgeGroupParams));
			!result)
			return result;
	}
	return {};
}

Result<void> Renderer::render(
	world::Scene& scene,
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
	stats_.reset();
	skinBoundsCache_.advanceFrame();
	if (auto result = prepareScene(scene, targetFormat, false); !result)
		return result;
	const wgpu::RenderPipeline outputPipeline =
		preparedOutput_ ? pipelines_.get(preparedOutput_.pipelineId) : wgpu::RenderPipeline{};
	if (!outputPipeline)
		return makeError("output pipeline is not ready", "eos.render");
	if (edge_ != nullptr && (!preparedEdge_ || !pipelines_.get(preparedEdge_.pipelineId) || !preparedEdgeMask_ ||
							 !pipelines_.get(preparedEdgeMask_.pipelineId)))
		return makeError("edge pipeline is not ready", "eos.render");
	const uint32_t requestedBloomLevels = view.bloom.enabled ? bloomLevelCount(width, height) : 0;
	const bool bloomRequested = requestedBloomLevels > 0;
	wgpu::RenderPipeline bloomDownPipeline;
	wgpu::RenderPipeline bloomUpPipeline;
	if (bloomRequested) {
		if (!preparedBloomDown_ || !preparedBloomUp_)
			return makeError("bloom pipeline is not ready", "eos.render");
		if (pipelines_.failed(preparedBloomDown_.pipelineId) || pipelines_.failed(preparedBloomUp_.pipelineId))
			return makeError("bloom pipeline failed to compile", "eos.render");
		bloomDownPipeline = pipelines_.get(preparedBloomDown_.pipelineId);
		bloomUpPipeline = pipelines_.get(preparedBloomUp_.pipelineId);
		if (!bloomDownPipeline || !bloomUpPipeline)
			return makeError("bloom pipeline is not ready", "eos.render");
	}
	sortRenderItems(preparedItems_, sceneExtractor_.camera());
	buildBatches(sceneExtractor_.camera());
	if (auto result = updateFrameData(view, width, height); !result)
		return result;
	if (!objectBindGroup_)
		return makeError("object bind group is not ready", "eos.render");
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
		1,
		wgpu::TextureFormat::Depth32Float,
		width,
		height,
		1,
		wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
		"prepass depth");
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
	const auto depthMsaa =
		createTexture(6, depthStencilFormat_, width, height, 4, wgpu::TextureUsage::RenderAttachment, "depth msaa");
	const auto finalTarget = frameGraph_.importTexture(7, {}, target, "final");
	const auto edgeMask = createTexture(
		8,
		wgpu::TextureFormat::R32Uint,
		width,
		height,
		1,
		wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
		"edge mask");

	bool anyEdgeGroupEnabled = false;
	edgeGroups_.forEach([&](EdgeGroupHandle, const EdgeGroupDesc& group) {
		anyEdgeGroupEnabled = anyEdgeGroupEnabled || group.enabled;
	});
	const bool edgesActive = edge_ != nullptr && anyEdgeGroupEnabled;
	if (edgesActive) {
		// The prepass exists for the screen-space edge mask. When no edge group
		// is enabled its producers are dead and the frame graph culls the pass.
		frameGraph_.preserve(prepassNormal);
		frameGraph_.preserve(prepassId);
		frameGraph_.preserve(prepassDepth);
	}

	const uint32_t bloomLevels = bloomRequested ? requestedBloomLevels : 0;
	const bool bloomActive = bloomLevels > 0;
	std::array<FrameTextureHandle, kBloomMaxLevels> bloomHandles{};
	std::array<uint32_t, kBloomMaxLevels> bloomWidths{};
	std::array<uint32_t, kBloomMaxLevels> bloomHeights{};
	if (bloomActive) {
		uint32_t bloomWidth = width / 2;
		uint32_t bloomHeight = height / 2;
		for (uint32_t level = 0; level < bloomLevels; ++level) {
			bloomWidths[level] = std::max(1u, bloomWidth);
			bloomHeights[level] = std::max(1u, bloomHeight);
			bloomHandles[level] = createTexture(
				20 + level,
				wgpu::TextureFormat::RGBA16Float,
				bloomWidths[level],
				bloomHeights[level],
				1,
				wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
				"bloom level");
			bloomWidth = std::max(1u, bloomWidth / 2);
			bloomHeight = std::max(1u, bloomHeight / 2);
		}
	}

	PassResources passResources;
	ShadowPass{}.addToFrameGraph(frameGraph_, passResources);
	PrepassPass{}.addToFrameGraph(frameGraph_, passResources, prepassDepth, prepassNormal, prepassId);
	ForwardPass{}.addToFrameGraph(frameGraph_, passResources, hdrMsaa, hdrResolved, depthMsaa);
	if (edgesActive) {
		EdgeMaskPass{}.addToFrameGraph(frameGraph_, passResources, prepassDepth, prepassNormal, prepassId, edgeMask);
		EdgePass{}.addToFrameGraph(frameGraph_, passResources, hdrResolved, edgeMask);
	}
	if (bloomActive) {
		for (uint32_t level = 0; level < bloomLevels; ++level) {
			const FrameTextureHandle source = level == 0 ? hdrResolved : bloomHandles[level - 1];
			BloomDownPass{}.addToFrameGraph(frameGraph_, passResources, level, source, bloomHandles[level]);
		}
		for (uint32_t index = 0; index < bloomLevels; ++index) {
			const uint32_t sourceIndex = bloomLevels - 1 - index;
			const FrameTextureHandle source = bloomHandles[sourceIndex];
			const FrameTextureHandle bloomTarget =
				index == bloomLevels - 1 ? hdrResolved : bloomHandles[sourceIndex - 1];
			BloomUpPass{}.addToFrameGraph(frameGraph_, passResources, index, source, bloomTarget);
		}
	}
	OutputPass{}.addToFrameGraph(frameGraph_, passResources, hdrResolved, finalTarget);

	frameGraph_.compile();
	if (auto result = ensureHdrBindGroup(frameGraph_.textureView(hdrResolved)); !result)
		return result;
	if (edgesActive) {
		if (auto result = ensureEdgeMaskBindGroup(
				frameGraph_.textureView(prepassDepth),
				frameGraph_.textureView(prepassNormal),
				frameGraph_.textureView(prepassId));
			!result) {
			return result;
		}
		if (auto result = ensureEdgeBindGroup(frameGraph_.textureView(edgeMask)); !result)
			return result;
	}

	std::array<wgpu::BindGroup, kBloomMaxLevels> bloomDownGroups{};
	std::array<wgpu::BindGroup, kBloomMaxLevels> bloomUpGroups{};
	if (bloomActive) {
		const auto nonNegative = [](float value, float fallback) {
			return std::isfinite(value) ? std::max(value, 0.0f) : fallback;
		};
		const float threshold = nonNegative(view.bloom.threshold, 1.0f);
		const float knee = nonNegative(view.bloom.knee, 0.5f);
		const float intensity = nonNegative(view.bloom.intensity, 0.5f);
		const float finalIntensity = intensity * (kBloomIntensityReferenceLevels / static_cast<float>(bloomLevels));
		for (uint32_t level = 0; level < bloomLevels; ++level) {
			const uint32_t sourceWidth = level == 0 ? width : bloomWidths[level - 1];
			const uint32_t sourceHeight = level == 0 ? height : bloomHeights[level - 1];
			BloomParams params{};
			params.settings = {threshold, knee, 1.0f, level == 0 ? 1.0f : 0.0f};
			params.texel = {
				1.0f / static_cast<float>(sourceWidth), 1.0f / static_cast<float>(sourceHeight), 0.0f, 0.0f};
			if (auto result = upload_.write(
					bloomParamsBuffer_, static_cast<uint64_t>(level) * bloomParamsStride_, &params, sizeof(params));
				!result) {
				return result;
			}
			const FrameTextureHandle sourceHandle = level == 0 ? hdrResolved : bloomHandles[level - 1];
			if (auto result = ensureBloomBindGroup(
					bloomDownBindings_[level],
					bloomDownGroupLayout_,
					frameGraph_.textureView(sourceHandle),
					level,
					"bloom down bind group");
				!result) {
				return result;
			}
			bloomDownGroups[level] = bloomDownBindings_[level].group;
		}
		for (uint32_t index = 0; index < bloomLevels; ++index) {
			const uint32_t sourceIndex = bloomLevels - 1 - index;
			const uint32_t slot = kBloomMaxLevels + index;
			BloomParams params{};
			params.settings = {0.0f, 0.0f, index == bloomLevels - 1 ? finalIntensity : 1.0f, 0.0f};
			params.texel = {
				1.0f / static_cast<float>(bloomWidths[sourceIndex]),
				1.0f / static_cast<float>(bloomHeights[sourceIndex]),
				0.0f,
				0.0f};
			if (auto result = upload_.write(
					bloomParamsBuffer_, static_cast<uint64_t>(slot) * bloomParamsStride_, &params, sizeof(params));
				!result) {
				return result;
			}
			if (auto result = ensureBloomBindGroup(
					bloomUpBindings_[index],
					bloomUpGroupLayout_,
					frameGraph_.textureView(bloomHandles[sourceIndex]),
					slot,
					"bloom up bind group");
				!result) {
				return result;
			}
			bloomUpGroups[index] = bloomUpBindings_[index].group;
		}
	}

	passResources.shadowCascadeViews = shadowCascadeViews_;
	passResources.shadowCastingBindGroup = shadowCastingBindGroup_;
	passResources.viewBindGroup = viewBindGroup_;
	passResources.passParamsBindGroup = passParamsBindGroup_;
	passResources.passParamsOffsets = passParamsOffsets_;
	passResources.objectBindGroup = objectBindGroup_;
	passResources.edgeMaskBindGroup = edgeMaskBindGroup_;
	passResources.edgeBindGroup = edgeBindGroup_;
	passResources.hdrBindGroup = hdrBindGroup_;
	passResources.outputParamsBindGroup = outputParamsBindGroup_;
	passResources.shadowBatches = shadowBatches_;
	passResources.prepassBatches = prepassBatches_;
	passResources.forwardDraws = forwardDraws_;
	passResources.edgeMaskPipeline =
		preparedEdgeMask_ ? pipelines_.get(preparedEdgeMask_.pipelineId) : wgpu::RenderPipeline{};
	passResources.edgePipeline = preparedEdge_ ? pipelines_.get(preparedEdge_.pipelineId) : wgpu::RenderPipeline{};
	passResources.outputPipeline = outputPipeline;
	passResources.bloomDownPipeline = bloomDownPipeline;
	passResources.bloomUpPipeline = bloomUpPipeline;
	if (bloomActive) {
		passResources.bloomDownBindGroups = std::span<const wgpu::BindGroup>(bloomDownGroups.data(), bloomLevels);
		passResources.bloomUpBindGroups = std::span<const wgpu::BindGroup>(bloomUpGroups.data(), bloomLevels);
	}
	passResources.stats = &stats_;
	passResources.drawBatches =
		+[](void* context,
			wgpu::RenderPassEncoder& pass,
			std::span<const Batch> batches,
			eos::material::PassKind kind,
			eos::gpu::FrameStats& stats) { static_cast<Renderer*>(context)->drawBatches(pass, batches, kind, stats); };
	passResources.drawContext = this;

	wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
	frameGraph_.execute(encoder);
	wgpu::CommandBuffer commands = encoder.Finish();
	queue_.Submit(1, &commands);
	return {};
}

void Renderer::drawBatches(
	wgpu::RenderPassEncoder& pass,
	std::span<const Batch> batches,
	eos::material::PassKind kind,
	eos::gpu::FrameStats& stats) {
	for (const Batch& batch : batches) {
		const MaterialInstance& material = materials_[batch.material];
		const Mesh& mesh = meshes_[batch.mesh];
		if (!mesh.indexCount)
			continue;
		const PipelineRef* runtime = pipelineFor(material, kind, batch.featureMask);
		if (runtime == nullptr)
			continue;
		const wgpu::RenderPipeline pipeline = pipelines_.get(runtime->pipelineId);
		if (!pipeline)
			continue;
		pass.SetPipeline(pipeline);
		wgpu::BindGroup bindGroup = material.bindGroup;
		if (kind == eos::material::PassKind::Prepass && material.prepassBindGroup)
			bindGroup = material.prepassBindGroup;
		if (kind == eos::material::PassKind::Shadow && material.shadowBindGroup)
			bindGroup = material.shadowBindGroup;
		pass.SetBindGroup(2, bindGroup);
		const uint32_t reference =
			batch.stencilReference != UINT32_MAX ? batch.stencilReference : stateFor(material, kind).stencil.reference;
		pass.SetStencilReference(reference);
		const auto* slots = streamSlotsFor(material, kind, batch.featureMask);
		if (!slots)
			continue;
		bindVertexStreams(pass, mesh, *slots);
		pass.SetIndexBuffer(mesh.indexBuffer, wgpu::IndexFormat::Uint32);
		pass.DrawIndexed(mesh.indexCount, batch.instanceCount, 0, 0, batch.firstInstance);

		switch (kind) {
		case eos::material::PassKind::Shadow:
			++stats.shadowDraws;
			stats.shadowInstances += batch.instanceCount;
			break;
		case eos::material::PassKind::Prepass:
			++stats.draws;
			stats.instances += batch.instanceCount;
			++stats.prepassDraws;
			stats.prepassInstances += batch.instanceCount;
			break;
		case eos::material::PassKind::Forward:
		case eos::material::PassKind::Outline:
		case eos::material::PassKind::Overlay:
		case eos::material::PassKind::Eyebrow:
			++stats.draws;
			stats.instances += batch.instanceCount;
			++stats.forwardDraws;
			stats.forwardInstances += batch.instanceCount;
			break;
		default:
			break;
		}
		stats.bindGroups += 3;
		++stats.pipelineBinds;
	}
}

Result<void> Renderer::ensureEdgeGroupBuffer(uint32_t count) {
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
	// Both bind groups hold the old buffer handle.
	edgeBindGroup_ = {};
	edgeMaskBindGroup_ = {};
	return {};
}

Result<void> Renderer::ensureEdgeBindGroup(const wgpu::TextureView& mask) {
	if (!mask)
		return makeError("edge mask view is null", "eos.render");
	if (edgeBindGroup_ && edgeMaskView_.Get() == mask.Get())
		return {};
	edgeMaskView_ = mask;

	wgpu::BindGroupEntry entries[3]{};
	entries[0].binding = 0;
	entries[0].buffer = edgeParamsBuffer_;
	entries[0].size = sizeof(EdgeParams);
	entries[1].binding = 1;
	entries[1].textureView = edgeMaskView_;
	entries[2].binding = 2;
	entries[2].buffer = edgeGroupBuffer_;
	entries[2].size = wgpu::kWholeSize;

	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "edge bind group";
	descriptor.layout = edgeGroupLayout_;
	descriptor.entryCount = 3;
	descriptor.entries = entries;
	edgeBindGroup_ = device_.CreateBindGroup(&descriptor);
	if (!edgeBindGroup_)
		return makeError("failed to create the edge bind group", "eos.render");
	return {};
}

Result<void> Renderer::ensureEdgeMaskBindGroup(
	const wgpu::TextureView& depth,
	const wgpu::TextureView& normal,
	const wgpu::TextureView& id) {
	if (!depth || !normal || !id)
		return makeError("edge pass input view is null", "eos.render");
	if (edgeMaskBindGroup_ && edgeDepthView_.Get() == depth.Get() && edgeNormalView_.Get() == normal.Get() &&
		edgeIdView_.Get() == id.Get()) {
		return {};
	}

	edgeDepthView_ = depth;
	edgeNormalView_ = normal;
	edgeIdView_ = id;

	wgpu::BindGroupEntry entries[5]{};
	entries[0].binding = 0;
	entries[0].buffer = edgeParamsBuffer_;
	entries[0].size = sizeof(EdgeParams);
	entries[1].binding = 1;
	entries[1].textureView = edgeDepthView_;
	entries[2].binding = 2;
	entries[2].textureView = edgeNormalView_;
	entries[3].binding = 3;
	entries[3].textureView = edgeIdView_;
	entries[4].binding = 4;
	entries[4].buffer = edgeGroupBuffer_;
	entries[4].size = wgpu::kWholeSize;

	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "edge mask bind group";
	descriptor.layout = edgeMaskGroupLayout_;
	descriptor.entryCount = 5;
	descriptor.entries = entries;
	edgeMaskBindGroup_ = device_.CreateBindGroup(&descriptor);
	if (!edgeMaskBindGroup_)
		return makeError("failed to create the edge mask bind group", "eos.render");
	return {};
}

Result<void> Renderer::ensureBloomBindGroup(
	BloomBinding& binding,
	wgpu::BindGroupLayout layout,
	const wgpu::TextureView& source,
	uint32_t slot,
	const char* label) {
	if (!source)
		return makeError("bloom source view is null", "eos.render");
	if (binding.group && binding.source.Get() == source.Get())
		return {};
	binding.source = source;

	wgpu::BindGroupEntry entries[3]{};
	entries[0].binding = 0;
	entries[0].buffer = bloomParamsBuffer_;
	entries[0].offset = static_cast<uint64_t>(slot) * bloomParamsStride_;
	entries[0].size = sizeof(BloomParams);
	entries[1].binding = 1;
	entries[1].textureView = binding.source;
	entries[2].binding = 2;
	entries[2].sampler = hdrSampler_;

	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = label;
	descriptor.layout = layout;
	descriptor.entryCount = 3;
	descriptor.entries = entries;
	binding.group = device_.CreateBindGroup(&descriptor);
	if (!binding.group)
		return makeError("failed to create the bloom bind group", "eos.render");
	return {};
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

Result<void> Renderer::reloadMaterialPack(std::string_view json) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");

	auto library = eos::material::Library::fromJson(json);
	if (!library)
		return makeError(library.error().message, library.error().code);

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
	for (const RenderItem& item : preparedItems_) {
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
				mesh->featureMask, instance.specializations, materialVariantMaskFor(definition, kind));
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

		if (auto result = materials_.uploadUniform(material); !result)
			return result;
	}
	preparedRequirements_ = std::move(nextRequirements);
	reportedInvalidPairs_.clear();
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

void Renderer::shutdown() {
	pipelines_.clear();
	frameGraph_ = eos::render::FrameGraph{};
	viewBindGroup_ = {};
	objectBindGroup_ = {};
	outputParamsBindGroup_ = {};
	hdrBindGroup_ = {};
	hdrView_ = {};
	hdrSampler_ = {};
	viewBuffer_ = {};
	objectBuffer_ = {};
	outputBuffer_ = {};
	outputVertexModules_.clear();
	outputFragmentModules_.clear();
	prepassVertexModules_.clear();
	prepassFragmentModules_.clear();
	shadowVertexModules_.clear();
	shadowFragmentModules_.clear();
	viewLayout_ = {};
	passLayout_ = {};
	objectLayout_ = {};
	prepassMaterialLayout_ = {};
	shadowPipelineLayout_ = {};
	shadowArrayView_ = {};
	shadowCascadeViews_ = {};
	shadowPlaceholderView_ = {};
	shadowPlaceholderTexture_ = {};
	shadowCastingBindGroup_ = {};
	shadowSampler_ = {};
	shadowTexture_ = {};
	passParamsBuffer_ = {};
	passParamsBindGroup_ = {};
	passParamsStride_ = 0;
	passParamsOffsets_ = {};
	pipelineRegistry_ = PipelineRegistry{};
	outputGroup0Layout_ = {};
	outputGroup1Layout_ = {};
	prepassPipelineLayout_ = {};
	outputPipelineLayout_ = {};
	materialLibraries_.clear();
	definitions_.clear();
	outputLibrary_ = {};
	prepassLibrary_ = {};
	shadowLibrary_ = {};
	output_ = nullptr;
	prepass_ = nullptr;
	shadow_ = nullptr;
	outputPass_ = nullptr;
	prepassPass_ = nullptr;
	shadowPass_ = nullptr;
	prepassBatches_.clear();
	forwardDraws_.clear();
	shadowBatches_.clear();
	edgeGroups_.clear();
	edgeParamsBuffer_ = {};
	edgeGroupBuffer_ = {};
	edgeGroupCapacity_ = 0;
	edgeGroupData_.clear();
	edgeBindGroup_ = {};
	edgeMaskBindGroup_ = {};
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
	edgeGroupLayout_ = {};
	edgeMaskGroupLayout_ = {};
	edgePipelineLayout_ = {};
	edgeMaskPipelineLayout_ = {};
	edgeDepthView_ = {};
	edgeNormalView_ = {};
	edgeIdView_ = {};
	edgeMaskView_ = {};
	edgeVertexModules_.clear();
	edgeFragmentModules_.clear();
	edgeMaskVertexModules_.clear();
	edgeMaskFragmentModules_.clear();
	edgeLibrary_ = {};
	edgeMaskLibrary_ = {};
	edge_ = nullptr;
	edgePass_ = nullptr;
	edgeMask_ = nullptr;
	edgeMaskPass_ = nullptr;
	bloomDownVertexModules_.clear();
	bloomDownFragmentModules_.clear();
	bloomUpVertexModules_.clear();
	bloomUpFragmentModules_.clear();
	bloomDownLibrary_ = {};
	bloomUpLibrary_ = {};
	bloomDown_ = nullptr;
	bloomDownPass_ = nullptr;
	bloomUp_ = nullptr;
	bloomUpPass_ = nullptr;
	bloomDownGroupLayout_ = {};
	bloomUpGroupLayout_ = {};
	bloomDownPipelineLayout_ = {};
	bloomUpPipelineLayout_ = {};
	bloomParamsBuffer_ = {};
	bloomParamsStride_ = 0;
	bloomDownBindings_ = {};
	bloomUpBindings_ = {};
	preparedBloomDown_ = {};
	preparedBloomUp_ = {};
	preparedEdgeMask_ = {};
	requestedOutputFormats_.clear();
	meshes_.clear();
	materials_.clear();
	textureRegistry_.clear();
	prepassBatches_.clear();
	forwardDraws_.clear();
	renderItems_.clear();
	objectData_.clear();
	objectCapacity_ = 0;
	overrideValues_.clear();
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	stats_.reset();
	upload_ = {};
	queue_ = nullptr;
	device_ = nullptr;
}

} // namespace eos::render
