#include "eos/render/material_registry.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

#include "eos/gpu/upload_ring.h"
#include "eos/render/renderer.h"

namespace eos::render {
namespace {

[[nodiscard]] const eos::material::BindingDesc*
findBinding(const eos::material::MaterialDesc& material, uint32_t group, std::string_view name) {
	for (const eos::material::BindingDesc& binding : material.bindings) {
		if (binding.group == group && binding.name == name)
			return &binding;
	}
	return nullptr;
}

[[nodiscard]] bool prepassEligible(const MaterialInstance& material) noexcept {
	const bool transparent = material.renderState.blend != eos::material::BlendMode::Opaque;
	return !transparent || material.renderState.depthWrite;
}

} // namespace

const CompiledVariant* PassModules::find(uint32_t featureMask) const noexcept {
	const auto found = std::lower_bound(
		variants.begin(), variants.end(), featureMask, [](const CompiledVariant& variant, uint32_t mask) {
			return variant.featureMask < mask;
		});
	if (found == variants.end() || found->featureMask != featureMask)
		return nullptr;
	return &*found;
}

const eos::material::PassDesc* materialForwardPass(const MaterialDefinition& definition) noexcept {
	return definition.desc != nullptr ? definition.desc->findForwardPass() : nullptr;
}

const eos::material::PassDesc* materialPrepassPass(const MaterialDefinition& definition) noexcept {
	return definition.desc != nullptr ? definition.desc->findPass(eos::material::PassKind::Prepass) : nullptr;
}

uint32_t materialPassIndex(const MaterialDefinition& definition, eos::material::PassKind kind) noexcept {
	for (uint32_t index = 0; index < definition.passes.size(); ++index) {
		if (definition.passes[index].desc != nullptr && definition.passes[index].desc->kind == kind)
			return index;
	}
	return UINT32_MAX;
}

uint32_t materialVariantMaskFor(const MaterialDefinition& definition, eos::material::PassKind kind) noexcept {
	if (definition.desc != nullptr) {
		if (const eos::material::PassDesc* pass = definition.desc->findPass(kind))
			return pass->variantMask;
		if (kind == eos::material::PassKind::Forward)
			return definition.desc->declaredFeatureMask;
	}
	return eos::material::kDeformationFeatureMask;
}

uint64_t materialUniformSize(const eos::material::MaterialDesc& material) noexcept {
	uint64_t size = 0;
	for (const eos::material::BindingDesc& binding : material.bindings) {
		if (binding.group == 2 && binding.kind == eos::material::BindingKind::UniformBuffer)
			size = std::max(size, binding.minBindingSize);
	}
	return std::max<uint64_t>(size, sizeof(eos::math::Vec4f));
}

float materialFloatParameter(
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

uint32_t materialInstanceSpecializations(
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

MaterialInstance resolveMaterialInstanceState(const MaterialDefinition& definition, MaterialInstance material) {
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

void MaterialRegistry::initialize(
	wgpu::Device device,
	wgpu::Queue queue,
	eos::gpu::UploadRing* upload,
	TextureRegistry* textures,
	const std::vector<MaterialDefinition>* definitions,
	wgpu::BindGroupLayout prepassMaterialLayout,
	const eos::material::MaterialDesc* prepassDescription,
	const eos::material::MaterialDesc* shadowDescription) noexcept {
	device_ = device;
	queue_ = queue;
	upload_ = upload;
	textures_ = textures;
	definitions_ = definitions;
	prepassMaterialLayout_ = prepassMaterialLayout;
	prepassDescription_ = prepassDescription;
	shadowDescription_ = shadowDescription;
}

void MaterialRegistry::clear() noexcept {
	slots_.clear();
	samplerCache_.clear();
	defaultTextures_.clear();
	device_ = {};
	queue_ = {};
	upload_ = nullptr;
	textures_ = nullptr;
	definitions_ = nullptr;
	prepassMaterialLayout_ = {};
	prepassDescription_ = nullptr;
	shadowDescription_ = nullptr;
}

Result<void> MaterialRegistry::releaseMaterialTextures(MaterialInstance& material) noexcept {
	if (textures_ == nullptr) {
		material.textures.clear();
		return {};
	}
	for (const MaterialTextureRef& ref : material.textures) {
		if (ref.handle)
			(void)textures_->release(ref.handle);
	}
	material.textures.clear();
	return {};
}

Result<void> MaterialRegistry::uploadUniform(const MaterialInstance& material) {
	if (upload_ == nullptr)
		return makeError("material registry is not initialized", "eos.render");
	if (material.definition >= definitions_->size())
		return makeError("material instance has no definition", "eos.render");
	if (material.parameters.size() > material.uniformSize)
		return makeError("material parameter block exceeds its uniform buffer", "eos.render");
	if (material.parameters.empty())
		return {};
	return upload_->write(material.uniformBuffer, 0, material.parameters.data(), material.parameters.size());
}

Result<void> MaterialRegistry::createUniformBufferAndUpload(MaterialInstance& material) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	wgpu::BufferDescriptor bufferDescriptor{};
	bufferDescriptor.label = "material params";
	bufferDescriptor.size = material.uniformSize;
	bufferDescriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
	material.uniformBuffer = device_.CreateBuffer(&bufferDescriptor);
	if (!material.uniformBuffer)
		return makeError("failed to create material uniform buffer", "eos.render");
	return uploadUniform(material);
}

Result<MaterialRegistry::Handle> MaterialRegistry::add(const MaterialDesc& desc) {
	if (!device_ || definitions_ == nullptr || definitions_->empty())
		return makeError("renderer is not initialized", "eos.render");

	uint32_t definitionIndex = 0;
	if (!desc.definition.empty()) {
		bool found = false;
		for (uint32_t index = 0; index < definitions_->size(); ++index) {
			if ((*definitions_)[index].name == desc.definition) {
				definitionIndex = index;
				found = true;
				break;
			}
		}
		if (!found)
			return makeError("material definition '" + desc.definition + "' was not loaded", "eos.render");
	}
	const MaterialDefinition& definition = (*definitions_)[definitionIndex];
	const eos::material::PassDesc* forward = materialForwardPass(definition);
	const uint32_t forwardIndex = materialPassIndex(definition, eos::material::PassKind::Forward);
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
	material = resolveMaterialInstanceState(definition, std::move(material));

	material.uniformSize = materialUniformSize(*definition.desc);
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
			material.outlineWidth =
				material.outlineEnableParameter.empty()
					? 1.0f
					: materialFloatParameter(
						  material.parameters, *definition.desc, material.outlineEnableParameter, 0.0f);
		}
		material.specializations =
			materialInstanceSpecializations(material.parameters, *definition.desc, material.receiveShadow);
	}
	if (auto result = createUniformBufferAndUpload(material); !result)
		return makeError(result.error().message, result.error().code);

	std::vector<eos::world::TextureHandle> retained;
	const auto releaseRetained = [&]() {
		if (textures_ == nullptr)
			return;
		for (const eos::world::TextureHandle handle : retained)
			(void)textures_->release(handle);
	};

	for (const MaterialTexture& texture : desc.textures) {
		if (texture.name.empty()) {
			releaseRetained();
			return makeError("material texture has no binding name", "eos.render");
		}
		const eos::material::BindingDesc* binding = findBinding(*definition.desc, 2, texture.name);
		if (binding == nullptr) {
			releaseRetained();
			return makeError(
				"material definition '" + definition.name + "' has no texture binding '" + std::string(texture.name) +
					"'",
				"eos.render");
		}
		MaterialTexture effective = texture;
		if (!binding->srgb)
			effective.srgb = false;
		auto handle = textures_->add(effective);
		if (!handle) {
			releaseRetained();
			return makeError(handle.error().message, handle.error().code);
		}
		material.textures.push_back({std::string(texture.name), textures_->view(*handle), *handle});
		retained.push_back(*handle);
	}
	for (const MaterialTextureBinding& texture : desc.textureHandles) {
		if (texture.name.empty()) {
			releaseRetained();
			return makeError("material texture binding has no name", "eos.render");
		}
		const eos::material::BindingDesc* binding = findBinding(*definition.desc, 2, texture.name);
		if (binding == nullptr) {
			releaseRetained();
			return makeError(
				"material definition '" + definition.name + "' has no texture binding '" + std::string(texture.name) +
					"'",
				"eos.render");
		}
		if (textures_->isSrgb(texture.texture) != binding->srgb) {
			releaseRetained();
			return makeError(
				"material texture '" + std::string(texture.name) + "' has the wrong colour space for binding '" +
					binding->name + "' (expected " + (binding->srgb ? "sRGB colour" : "linear data") + ")",
				"eos.render");
		}
		if (auto result = textures_->retain(texture.texture); !result) {
			releaseRetained();
			return makeError("material references an invalid texture handle", "eos.render");
		}
		material.textures.push_back({std::string(texture.name), textures_->view(texture.texture), texture.texture});
		retained.push_back(texture.texture);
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
			releaseRetained();
			return makeError(
				"material definition '" + definition.name + "' requires texture '" + binding.name +
					"' or a semantic default",
				"eos.render");
		}
		auto defaulted = ensureDefaultTexture(binding.semantic);
		if (!defaulted) {
			releaseRetained();
			return makeError(defaulted.error().message, defaulted.error().code);
		}
		material.textures.push_back({std::string(binding.name), (*defaulted)->view, TextureHandle{}});
	}

