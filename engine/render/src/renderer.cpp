#include "eos/render/renderer.h"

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

[[nodiscard]] float materialFloatParameter(
	std::span<const std::byte> bytes,
	const eos::material::MaterialDesc& material,
	std::string_view name,
	float fallback) noexcept {
	for (const eos::material::ParameterDesc& parameter : material.parameters) {
		if (parameter.name != name || parameter.type != eos::material::ParameterType::Float ||
			parameter.size < sizeof(float) || static_cast<size_t>(parameter.offset) + sizeof(float) > bytes.size()) {
			continue;
		}
		float value = fallback;
		std::memcpy(&value, bytes.data() + parameter.offset, sizeof(value));
		return value;
	}
	return fallback;
}

// Specialization-driving parameters have one authoritative source: the final
// resolved parameter block. The convenience fields on MaterialInstance are only
// fallbacks for definitions that do not expose the parameter.
[[nodiscard]] uint32_t materialSpecializations(
	std::span<const std::byte> bytes,
	const eos::material::MaterialDesc& material,
	bool receiveShadowFallback) noexcept {
	uint32_t mask = 0;
	if (materialFloatParameter(bytes, material, "alphaCutoff", 0.0f) > 0.0f)
		mask |= eos::material::featureBit(eos::material::Feature::AlphaMask);
	const float receive = materialFloatParameter(bytes, material, "receiveShadow", receiveShadowFallback ? 1.0f : 0.0f);
	if (receive > 0.5f)
		mask |= eos::material::featureBit(eos::material::Feature::ShadowReceive);
	return mask;
}

[[nodiscard]] uint64_t materialUniformSize(const eos::material::MaterialDesc& material) noexcept {
	uint64_t size = 0;
	for (const eos::material::BindingDesc& binding : material.bindings) {
		if (binding.group == 2 && binding.kind == eos::material::BindingKind::UniformBuffer)
			size = std::max(size, binding.minBindingSize);
	}
	return std::max<uint64_t>(size, sizeof(eos::math::Vec4f));
}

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

