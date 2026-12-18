#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/core/error.h"
#include "eos/core/slot_map.h"
#include "eos/material/package.h"
#include "eos/render/mesh_registry.h"
#include "eos/render/texture_registry.h"
#include "eos/world/handles.h"

namespace eos::gpu {
class UploadRing;
}

namespace eos::render {

// One compiled material-pass entry. The owner supplies the material instance.
struct PassVariantKey {
	eos::material::PassKind kind = eos::material::PassKind::Forward;
	uint32_t featureMask = 0;

	[[nodiscard]] friend constexpr bool operator==(const PassVariantKey&, const PassVariantKey&) noexcept = default;
};

BOOST_DESCRIBE_STRUCT(PassVariantKey, (), (kind, featureMask))

[[nodiscard]] inline size_t hash_value(const PassVariantKey& value) noexcept { return eos::hashDescribe(value); }

struct PipelineRef {
	uint32_t pipelineId = UINT32_MAX;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return pipelineId != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const PipelineRef&, const PipelineRef&) noexcept = default;
};

struct MaterialTextureRef {
	std::string name;
	wgpu::TextureView view;
	eos::world::TextureHandle handle;
};

struct SamplerResource {
	std::string name;
	wgpu::Sampler sampler;
};

// A material binding to a shared registry texture. addMaterial retains the
// handle; destroyMaterial releases the material's reference.
struct MaterialTextureBinding {
	std::string_view name;
	TextureHandle texture;
};

// A named sampler resource. Missing sampler resources fall back to a linear
// repeat sampler with the binding's declared sampler type.
struct MaterialSampler {
	std::string_view name;
	wgpu::AddressMode addressU = wgpu::AddressMode::Repeat;
	wgpu::AddressMode addressV = wgpu::AddressMode::Repeat;
	wgpu::AddressMode addressW = wgpu::AddressMode::Repeat;
	wgpu::FilterMode magFilter = wgpu::FilterMode::Linear;
	wgpu::FilterMode minFilter = wgpu::FilterMode::Linear;
	wgpu::MipmapFilterMode mipmapFilter = wgpu::MipmapFilterMode::Linear;
	uint16_t maxAnisotropy = 1;
	wgpu::CompareFunction compare = wgpu::CompareFunction::Undefined;
};

using MaterialParameterValue = std::variant<float, int, bool, eos::math::Vec2f, eos::math::Vec3f, eos::math::Vec4f>;

// One reflected material parameter supplied by the caller. The material source
// owns the default value; this list overrides it by name.
struct MaterialParameter {
	std::string name;
	MaterialParameterValue value;
};

class MaterialParameterList {
public:
	void set(std::string_view name, float value) { values_.push_back({std::string(name), value}); }
	void set(std::string_view name, int value) { values_.push_back({std::string(name), value}); }
	void set(std::string_view name, bool value) { values_.push_back({std::string(name), value}); }
	void set(std::string_view name, const eos::math::Vec2f& value) { values_.push_back({std::string(name), value}); }
	void set(std::string_view name, const eos::math::Vec3f& value) { values_.push_back({std::string(name), value}); }
	void set(std::string_view name, const eos::math::Vec4f& value) { values_.push_back({std::string(name), value}); }

	[[nodiscard]] std::span<const MaterialParameter> span() const noexcept { return values_; }

private:
	std::vector<MaterialParameter> values_;
};

struct MaterialDesc {
	// Empty selects the first loaded material definition.
	std::string definition;
	eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
	float alphaCutoff = 0.0f;
	bool doubleSided = false;
	// Generic reflected parameters. Missing parameters use the material
	// source's emitted defaults.
	std::span<const MaterialParameter> parameters;

	// Optional per-instance shadow overrides. Empty uses the material pack's
	// material-level shadow flags.
	std::optional<bool> castShadow;
	std::optional<bool> receiveShadow;
	std::optional<bool> selfShadow;

	// Runtime override for glTF alpha-mode BLEND and similar content. The
	// material pack's per-pass state remains the default.
	eos::material::BlendMode blend = eos::material::BlendMode::Opaque;
	bool overrideBlend = false;
	// VRM transparentWithZWrite: keep the blended material depth-writing.
	bool transparentWithZWrite = false;
	// Signed queue offset applied to every pass while preserving pass offsets
	// (for example VRM renderQueueOffsetNumber).
	int32_t queueOffset = 0;
	std::span<const MaterialTexture> textures;
	std::span<const MaterialTextureBinding> textureHandles;
	std::span<const MaterialSampler> samplers;
};

// Applies a generic parameter list to a reflected block. Unknown names or
// values larger than the reflected field are errors.
[[nodiscard]] Result<void>
applyMaterialParameters(std::span<const MaterialParameter> parameters, eos::material::ParameterBlock& block);