	for (const MaterialSampler& sampler : desc.samplers) {
		if (sampler.name.empty()) {
			releaseRetained();
			return makeError("material sampler has no binding name", "eos.render");
		}
		const eos::material::BindingDesc* binding = findBinding(*definition.desc, 2, sampler.name);
		if (binding == nullptr || binding->kind != eos::material::BindingKind::Sampler) {
			releaseRetained();
			return makeError(
				"material definition '" + definition.name + "' has no sampler binding '" + std::string(sampler.name) +
					"'",
				"eos.render");
		}
		auto created = getSampler(sampler, binding->samplerType);
		if (!created) {
			releaseRetained();
			return makeError(created.error().message, created.error().code);
		}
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
		if (!created) {
			releaseRetained();
			return makeError(created.error().message, created.error().code);
		}
		material.samplers.push_back({binding.name, *created});
	}

	if (auto result = bindMaterial(definition, material); !result) {
		releaseRetained();
		return makeError(result.error().message, result.error().code);
	}
	return insert(std::move(material));
}

Result<MaterialRegistry::Handle> MaterialRegistry::clone(Handle handle) {
	if (!device_ || definitions_ == nullptr)
		return makeError("renderer is not initialized", "eos.render");
	const MaterialInstance* source = get(handle);
	if (source == nullptr)
		return makeError("invalid material handle", "eos.render");
	if (source->definition >= definitions_->size())
		return makeError("material instance has no definition", "eos.render");
	const MaterialDefinition& definition = (*definitions_)[source->definition];

	MaterialInstance candidate = *source;
	candidate.uniformBuffer = {};
	candidate.bindGroup = {};
	candidate.prepassBindGroup = {};
	candidate.shadowBindGroup = {};
	candidate.passes.clear();
	candidate.depthPrepassPipelines.clear();
	candidate.depthEqualForwardPipelines.clear();
	std::vector<eos::world::TextureHandle> retained;
	const auto releaseRetained = [&]() {
		if (textures_ == nullptr)
			return;
		for (const eos::world::TextureHandle texture : retained)
			(void)textures_->release(texture);
	};
	for (const MaterialTextureRef& ref : candidate.textures) {
		if (!ref.handle)
			continue;
		if (auto result = textures_->retain(ref.handle); !result) {
			releaseRetained();
			return makeError(result.error().message, result.error().code);
		}
		retained.push_back(ref.handle);
	}
	if (auto result = createUniformBufferAndUpload(candidate); !result) {
		releaseRetained();
		return makeError(result.error().message, result.error().code);
	}
	if (auto result = bindMaterial(definition, candidate); !result) {
		releaseRetained();
		return makeError(result.error().message, result.error().code);
	}
	return insert(std::move(candidate));
}

