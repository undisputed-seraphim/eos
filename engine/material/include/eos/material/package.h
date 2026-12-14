#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/core/error.h"

namespace eos::material {

enum class BindingKind {
	UniformBuffer,
	Texture,
	Sampler,
	StorageBuffer,
};

enum class PassKind {
	Forward,
	Prepass,
	Shadow,
	Outline,
	Overlay,
	Eyebrow,
	Custom,
};

inline constexpr size_t kPassKindCount = 7;

[[nodiscard]] constexpr size_t passKindIndex(PassKind kind) noexcept { return static_cast<size_t>(kind); }

// Feature bits shared by matc, the material pack and the renderer. The numeric
// values are part of the pack format.
enum class Feature : uint32_t {
	Skinning = 1u << 0,
	Morph = 1u << 1,
	AlphaMask = 1u << 2,
	ShadowReceive = 1u << 3,
};

inline constexpr uint32_t featureBit(Feature feature) noexcept { return static_cast<uint32_t>(feature); }

inline constexpr uint32_t kKnownFeatureMask = featureBit(Feature::Skinning) | featureBit(Feature::Morph) |
											  featureBit(Feature::AlphaMask) | featureBit(Feature::ShadowReceive);

inline constexpr uint32_t kDeformationFeatureMask = featureBit(Feature::Skinning) | featureBit(Feature::Morph);

enum class BlendMode {
	Opaque,
	Alpha,
	Additive,
	Premultiplied,
};

struct StencilFaceState {
	wgpu::CompareFunction compare = wgpu::CompareFunction::Always;
	wgpu::StencilOperation failOp = wgpu::StencilOperation::Keep;
	wgpu::StencilOperation depthFailOp = wgpu::StencilOperation::Keep;
	wgpu::StencilOperation passOp = wgpu::StencilOperation::Keep;

	[[nodiscard]] friend constexpr bool operator==(const StencilFaceState&, const StencilFaceState&) noexcept = default;
};

struct StencilState {
	uint32_t readMask = 0xFF;
	uint32_t writeMask = 0xFF;
	uint32_t reference = 0;
	StencilFaceState front{};
	StencilFaceState back{};

	[[nodiscard]] friend constexpr bool operator==(const StencilState&, const StencilState&) noexcept = default;
};

BOOST_DESCRIBE_STRUCT(StencilFaceState, (), (compare, failOp, depthFailOp, passOp))
BOOST_DESCRIBE_STRUCT(StencilState, (), (readMask, writeMask, reference, front, back))

[[nodiscard]] inline size_t hash_value(const StencilFaceState& value) noexcept { return eos::hashDescribe(value); }
[[nodiscard]] inline size_t hash_value(const StencilState& value) noexcept { return eos::hashDescribe(value); }

struct ShadowState {
	bool cast = true;
	bool receive = true;
	bool self = true;
};

struct RenderState {
	uint32_t queue = 2000;
	uint32_t priority = 0;
	wgpu::CullMode cull = wgpu::CullMode::Back;
	bool depthTest = true;
	bool depthWrite = true;
	BlendMode blend = BlendMode::Opaque;
	StencilState stencil{};
};

struct BindingDesc {
	std::string name;
	uint32_t group = 0;
	uint32_t binding = 0;
	BindingKind kind = BindingKind::UniformBuffer;
	uint64_t minBindingSize = 0;
	uint32_t visibility = 0;
	bool readOnly = true;
	wgpu::TextureSampleType sampleType = wgpu::TextureSampleType::Float;
	wgpu::TextureViewDimension viewDimension = wgpu::TextureViewDimension::e2D;
	bool multisampled = false;
	wgpu::SamplerBindingType samplerType = wgpu::SamplerBindingType::Filtering;
	// Engine-independent texture fallback requested by the material source
	// (white, black, flatNormal, ramp).
	std::string semantic;
	// Texture bindings declare whether contents are sRGB colour ("srgb", the
	// default) or linear data ("linear", e.g. normals, masks, ramp).
	bool srgb = true;
};

enum class ParameterType {
	Unknown,
	Float,
	Int,
	Uint,
	Bool,
	Vec2,
	Vec3,
	Vec4,
};

struct ParameterDesc {
	std::string name;
	uint32_t offset = 0;
	uint32_t size = 0;
	// Values emitted by the material source; empty means zero-initialised.
	std::vector<float> defaultValue;
	ParameterType type = ParameterType::Unknown;
};

struct OverrideDesc {
	std::string name;
	uint32_t id = 0;
	std::string stage = "fragment";
	// UINT32_MAX means the override applies to every pass or variant.
	uint32_t pass = UINT32_MAX;
	uint32_t variant = UINT32_MAX;
};

struct VertexInputDesc {
	std::string name;
	std::string semantic;
	uint32_t location = 0;
	std::string type;
};

struct VariantDesc {
	uint32_t key = 0;
	std::string vertexEntry;
	std::string fragmentEntry;
	std::string vertexWgsl;
	std::string fragmentWgsl;
	std::vector<VertexInputDesc> inputs;
};

struct PassDesc {
	std::string name = "main";
	PassKind kind = PassKind::Forward;
	// Optional material parameter that enables this pass at runtime. An empty
	// name means the pass is unconditional.
	std::string enableParameter;
	// Feature axes this pass compiles and accepts at runtime. UINT32_MAX means
	// "resolve from kind and declaredFeatureMask": forward uses every declared
	// axis, other passes use only deformation axes.
	uint32_t variantMask = UINT32_MAX;
	RenderState renderState;
	std::vector<VariantDesc> variants;