[[nodiscard]] bool isQualcomm24BitDepthPath(const eos::gpu::Capabilities& capabilities) {
	// Native D3D12 keys on the ACPI vendor id Dawn uses for its own Qualcomm
	// workaround. Android Vulkan reports 0x5143 for Adreno but keeps the
	// 32-bit path. The web backend does not reliably report a backend type, so
	// it keys on the vendor string instead.
	if (capabilities.backend == wgpu::BackendType::D3D12)
		return capabilities.adapterVendorID == 0x4D4F4351;
	const bool webBackend =
		capabilities.backend == wgpu::BackendType::Undefined || capabilities.backend == wgpu::BackendType::WebGPU;
	if (!webBackend)
		return false;
	std::string vendor = capabilities.adapterVendor;
	std::transform(vendor.begin(), vendor.end(), vendor.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return vendor.find("qualcomm") != std::string::npos;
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
	return materialSpecializations(bytes, material, receiveShadowFallback);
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

wgpu::TextureFormat Renderer::selectForwardDepthStencil(const eos::gpu::Capabilities& capabilities) noexcept {
	// Qualcomm D3D12 (and the same vendor on the web, where the backend type is
	// not reliable) uses the portable 24-bit depth-stencil format.
	if (isQualcomm24BitDepthPath(capabilities))
		return wgpu::TextureFormat::Depth24PlusStencil8;
	if (capabilities.depth32FloatStencil8)
		return wgpu::TextureFormat::Depth32FloatStencil8;
	return wgpu::TextureFormat::Depth24PlusStencil8;
}

namespace {

[[nodiscard]] std::optional<std::vector<std::byte>>
encodeParameter(const eos::material::ParameterDesc& parameter, const MaterialParameterValue& value) {
	const auto write = [&](const auto& typed) -> std::optional<std::vector<std::byte>> {
		if (parameter.size < sizeof(typed))
			return std::nullopt;
		std::vector<std::byte> bytes(parameter.size, std::byte{0});
		std::memcpy(bytes.data(), &typed, sizeof(typed));
		return bytes;
	};

	switch (parameter.type) {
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
		const auto bytes = encodeParameter(*description, parameter.value);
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
	depthStencilFormat_ = Renderer::selectForwardDepthStencil(capabilities_);
	EOS_LOG_INFO(
		kLogger,
		"forward depth-stencil: format={} 32-bit-depth={} depth32float-stencil8-feature={}",
		static_cast<uint32_t>(depthStencilFormat_),
		uses32BitDepth(),
		capabilities_.depth32FloatStencil8);
	upload_ = eos::gpu::UploadRing(queue_, &stats_);
	frameGraph_ = eos::render::FrameGraph(device_);

	auto outputLibrary = eos::material::Library::fromJson(config.outputJson);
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

	auto prepassLibrary = eos::material::Library::fromJson(config.prepassJson);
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

	if (config.shadowJson.empty())
		return makeError("renderer config has no shadow pack", "eos.render");
	auto shadowLibrary = eos::material::Library::fromJson(config.shadowJson);
	if (!shadowLibrary)
		return makeError(shadowLibrary.error().message, shadowLibrary.error().code);
	shadowLibrary_ = std::move(*shadowLibrary);
	shadow_ = shadowLibrary_.find(config.shadowName);
	if (shadow_ == nullptr || shadow_->passes.empty())
		return makeError("shadow pack is missing the requested material or pass", "eos.render");
	shadowPass_ = &shadow_->passes.front();
	if (shadowPass_->variants.empty())
		return makeError("shadow pass has no variant", "eos.render");

	if (!config.edgeJson.empty()) {
		auto edgeLibrary = eos::material::Library::fromJson(config.edgeJson);
		if (!edgeLibrary)
			return makeError(edgeLibrary.error().message, edgeLibrary.error().code);
		edgeLibrary_ = std::move(*edgeLibrary);
		edge_ = edgeLibrary_.find(config.edgeName);
		if (edge_ == nullptr || edge_->passes.empty())
			return makeError("edge pack is missing the requested material or pass", "eos.render");
		edgePass_ = &edge_->passes.front();
		if (edgePass_->variants.empty())
			return makeError("edge pass has no variant", "eos.render");

		if (config.edgeMaskJson.empty())
			return makeError("edge pass requires an edge mask pack", "eos.render");
		auto edgeMaskLibrary = eos::material::Library::fromJson(config.edgeMaskJson);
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
	if (auto result = ensureMorphBuffer(1); !result)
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

	for (const MaterialPackSource& source : config.materialPacks) {
		if (source.name.empty())
			return makeError("material pack source has no name", "eos.render");
		auto library = eos::material::Library::fromJson(source.json);
		if (!library)
			return makeError(library.error().message, library.error().code);
		if (library->name() != source.name) {
			return makeError(
				"material pack name mismatch: source '" + source.name + "' contains '" + std::string(library->name()) +
					"'",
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
			definitions_.push_back(std::move(*definition));
		}
	}
	if (definitions_.empty())
		return makeError("no material definitions were loaded", "eos.render");
	return {};
}

Result<Renderer::MaterialDefinition>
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

const eos::material::PassDesc* Renderer::forwardPass(const MaterialDefinition& definition) const noexcept {
	return definition.desc != nullptr ? definition.desc->findForwardPass() : nullptr;
}

const eos::material::PassDesc* Renderer::prepassPass(const MaterialDefinition& definition) const noexcept {
	return definition.desc != nullptr ? definition.desc->findPass(eos::material::PassKind::Prepass) : nullptr;
}

const Renderer::CompiledVariant* Renderer::PassModules::find(uint32_t featureMask) const noexcept {
	const auto found = std::lower_bound(
		variants.begin(), variants.end(), featureMask, [](const CompiledVariant& variant, uint32_t mask) {
			return variant.featureMask < mask;
		});
	if (found == variants.end() || found->featureMask != featureMask)
		return nullptr;
	return &*found;
}

uint32_t Renderer::passIndex(const MaterialDefinition& definition, eos::material::PassKind kind) const noexcept {
	for (uint32_t index = 0; index < definition.passes.size(); ++index) {
		if (definition.passes[index].desc != nullptr && definition.passes[index].desc->kind == kind)
			return index;
	}
	return UINT32_MAX;
}

Renderer::MaterialInstance
Renderer::resolveInstanceState(const MaterialDefinition& definition, MaterialInstance material) {
	const eos::material::PassDesc* forward = definition.desc->findForwardPass();
	if (forward != nullptr)
		material.renderState = forward->renderState;
	if (material.overrideBlend) {
		material.renderState.blend = material.blend;
		// Content-driven BLEND uses the safe default: depth-test against opaque
		// geometry but do not write depth. transparentWithZWrite keeps depth
		// writes, matching VRM's material variant.
		if (material.blend != eos::material::BlendMode::Opaque) {
			material.renderState.depthWrite = material.transparentWithZWrite;
			material.renderState.depthTest = true;
		}
	}

	const eos::material::PassDesc* prepass = definition.desc->findPass(eos::material::PassKind::Prepass);
	material.prepassState = prepass != nullptr ? prepass->renderState : material.renderState;
	if (material.overrideBlend) {
		material.prepassState.blend = material.blend;
		if (material.blend != eos::material::BlendMode::Opaque)
			material.prepassState.depthWrite = material.transparentWithZWrite;
	}

	const eos::material::PassDesc* shadow = definition.desc->findPass(eos::material::PassKind::Shadow);
	material.shadowState = shadow != nullptr ? shadow->renderState : material.prepassState;

	// Stencil is forward-only. A material that writes stencil in its forward
	// pass still needs a stencil-free shared prepass and shadow pass.
	material.prepassState.stencil = {};
	material.shadowState.stencil = {};

	const eos::material::PassDesc* outline = definition.desc->findPass(eos::material::PassKind::Outline);
	if (outline != nullptr)
		material.outlineState = outline->renderState;
	if (outline != nullptr && material.overrideBlend && material.blend != eos::material::BlendMode::Opaque) {
		// A blended object's hull must blend exactly like its surface. Keeping
		// the authored cull and queue offset is intentional.
		material.outlineState.blend = material.renderState.blend;
		material.outlineState.depthWrite = material.renderState.depthWrite;
	}
	const eos::material::PassDesc* overlay = definition.desc->findPass(eos::material::PassKind::Overlay);
	if (overlay != nullptr)
		material.overlayState = overlay->renderState;
	const eos::material::PassDesc* eyebrow = definition.desc->findPass(eos::material::PassKind::Eyebrow);
	if (eyebrow != nullptr)
		material.eyebrowState = eyebrow->renderState;

	material.renderState.cull =
		resolvePassCull(material.doubleSided, eos::material::PassKind::Forward, material.renderState.cull);
	material.prepassState.cull =
		resolvePassCull(material.doubleSided, eos::material::PassKind::Prepass, material.prepassState.cull);
	material.shadowState.cull =
		resolvePassCull(material.doubleSided, eos::material::PassKind::Shadow, material.shadowState.cull);
	material.outlineState.cull =
		resolvePassCull(material.doubleSided, eos::material::PassKind::Outline, material.outlineState.cull);
	material.overlayState.cull =
		resolvePassCull(material.doubleSided, eos::material::PassKind::Overlay, material.overlayState.cull);
	material.eyebrowState.cull =
		resolvePassCull(material.doubleSided, eos::material::PassKind::Eyebrow, material.eyebrowState.cull);
	return material;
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

Result<void> Renderer::ensureMorphBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= morphCapacity_ && morphBuffer_)
		return {};
	const uint64_t maxBytes = capabilities_.maxStorageBufferBindingSize;
	const uint64_t maxEntries = maxBytes / sizeof(MorphDeltaVertex);
	if (required > maxEntries)
		return makeError("morph delta data exceeds the storage buffer binding limit", "eos.render");
	const uint32_t capacity = static_cast<uint32_t>(
		std::min<uint64_t>(static_cast<uint64_t>(std::max(required, morphCapacity_ * 2)), maxEntries));
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "morph deltas";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(MorphDeltaVertex);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	morphBuffer_ = device_.CreateBuffer(&descriptor);
	if (!morphBuffer_)
		return makeError("failed to grow the morph delta buffer", "eos.render");
	morphCapacity_ = capacity;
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
	if (!objectLayout_ || !objectBuffer_ || !skinBuffer_ || !morphBuffer_ || !morphWeightBuffer_ || !characterBuffer_ ||
		!instanceIndexBuffer_) {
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
	entries[2].buffer = morphBuffer_;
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

Renderer::MaterialTextureGuard::~MaterialTextureGuard() {
	if (renderer == nullptr)
		return;
	for (const TextureHandle handle : handles)
		(void)renderer->releaseTexture(handle);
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

bool Renderer::meshAlive(uint32_t index) const noexcept { return index < meshes_.size() && meshAlive_[index] != 0; }

bool Renderer::materialAlive(uint32_t index) const noexcept {
	return index < materials_.size() && materialAlive_[index] != 0;
}

Renderer::Mesh* Renderer::findMesh(MeshHandle handle) noexcept {
	if (!handle || handle.index >= meshes_.size() || meshAlive_[handle.index] == 0 ||
		meshGenerations_[handle.index] != handle.generation) {
		return nullptr;
	}
	return &meshes_[handle.index];
}

const Renderer::Mesh* Renderer::findMesh(MeshHandle handle) const noexcept {
	if (!handle || handle.index >= meshes_.size() || meshAlive_[handle.index] == 0 ||
		meshGenerations_[handle.index] != handle.generation) {
		return nullptr;
	}
	return &meshes_[handle.index];
}

Renderer::MaterialInstance* Renderer::findMaterial(MaterialHandle handle) noexcept {
	if (!handle || handle.index >= materials_.size() || materialAlive_[handle.index] == 0 ||
		materialGenerations_[handle.index] != handle.generation) {
		return nullptr;
	}
	return &materials_[handle.index];
}

const Renderer::MaterialInstance* Renderer::findMaterial(MaterialHandle handle) const noexcept {
	if (!handle || handle.index >= materials_.size() || materialAlive_[handle.index] == 0 ||
		materialGenerations_[handle.index] != handle.generation) {
		return nullptr;
	}
	return &materials_[handle.index];
}

Result<TextureHandle> Renderer::addTexture(const MaterialTexture& texture) { return textureRegistry_.add(texture); }

Result<void> Renderer::retainTexture(TextureHandle handle) { return textureRegistry_.retain(handle); }

Result<void> Renderer::releaseTexture(TextureHandle handle) { return textureRegistry_.release(handle); }

Result<void> Renderer::destroyTexture(TextureHandle handle) { return textureRegistry_.release(handle); }

uint32_t Renderer::textureRefCount(TextureHandle handle) const noexcept { return textureRegistry_.refCount(handle); }

void Renderer::releaseMaterialTextures(MaterialInstance& material) {
	for (const MaterialTextureRef& ref : material.textures) {
		if (ref.handle)
			(void)textureRegistry_.release(ref.handle);
	}
	material.textures.clear();
}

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
	const size_t vertexCount = desc.positions.size();
	if (vertexCount == 0 || desc.indices.empty())
		return makeError("mesh has no vertices or indices", "eos.render");

	const auto validateCount = [&](size_t count, const char* name) -> Result<void> {
		if (count != 0 && count != vertexCount)
			return makeError(std::string("mesh ") + name + " count does not match positions", "eos.render");
		return {};
	};
	if (auto result = validateCount(desc.normals.size(), "normal"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.tangents.size(), "tangent"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.uvs.size(), "uv"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.uv1s.size(), "uv1"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.colors.size(), "color"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.outlineNormals.size(), "outline normal"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.joints.size(), "joint"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.weights.size(), "weight"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateMeshDeformationAttributes(!desc.joints.empty(), !desc.weights.empty()); !result)
		return makeError(result.error().message, result.error().code);
	for (const MorphTargetDesc& target : desc.morphTargets) {
		if (target.positions.size() != vertexCount)
			return makeError("morph target position count does not match positions", "eos.render");
		if (!target.normals.empty() && target.normals.size() != vertexCount)
			return makeError("morph target normal count does not match positions", "eos.render");
		if (!target.tangents.empty() && target.tangents.size() != vertexCount)
			return makeError("morph target tangent count does not match positions", "eos.render");
	}

	Mesh mesh;
	mesh.name = std::string(desc.name);
	if (!desc.joints.empty() && !desc.weights.empty()) {
		mesh.featureMask |= eos::material::featureBit(eos::material::Feature::Skinning);
		for (const std::array<uint16_t, 4>& joint : desc.joints)
			for (const uint16_t index : joint)
				mesh.maxJointIndex = std::max(mesh.maxJointIndex, static_cast<uint32_t>(index));
	}
	if (!desc.morphTargets.empty())
		mesh.featureMask |= eos::material::featureBit(eos::material::Feature::Morph);
	const auto createStream = [&](uint32_t stream, const void* data, size_t bytes, uint32_t stride) -> Result<void> {
		auto buffer =
			createBuffer(device_, bytes, wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst, "mesh vertex stream");
		if (!buffer)
			return makeError(buffer.error().message, buffer.error().code);
		if (auto result = upload_.write(*buffer, 0, data, bytes); !result)
			return makeError(result.error().message, result.error().code);
		mesh.streams[stream].buffer = *buffer;
		mesh.streams[stream].stride = stride;
		mesh.streams[stream].count = static_cast<uint32_t>(vertexCount);
		return {};
	};

	if (auto result = createStream(0, desc.positions.data(), desc.positions.size_bytes(), kPositionStreamStride);
		!result)
		return makeError(result.error().message, result.error().code);

	{
		std::vector<MeshStream1Vertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.normals.empty())
				data[index].normal = desc.normals[index];
			if (!desc.tangents.empty())
				data[index].tangent = desc.tangents[index];
			if (!desc.uvs.empty())
				data[index].uv = desc.uvs[index];
			if (!desc.uv1s.empty())
				data[index].uv1 = desc.uv1s[index];
		}
		if (auto result = createStream(1, data.data(), data.size() * sizeof(MeshStream1Vertex), kAttributeStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}

	if (!desc.joints.empty() || !desc.weights.empty()) {
		std::vector<MeshStream2Vertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.joints.empty())
				data[index].joints = desc.joints[index];
			if (!desc.weights.empty())
				data[index].weights = desc.weights[index];
		}
		if (auto result = createStream(2, data.data(), data.size() * sizeof(MeshStream2Vertex), kSkinStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}

	if (!desc.outlineNormals.empty() || !desc.colors.empty()) {
		std::vector<MeshStream3Vertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.outlineNormals.empty())
				data[index].outlineNormal = desc.outlineNormals[index];
			if (!desc.colors.empty())
				data[index].color = desc.colors[index];
		}
		if (auto result = createStream(3, data.data(), data.size() * sizeof(MeshStream3Vertex), kOutlineStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}

	{
		auto buffer = createBuffer(
			device_, desc.indices.size_bytes(), wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst, "mesh indices");
		if (!buffer)
			return makeError(buffer.error().message, buffer.error().code);
		if (auto result = upload_.write(*buffer, 0, desc.indices.data(), desc.indices.size_bytes()); !result)
			return makeError(result.error().message, result.error().code);
		mesh.indexBuffer = *buffer;
	}
	mesh.indexCount = static_cast<uint32_t>(desc.indices.size());
	if (desc.submeshes.empty()) {
		mesh.submeshes.push_back({0, mesh.indexCount, UINT32_MAX});
	} else {
		for (const MeshSubmesh& submesh : desc.submeshes) {
			if (submesh.firstIndex > mesh.indexCount || submesh.indexCount > mesh.indexCount - submesh.firstIndex)
				return makeError("mesh submesh range is outside the index buffer", "eos.render");
			mesh.submeshes.push_back(submesh);
		}
	}

	mesh.bounds = eos::math::AABB::empty();
	for (const eos::math::Vec3f& position : desc.positions)
		mesh.bounds = mesh.bounds.merged({position, position});

	if (!desc.morphTargets.empty()) {
		mesh.morphVertexCount = static_cast<uint32_t>(vertexCount);
		mesh.morphTargetCount = static_cast<uint32_t>(desc.morphTargets.size());
		mesh.morphWeights.assign(mesh.morphTargetCount, 0.0f);
		const size_t copyCount = std::min(mesh.morphWeights.size(), desc.morphWeights.size());
		std::copy_n(desc.morphWeights.begin(), copyCount, mesh.morphWeights.begin());
		const size_t added = static_cast<size_t>(mesh.morphTargetCount) * vertexCount;
		const size_t previousSize = morphData_.size();
		const auto previousFreeRanges = freeMorphRanges_;
		size_t offset = previousSize;
		bool reusedRange = false;
		for (size_t rangeIndex = 0; rangeIndex < freeMorphRanges_.size(); ++rangeIndex) {
			MorphRange& range = freeMorphRanges_[rangeIndex];
			if (range.count < added)
				continue;
			offset = range.offset;
			reusedRange = true;
			if (range.count == added) {
				freeMorphRanges_.erase(freeMorphRanges_.begin() + static_cast<std::ptrdiff_t>(rangeIndex));
			} else {
				range.offset += added;
				range.count -= added;
			}
			break;
		}
		if (!reusedRange)
			morphData_.resize(previousSize + added);
		mesh.morphOffset = static_cast<uint32_t>(offset);
		const uint64_t requiredBytes = static_cast<uint64_t>(morphData_.size()) * sizeof(MorphDeltaVertex);
		if (requiredBytes > capabilities_.maxStorageBufferBindingSize) {
			morphData_.resize(previousSize);
			freeMorphRanges_ = previousFreeRanges;
			return makeError("mesh morph deltas exceed the storage buffer binding limit", "eos.render");
		}
		for (size_t target = 0; target < desc.morphTargets.size(); ++target) {
			const MorphTargetDesc& source = desc.morphTargets[target];
			for (size_t vertex = 0; vertex < vertexCount; ++vertex) {
				MorphDeltaVertex& delta = morphData_[offset + target * vertexCount + vertex];
				delta = {};
				delta.position = {source.positions[vertex], 0.0f};
				if (!source.normals.empty())
					delta.normal = {source.normals[vertex], 0.0f};
				if (!source.tangents.empty())
					delta.tangent = {source.tangents[vertex], 0.0f};
			}
		}
		const uint32_t previousMorphCapacity = morphCapacity_;
		const bool hadMorphBuffer = static_cast<bool>(morphBuffer_);
		if (auto result = ensureMorphBuffer(static_cast<uint32_t>(morphData_.size())); !result) {
			morphData_.resize(previousSize);
			freeMorphRanges_ = previousFreeRanges;
			return makeError(result.error().message, result.error().code);
		}
		const bool fullUpload = !hadMorphBuffer || morphCapacity_ != previousMorphCapacity;
		const size_t uploadOffset = fullUpload ? 0 : offset * sizeof(MorphDeltaVertex);
		const size_t uploadCount = fullUpload ? morphData_.size() : added;
		const MorphDeltaVertex* uploadData = morphData_.data() + (fullUpload ? 0 : offset);
		if (auto result = upload_.write(morphBuffer_, uploadOffset, uploadData, uploadCount * sizeof(MorphDeltaVertex));
			!result) {
			morphData_.resize(previousSize);
			freeMorphRanges_ = previousFreeRanges;
			return makeError(result.error().message, result.error().code);
		}
	}

	if (auto result = ensureDefaultVertexBuffer(static_cast<uint32_t>(vertexCount)); !result)
		return makeError(result.error().message, result.error().code);

	uint32_t slot = UINT32_MAX;
	if (!freeMeshes_.empty()) {
		slot = freeMeshes_.back();
		freeMeshes_.pop_back();
		meshes_[slot] = std::move(mesh);
		meshAlive_[slot] = 1;
	} else {
		slot = static_cast<uint32_t>(meshes_.size());
		meshes_.push_back(std::move(mesh));
		meshGenerations_.push_back(1);
		meshAlive_.push_back(1);
	}
	return MeshHandle{slot, meshGenerations_[slot]};
}

Result<void> Renderer::destroyMesh(MeshHandle handle) {
	if (!handle || handle.index >= meshes_.size() || meshAlive_[handle.index] == 0 ||
		meshGenerations_[handle.index] != handle.generation) {
		return makeError("invalid mesh handle", "eos.render");
	}
	const Mesh& destroyed = meshes_[handle.index];
	const size_t morphCount =
		static_cast<size_t>(destroyed.morphTargetCount) * static_cast<size_t>(destroyed.morphVertexCount);
	if (morphCount != 0) {
		freeMorphRanges_.push_back({destroyed.morphOffset, morphCount});
		std::sort(freeMorphRanges_.begin(), freeMorphRanges_.end(), [](const MorphRange& a, const MorphRange& b) {
			return a.offset < b.offset;
		});
		for (size_t range = 1; range < freeMorphRanges_.size();) {
			MorphRange& previous = freeMorphRanges_[range - 1];
			const MorphRange& current = freeMorphRanges_[range];
			if (previous.offset + previous.count == current.offset) {
				previous.count += current.count;
				freeMorphRanges_.erase(freeMorphRanges_.begin() + static_cast<std::ptrdiff_t>(range));
			} else {
				++range;
			}
		}
		while (!freeMorphRanges_.empty() &&
			   freeMorphRanges_.back().offset + freeMorphRanges_.back().count == morphData_.size()) {
			morphData_.resize(freeMorphRanges_.back().offset);
			freeMorphRanges_.pop_back();
		}
	}
	meshes_[handle.index] = Mesh{};
	meshAlive_[handle.index] = 0;
	meshGenerations_[handle.index] = meshGenerations_[handle.index] == 0 ? 1 : meshGenerations_[handle.index] + 1;
	freeMeshes_.push_back(handle.index);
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
	const uint32_t index = passIndex(definition, kind);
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

	uint32_t definitionIndex = 0;
	if (!desc.definition.empty()) {
		bool found = false;
		for (uint32_t index = 0; index < definitions_.size(); ++index) {
			if (definitions_[index].name == desc.definition) {
				definitionIndex = index;
				found = true;
				break;
			}
		}
		if (!found)
			return makeError("material definition '" + desc.definition + "' was not loaded", "eos.render");
	}
	const MaterialDefinition& definition = definitions_[definitionIndex];
	const eos::material::PassDesc* forward = forwardPass(definition);
	const uint32_t forwardIndex = passIndex(definition, eos::material::PassKind::Forward);
	if (forward == nullptr || forwardIndex == UINT32_MAX)
		return makeError("material definition '" + definition.name + "' has no forward pass", "eos.render");

	ShadowFlags shadowFlags = resolveShadowFlags(*definition.desc, desc);
	if (desc.overrideBlend && desc.blend != eos::material::BlendMode::Opaque && !desc.castShadow.has_value())
		shadowFlags.cast = false;
	MaterialInstance material;
	material.definition = definitionIndex;
	material.queueOffset = desc.queueOffset;
	material.doubleSided = desc.doubleSided;
	material.castShadow = shadowFlags.cast;
	material.receiveShadow = shadowFlags.receive;
	material.selfShadow = shadowFlags.self;
	material.castShadowOverride = desc.castShadow;
	material.receiveShadowOverride = desc.receiveShadow;
	material.selfShadowOverride = desc.selfShadow;
	material.overrideBlend = desc.overrideBlend;
	material.transparentWithZWrite = desc.transparentWithZWrite;
	material.blend = desc.overrideBlend ? desc.blend : eos::material::BlendMode::Opaque;
	material.baseColor = desc.baseColor;
	material = resolveInstanceState(definition, std::move(material));

	material.uniformSize = materialUniformSize(*definition.desc);
	{
		wgpu::BufferDescriptor bufferDescriptor{};
		bufferDescriptor.label = "material params";
		bufferDescriptor.size = material.uniformSize;
		bufferDescriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
		material.uniformBuffer = device_.CreateBuffer(&bufferDescriptor);
		if (!material.uniformBuffer)
			return makeError("failed to create material uniform buffer", "eos.render");
	}
	{
		eos::material::ParameterBlock parameters(*definition.desc);
		if (parameters.find("baseColor") != nullptr)
			(void)parameters.set("baseColor", desc.baseColor);
		if (parameters.find("alphaCutoff") != nullptr)
			(void)parameters.set("alphaCutoff", desc.alphaCutoff);
		if (auto result = applyMaterialParameters(desc.parameters, parameters); !result)
			return makeError(result.error().message, result.error().code);
		if (parameters.find("receiveShadow") != nullptr)
			(void)parameters.set("receiveShadow", shadowFlags.receive ? 1.0f : 0.0f);
		if (parameters.find("selfShadow") != nullptr)
			(void)parameters.set("selfShadow", shadowFlags.self ? 1.0f : 0.0f);
		material.parameters = parameters.bytes();
		const eos::material::PassDesc* outlinePass = definition.desc->findPass(eos::material::PassKind::Outline);
		material.hasOutline = outlinePass != nullptr;
		if (outlinePass != nullptr) {
			material.outlineEnableParameter = outlinePass->enableParameter;
			// An omitted enable attribute is an unconditional pass, so treat it
			// as enabled without inventing a material parameter.
			material.outlineWidth =
				material.outlineEnableParameter.empty()
					? 1.0f
					: materialFloatParameter(
						  material.parameters, *definition.desc, material.outlineEnableParameter, 0.0f);
		}
		material.specializations =
			materialSpecializations(material.parameters, *definition.desc, material.receiveShadow);
	}

	MaterialTextureGuard textureGuard{this, {}};
	for (const MaterialTexture& texture : desc.textures) {
		if (texture.name.empty())
			return makeError("material texture has no binding name", "eos.render");
		const eos::material::BindingDesc* binding = findBinding(*definition.desc, 2, texture.name);
		if (binding == nullptr) {
			return makeError(
				"material definition '" + definition.name + "' has no texture binding '" + std::string(texture.name) +
					"'",
				"eos.render");
		}
		MaterialTexture effective = texture;
		if (binding->semantic == "ramp")
			effective.srgb = false;
		auto handle = textureRegistry_.add(effective);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		material.textures.push_back({std::string(texture.name), textureRegistry_.view(*handle), *handle});
		textureGuard.handles.push_back(*handle);
	}
	for (const MaterialTextureBinding& texture : desc.textureHandles) {
		if (texture.name.empty())
			return makeError("material texture binding has no name", "eos.render");
		const eos::material::BindingDesc* binding = findBinding(*definition.desc, 2, texture.name);
		if (binding == nullptr) {
			return makeError(
				"material definition '" + definition.name + "' has no texture binding '" + std::string(texture.name) +
					"'",
				"eos.render");
		}
		if (auto result = textureRegistry_.retain(texture.texture); !result)
			return makeError("material references an invalid texture handle", "eos.render");
		material.textures.push_back(
			{std::string(texture.name), textureRegistry_.view(texture.texture), texture.texture});
		textureGuard.handles.push_back(texture.texture);
	}
	for (const eos::material::BindingDesc& binding : definition.desc->bindings) {
		if (binding.group != 2 || binding.kind != eos::material::BindingKind::Texture)
			continue;
		const auto found =
			std::find_if(material.textures.begin(), material.textures.end(), [&](const MaterialTextureRef& resource) {
				return resource.name == binding.name;
			});
		if (found != material.textures.end())
			continue;
		if (binding.semantic.empty()) {
			return makeError(
				"material definition '" + definition.name + "' requires texture '" + binding.name +
					"' or a semantic default",
				"eos.render");
		}
		auto defaulted = ensureDefaultTexture(binding.semantic);
		if (!defaulted)
			return makeError(defaulted.error().message, defaulted.error().code);
		material.textures.push_back({std::string(binding.name), (*defaulted)->view, TextureHandle{}});
	}

	for (const MaterialSampler& sampler : desc.samplers) {
		if (sampler.name.empty())
			return makeError("material sampler has no binding name", "eos.render");
		const eos::material::BindingDesc* binding = findBinding(*definition.desc, 2, sampler.name);
		if (binding == nullptr || binding->kind != eos::material::BindingKind::Sampler) {
			return makeError(
				"material definition '" + definition.name + "' has no sampler binding '" + std::string(sampler.name) +
					"'",
				"eos.render");
		}
		auto created = getSampler(sampler, binding->samplerType);
		if (!created)
			return makeError(created.error().message, created.error().code);
		material.samplers.push_back({std::string(sampler.name), *created});
	}
	for (const eos::material::BindingDesc& binding : definition.desc->bindings) {
		if (binding.group != 2 || binding.kind != eos::material::BindingKind::Sampler)
			continue;
		const auto found =
			std::find_if(material.samplers.begin(), material.samplers.end(), [&](const SamplerResource& resource) {
				return resource.name == binding.name;
			});
		if (found != material.samplers.end())
			continue;
		auto created = getDefaultSampler(binding.name, binding.samplerType);
		if (!created)
			return makeError(created.error().message, created.error().code);
		material.samplers.push_back({binding.name, *created});
	}

	if (auto result = uploadMaterialUniform(material); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = bindMaterial(material); !result)
		return makeError(result.error().message, result.error().code);

	textureGuard.release();
	uint32_t materialIndex = UINT32_MAX;
	if (!freeMaterials_.empty()) {
		materialIndex = freeMaterials_.back();
		freeMaterials_.pop_back();
		materials_[materialIndex] = std::move(material);
		materialAlive_[materialIndex] = 1;
	} else {
		materialIndex = static_cast<uint32_t>(materials_.size());
		materials_.push_back(std::move(material));
		materialGenerations_.push_back(1);
		materialAlive_.push_back(1);
	}
	return MaterialHandle{materialIndex, materialGenerations_[materialIndex]};
}

Result<void> Renderer::destroyMaterial(MaterialHandle handle) {
	MaterialInstance* material = findMaterial(handle);
	if (material == nullptr)
		return makeError("invalid material handle", "eos.render");
	releaseMaterialTextures(*material);
	*material = MaterialInstance{};
	materialAlive_[handle.index] = 0;
	materialGenerations_[handle.index] =
		materialGenerations_[handle.index] == 0 ? 1 : materialGenerations_[handle.index] + 1;
	freeMaterials_.push_back(handle.index);
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	preparedRequirements_.clear();
	return {};
}

Result<void> Renderer::createTexture(const MaterialTexture& texture, TextureResource& out) {
	if (texture.levels.empty() || texture.levels.front().data == nullptr || texture.levels.front().width == 0 ||
		texture.levels.front().height == 0) {
		return makeError("material texture has no base level", "eos.render");
	}

	const uint32_t width = texture.levels.front().width;
	const uint32_t height = texture.levels.front().height;
	for (uint32_t index = 0; index < texture.levels.size(); ++index) {
		const TextureLevelView& level = texture.levels[index];
		const uint32_t expectedWidth = std::max(1u, width >> index);
		const uint32_t expectedHeight = std::max(1u, height >> index);
		if (level.data == nullptr || level.width != expectedWidth || level.height != expectedHeight)
			return makeError("invalid material mip chain", "eos.render");
	}

	wgpu::TextureDescriptor descriptor{};
	descriptor.label = "material texture";
	descriptor.size = {width, height, 1};
	descriptor.mipLevelCount = static_cast<uint32_t>(texture.levels.size());
	descriptor.format = texture.srgb ? wgpu::TextureFormat::RGBA8UnormSrgb : wgpu::TextureFormat::RGBA8Unorm;
	descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
	out.texture = device_.CreateTexture(&descriptor);
	if (!out.texture)
		return makeError("failed to create material texture", "eos.render");
	out.view = out.texture.CreateView();
	out.name = std::string(texture.name);

	for (uint32_t index = 0; index < texture.levels.size(); ++index) {
		const TextureLevelView& level = texture.levels[index];
		wgpu::TexelCopyTextureInfo destination{};
		destination.texture = out.texture;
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
	return {};
}

Result<wgpu::Sampler> Renderer::getSampler(const MaterialSampler& sampler, wgpu::SamplerBindingType type) {
	SamplerKey key;
	key.addressU = sampler.addressU;
	key.addressV = sampler.addressV;
	key.addressW = sampler.addressW;
	key.magFilter = sampler.magFilter;
	key.minFilter = sampler.minFilter;
	key.mipmapFilter = sampler.mipmapFilter;
	key.maxAnisotropy = sampler.maxAnisotropy;
	key.compare = sampler.compare;
	if (type != wgpu::SamplerBindingType::Comparison && key.compare != wgpu::CompareFunction::Undefined)
		return makeError("a comparison sampler is bound to a non-comparison binding", "eos.render");
	if (type == wgpu::SamplerBindingType::Comparison && key.compare == wgpu::CompareFunction::Undefined)
		key.compare = wgpu::CompareFunction::LessEqual;
	if (type == wgpu::SamplerBindingType::NonFiltering) {
		key.magFilter = wgpu::FilterMode::Nearest;
		key.minFilter = wgpu::FilterMode::Nearest;
		key.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
	}

	for (const auto& entry : samplerCache_) {
		if (entry.first == key)
			return entry.second;
	}

	wgpu::SamplerDescriptor descriptor{};
	descriptor.label = "material sampler";
	descriptor.addressModeU = key.addressU;
	descriptor.addressModeV = key.addressV;
	descriptor.addressModeW = key.addressW;
	descriptor.magFilter = key.magFilter;
	descriptor.minFilter = key.minFilter;
	descriptor.mipmapFilter = key.mipmapFilter;
	descriptor.maxAnisotropy = key.maxAnisotropy;
	descriptor.compare = key.compare;
	wgpu::Sampler created = device_.CreateSampler(&descriptor);
	if (!created)
		return makeError("failed to create material sampler", "eos.render");
	samplerCache_.push_back({key, created});
	return created;
}

Result<wgpu::Sampler> Renderer::getDefaultSampler(std::string_view name, wgpu::SamplerBindingType type) {
	MaterialSampler sampler;
	if (name == "rampSampler") {
		sampler.addressU = wgpu::AddressMode::ClampToEdge;
		sampler.addressV = wgpu::AddressMode::ClampToEdge;
		sampler.addressW = wgpu::AddressMode::ClampToEdge;
		sampler.magFilter = wgpu::FilterMode::Nearest;
		sampler.minFilter = wgpu::FilterMode::Nearest;
		sampler.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
	}
	if (type == wgpu::SamplerBindingType::Comparison)
		sampler.compare = wgpu::CompareFunction::LessEqual;
	return getSampler(sampler, type);
}

Result<const Renderer::TextureResource*> Renderer::ensureDefaultTexture(std::string_view name) {
	for (const TextureResource& texture : defaultTextures_) {
		if (texture.name == name)
			return &texture;
	}

	std::vector<uint8_t> pixels;
	uint32_t width = 1;
	uint32_t height = 1;
	bool srgb = false;
	if (name == "flatNormal") {
		pixels = {128, 128, 255, 255};
	} else if (name == "black") {
		pixels = {0, 0, 0, 255};
	} else if (name == "white") {
		pixels = {255, 255, 255, 255};
	} else if (name == "ramp") {
		width = 64;
		pixels.resize(static_cast<size_t>(width) * 4);
		for (uint32_t index = 0; index < width; ++index) {
			const uint8_t value = index < width / 3 ? 0 : (index < 2 * width / 3 ? 128 : 255);
			const size_t offset = static_cast<size_t>(index) * 4;
			pixels[offset + 0] = value;
			pixels[offset + 1] = value;
			pixels[offset + 2] = value;
			pixels[offset + 3] = 255;
		}
	} else {
		return makeError("material requires unsupported default texture '" + std::string(name) + "'", "eos.render");
	}

	const TextureLevelView level{pixels.data(), width, height};
	const MaterialTexture texture{name, std::span<const TextureLevelView>(&level, 1), srgb};
	TextureResource resource;
	if (auto result = createTexture(texture, resource); !result)
		return makeError(result.error().message, result.error().code);
	defaultTextures_.push_back(std::move(resource));
	return &defaultTextures_.back();
}

Result<void> Renderer::uploadMaterialUniform(const MaterialInstance& material) {
	if (material.definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	if (material.parameters.size() > material.uniformSize)
		return makeError("material parameter block exceeds its uniform buffer", "eos.render");
	if (material.parameters.empty())
		return {};
	return upload_.write(material.uniformBuffer, 0, material.parameters.data(), material.parameters.size());
}

Result<wgpu::BindGroup> Renderer::createBindGroup(
	wgpu::BindGroupLayout layout,
	const eos::material::MaterialDesc& layoutSource,
	uint32_t group,
	const MaterialInstance& material,
	const char* label) {
	std::vector<wgpu::BindGroupEntry> entries;
	for (const eos::material::BindingDesc& binding : layoutSource.bindings) {
		if (binding.group != group)
			continue;
		wgpu::BindGroupEntry entry{};
		entry.binding = binding.binding;
		switch (binding.kind) {
		case eos::material::BindingKind::UniformBuffer:
			entry.buffer = material.uniformBuffer;
			entry.size = wgpu::kWholeSize;
			break;
		case eos::material::BindingKind::Texture: {
			const auto found = std::find_if(
				material.textures.begin(), material.textures.end(), [&](const MaterialTextureRef& resource) {
					return resource.name == binding.name;
				});
			if (found == material.textures.end())
				return makeError("material resource '" + binding.name + "' is missing", "eos.render");
			entry.textureView = found->view;
			break;
		}
		case eos::material::BindingKind::Sampler: {
			const auto found =
				std::find_if(material.samplers.begin(), material.samplers.end(), [&](const SamplerResource& resource) {
					return resource.name == binding.name;
				});
			if (found == material.samplers.end())
				return makeError("material sampler '" + binding.name + "' is missing", "eos.render");
			entry.sampler = found->sampler;
			break;
		}
		case eos::material::BindingKind::StorageBuffer:
			return makeError("material storage bindings are not supported", "eos.render");
		}
		entries.push_back(entry);
	}
	if (entries.empty())
		return makeError("material has no group-2 bindings", "eos.render");

	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = label;
	descriptor.layout = layout;
	descriptor.entryCount = static_cast<uint32_t>(entries.size());
	descriptor.entries = entries.data();
	wgpu::BindGroup bindGroup = device_.CreateBindGroup(&descriptor);
	if (!bindGroup)
		return makeError("failed to create material bind group", "eos.render");
	return bindGroup;
}

Result<void> Renderer::buildMaterialBindGroups(
	const MaterialDefinition& definition,
	const MaterialInstance& material,
	wgpu::BindGroup& bindGroup,
	wgpu::BindGroup& prepassBindGroup,
	wgpu::BindGroup& shadowBindGroup) {
	auto created = createBindGroup(definition.materialLayout, *definition.desc, 2, material, "material bind group");
	if (!created)
		return makeError(created.error().message, created.error().code);
	bindGroup = *created;

	if (!prepassEligible(material)) {
		prepassBindGroup = {};
	} else if (prepassPass(definition) != nullptr) {
		prepassBindGroup = bindGroup;
	} else {
		auto createdPrepass =
			createBindGroup(prepassMaterialLayout_, *prepass_, 2, material, "prepass material bind group");
		if (!createdPrepass)
			return makeError(createdPrepass.error().message, createdPrepass.error().code);
		prepassBindGroup = *createdPrepass;
	}

	shadowBindGroup = {};
	const bool declaredShadow = passIndex(definition, eos::material::PassKind::Shadow) != UINT32_MAX;
	if (material.castShadow && !declaredShadow) {
		if (auto result = validatePrepassResources(*definition.desc, *shadow_); !result)
			return makeError(result.error().message, result.error().code);
		auto createdShadow =
			createBindGroup(prepassMaterialLayout_, *shadow_, 2, material, "shadow material bind group");
		if (!createdShadow)
			return makeError(createdShadow.error().message, createdShadow.error().code);
		shadowBindGroup = *createdShadow;
	}
	return {};
}

Result<void> Renderer::bindMaterial(MaterialInstance& material) {
	if (material.definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	return buildMaterialBindGroups(
		definitions_[material.definition],
		material,
		material.bindGroup,
		material.prepassBindGroup,
		material.shadowBindGroup);
}

Result<void>
Renderer::setMaterialParameter(MaterialHandle handle, std::string_view name, const MaterialParameterValue& value) {
	MaterialInstance* materialPtr = findMaterial(handle);
	if (materialPtr == nullptr)
		return makeError("invalid material handle", "eos.render");
	MaterialInstance& material = *materialPtr;
	if (material.definition >= definitions_.size())
		return makeError("material instance has no definition", "eos.render");
	const eos::material::MaterialDesc& description = *definitions_[material.definition].desc;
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
	const auto bytes = encodeParameter(*parameter, value);
	if (!bytes)
		return makeError(
			"material parameter '" + std::string(name) + "' has a value that does not match its reflected type",
			"eos.render");
	if (static_cast<size_t>(parameter->offset) + bytes->size() > material.parameters.size())
		return makeError("material parameter '" + std::string(name) + "' exceeds the parameter block", "eos.render");
	std::memcpy(material.parameters.data() + parameter->offset, bytes->data(), bytes->size());
	const bool outlineEnable =
		material.hasOutline && !material.outlineEnableParameter.empty() && name == material.outlineEnableParameter;
	if (outlineEnable && bytes->size() >= sizeof(float)) {
		float width = 0.0f;
		std::memcpy(&width, bytes->data(), sizeof(width));
		material.outlineWidth = width;
	}
	material.specializations = materialSpecializations(material.parameters, description, material.receiveShadow);
	reportedInvalidPairs_.clear();
	return uploadMaterialUniform(material);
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

	for (uint32_t index = 0; index < materials_.size(); ++index) {
		if (!materialAlive(index))
			continue;
		MaterialInstance& material = materials_[index];
		if (std::find(affected.begin(), affected.end(), material.definition) != affected.end())
			material.passes.clear();
	}
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	return requestPreparedPipelines();
}

Result<void> Renderer::validateRenderable(const RenderableDesc& desc) const {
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
		const uint32_t passMask =
			resolvePassFeatureMask(mesh->featureMask, material->specializations, variantMaskFor(definition, kind));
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
	uint32_t index = UINT32_MAX;
	if (!freeEdgeGroups_.empty()) {
		index = freeEdgeGroups_.back();
		freeEdgeGroups_.pop_back();
		++edgeGroupGenerations_[index];
		edgeGroups_[index] = {};
	} else {
		index = static_cast<uint32_t>(edgeGroups_.size());
		edgeGroups_.push_back({});
		edgeGroupGenerations_.push_back(1);
	}
	return EdgeGroupHandle{index + 1, edgeGroupGenerations_[index]};
}

Result<void> Renderer::configureEdgeGroup(EdgeGroupHandle handle, const EdgeGroupDesc& desc) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!handle || handle.index > edgeGroups_.size() || handle.generation != edgeGroupGenerations_[handle.index - 1])
		return makeError("invalid edge group handle", "eos.render");
	edgeGroups_[handle.index - 1] = desc;
	return {};
}

Result<void> Renderer::destroyEdgeGroup(EdgeGroupHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!handle || handle.index > edgeGroups_.size() || handle.generation != edgeGroupGenerations_[handle.index - 1])
		return makeError("invalid edge group handle", "eos.render");
	const uint32_t index = handle.index - 1;
	edgeGroups_[index] = EdgeGroupDesc{.enabled = false};
	++edgeGroupGenerations_[index];
	freeEdgeGroups_.push_back(index);
	return {};
}

Result<SkinHandle> Renderer::createSkin() {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	uint32_t index = UINT32_MAX;
	if (!freeSkins_.empty()) {
		index = freeSkins_.back();
		freeSkins_.pop_back();
		++skinGenerations_[index];
		skins_[index] = {};
	} else {
		index = static_cast<uint32_t>(skins_.size());
		skins_.push_back({});
		skinGenerations_.push_back(1);
	}
	return SkinHandle{index + 1, skinGenerations_[index]};
}

Result<void> Renderer::setSkinPalette(SkinHandle handle, std::span<const eos::math::Mat4f> palette) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!handle || handle.index > skins_.size() || handle.generation != skinGenerations_[handle.index - 1])
		return makeError("invalid skin handle", "eos.render");
	if (palette.size() > 65535)
		return makeError("skin palette has too many joints (limit 65535)", "eos.render");
	skins_[handle.index - 1].palette.assign(palette.begin(), palette.end());
	return {};
}

Result<void> Renderer::destroySkin(SkinHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!handle || handle.index > skins_.size() || handle.generation != skinGenerations_[handle.index - 1])
		return makeError("invalid skin handle", "eos.render");
	const uint32_t index = handle.index - 1;
	skins_[index] = {};
	++skinGenerations_[index];
	freeSkins_.push_back(index);
	return {};
}

Result<CharacterHandle> Renderer::createCharacter() {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	uint32_t index = UINT32_MAX;
	if (!freeCharacters_.empty()) {
		index = freeCharacters_.back();
		freeCharacters_.pop_back();
		++characterGenerations_[index];
		characters_[index] = {};
	} else {
		index = static_cast<uint32_t>(characters_.size());
		characters_.push_back({});
		characterGenerations_.push_back(1);
	}
	return CharacterHandle{index + 1, characterGenerations_[index]};
}

Result<void> Renderer::configureCharacter(CharacterHandle handle, const CharacterDesc& desc) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!handle || handle.index > characters_.size() || handle.generation != characterGenerations_[handle.index - 1]) {
		return makeError("invalid character handle", "eos.render");
	}
	characters_[handle.index - 1].desc = desc;
	return {};
}

Result<void> Renderer::destroyCharacter(CharacterHandle handle) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!handle || handle.index > characters_.size() || handle.generation != characterGenerations_[handle.index - 1]) {
		return makeError("invalid character handle", "eos.render");
	}
	const uint32_t index = handle.index - 1;
	characters_[index] = {};
	++characterGenerations_[index];
	freeCharacters_.push_back(index);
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
	const uint32_t index = passIndex(definition, kind);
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

uint32_t Renderer::variantMaskFor(const MaterialDefinition& definition, eos::material::PassKind kind) const noexcept {
	if (definition.desc != nullptr) {
		if (const eos::material::PassDesc* pass = definition.desc->findPass(kind))
			return pass->variantMask;
		if (kind == eos::material::PassKind::Forward)
			return definition.desc->declaredFeatureMask;
	}
	return eos::material::kDeformationFeatureMask;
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
	if (passIndex(definition, eos::material::PassKind::Overlay) != UINT32_MAX)
		passes.push_back(eos::material::PassKind::Overlay);
	if (passIndex(definition, eos::material::PassKind::Eyebrow) != UINT32_MAX)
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

	const uint32_t index = passIndex(definition, kind);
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

Result<void> Renderer::resolvePreparedItems(Scene& scene, bool failFast) {
	const std::span<const RenderItem> items = scene.buildRenderItems();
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
				item.requiredFeatureMask, item.specializationMask, variantMaskFor(definition, kind));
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

Result<void> Renderer::prepareScene(Scene& scene, wgpu::TextureFormat format, bool failFast) {
	preparedFormat_ = format;
	scene.transforms().update();
	for (const SkeletonUpdate& update : scene.skeletons().update(scene.transforms())) {
		if (auto result = setSkinPalette(update.skin, update.palette); !result)
			return makeError(result.error().message, result.error().code);
	}
	preparedItems_.clear();
	preparedRequirements_.clear();
	preparedOutput_ = {};
	preparedEdge_ = {};
	preparedEdgeMask_ = {};
	if (auto result = requestOutputPipeline(format, preparedOutput_); !result)
		return result;
	if (edge_ != nullptr) {
		if (auto result = requestEdgePipeline(wgpu::TextureFormat::RGBA16Float, preparedEdge_); !result)
			return result;
		if (auto result = requestEdgeMaskPipeline(wgpu::TextureFormat::R32Uint, preparedEdgeMask_); !result)
			return result;
	}
	if (auto result = resolvePreparedItems(scene, failFast); !result)
		return result;
	stats_.preparedItems = static_cast<uint32_t>(preparedItems_.size());
	stats_.preparedRequirements = static_cast<uint32_t>(preparedRequirements_.size());
	return {};
}

Result<void> Renderer::prepare(Scene& scene, wgpu::TextureFormat targetFormat) {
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

eos::math::AABB Renderer::worldBoundsFor(const RenderItem& item) const noexcept {
	const Mesh* mesh = findMesh(item.mesh);
	if (mesh == nullptr)
		return eos::math::AABB::empty();
	const uint32_t skin = skinIndex(item.skin, skinGenerations_);
	const bool skinned =
		skin != 0 && !skins_[skin - 1].palette.empty() && mesh->maxJointIndex < skins_[skin - 1].palette.size();
	if (!skinned)
		return eos::math::transformed(mesh->bounds, item.transform);
	return skinBoundsCache_.query(skin, item.mesh.index, mesh->bounds, skins_[skin - 1].palette);
}

void Renderer::sortRenderItems(std::span<const RenderItem> items, const Camera& camera) {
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
	const uint32_t character = characterIndex(item.character, characterGenerations_);
	if (character != 0 && characters_[character - 1].desc.stencilReference != UINT32_MAX)
		return characters_[character - 1].desc.stencilReference;
	return UINT32_MAX;
}

void Renderer::buildBatches(const Camera& camera) {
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
				item.requiredFeatureMask, item.specializationMask, variantMaskFor(definition, kind));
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
				item.requiredFeatureMask, item.specializationMask, variantMaskFor(definition, kind));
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
				   passIndex(definitions_[material.definition], eos::material::PassKind::Overlay) != UINT32_MAX;
		},
		false);
	appendPass(
		eos::material::PassKind::Eyebrow,
		[this](const MaterialInstance& material) {
			return material.definition < definitions_.size() &&
				   passIndex(definitions_[material.definition], eos::material::PassKind::Eyebrow) != UINT32_MAX;
		},
		false);

	std::stable_sort(forwardDraws_.begin(), forwardDraws_.end(), [](const ForwardDraw& a, const ForwardDraw& b) {
		return forwardSortLess(a.key, b.key);
	});
}

