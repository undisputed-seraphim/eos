#include "eos/material/package.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "eos/core/log.h"

namespace eos::material {
namespace {

[[nodiscard]] std::string getString(const boost::json::object& object, std::string_view key) {
	const boost::json::value* value = object.if_contains(key);
	if (value == nullptr || !value->is_string())
		return {};
	return std::string(value->as_string());
}

[[nodiscard]] int64_t getInt(const boost::json::object& object, std::string_view key, int64_t fallback = 0) {
	const boost::json::value* value = object.if_contains(key);
	if (value == nullptr)
		return fallback;
	if (value->is_int64())
		return value->as_int64();
	if (value->is_uint64())
		return static_cast<int64_t>(value->as_uint64());
	return fallback;
}

[[nodiscard]] bool getBool(const boost::json::object& object, std::string_view key, bool fallback = false) {
	const boost::json::value* value = object.if_contains(key);
	if (value == nullptr || !value->is_bool())
		return fallback;
	return value->as_bool();
}

[[nodiscard]] const boost::json::array* getArray(const boost::json::object& object, std::string_view key) {
	const boost::json::value* value = object.if_contains(key);
	if (value == nullptr || !value->is_array())
		return nullptr;
	return &value->as_array();
}

[[nodiscard]] const boost::json::object* getObject(const boost::json::object& object, std::string_view key) {
	const boost::json::value* value = object.if_contains(key);
	if (value == nullptr || !value->is_object())
		return nullptr;
	return &value->as_object();
}

[[nodiscard]] BindingKind parseBindingKind(std::string_view text) {
	if (text == "texture")
		return BindingKind::Texture;
	if (text == "sampler")
		return BindingKind::Sampler;
	if (text == "storageBuffer")
		return BindingKind::StorageBuffer;
	return BindingKind::UniformBuffer;
}

[[nodiscard]] PassKind parsePassKind(std::string_view text) {
	if (text == "forward" || text == "main")
		return PassKind::Forward;
	if (text == "prepass" || text == "depth")
		return PassKind::Prepass;
	if (text == "shadow")
		return PassKind::Shadow;
	if (text == "outline")
		return PassKind::Outline;
	if (text == "overlay")
		return PassKind::Overlay;
	return PassKind::Custom;
}

[[nodiscard]] BlendMode parseBlendMode(std::string_view text) {
	if (text == "alpha")
		return BlendMode::Alpha;
	if (text == "additive")
		return BlendMode::Additive;
	if (text == "premultiplied")
		return BlendMode::Premultiplied;
	return BlendMode::Opaque;
}

[[nodiscard]] wgpu::CullMode parseCullMode(std::string_view text) noexcept {
	if (text == "none")
		return wgpu::CullMode::None;
	if (text == "front")
		return wgpu::CullMode::Front;
	return wgpu::CullMode::Back;
}

[[nodiscard]] wgpu::TextureSampleType parseSampleType(std::string_view text) noexcept {
	if (text == "uint")
		return wgpu::TextureSampleType::Uint;
	if (text == "sint")
		return wgpu::TextureSampleType::Sint;
	if (text == "depth")
		return wgpu::TextureSampleType::Depth;
	if (text == "unfilterableFloat")
		return wgpu::TextureSampleType::UnfilterableFloat;
	return wgpu::TextureSampleType::Float;
}

[[nodiscard]] wgpu::TextureViewDimension parseViewDimension(std::string_view text) noexcept {
	if (text == "2dArray")
		return wgpu::TextureViewDimension::e2DArray;
	if (text == "cube")
		return wgpu::TextureViewDimension::Cube;
	if (text == "cubeArray")
		return wgpu::TextureViewDimension::CubeArray;
	if (text == "3d")
		return wgpu::TextureViewDimension::e3D;
	return wgpu::TextureViewDimension::e2D;
}

[[nodiscard]] wgpu::SamplerBindingType parseSamplerType(std::string_view text) noexcept {
	if (text == "comparison")
		return wgpu::SamplerBindingType::Comparison;
	if (text == "nonFiltering")
		return wgpu::SamplerBindingType::NonFiltering;
	return wgpu::SamplerBindingType::Filtering;
}

[[nodiscard]] wgpu::CompareFunction parseCompareFunction(std::string_view text) noexcept {
	if (text == "never")
		return wgpu::CompareFunction::Never;
	if (text == "less")
		return wgpu::CompareFunction::Less;
	if (text == "equal")
		return wgpu::CompareFunction::Equal;
	if (text == "less-equal" || text == "lessEqual")
		return wgpu::CompareFunction::LessEqual;
	if (text == "greater")
		return wgpu::CompareFunction::Greater;
	if (text == "not-equal" || text == "notEqual")
		return wgpu::CompareFunction::NotEqual;
	if (text == "greater-equal" || text == "greaterEqual")
		return wgpu::CompareFunction::GreaterEqual;
	return wgpu::CompareFunction::Always;
}

[[nodiscard]] wgpu::StencilOperation parseStencilOperation(std::string_view text) noexcept {
	if (text == "zero")
		return wgpu::StencilOperation::Zero;
	if (text == "replace")
		return wgpu::StencilOperation::Replace;
	if (text == "invert")
		return wgpu::StencilOperation::Invert;
	if (text == "increment-clamp" || text == "incrementClamp")
		return wgpu::StencilOperation::IncrementClamp;
	if (text == "decrement-clamp" || text == "decrementClamp")
		return wgpu::StencilOperation::DecrementClamp;
	if (text == "increment-wrap" || text == "incrementWrap")
		return wgpu::StencilOperation::IncrementWrap;
	if (text == "decrement-wrap" || text == "decrementWrap")
		return wgpu::StencilOperation::DecrementWrap;
	return wgpu::StencilOperation::Keep;
}

void parseStencilFace(const boost::json::object& object, StencilFaceState& out) {
	out.compare = parseCompareFunction(getString(object, "compare"));
	out.failOp = parseStencilOperation(getString(object, "failOp"));
	out.depthFailOp = parseStencilOperation(getString(object, "depthFailOp"));
	out.passOp = parseStencilOperation(getString(object, "passOp"));
}

void parseRenderState(const boost::json::object& object, RenderState& out) {
	out.queue = static_cast<uint32_t>(getInt(object, "queue", 0));
	out.priority = static_cast<uint32_t>(getInt(object, "priority", 0));
	if (const boost::json::value* cull = object.if_contains("cull"); cull != nullptr && cull->is_string())
		out.cull = parseCullMode(cull->as_string());
	out.depthTest = getBool(object, "depthTest", true);
	out.depthWrite = getBool(object, "depthWrite", true);
	out.blend = parseBlendMode(getString(object, "blend"));

	if (const boost::json::object* shadow = getObject(object, "shadow")) {
		out.castShadow = getBool(*shadow, "cast", true);
		out.receiveShadow = getBool(*shadow, "receive", true);
		out.selfShadow = getBool(*shadow, "self", true);
	}

	if (const boost::json::object* stencil = getObject(object, "stencil")) {
		out.stencil.readMask = static_cast<uint32_t>(getInt(*stencil, "readMask", 0xFF));
		out.stencil.writeMask = static_cast<uint32_t>(getInt(*stencil, "writeMask", 0xFF));
		out.stencil.reference = static_cast<uint32_t>(getInt(*stencil, "reference", 0));
		if (const boost::json::object* front = getObject(*stencil, "front"))
			parseStencilFace(*front, out.stencil.front);
		if (const boost::json::object* back = getObject(*stencil, "back"))
			parseStencilFace(*back, out.stencil.back);
	}
}

[[nodiscard]] std::string
materialGroupBindingError(const std::string& materialName, uint32_t binding, std::string_view reason) {
	return "material '" + materialName + "' group 2 binding " + std::to_string(binding) + ": " + std::string(reason);
}

} // namespace

const VariantDesc* PassDesc::findVariant(uint32_t key) const noexcept {
	for (const VariantDesc& variant : variants) {
		if (variant.key == key)
			return &variant;
	}
	return nullptr;
}

const PassDesc* MaterialDesc::findPass(PassKind expected) const noexcept {
	for (const PassDesc& pass : passes) {
		if (pass.kind == expected)
			return &pass;
	}
	return nullptr;
}

const PassDesc* MaterialDesc::findPass(std::string_view expected) const noexcept {
	for (const PassDesc& pass : passes) {
		if (pass.name == expected)
			return &pass;
	}
	return nullptr;
}

const PassDesc* MaterialDesc::findForwardPass() const noexcept { return findPass(PassKind::Forward); }

Result<Library> Library::fromJson(std::string_view json) {
	boost::system::error_code errorCode;
	boost::json::value document = boost::json::parse(json, errorCode);
	if (errorCode)
		return makeError("material JSON parse failed: " + errorCode.message(), "eos.material");
	if (!document.is_object())
		return makeError("material JSON root is not an object", "eos.material");

	const boost::json::object& root = document.as_object();
	const boost::json::array* materials = getArray(root, "materials");
	if (materials == nullptr)
		return makeError("material JSON has no materials array", "eos.material");

	Library library;
	library.name_ = getString(root, "name");

	for (const boost::json::value& item : *materials) {
		if (!item.is_object())
			return makeError("material JSON contains a non-object material", "eos.material");
		const boost::json::object& object = item.as_object();

		MaterialDesc material;
		material.name = getString(object, "name");
		if (material.name.empty())
			return makeError("material JSON contains a material without a name", "eos.material");

		if (const boost::json::array* passes = getArray(object, "passes")) {
			for (const boost::json::value& passValue : *passes) {
				if (!passValue.is_object())
					return makeError("material '" + material.name + "' has a non-object pass", "eos.material");
				const boost::json::object& passObject = passValue.as_object();
				PassDesc pass;
				pass.name = getString(passObject, "name");
				if (pass.name.empty())
					pass.name = "main";
				pass.kind = parsePassKind(getString(passObject, "kind"));
				if (const boost::json::object* state = getObject(passObject, "renderState"))
					parseRenderState(*state, pass.renderState);

				if (const boost::json::array* variants = getArray(passObject, "variants")) {
					for (const boost::json::value& variantValue : *variants) {
						if (!variantValue.is_object())
							return makeError(
								"material '" + material.name + "' pass '" + pass.name + "' has a non-object variant",
								"eos.material");
						const boost::json::object& variantObject = variantValue.as_object();
						VariantDesc variant;
						variant.key = static_cast<uint32_t>(getInt(variantObject, "key", 0));
						variant.vertexEntry = getString(variantObject, "vertexEntry");
						variant.fragmentEntry = getString(variantObject, "fragmentEntry");
						variant.vertexWgsl = getString(variantObject, "vertexWgsl");
						variant.fragmentWgsl = getString(variantObject, "fragmentWgsl");
						pass.variants.push_back(std::move(variant));
					}
				}
				if (pass.variants.empty())
					return makeError(
						"material '" + material.name + "' pass '" + pass.name + "' has no variants", "eos.material");
				material.passes.push_back(std::move(pass));
			}
		}
		if (material.passes.empty())
			return makeError("material '" + material.name + "' has no passes", "eos.material");

		if (const boost::json::array* bindings = getArray(object, "bindings")) {
			for (const boost::json::value& bindingValue : *bindings) {
				if (!bindingValue.is_object())
					return makeError("material '" + material.name + "' has a non-object binding", "eos.material");
				const boost::json::object& bindingObject = bindingValue.as_object();
				BindingDesc binding;
				binding.name = getString(bindingObject, "name");
				binding.group = static_cast<uint32_t>(getInt(bindingObject, "group", 0));
				binding.binding = static_cast<uint32_t>(getInt(bindingObject, "binding", 0));
				binding.kind = parseBindingKind(getString(bindingObject, "kind"));
				binding.minBindingSize = static_cast<uint64_t>(getInt(bindingObject, "minBindingSize", 0));
				binding.visibility = static_cast<uint32_t>(getInt(bindingObject, "visibility", 0));
				binding.readOnly = getBool(bindingObject, "readOnly", true);
				binding.sampleType = parseSampleType(getString(bindingObject, "sampleType"));
				binding.viewDimension = parseViewDimension(getString(bindingObject, "viewDimension"));
				binding.multisampled = getBool(bindingObject, "multisampled", false);
				binding.samplerType = parseSamplerType(getString(bindingObject, "samplerType"));
				if (binding.group == 2 && binding.name.empty())
					return makeError(
						materialGroupBindingError(material.name, binding.binding, "the binding has no name"),
						"eos.material");
				material.bindings.push_back(std::move(binding));
			}
		}

		if (const boost::json::array* parameters = getArray(object, "parameters")) {
			for (const boost::json::value& parameterValue : *parameters) {
				if (!parameterValue.is_object())
					continue;
				const boost::json::object& parameterObject = parameterValue.as_object();
				ParameterDesc parameter;
				parameter.name = getString(parameterObject, "name");
				parameter.offset = static_cast<uint32_t>(getInt(parameterObject, "offset", 0));
				parameter.size = static_cast<uint32_t>(getInt(parameterObject, "size", 0));
				material.parameters.push_back(std::move(parameter));
			}
		}

		if (const boost::json::array* overrides = getArray(object, "overrides")) {
			for (const boost::json::value& overrideValue : *overrides) {
				if (!overrideValue.is_object())
					continue;
				const boost::json::object& overrideObject = overrideValue.as_object();
				OverrideDesc override;
				override.name = getString(overrideObject, "name");
				override.id = static_cast<uint32_t>(getInt(overrideObject, "id", 0));
				override.stage = getString(overrideObject, "stage");
				if (override.stage.empty())
					override.stage = "fragment";
				material.overrides.push_back(std::move(override));
			}
		}

		library.materials_.push_back(std::move(material));
	}

	if (library.materials_.empty())
		return makeError("material JSON has no materials", "eos.material");
	if (library.name_.empty())
		library.name_ = library.materials_.front().name;
	return library;
}

const MaterialDesc* Library::find(std::string_view name) const noexcept {
	for (const MaterialDesc& material : materials_) {
		if (material.name == name)
			return &material;
	}
	return nullptr;
}

Result<void>
validateGroupLayout(const MaterialDesc& material, uint32_t group, std::span<const LayoutBinding> engineBindings) {
	for (const BindingDesc& binding : material.bindings) {
		if (binding.group != group)
			continue;

		const LayoutBinding* engine = nullptr;
		for (const LayoutBinding& candidate : engineBindings) {
			if (candidate.binding == binding.binding) {
				engine = &candidate;
				break;
			}
		}
		if (engine == nullptr) {
			return makeError(
				"material '" + material.name + "' group " + std::to_string(group) + " binding " +
					std::to_string(binding.binding) + " is not declared by the engine layout",
				"eos.material");
		}

		const auto mismatch = [&](std::string_view field) {
			return makeError(
				"material '" + material.name + "' group " + std::to_string(group) + " binding " +
					std::to_string(binding.binding) + " does not match the engine layout (" + std::string(field) + ")",
				"eos.material");
		};

		if (binding.kind != engine->kind)
			return mismatch("kind");
		if (binding.readOnly != engine->readOnly)
			return mismatch("readOnly");
		if (binding.sampleType != engine->sampleType)
			return mismatch("sampleType");
		if (binding.viewDimension != engine->viewDimension)
			return mismatch("viewDimension");
		if (binding.multisampled != engine->multisampled)
			return mismatch("multisampled");
		if (binding.samplerType != engine->samplerType)
			return mismatch("samplerType");
		if ((binding.visibility & ~engine->visibility) != 0) {
			return makeError(
				"material '" + material.name + "' group " + std::to_string(group) + " binding " +
					std::to_string(binding.binding) + " visibility " + std::to_string(binding.visibility) +
					" is not a subset of engine visibility " + std::to_string(engine->visibility),
				"eos.material");
		}
		if (engine->minBindingSize != 0 && binding.minBindingSize > engine->minBindingSize)
			return mismatch("minBindingSize");
	}
	return {};
}

ParameterBlock::ParameterBlock(const MaterialDesc& material)
	: material_(&material) {
	size_t size = 0;
	for (const ParameterDesc& parameter : material.parameters)
		size = std::max(size, static_cast<size_t>(parameter.offset) + parameter.size);
	bytes_.resize(size, std::byte{0});
}

const ParameterDesc* ParameterBlock::find(std::string_view name) const noexcept {
	if (material_ == nullptr)
		return nullptr;
	for (const ParameterDesc& parameter : material_->parameters) {
		if (parameter.name == name)
			return &parameter;
	}
	return nullptr;
}

bool ParameterBlock::setBytes(std::string_view name, const void* data, size_t size) {
	const ParameterDesc* parameter = find(name);
	if (parameter == nullptr || data == nullptr || size > parameter->size)
		return false;
	if (parameter->offset + size > bytes_.size())
		return false;
	std::memcpy(bytes_.data() + parameter->offset, data, size);
	return true;
}

Result<wgpu::ShaderModule> createShaderModule(const wgpu::Device& device, const char* label, std::string_view wgsl) {
	wgpu::ShaderSourceWGSL source{};
	source.code = wgsl;

	wgpu::ShaderModuleDescriptor descriptor{};
	descriptor.label = label;
	descriptor.nextInChain = &source;

	wgpu::ShaderModule module = device.CreateShaderModule(&descriptor);
	if (!module)
		return makeError("failed to create shader module", "eos.material");
	return module;
}

Result<wgpu::BindGroupLayout>
createBindGroupLayout(const wgpu::Device& device, const MaterialDesc& material, uint32_t group) {
	std::vector<wgpu::BindGroupLayoutEntry> entries;
	for (const BindingDesc& binding : material.bindings) {
		if (binding.group != group)
			continue;

		wgpu::BindGroupLayoutEntry entry{};
		entry.binding = binding.binding;
		entry.visibility = static_cast<wgpu::ShaderStage>(binding.visibility);
		switch (binding.kind) {
		case BindingKind::UniformBuffer:
			entry.buffer.type = wgpu::BufferBindingType::Uniform;
			entry.buffer.minBindingSize = binding.minBindingSize;
			break;
		case BindingKind::Texture:
			entry.texture.sampleType = binding.sampleType;
			entry.texture.viewDimension = binding.viewDimension;
			entry.texture.multisampled = binding.multisampled;
			break;
		case BindingKind::Sampler:
			entry.sampler.type = binding.samplerType;
			break;
		case BindingKind::StorageBuffer:
			entry.buffer.type =
				binding.readOnly ? wgpu::BufferBindingType::ReadOnlyStorage : wgpu::BufferBindingType::Storage;
			entry.buffer.minBindingSize = 0;
			break;
		}
		entries.push_back(entry);
	}

	const std::string label = material.name + ".group" + std::to_string(group);
	wgpu::BindGroupLayoutDescriptor descriptor{};
	descriptor.label = wgpu::StringView(label);
	descriptor.entryCount = static_cast<uint32_t>(entries.size());
	descriptor.entries = entries.empty() ? nullptr : entries.data();

	wgpu::BindGroupLayout layout = device.CreateBindGroupLayout(&descriptor);
	if (!layout)
		return makeError("failed to create material bind-group layout", "eos.material");
	return layout;
}

} // namespace eos::material