Result<void> MaterialRegistry::destroy(Handle handle) {
	MaterialInstance* material = get(handle);
	if (material == nullptr)
		return makeError("invalid material handle", "eos.render");
	(void)releaseMaterialTextures(*material);
	if (!slots_.destroy(handle))
		return makeError("invalid material handle", "eos.render");
	return {};
}

Result<void> MaterialRegistry::createTexture(const MaterialTexture& texture, DefaultTextureResource& out) {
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

Result<wgpu::Sampler> MaterialRegistry::getSampler(const MaterialSampler& sampler, wgpu::SamplerBindingType type) {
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

Result<wgpu::Sampler> MaterialRegistry::getDefaultSampler(std::string_view name, wgpu::SamplerBindingType type) {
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

Result<const MaterialRegistry::DefaultTextureResource*> MaterialRegistry::ensureDefaultTexture(std::string_view name) {
	for (const DefaultTextureResource& texture : defaultTextures_) {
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
	DefaultTextureResource resource;
	if (auto result = createTexture(texture, resource); !result)
		return makeError(result.error().message, result.error().code);
	defaultTextures_.push_back(std::move(resource));
	return &defaultTextures_.back();
}

Result<wgpu::BindGroup> MaterialRegistry::createBindGroup(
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

Result<void> MaterialRegistry::buildMaterialBindGroups(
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
	} else if (materialPrepassPass(definition) != nullptr) {
		prepassBindGroup = bindGroup;
	} else {
		if (prepassDescription_ == nullptr)
			return makeError("renderer has no prepass pack", "eos.render");
		auto createdPrepass =
			createBindGroup(prepassMaterialLayout_, *prepassDescription_, 2, material, "prepass material bind group");
		if (!createdPrepass)
			return makeError(createdPrepass.error().message, createdPrepass.error().code);
		prepassBindGroup = *createdPrepass;
	}

	shadowBindGroup = {};
	const bool declaredShadow = materialPassIndex(definition, eos::material::PassKind::Shadow) != UINT32_MAX;
	if (material.castShadow && !declaredShadow) {
		if (shadowDescription_ == nullptr)
			return makeError("renderer has no shadow pack", "eos.render");
		auto createdShadow =
			createBindGroup(prepassMaterialLayout_, *shadowDescription_, 2, material, "shadow material bind group");
		if (!createdShadow)
			return makeError(createdShadow.error().message, createdShadow.error().code);
		shadowBindGroup = *createdShadow;
	}
	return {};
}

Result<void> MaterialRegistry::bindMaterial(const MaterialDefinition& definition, MaterialInstance& material) {
	return buildMaterialBindGroups(
		definition, material, material.bindGroup, material.prepassBindGroup, material.shadowBindGroup);
}

} // namespace eos::render
