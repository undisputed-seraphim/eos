#include "eos/material/package.h"

#include <algorithm>
#include <cstring>
#include <string>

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

[[nodiscard]] bool parseFormatMajor(std::string_view version, uint32_t& major) noexcept {
	uint32_t components[3]{};
	size_t index = 0;
	for (int part = 0; part < 3; ++part) {
		if (index >= version.size() || version[index] < '0' || version[index] > '9')
			return false;
		uint64_t value = 0;
		while (index < version.size() && version[index] >= '0' && version[index] <= '9') {
			value = value * 10 + static_cast<uint64_t>(version[index] - '0');
			if (value > UINT32_MAX)
				return false;
			++index;
		}
		components[part] = static_cast<uint32_t>(value);
		if (part < 2) {
			if (index >= version.size() || version[index] != '.')
				return false;
			++index;
		}
	}
	// Allow an optional pre-release/build suffix, but no other trailing text.
	if (index < version.size() && version[index] != '-' && version[index] != '+')
		return false;
	major = components[0];
	return true;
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

} // namespace

const VariantDesc* MaterialDesc::findVariant(uint32_t key) const noexcept {
	for (const VariantDesc& variant : variants) {
		if (variant.key == key)
			return &variant;
	}
	return nullptr;
}

Result<Library> Library::fromJson(std::string_view json) {
	boost::system::error_code errorCode;
	boost::json::value document = boost::json::parse(json, errorCode);
	if (errorCode) {
		return makeError("material JSON parse failed: " + errorCode.message(), "eos.material");
	}
	if (!document.is_object())
		return makeError("material JSON root is not an object", "eos.material");

	const boost::json::object& root = document.as_object();
	const std::string version = getString(root, "formatVersion");
	uint32_t major = 0;
	if (!parseFormatMajor(version, major) || major != 1)
		return makeError("unsupported material formatVersion: " + version, "eos.material");

	const boost::json::array* materials = getArray(root, "materials");
	if (materials == nullptr)
		return makeError("material JSON has no materials array", "eos.material");

	Library library;
	for (const boost::json::value& item : *materials) {
		if (!item.is_object())
			continue;
		const boost::json::object& object = item.as_object();

		MaterialDesc material;
		material.name = getString(object, "name");

		if (const boost::json::object* state = getObject(object, "renderState")) {
			material.renderState.queue = static_cast<uint32_t>(getInt(*state, "queue", 0));
			if (const boost::json::value* cull = state->if_contains("cull")) {
				if (cull->is_string()) {
					material.renderState.cull = parseCullMode(cull->as_string());
				} else if (cull->is_int64() || cull->is_uint64()) {
					const int64_t value = cull->is_int64() ? cull->as_int64() : static_cast<int64_t>(cull->as_uint64());
					EOS_LOG_WARN(
						"eos.material", "legacy numeric cull mode in material '{}'; use a string", material.name);
					switch (value) {
					case 1:
						material.renderState.cull = wgpu::CullMode::None;
						break;
					case 2:
						material.renderState.cull = wgpu::CullMode::Front;
						break;
					default:
						material.renderState.cull = wgpu::CullMode::Back;
						break;
					}
				}
			}
			material.renderState.depthTest = getBool(*state, "depthTest", true);
			material.renderState.depthWrite = getBool(*state, "depthWrite", true);
		}

		if (const boost::json::array* variants = getArray(object, "variants")) {
			for (const boost::json::value& variantValue : *variants) {
				if (!variantValue.is_object())
					continue;
				const boost::json::object& variantObject = variantValue.as_object();
				VariantDesc variant;
				variant.key = static_cast<uint32_t>(getInt(variantObject, "key", 0));
				variant.vertexEntry = getString(variantObject, "vertexEntry");
				variant.fragmentEntry = getString(variantObject, "fragmentEntry");
				variant.vertexWgsl = getString(variantObject, "vertexWgsl");
				variant.fragmentWgsl = getString(variantObject, "fragmentWgsl");
				material.variants.push_back(std::move(variant));
			}
		}

		if (const boost::json::array* bindings = getArray(object, "bindings")) {
			for (const boost::json::value& bindingValue : *bindings) {
				if (!bindingValue.is_object())
					continue;
				const boost::json::object& bindingObject = bindingValue.as_object();
				BindingDesc binding;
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

	return library;
}

const MaterialDesc* Library::find(std::string_view name) const noexcept {
	for (const MaterialDesc& material : materials_) {
		if (material.name == name)
			return &material;
	}
	return nullptr;
}

Result<void> validateSharedLayouts(const MaterialDesc& material, const MaterialDesc& prepass) {
	for (uint32_t group = 0; group < 4; ++group) {
		std::vector<const BindingDesc*> left;
		std::vector<const BindingDesc*> right;
		for (const BindingDesc& binding : material.bindings) {
			if (binding.group == group)
				left.push_back(&binding);
		}
		for (const BindingDesc& binding : prepass.bindings) {
			if (binding.group == group)
				right.push_back(&binding);
		}
		const auto byBinding = [](const BindingDesc* a, const BindingDesc* b) { return a->binding < b->binding; };
		std::sort(left.begin(), left.end(), byBinding);
		std::sort(right.begin(), right.end(), byBinding);

		if (left.size() != right.size()) {
			return makeError(
				"material '" + material.name + "' group " + std::to_string(group) + " does not match the prepass pack",
				"eos.material");
		}
		for (size_t index = 0; index < left.size(); ++index) {
			const BindingDesc& a = *left[index];
			const BindingDesc& b = *right[index];
			if (a.binding != b.binding || a.kind != b.kind || a.visibility != b.visibility ||
				a.minBindingSize != b.minBindingSize || a.readOnly != b.readOnly || a.sampleType != b.sampleType ||
				a.viewDimension != b.viewDimension || a.multisampled != b.multisampled ||
				a.samplerType != b.samplerType) {
				return makeError(
					"material '" + material.name + "' group " + std::to_string(group) + " binding " +
						std::to_string(a.binding) + " does not match the prepass pack",
					"eos.material");
			}
		}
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