Result<void> Renderer::updateFrameData(const Scene& scene, const View& view, uint32_t width, uint32_t height) {
	const Camera& camera = scene.camera;
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	const DirectionalLight& light = scene.lights.keyLight();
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
	ViewParams viewParams = packViewParams(scene, cascades, width, height);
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
	const DirectionalLight& keyLight = scene.lights.keyLight();
	for (const CharacterResource& character : characters_) {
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
	}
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
	skinData_.assign(1, eos::math::Mat4f::identity());
	FlatMap<uint32_t, uint32_t> skinOffsets;
	morphWeightData_.assign(1, 0.0f);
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
		const uint32_t skin = skinIndex(item.skin, skinGenerations_);
		const Mesh* itemMesh = findMesh(item.mesh);
		const bool meshSkinned =
			itemMesh != nullptr &&
			(itemMesh->featureMask & eos::material::featureBit(eos::material::Feature::Skinning)) != 0;
		const bool paletteUsable = skin != 0 && !skins_[skin - 1].palette.empty() && itemMesh != nullptr &&
								   itemMesh->maxJointIndex < skins_[skin - 1].palette.size();
		const bool skinned = meshSkinned && paletteUsable;
		// Joint palettes already contain the full scene transform, matching the
		// glTF rule that a skinned node's own transform is ignored.
		object.model = skinned ? eos::math::Mat4f::identity() : item.transform;
		object.normalMatrix = skinned ? eos::math::Mat4f::identity() : eos::math::normalMatrix4(item.transform);
		object.id = item.objectId;
		object.edgeGroup = edgeGroupIndex(item.edgeGroup, edgeGroupGenerations_);
		object.characterIndex = characterIndex(item.character, characterGenerations_);
		if (skinned) {
			const auto existing = skinOffsets.find(skin);
			if (existing != skinOffsets.end()) {
				object.skinOffset = existing->second;
			} else {
				const uint32_t offset = static_cast<uint32_t>(skinData_.size());
				skinOffsets.emplace(skin, offset);
				object.skinOffset = offset;
				const std::span<const eos::math::Mat4f> palette = skins_[skin - 1].palette;
				skinData_.insert(skinData_.end(), palette.begin(), palette.end());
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
				object.morphWeightOffset = static_cast<uint32_t>(morphWeightData_.size());
				morphWeightData_.insert(morphWeightData_.end(), weights.begin(), weights.begin() + targetCount);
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
	if (auto result = ensureSkinBuffer(static_cast<uint32_t>(skinData_.size())); !result)
		return result;
	if (auto result = ensureMorphWeightBuffer(static_cast<uint32_t>(morphWeightData_.size())); !result)
		return result;
	if (auto result = ensureInstanceIndexBuffer(static_cast<uint32_t>(instanceIndices_.size())); !result)
		return result;
	if (!skinData_.empty()) {
		if (auto result = upload_.write(skinBuffer_, 0, skinData_.data(), skinData_.size() * sizeof(eos::math::Mat4f));
			!result)
			return result;
	}
	if (!morphWeightData_.empty()) {
		if (auto result =
				upload_.write(morphWeightBuffer_, 0, morphWeightData_.data(), morphWeightData_.size() * sizeof(float));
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
		EdgeParams edges{};
		float maxRadiusPixels = 0.0f;
		for (const EdgeGroupDesc& group : edgeGroups_) {
			if (!group.enabled)
				continue;
			const float thickness = std::max(1.0f, std::round(group.width * static_cast<float>(height) * 0.5f));
			maxRadiusPixels = std::max(maxRadiusPixels, std::floor((thickness - 1.0f) * 0.5f));
		}
		edges.viewport = {
			static_cast<float>(width),
			static_cast<float>(height),
			std::min(maxRadiusPixels, 31.0f),
			1.0f / static_cast<float>(height)};
		edges.groupCount = static_cast<uint32_t>(edgeGroups_.size());
		if (auto result = upload_.write(edgeParamsBuffer_, 0, &edges, sizeof(edges)); !result)
			return result;

		if (auto result = ensureEdgeGroupBuffer(edges.groupCount); !result)
			return result;
		edgeGroupData_.resize(edgeGroups_.size());
		for (size_t index = 0; index < edgeGroups_.size(); ++index) {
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
	sortRenderItems(preparedItems_, scene.camera);
	buildBatches(scene.camera);
	if (forwardDraws_.empty())
		return makeError("no drawable render items", "eos.render");
	if (auto result = updateFrameData(scene, view, width, height); !result)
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

	frameGraph_.preserve(prepassNormal);
	frameGraph_.preserve(prepassId);
	frameGraph_.preserve(prepassDepth);

	frameGraph_.addPass("shadow").sideEffect().execute(
		[this](eos::render::PassContext& context) { renderShadow(context); });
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
	const bool edgesActive =
		edge_ != nullptr && !edgeGroups_.empty() &&
		std::any_of(edgeGroups_.begin(), edgeGroups_.end(), [](const EdgeGroupDesc& group) { return group.enabled; });
	if (edgesActive) {
		frameGraph_.addPass("edge mask")
			.read(prepassDepth)
			.read(prepassNormal)
			.read(prepassId)
			.write(edgeMask)
			.execute([this, edgeMask](eos::render::PassContext& context) { renderEdgeMask(context, edgeMask); });
		frameGraph_.addPass("edges")
			.read(hdrResolved)
			.read(edgeMask)
			.write(hdrResolved)
			.execute([this, hdrResolved](eos::render::PassContext& context) { renderEdges(context, hdrResolved); });
	}
	frameGraph_.addPass("output")
		.read(hdrResolved)
		.write(finalTarget)
		.execute([this, finalTarget, outputPipeline](eos::render::PassContext& context) {
			renderOutput(context, finalTarget, outputPipeline);
		});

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

void Renderer::renderShadow(eos::render::PassContext& context) {
	for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
		wgpu::RenderPassDepthStencilAttachment depthAttachment{};
		depthAttachment.view = shadowCascadeViews_[cascade];
		depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
		depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
		depthAttachment.depthClearValue = 0.0f;

		wgpu::RenderPassDescriptor descriptor{};
		descriptor.label = "shadow";
		descriptor.colorAttachmentCount = 0;
		descriptor.colorAttachments = nullptr;
		descriptor.depthStencilAttachment = &depthAttachment;

		wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
		pass.SetBindGroup(0, shadowCastingBindGroup_);
		pass.SetBindGroup(1, passParamsBindGroup_, 1, &passParamsOffsets_[4 + cascade]);
		pass.SetBindGroup(3, objectBindGroup_);
		drawBatches(pass, shadowBatches_, eos::material::PassKind::Shadow, stats_);
		pass.End();
	}
}

void Renderer::renderPrepass(
	eos::render::PassContext& context,
	FrameTextureHandle normal,
	FrameTextureHandle id,
	FrameTextureHandle depth) {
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
	pass.SetBindGroup(1, passParamsBindGroup_, 1, &passParamsOffsets_[0]);
	pass.SetBindGroup(3, objectBindGroup_);
	++stats_.passes;
	drawBatches(pass, prepassBatches_, eos::material::PassKind::Prepass, stats_);
	pass.End();
}

void Renderer::renderForward(
	eos::render::PassContext& context,
	FrameTextureHandle color,
	FrameTextureHandle resolved,
	FrameTextureHandle depth) {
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
	depthAttachment.stencilLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.stencilStoreOp = wgpu::StoreOp::Discard;
	depthAttachment.stencilClearValue = 0;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "forward";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetBindGroup(0, viewBindGroup_);
	pass.SetBindGroup(1, passParamsBindGroup_, 1, &passParamsOffsets_[1]);
	pass.SetBindGroup(3, objectBindGroup_);
	++stats_.passes;
	for (const ForwardDraw& draw : forwardDraws_) {
		const std::span<const Batch> batch(&draw.batch, 1);
		drawBatches(pass, batch, draw.kind, stats_);
	}
	pass.End();
}

void Renderer::renderEdgeMask(eos::render::PassContext& context, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edge mask";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::RenderPipeline pipeline =
		preparedEdgeMask_ ? pipelines_.get(preparedEdgeMask_.pipelineId) : wgpu::RenderPipeline{};
	if (!pipeline || !edgeMaskBindGroup_) {
		++stats_.passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, edgeMaskBindGroup_);
	pass.Draw(3);
	pass.End();

	++stats_.passes;
	++stats_.draws;
	stats_.bindGroups += 1;
	++stats_.pipelineBinds;
}

void Renderer::renderEdges(eos::render::PassContext& context, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Load;
	colorAttachment.storeOp = wgpu::StoreOp::Store;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edges";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::RenderPipeline pipeline =
		preparedEdge_ ? pipelines_.get(preparedEdge_.pipelineId) : wgpu::RenderPipeline{};
	if (!pipeline || !edgeBindGroup_) {
		++stats_.passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, edgeBindGroup_);
	pass.Draw(3);
	pass.End();

	++stats_.passes;
	++stats_.draws;
	stats_.bindGroups += 1;
	++stats_.pipelineBinds;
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

void Renderer::renderOutput(
	eos::render::PassContext& context,
	FrameTextureHandle target,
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

Result<Renderer::MaterialDefinition>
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
	std::vector<PendingMaterial*> pendingByMaterial(materials_.size(), nullptr);
	for (size_t materialIndex = 0; materialIndex < materials_.size(); ++materialIndex) {
		if (!materialAlive(static_cast<uint32_t>(materialIndex)))
			continue;
		const MaterialInstance& material = materials_[materialIndex];
		if (material.definition >= definitions_.size())
			continue;
		if (definitions_[material.definition].libraryIndex != libraryIndex)
			continue;
		const MaterialDefinition& definition = *pendingByIndex[material.definition];
		const eos::material::PassDesc* forward = forwardPass(definition);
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
		candidate = resolveInstanceState(definition, std::move(candidate));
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
		candidate.specializations = materialSpecializations(candidate.parameters, description, candidate.receiveShadow);

		PendingMaterial entry;
		entry.index = materialIndex;
		entry.shadow = shadowFlags;
		entry.instance = std::move(candidate);
		if (auto result = buildMaterialBindGroups(
				definition, entry.instance, entry.bindGroup, entry.prepassBindGroup, entry.shadowBindGroup);
			!result) {
			return makeError(result.error().message, result.error().code);
		}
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
			const uint32_t passMask =
				resolvePassFeatureMask(mesh->featureMask, instance.specializations, variantMaskFor(definition, kind));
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
	for (PendingDefinition& entry : pending)
		definitions_[entry.index] = std::move(entry.definition);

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

		if (auto result = uploadMaterialUniform(material); !result)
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
	samplerCache_.clear();
	defaultTextures_.clear();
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
	edgeGroupGenerations_.clear();
	freeEdgeGroups_.clear();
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
	skins_.clear();
	skinGenerations_.clear();
	freeSkins_.clear();
	skinData_.clear();
	skinBuffer_ = {};
	skinCapacity_ = 0;
	instanceIndices_.clear();
	instanceIndexBuffer_ = {};
	instanceIndexCapacity_ = 0;
	morphData_.clear();
	morphBuffer_ = {};
	morphCapacity_ = 0;
	morphWeightData_.clear();
	morphWeightBuffer_ = {};
	morphWeightCapacity_ = 0;
	characterData_.clear();
	characterBuffer_ = {};
	characterCapacity_ = 0;
	characters_.clear();
	characterGenerations_.clear();
	freeCharacters_.clear();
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
	preparedEdgeMask_ = {};
	requestedOutputFormats_.clear();
	meshes_.clear();
	meshGenerations_.clear();
	meshAlive_.clear();
	freeMeshes_.clear();
	materials_.clear();
	materialGenerations_.clear();
	materialAlive_.clear();
	freeMaterials_.clear();
	textureRegistry_.clear();
	prepassBatches_.clear();
	forwardDraws_.clear();
	renderItems_.clear();
	objectData_.clear();
	objectCapacity_ = 0;
	overrideValues_.clear();
	reportedInvalidPairs_.clear();
	reportedStaleRenderables_.clear();
	freeMorphRanges_.clear();
	stats_.reset();
	upload_ = {};
	queue_ = nullptr;
	device_ = nullptr;
}

} // namespace eos::render