struct MaterialInstance {
	uint32_t definition = UINT32_MAX;
	int32_t queueOffset = 0;
	bool doubleSided = false;
	bool castShadow = true;
	bool receiveShadow = true;
	bool selfShadow = true;
	eos::material::RenderState shadowState;
	std::optional<bool> castShadowOverride;
	std::optional<bool> receiveShadowOverride;
	std::optional<bool> selfShadowOverride;
	eos::material::BlendMode blend = eos::material::BlendMode::Opaque;
	bool overrideBlend = false;
	bool transparentWithZWrite = false;
	eos::material::RenderState renderState;
	eos::material::RenderState prepassState;
	eos::material::RenderState outlineState;
	eos::material::RenderState overlayState;
	eos::material::RenderState eyebrowState;
	wgpu::Buffer uniformBuffer;
	uint64_t uniformSize = 0;
	std::vector<MaterialTextureRef> textures;
	std::vector<SamplerResource> samplers;
	wgpu::BindGroup bindGroup;
	wgpu::BindGroup prepassBindGroup;
	wgpu::BindGroup shadowBindGroup;
	FlatMap<PassVariantKey, PipelineRef> passes;
	FlatMap<uint32_t, PipelineRef> depthPrepassPipelines;
	FlatMap<uint32_t, PipelineRef> depthEqualForwardPipelines;
	std::vector<std::byte> parameters;
	// Cached specialization bits derived from the parameter block.
	uint32_t specializations = 0;
	eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
	float outlineWidth = 0.0f;
	std::string outlineEnableParameter;
	bool hasOutline = false;
};

// Compiled shader and pass metadata for one loaded material definition.
struct CompiledVariant {
	uint32_t featureMask = 0;
	wgpu::ShaderModule vertex;
	wgpu::ShaderModule fragment;
	// Vertex-buffer slot for each physical stream, or -1 when unused.
	std::array<int8_t, kVertexStreamCount> streamSlots{};
};

struct PassModules {
	const eos::material::PassDesc* desc = nullptr;
	// Sorted by feature mask. Keys are sparse; storage is dense.
	std::vector<CompiledVariant> variants;

	[[nodiscard]] const CompiledVariant* find(uint32_t featureMask) const noexcept;
};

struct MaterialDefinition {
	std::string name;
	size_t libraryIndex = 0;
	const eos::material::MaterialDesc* desc = nullptr;
	std::vector<PassModules> passes;
	wgpu::BindGroupLayout materialLayout;
	wgpu::PipelineLayout pipelineLayout;
	wgpu::PipelineLayout shadowPipelineLayout;
	uint32_t overrideRevision = 0;
	// Forward vertex shaders must mark clip position @invariant for the
	// depth-prepass and forward-at-Equal pipelines to agree bit-for-bit. Packs
	// built by an older compiler without the marker stay on the normal forward
	// path.
	bool depthPrepassCapable = true;
};

[[nodiscard]] const eos::material::PassDesc* materialForwardPass(const MaterialDefinition& definition) noexcept;
[[nodiscard]] const eos::material::PassDesc* materialPrepassPass(const MaterialDefinition& definition) noexcept;
[[nodiscard]] uint32_t materialPassIndex(const MaterialDefinition& definition, eos::material::PassKind kind) noexcept;
[[nodiscard]] uint32_t
materialVariantMaskFor(const MaterialDefinition& definition, eos::material::PassKind kind) noexcept;
[[nodiscard]] uint64_t materialUniformSize(const eos::material::MaterialDesc& material) noexcept;
[[nodiscard]] float materialFloatParameter(
	std::span<const std::byte> bytes,
	const eos::material::MaterialDesc& material,
	std::string_view name,
	float fallback) noexcept;
[[nodiscard]] uint32_t materialInstanceSpecializations(
	std::span<const std::byte> bytes,
	const eos::material::MaterialDesc& material,
	bool receiveShadowFallback) noexcept;
[[nodiscard]] MaterialInstance
resolveMaterialInstanceState(const MaterialDefinition& definition, MaterialInstance material);

class MaterialRegistry {
public:
	using Handle = eos::world::MaterialHandle;

	// Device, upload ring, texture registry and the current definition table
	// are captured once. Definitions stay owned by the renderer.
	void initialize(
		wgpu::Device device,
		wgpu::Queue queue,
		eos::gpu::UploadRing* upload,
		TextureRegistry* textures,
		const std::vector<MaterialDefinition>* definitions,
		wgpu::BindGroupLayout prepassMaterialLayout,
		const eos::material::MaterialDesc* prepassDescription,
		const eos::material::MaterialDesc* shadowDescription) noexcept;