	[[nodiscard]] const VariantDesc* findVariant(uint32_t key) const noexcept;
};

struct MaterialDesc {
	std::string name;
	// Feature axes the definition supports. A deformation definition must
	// declare its own prepass and shadow passes so those passes can use the same
	// deformation stage as the forward pass.
	uint32_t declaredFeatureMask = 0;
	ShadowState shadow{};
	std::vector<PassDesc> passes;
	std::vector<BindingDesc> bindings;
	std::vector<ParameterDesc> parameters;
	std::vector<OverrideDesc> overrides;

	[[nodiscard]] const PassDesc* findPass(PassKind kind) const noexcept;
	[[nodiscard]] const PassDesc* findPass(std::string_view name) const noexcept;
	[[nodiscard]] const PassDesc* findForwardPass() const noexcept;
};

class Library {
public:
	static Result<Library> fromJson(std::string_view json);

	[[nodiscard]] std::string_view name() const noexcept { return name_; }
	[[nodiscard]] const MaterialDesc* find(std::string_view name) const noexcept;
	[[nodiscard]] const std::vector<MaterialDesc>& materials() const noexcept { return materials_; }

private:
	std::string name_;
	std::vector<MaterialDesc> materials_;
};

// One binding in an engine-owned layout (group 0, 1 or 3). Material packs may
// use a subset of these bindings, but every binding they declare must match the
// engine's kind, visibility and resource type.
struct LayoutBinding {
	uint32_t binding = 0;
	BindingKind kind = BindingKind::UniformBuffer;
	uint32_t visibility = 0;
	bool readOnly = true;
	uint64_t minBindingSize = 0;
	wgpu::TextureSampleType sampleType = wgpu::TextureSampleType::Float;
	wgpu::TextureViewDimension viewDimension = wgpu::TextureViewDimension::e2D;
	bool multisampled = false;
	wgpu::SamplerBindingType samplerType = wgpu::SamplerBindingType::Filtering;
};

// Validates the material's bindings in `group` against an engine-owned layout.
// Missing engine bindings are allowed (the shader simply does not use them);
// unknown, mismatched or over-broad bindings are rejected.
[[nodiscard]] Result<void>
validateGroupLayout(const MaterialDesc& material, uint32_t group, std::span<const LayoutBinding> engineBindings);

// Deforming materials must declare prepass and shadow passes that cover every
// forward variant.
[[nodiscard]] Result<void> validateDeformationMaterial(const MaterialDesc& material);

// Typed view over a material's reflected parameter block. The renderer copies
// values into a CPU byte buffer and uploads it to the material UBO.
class ParameterBlock {
public:
	explicit ParameterBlock(const MaterialDesc& material);

	[[nodiscard]] const ParameterDesc* find(std::string_view name) const noexcept;
	bool setBytes(std::string_view name, const void* data, size_t size);
	template <class T>
	bool set(std::string_view name, const T& value) {
		return setBytes(name, &value, sizeof(T));
	}

	[[nodiscard]] const std::vector<std::byte>& bytes() const noexcept { return bytes_; }

private:
	const MaterialDesc* material_ = nullptr;
	std::vector<std::byte> bytes_;
};

[[nodiscard]] Result<wgpu::ShaderModule>
createShaderModule(const wgpu::Device& device, const char* label, std::string_view wgsl);

// Builds a bind-group layout for one group from the reflected bindings. An
// empty group is valid and produces an empty layout.
[[nodiscard]] Result<wgpu::BindGroupLayout>
createBindGroupLayout(const wgpu::Device& device, const MaterialDesc& material, uint32_t group);

} // namespace eos::material
