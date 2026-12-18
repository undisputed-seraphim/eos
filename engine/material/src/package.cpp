#include "eos/material/package.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "eos/core/log.h"

namespace eos::material {
namespace {

[[nodiscard]] std::string formatFeatureMaskHex(uint32_t mask) {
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

[[nodiscard]] std::optional<BindingKind> parseBindingKind(std::string_view text) {
	if (text == "uniformBuffer")
		return BindingKind::UniformBuffer;
	if (text == "texture")
		return BindingKind::Texture;
	if (text == "sampler")
		return BindingKind::Sampler;
	if (text == "storageBuffer")
		return BindingKind::StorageBuffer;
	return std::nullopt;
}

[[nodiscard]] std::optional<PassKind> parsePassKind(std::string_view text) {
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
	if (text == "eyebrow")
		return PassKind::Eyebrow;
	if (text == "custom")
		return PassKind::Custom;
	return std::nullopt;
}

[[nodiscard]] std::optional<ParameterType> parseParameterType(std::string_view text) {
	if (text == "float")
		return ParameterType::Float;
	if (text == "int")
		return ParameterType::Int;
	if (text == "uint")
		return ParameterType::Uint;
	if (text == "bool")
		return ParameterType::Bool;
	if (text == "vec2")
		return ParameterType::Vec2;
	if (text == "vec3")
		return ParameterType::Vec3;
	if (text == "vec4")
		return ParameterType::Vec4;
	if (text == "unknown")
		return ParameterType::Unknown;
	return std::nullopt;
}

[[nodiscard]] std::optional<BlendMode> parseBlendMode(std::string_view text) {
	if (text == "opaque")
		return BlendMode::Opaque;
	if (text == "alpha")
		return BlendMode::Alpha;
	if (text == "additive")
		return BlendMode::Additive;
	if (text == "premultiplied")
		return BlendMode::Premultiplied;
	return std::nullopt;
}

[[nodiscard]] std::optional<wgpu::CullMode> parseCullMode(std::string_view text) {
	if (text == "none")
		return wgpu::CullMode::None;
	if (text == "front")
		return wgpu::CullMode::Front;
	if (text == "back")
		return wgpu::CullMode::Back;
	return std::nullopt;
}

[[nodiscard]] std::optional<wgpu::TextureSampleType> parseSampleType(std::string_view text) {
	if (text == "float")
		return wgpu::TextureSampleType::Float;
	if (text == "uint")
		return wgpu::TextureSampleType::Uint;
	if (text == "sint")
		return wgpu::TextureSampleType::Sint;
	if (text == "depth")
		return wgpu::TextureSampleType::Depth;
	if (text == "unfilterableFloat")
		return wgpu::TextureSampleType::UnfilterableFloat;
	return std::nullopt;
}

[[nodiscard]] std::optional<wgpu::TextureViewDimension> parseViewDimension(std::string_view text) {
	if (text == "2d")
		return wgpu::TextureViewDimension::e2D;
	if (text == "2dArray")
		return wgpu::TextureViewDimension::e2DArray;
	if (text == "cube")
		return wgpu::TextureViewDimension::Cube;
	if (text == "cubeArray")
		return wgpu::TextureViewDimension::CubeArray;
	if (text == "3d")
		return wgpu::TextureViewDimension::e3D;
	return std::nullopt;
}

[[nodiscard]] std::optional<wgpu::SamplerBindingType> parseSamplerType(std::string_view text) {
	if (text == "filtering")
		return wgpu::SamplerBindingType::Filtering;
	if (text == "comparison")
		return wgpu::SamplerBindingType::Comparison;
	if (text == "nonFiltering")
		return wgpu::SamplerBindingType::NonFiltering;
	return std::nullopt;
}

[[nodiscard]] std::optional<wgpu::CompareFunction> parseCompareFunction(std::string_view text) {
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
	if (text == "always")
		return wgpu::CompareFunction::Always;
	return std::nullopt;
}

[[nodiscard]] std::optional<wgpu::StencilOperation> parseStencilOperation(std::string_view text) {
	if (text == "keep")
		return wgpu::StencilOperation::Keep;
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
	return std::nullopt;
}

template <class Enum, class Parser>
[[nodiscard]] Result<void> parseOptionalEnum(
	const boost::json::object& object,
	std::string_view key,
	const std::string& context,
	Enum& out,
	Parser parser) {
	const boost::json::value* value = object.if_contains(key);
	if (value == nullptr)
		return {};
	if (!value->is_string())
		return makeError(context + ": " + std::string(key) + " must be a string", "eos.material");
	const auto parsed = parser(value->as_string());
	if (!parsed) {
		return makeError(
			context + ": unknown " + std::string(key) + " value '" + std::string(value->as_string()) + "'",
			"eos.material");
	}
	out = *parsed;
	return {};
}

[[nodiscard]] Result<void>
parseStencilFace(const boost::json::object& object, StencilFaceState& out, const std::string& context) {
	if (auto result = parseOptionalEnum(object, "compare", context, out.compare, parseCompareFunction); !result)
		return result;
	if (auto result = parseOptionalEnum(object, "failOp", context, out.failOp, parseStencilOperation); !result)
		return result;
	if (auto result = parseOptionalEnum(object, "depthFailOp", context, out.depthFailOp, parseStencilOperation);
		!result)
		return result;
	if (auto result = parseOptionalEnum(object, "passOp", context, out.passOp, parseStencilOperation); !result)
		return result;
	return {};
}

[[nodiscard]] Result<void>
parseRenderState(const boost::json::object& object, RenderState& out, const std::string& context) {
	out.queue = static_cast<uint32_t>(getInt(object, "queue", 0));
	out.priority = static_cast<uint32_t>(getInt(object, "priority", 0));
	if (auto result = parseOptionalEnum(object, "cull", context, out.cull, parseCullMode); !result)
		return result;
	out.depthTest = getBool(object, "depthTest", true);
	out.depthWrite = getBool(object, "depthWrite", true);
	if (auto result = parseOptionalEnum(object, "blend", context, out.blend, parseBlendMode); !result)
		return result;

	if (const boost::json::value* stencilValue = object.if_contains("stencil")) {
		if (!stencilValue->is_object())
			return makeError(context + ": stencil must be an object", "eos.material");
		const boost::json::object& stencil = stencilValue->as_object();
		out.stencil.readMask = static_cast<uint32_t>(getInt(stencil, "readMask", 0xFF));
		out.stencil.writeMask = static_cast<uint32_t>(getInt(stencil, "writeMask", 0xFF));
		out.stencil.reference = static_cast<uint32_t>(getInt(stencil, "reference", 0));
		if (const boost::json::value* frontValue = stencil.if_contains("front")) {
			if (!frontValue->is_object())
				return makeError(context + ": stencil.front must be an object", "eos.material");
			if (auto result = parseStencilFace(frontValue->as_object(), out.stencil.front, context + ".front"); !result)
				return result;
		}
		if (const boost::json::value* backValue = stencil.if_contains("back")) {
			if (!backValue->is_object())
				return makeError(context + ": stencil.back must be an object", "eos.material");
			if (auto result = parseStencilFace(backValue->as_object(), out.stencil.back, context + ".back"); !result)
				return result;
		}
	}
	return {};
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
		if (library.find(material.name) != nullptr)
			return makeError("duplicate material name '" + material.name + "'", "eos.material");

		const int64_t declaredMask = getInt(object, "declaredFeatureMask", 0);
		if (declaredMask < 0 ||
			(static_cast<uint64_t>(declaredMask) & ~static_cast<uint64_t>(kKnownFeatureMask)) != 0) {
			return makeError("material '" + material.name + "' declares unknown feature bits", "eos.material");
		}
		material.declaredFeatureMask = static_cast<uint32_t>(declaredMask);
		if (const boost::json::value* shadowValue = object.if_contains("shadow")) {
			if (!shadowValue->is_object())
				return makeError("material '" + material.name + "' shadow must be an object", "eos.material");
			const boost::json::object& shadow = shadowValue->as_object();
			material.shadow.cast = getBool(shadow, "cast", true);
			material.shadow.receive = getBool(shadow, "receive", true);
			material.shadow.self = getBool(shadow, "self", true);
		}

		if (const boost::json::array* passes = getArray(object, "passes")) {
			for (const boost::json::value& passValue : *passes) {
				if (!passValue.is_object())
					return makeError("material '" + material.name + "' has a non-object pass", "eos.material");
				const boost::json::object& passObject = passValue.as_object();
				PassDesc pass;
				pass.name = getString(passObject, "name");
				if (pass.name.empty())
					pass.name = "main";
				if (std::any_of(material.passes.begin(), material.passes.end(), [&](const PassDesc& existing) {
						return existing.name == pass.name;
					})) {
					return makeError(
						"material '" + material.name + "' has duplicate pass name '" + pass.name + "'", "eos.material");
				}
				pass.kind = PassKind::Forward;
				pass.enableParameter = getString(passObject, "enableParameter");
				if (const boost::json::value* maskValue = passObject.if_contains("variantMask")) {
					if (!maskValue->is_int64()) {
						return makeError(
							"material '" + material.name + "' pass '" + pass.name + "' has a non-integer variantMask",
							"eos.material");
					}
					const int64_t mask = maskValue->as_int64();
					if (mask < 0 || (static_cast<uint64_t>(mask) & ~static_cast<uint64_t>(kKnownFeatureMask)) != 0) {
						return makeError(
							"material '" + material.name + "' pass '" + pass.name + "' uses unknown feature bits",
							"eos.material");
					}
					pass.variantMask = static_cast<uint32_t>(mask);
				}
				const std::string passContext = "material '" + material.name + "' pass '" + pass.name + "'";
				if (auto result = parseOptionalEnum(passObject, "kind", passContext, pass.kind, parsePassKind); !result)
					return makeError(result.error().message, result.error().code);
				if (std::any_of(material.passes.begin(), material.passes.end(), [&](const PassDesc& existing) {
						return existing.kind == pass.kind;
					})) {
					return makeError(
						"material '" + material.name + "' has duplicate pass kind for '" + pass.name + "'",
						"eos.material");
				}
				if (const boost::json::value* stateValue = passObject.if_contains("renderState")) {
					if (!stateValue->is_object())
						return makeError(passContext + ": renderState must be an object", "eos.material");
					if (auto result = parseRenderState(stateValue->as_object(), pass.renderState, passContext); !result)
						return makeError(result.error().message, result.error().code);
				}

				if (const boost::json::array* variants = getArray(passObject, "variants")) {
					for (const boost::json::value& variantValue : *variants) {
						if (!variantValue.is_object())
							return makeError(
								"material '" + material.name + "' pass '" + pass.name + "' has a non-object variant",
								"eos.material");
						const boost::json::object& variantObject = variantValue.as_object();
						VariantDesc variant;
						variant.key = static_cast<uint32_t>(getInt(variantObject, "key", 0));
						if ((variant.key & ~material.declaredFeatureMask) != 0) {
							return makeError(
								"material '" + material.name + "' pass '" + pass.name + "' variant " +
									formatFeatureMaskHex(variant.key) + " uses undeclared feature bits",
								"eos.material");
						}
						if (std::any_of(pass.variants.begin(), pass.variants.end(), [&](const VariantDesc& existing) {
								return existing.key == variant.key;
							})) {
							return makeError(
								"material '" + material.name + "' pass '" + pass.name + "' has duplicate variant key " +
									std::to_string(variant.key),
								"eos.material");
						}
						variant.vertexEntry = getString(variantObject, "vertexEntry");
						variant.fragmentEntry = getString(variantObject, "fragmentEntry");
						variant.vertexWgsl = getString(variantObject, "vertexWgsl");
						variant.fragmentWgsl = getString(variantObject, "fragmentWgsl");
						if (const boost::json::array* inputs = getArray(variantObject, "inputs")) {
							for (const boost::json::value& inputValue : *inputs) {
								if (!inputValue.is_object())
									return makeError(
										"material '" + material.name + "' pass '" + pass.name +
											"' has a non-object vertex input",
										"eos.material");
								const boost::json::object& inputObject = inputValue.as_object();
								VertexInputDesc input;
								input.name = getString(inputObject, "name");
								input.semantic = getString(inputObject, "semantic");
								input.location = static_cast<uint32_t>(getInt(inputObject, "location", 0));
								input.type = getString(inputObject, "type");
								if (input.semantic.empty())
									return makeError(
										"material '" + material.name + "' pass '" + pass.name +
											"' has a vertex input without a semantic",
										"eos.material");
								variant.inputs.push_back(std::move(input));
							}
						}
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

		for (PassDesc& pass : material.passes) {
			if (pass.variantMask == UINT32_MAX) {
				pass.variantMask = pass.kind == PassKind::Forward
									   ? material.declaredFeatureMask
									   : material.declaredFeatureMask & kDeformationFeatureMask;
			}
			if ((pass.variantMask & ~material.declaredFeatureMask) != 0) {
				return makeError(
					"material '" + material.name + "' pass '" + pass.name + "' uses axes the material does not declare",
					"eos.material");
			}
			for (const VariantDesc& variant : pass.variants) {
				if ((variant.key & ~pass.variantMask) != 0) {
					return makeError(
						"material '" + material.name + "' pass '" + pass.name + "' variant " +
							formatFeatureMaskHex(variant.key) + " is outside the pass variantMask",
						"eos.material");
				}
			}
		}

		if (const boost::json::array* bindings = getArray(object, "bindings")) {
			for (const boost::json::value& bindingValue : *bindings) {
				if (!bindingValue.is_object())
					return makeError("material '" + material.name + "' has a non-object binding", "eos.material");
				const boost::json::object& bindingObject = bindingValue.as_object();
				BindingDesc binding;
				binding.name = getString(bindingObject, "name");
				binding.group = static_cast<uint32_t>(getInt(bindingObject, "group", 0));
				binding.binding = static_cast<uint32_t>(getInt(bindingObject, "binding", 0));
				const std::string bindingContext = "material '" + material.name + "' binding " +
												   std::to_string(binding.group) + ":" +
												   std::to_string(binding.binding);
				binding.kind = BindingKind::UniformBuffer;
				if (auto result =
						parseOptionalEnum(bindingObject, "kind", bindingContext, binding.kind, parseBindingKind);
					!result)
					return makeError(result.error().message, result.error().code);
				binding.minBindingSize = static_cast<uint64_t>(getInt(bindingObject, "minBindingSize", 0));
				binding.visibility = static_cast<uint32_t>(getInt(bindingObject, "visibility", 0));
				binding.readOnly = getBool(bindingObject, "readOnly", true);
				binding.sampleType = wgpu::TextureSampleType::Float;
				if (auto result = parseOptionalEnum(
						bindingObject, "sampleType", bindingContext, binding.sampleType, parseSampleType);
					!result)
					return makeError(result.error().message, result.error().code);
				binding.viewDimension = wgpu::TextureViewDimension::e2D;
				if (auto result = parseOptionalEnum(
						bindingObject, "viewDimension", bindingContext, binding.viewDimension, parseViewDimension);
					!result)
					return makeError(result.error().message, result.error().code);
				binding.multisampled = getBool(bindingObject, "multisampled", false);
				binding.samplerType = wgpu::SamplerBindingType::Filtering;
				if (auto result = parseOptionalEnum(
						bindingObject, "samplerType", bindingContext, binding.samplerType, parseSamplerType);
					!result)
					return makeError(result.error().message, result.error().code);
				binding.semantic = getString(bindingObject, "semantic");
				const std::string colorSpaceValue = getString(bindingObject, "colorSpace");
				const std::string colorSpace = colorSpaceValue.empty() ? "srgb" : colorSpaceValue;
				if (colorSpace != "srgb" && colorSpace != "linear")
					return makeError(bindingContext + ": unknown colorSpace '" + colorSpace + "'", "eos.material");
				binding.srgb = colorSpace == "srgb";
				if (binding.group == 2 && binding.name.empty())
					return makeError(
						materialGroupBindingError(material.name, binding.binding, "the binding has no name"),
						"eos.material");
				if (std::any_of(material.bindings.begin(), material.bindings.end(), [&](const BindingDesc& existing) {
						return existing.group == binding.group && existing.binding == binding.binding;
					})) {
					return makeError(
						"material '" + material.name + "' has duplicate binding " + std::to_string(binding.group) +
							":" + std::to_string(binding.binding),
						"eos.material");
				}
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
				if (const boost::json::value* typeValue = parameterObject.if_contains("type")) {
					if (!typeValue->is_string())
						return makeError(
							"material '" + material.name + "' parameter '" + parameter.name + "' has a non-string type",
							"eos.material");
					const auto parsedType = parseParameterType(typeValue->as_string());
					if (!parsedType)
						return makeError(
							"material '" + material.name + "' parameter '" + parameter.name + "' has an unknown type",
							"eos.material");
					parameter.type = *parsedType;
				}
				if (const boost::json::value* defaultValue = parameterObject.if_contains("default")) {
					if (defaultValue->is_number()) {
						parameter.defaultValue.push_back(static_cast<float>(defaultValue->as_double()));
					} else if (defaultValue->is_array()) {
						for (const boost::json::value& component : defaultValue->as_array()) {
							if (!component.is_number())
								return makeError(
									"material '" + material.name + "' parameter '" + parameter.name +
										"' has a non-numeric default",
									"eos.material");
							parameter.defaultValue.push_back(static_cast<float>(component.as_double()));
						}
					} else {
						return makeError(
							"material '" + material.name + "' parameter '" + parameter.name +
								"' has an invalid default",
							"eos.material");
					}
				}
				if (std::any_of(
						material.parameters.begin(), material.parameters.end(), [&](const ParameterDesc& existing) {
							return existing.name == parameter.name;
						})) {
					return makeError(
						"material '" + material.name + "' has duplicate parameter '" + parameter.name + "'",
						"eos.material");
				}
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
				if (const boost::json::value* passValue = overrideObject.if_contains("pass");
					passValue != nullptr && passValue->is_int64()) {
					override.pass = static_cast<uint32_t>(passValue->as_int64());
				}
				if (const boost::json::value* variantValue = overrideObject.if_contains("variant");
					variantValue != nullptr && variantValue->is_int64()) {
					override.variant = static_cast<uint32_t>(variantValue->as_int64());
				}
				material.overrides.push_back(std::move(override));
			}
		}

		for (const PassDesc& pass : material.passes) {
			if (pass.enableParameter.empty())
				continue;
			const auto parameter = std::find_if(
				material.parameters.begin(), material.parameters.end(), [&](const ParameterDesc& candidate) {
					return candidate.name == pass.enableParameter;
				});
			if (parameter == material.parameters.end()) {
				return makeError(
					"material '" + material.name + "' pass '" + pass.name + "' enable parameter '" +
						pass.enableParameter + "' does not exist",
					"eos.material");
			}
			if (parameter->type != ParameterType::Float || parameter->size < sizeof(float)) {
				return makeError(
					"material '" + material.name + "' pass '" + pass.name + "' enable parameter '" +
						pass.enableParameter + "' must be a float",
					"eos.material");
			}
		}

		if (auto result = validateDeformationMaterial(material); !result)
			return makeError(result.error().message, result.error().code);

		// WebGPU Core defaults to eight storage buffers visible to one stage.
		// Validate the pack's declared storage bindings against that cap and
		// name the bindings when it is exceeded.
		{
			constexpr uint32_t kStorageBudget = 8;
			for (const uint32_t stage :
				 {static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
				  static_cast<uint32_t>(wgpu::ShaderStage::Fragment),
				  static_cast<uint32_t>(wgpu::ShaderStage::Compute)}) {
				std::string names;
				uint32_t count = 0;
				for (const BindingDesc& binding : material.bindings) {
					if (binding.kind != BindingKind::StorageBuffer || (binding.visibility & stage) == 0)
						continue;
					++count;
					if (!names.empty())
						names += ", ";
					names += std::to_string(binding.group) + ":" + std::to_string(binding.binding) + " " + binding.name;
				}
				if (count > kStorageBudget) {
					return makeError(
						"material '" + material.name + "' exceeds the per-stage storage buffer budget (" +
							std::to_string(count) + " > " + std::to_string(kStorageBudget) + "); bindings: " + names,
						"eos.material");
				}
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
		if (binding.kind == BindingKind::StorageBuffer && engine->minBindingSize != 0) {
			// Structured-buffer strides must match exactly; a larger shader
			// struct would read beyond the engine buffer and a smaller one
			// silently changes the layout contract.
			if (binding.minBindingSize != engine->minBindingSize)
				return mismatch("minBindingSize");
		} else if (engine->minBindingSize != 0 && binding.minBindingSize > engine->minBindingSize) {
			return mismatch("minBindingSize");
		}
	}
	return {};
}

Result<void> validateDeformationMaterial(const MaterialDesc& material) {
	if ((material.declaredFeatureMask & kDeformationFeatureMask) == 0)
		return {};
	const PassDesc* forward = material.findForwardPass();
	if (forward == nullptr)
		return makeError("deforming material '" + material.name + "' has no forward pass", "eos.material");
	for (const PassKind kind : {PassKind::Prepass, PassKind::Shadow}) {
		const PassDesc* pass = material.findPass(kind);
		if (pass == nullptr) {
			return makeError(
				"deforming material '" + material.name + "' must declare its own prepass and shadow passes",
				"eos.material");
		}
		for (const VariantDesc& variant : forward->variants) {
			// Forward may specialize alpha-mask or shadow-receive; those are
			// forward-only axes and are not required in prepass or shadow.
			if ((variant.key & ~kDeformationFeatureMask) != 0)
				continue;
			if (pass->findVariant(variant.key) == nullptr) {
				return makeError(
					"deforming material '" + material.name + "' is missing a prepass or shadow variant",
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
	for (const ParameterDesc& parameter : material.parameters) {
		const size_t componentCount =
			std::min<size_t>(parameter.defaultValue.size(), static_cast<size_t>(parameter.size) / sizeof(float));
		for (size_t index = 0; index < componentCount; ++index) {
			const float value = parameter.defaultValue[index];
			void* destination = bytes_.data() + parameter.offset + index * sizeof(float);
			switch (parameter.type) {
			case ParameterType::Int: {
				const int32_t typed = static_cast<int32_t>(value);
				std::memcpy(destination, &typed, sizeof(typed));
				break;
			}
			case ParameterType::Uint: {
				const uint32_t typed = value < 0.0f ? 0u : static_cast<uint32_t>(value);
				std::memcpy(destination, &typed, sizeof(typed));
				break;
			}
			case ParameterType::Bool: {
				const uint32_t typed = value != 0.0f ? 1u : 0u;
				std::memcpy(destination, &typed, sizeof(typed));
				break;
			}
			default:
				std::memcpy(destination, &value, sizeof(value));
				break;
			}
		}
	}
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
			entry.buffer.minBindingSize = binding.minBindingSize;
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