	// Creates the material uniform block, retains textures, resolves samplers
	// and builds its bind groups. Failures roll back every retained texture.
	[[nodiscard]] Result<Handle> add(const MaterialDesc& desc);
	[[nodiscard]] Result<Handle> clone(Handle handle);
	[[nodiscard]] Result<void> destroy(Handle handle);
	[[nodiscard]] Result<void> uploadUniform(const MaterialInstance& material);
	[[nodiscard]] Result<void> bindMaterial(const MaterialDefinition& definition, MaterialInstance& material);

	[[nodiscard]] Handle insert(MaterialInstance material) { return slots_.emplace(std::move(material)); }
	[[nodiscard]] bool erase(Handle handle) noexcept { return slots_.destroy(handle); }
	[[nodiscard]] MaterialInstance* get(Handle handle) noexcept { return slots_.get(handle); }
	[[nodiscard]] const MaterialInstance* get(Handle handle) const noexcept { return slots_.get(handle); }
	[[nodiscard]] MaterialInstance& at(uint32_t slot) noexcept { return slots_.at(slot); }
	[[nodiscard]] const MaterialInstance& at(uint32_t slot) const noexcept { return slots_.at(slot); }
	[[nodiscard]] MaterialInstance& operator[](uint32_t slot) noexcept { return slots_.at(slot); }
	[[nodiscard]] const MaterialInstance& operator[](uint32_t slot) const noexcept { return slots_.at(slot); }
	[[nodiscard]] bool occupied(uint32_t slot) const noexcept { return slots_.occupied(slot); }
	[[nodiscard]] uint32_t generation(uint32_t slot) const noexcept { return slots_.generation(slot); }
	[[nodiscard]] std::size_t slotCount() const noexcept { return slots_.slotCount(); }
	[[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }
	[[nodiscard]] bool empty() const noexcept { return slots_.empty(); }

	template <class Fn>
	void forEach(Fn&& fn) {
		slots_.forEach(std::forward<Fn>(fn));
	}
	template <class Fn>
	void forEach(Fn&& fn) const {
		slots_.forEach(std::forward<Fn>(fn));
	}

	void clear() noexcept;

private:
	struct SamplerKey {
		wgpu::AddressMode addressU = wgpu::AddressMode::Repeat;
		wgpu::AddressMode addressV = wgpu::AddressMode::Repeat;
		wgpu::AddressMode addressW = wgpu::AddressMode::Repeat;
		wgpu::FilterMode magFilter = wgpu::FilterMode::Linear;
		wgpu::FilterMode minFilter = wgpu::FilterMode::Linear;
		wgpu::MipmapFilterMode mipmapFilter = wgpu::MipmapFilterMode::Linear;
		uint16_t maxAnisotropy = 1;
		wgpu::CompareFunction compare = wgpu::CompareFunction::Undefined;

		[[nodiscard]] friend bool operator==(const SamplerKey&, const SamplerKey&) = default;
	};
	struct DefaultTextureResource {
		std::string name;
		wgpu::Texture texture;
		wgpu::TextureView view;
	};

	[[nodiscard]] Result<void> releaseMaterialTextures(MaterialInstance& material) noexcept;
	[[nodiscard]] Result<wgpu::BindGroup> createBindGroup(
		wgpu::BindGroupLayout layout,
		const eos::material::MaterialDesc& layoutSource,
		uint32_t group,
		const MaterialInstance& material,
		const char* label);
	[[nodiscard]] Result<void> buildMaterialBindGroups(
		const MaterialDefinition& definition,
		const MaterialInstance& material,
		wgpu::BindGroup& bindGroup,
		wgpu::BindGroup& prepassBindGroup,
		wgpu::BindGroup& shadowBindGroup);
	[[nodiscard]] Result<wgpu::Sampler> getSampler(const MaterialSampler& sampler, wgpu::SamplerBindingType type);
	[[nodiscard]] Result<wgpu::Sampler> getDefaultSampler(std::string_view name, wgpu::SamplerBindingType type);
	[[nodiscard]] Result<void> createTexture(const MaterialTexture& texture, DefaultTextureResource& out);
	[[nodiscard]] Result<const DefaultTextureResource*> ensureDefaultTexture(std::string_view name);
	[[nodiscard]] Result<void> createUniformBufferAndUpload(MaterialInstance& material);

	wgpu::Device device_;
	wgpu::Queue queue_;
	eos::gpu::UploadRing* upload_ = nullptr;
	TextureRegistry* textures_ = nullptr;
	const std::vector<MaterialDefinition>* definitions_ = nullptr;
	wgpu::BindGroupLayout prepassMaterialLayout_;
	const eos::material::MaterialDesc* prepassDescription_ = nullptr;
	const eos::material::MaterialDesc* shadowDescription_ = nullptr;
	std::vector<std::pair<SamplerKey, wgpu::Sampler>> samplerCache_;
	std::vector<DefaultTextureResource> defaultTextures_;
	eos::SlotMap<MaterialInstance, eos::world::MaterialTag> slots_;
};

} // namespace eos::render
