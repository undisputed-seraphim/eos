#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/gpu/context.h"
#include "eos/gpu/pipeline_cache.h"
#include "eos/gpu/stats.h"
#include "eos/gpu/upload_ring.h"
#include "eos/material/package.h"
#include "eos/render/frame_data.h"
#include "eos/render/frame_graph.h"
#include "eos/render/pipeline_desc.h"
#include "eos/render/resource_handles.h"
#include "eos/render/scene.h"
#include "eos/render/shadow.h"
#include "eos/render/texture_registry.h"

namespace eos::render {

struct Vertex {
	eos::math::Vec3f position{};
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec2f uv{};
	// xyz: tangent, w: bitangent sign. A zero xyz means "derive from UVs".
	eos::math::Vec4f tangent{0.0f, 0.0f, 0.0f, 1.0f};
};

// Usage-based vertex streams. Stream 0 is position, stream 1 carries
// normal/tangent/UVs, stream 2 joints/weights and stream 3 outline normals and
// vertex colour. Pipelines bind only the streams their vertex entry reflects.
inline constexpr uint32_t kVertexStreamCount = 4;
inline constexpr uint32_t kMaxVertexStreamAttributes = 8;

inline constexpr uint32_t kPositionStreamStride = 12;
inline constexpr uint32_t kAttributeStreamStride = 44;
inline constexpr uint32_t kSkinStreamStride = 16;
inline constexpr uint32_t kOutlineStreamStride = 28;

struct MeshSubmesh {
	uint32_t firstIndex = 0;
	uint32_t indexCount = 0;
	// UINT32_MAX means the render item's material.
	uint32_t material = UINT32_MAX;
};

// One glTF morph target. Deltas are object-space and all spans must either be
// empty or match the mesh vertex count.
struct MorphTargetDesc {
	std::span<const eos::math::Vec3f> positions;
	std::span<const eos::math::Vec3f> normals;
	std::span<const eos::math::Vec3f> tangents;
};

// One span per attribute. Missing optional spans are filled with zeros or read
// from the shared default stream at draw time.
struct MeshDesc {
	std::span<const eos::math::Vec3f> positions;
	std::span<const eos::math::Vec3f> normals;
	std::span<const eos::math::Vec4f> tangents;
	std::span<const eos::math::Vec2f> uvs;
	std::span<const eos::math::Vec2f> uv1s;
	std::span<const eos::math::Vec4f> colors;
	std::span<const eos::math::Vec3f> outlineNormals;
	std::span<const std::array<uint16_t, 4>> joints;
	std::span<const std::array<uint16_t, 4>> weights;
	std::span<const MorphTargetDesc> morphTargets;
	// Optional initial weights. Missing values default to zero.
	std::span<const float> morphWeights;
	std::span<const uint32_t> indices;
	std::span<const MeshSubmesh> submeshes;
	// Optional debug name for feature-resolution errors. The handle is always
	// included as well because names can repeat.
	std::string_view name;
};

// Per-character screen-space edge styling. The edge pass reads these values
// from its own storage buffer; group 0 is the reserved "no edges" handle.
struct EdgeGroupDesc {
	eos::math::Vec4f color{0.0f, 0.0f, 0.0f, 1.0f};
	// Width in NDC units, matching screen-space outlines. One NDC unit spans
	// half the viewport height, so the edge stays resolution-relative.
	float width = 0.01f;
	float threshold = 0.02f;
	bool enabled = true;
};

// Sort key for a draw inside the forward render pass. The render item supplies
// per-container queue/priority overrides; otherwise the pass state supplies
// them. Transparent draws sort back-to-front, then by item and pass order so an
// object's outline follows its own surface.
struct ForwardSortKey {
	uint32_t queue = 0;
	uint32_t priority = 0;
	float depth = 0.0f;
	uint32_t item = 0;
	uint32_t passOrder = 0;
	bool transparent = false;
};

[[nodiscard]] bool forwardSortLess(const ForwardSortKey& a, const ForwardSortKey& b) noexcept;

// Applies a signed material queue offset while clamping into the sort-key
// range. Pass offsets (for example outline +450) stay relative to the shifted
// base.
[[nodiscard]] constexpr uint32_t applyQueueOffset(uint32_t base, int32_t offset) noexcept {
	const int64_t shifted = static_cast<int64_t>(base) + static_cast<int64_t>(offset);
	if (shifted < 0)
		return 0;
	if (shifted > static_cast<int64_t>(UINT32_MAX))
		return UINT32_MAX;
	return static_cast<uint32_t>(shifted);
}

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

// Resolves required deformation bits and optional material specializations.
// The caller rejects required bits the definition does not declare.
[[nodiscard]] uint32_t resolveFeatureMask(uint32_t required, uint32_t declared, uint32_t specializations) noexcept;

// Per-pass specialization mask. Forward accepts every axis the pass declares;
// prepass, shadow and outline default to deformation axes only.
[[nodiscard]] uint32_t
resolvePassFeatureMask(uint32_t required, uint32_t specializations, uint32_t variantMask) noexcept;

// Human-readable bit names for feature-resolution errors.
[[nodiscard]] std::string featureMaskLabel(uint32_t mask);

// Derives the optional specialization bits from the final resolved parameter
// block. This is the single authoritative source used by per-draw resolution;
// generic parameter setters and convenience setters therefore agree.
[[nodiscard]] uint32_t resolveMaterialSpecializations(
	std::span<const std::byte> parameters,
	const eos::material::MaterialDesc& material,
	bool receiveShadowFallback) noexcept;

// Joints and weights are a paired contract. Kept pure so addMesh validation is
// testable without a GPU device.
[[nodiscard]] Result<void> validateMeshDeformationAttributes(bool hasJoints, bool hasWeights);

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
	void set(std::string name, float value) { values_.push_back({std::move(name), value}); }
	void set(std::string name, int value) { values_.push_back({std::move(name), value}); }
	void set(std::string name, bool value) { values_.push_back({std::move(name), value}); }
	void set(std::string name, const eos::math::Vec2f& value) { values_.push_back({std::move(name), value}); }
	void set(std::string name, const eos::math::Vec3f& value) { values_.push_back({std::move(name), value}); }
	void set(std::string name, const eos::math::Vec4f& value) { values_.push_back({std::move(name), value}); }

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

struct CharacterDesc {
	// Multiplies the material's physical light before the toon ramp.
	float keyLightNormalization = 0.0f;
	// Extra outline width scale; 1 keeps the material value.
	float outlineWidthScale = 1.0f;
	// Added to the material's eyebrow depth push.
	float eyebrowDepthPush = 0.0f;
	// UINT32_MAX keeps the material/renderable stencil reference.
	uint32_t stencilReference = UINT32_MAX;
	// Optional key-light override. Shadows continue to use the scene light.
	bool overrideKeyLight = false;
	eos::math::Vec3f lightDirection{0.0f, 1.0f, 0.0f};
	eos::math::Vec3f lightColor{1.0f, 1.0f, 1.0f};
	float illuminance = 100000.0f;
};

struct ShadowFlags {
	bool cast = true;
	bool receive = true;
	bool self = true;
};

// Resolves pack-level shadow flags against optional per-instance overrides.
[[nodiscard]] ShadowFlags
resolveShadowFlags(const eos::material::MaterialDesc& pack, const MaterialDesc& instance) noexcept;

// Applies the double-sided cull override without disabling culling on the
// outline pass. The outline keeps its authored front-face cull so the inverted
// hull stays visible.
[[nodiscard]] wgpu::CullMode
resolvePassCull(bool doubleSided, eos::material::PassKind kind, wgpu::CullMode authored) noexcept;

// Per-view overrides only. The active camera, light and ambient environment
// live on Scene so a view cannot drift from the scene it renders.
struct View {
	uint32_t outputTransform = 1;
	// When false, shadow sampling returns fully lit and casters are skipped.
	bool shadows = true;
};

struct MaterialPackSource {
	std::string name;
	std::string_view json;
};

struct RendererConfig {
	std::vector<MaterialPackSource> materialPacks;
	std::string_view outputJson;
	std::string_view prepassJson;
	std::string_view shadowJson;
	// Optional screen-space edge post passes. Empty disables the pass.
	std::string_view edgeJson;
	std::string_view edgeMaskJson;
	std::string_view outputName = "lit_output";
	std::string_view prepassName = "lit_prepass";
	std::string_view shadowName = "lit_shadow";
	std::string_view edgeName = "lit_edges";
	std::string_view edgeMaskName = "lit_edge_mask";
};

// Group-3 storage layout, one entry per render item. The four scalar words are
// the prepass/edge/character words; the first is the entity id and the second
// the screen-space edge group written to the prepass ID target.
struct ObjectData {
	eos::math::Mat4f model;
	eos::math::Mat4f normalMatrix;
	uint32_t id = 1;
	uint32_t edgeGroup = 0;
	// 0 = no character override.
	uint32_t characterIndex = 0;
	// 0 = identity joint palette.
	uint32_t skinOffset = 0;
	// Target-major morph delta base and per-instance weight base.
	uint32_t morphOffset = 0;
	uint32_t morphWeightOffset = 0;
	uint32_t morphVertexCount = 0;
	uint32_t morphTargetCount = 0;
};

static_assert(sizeof(ObjectData) == 160);

// Per-frame skinned world-bounds cache keyed by (skin, mesh). The bounds
// depend on both the joint palette and the mesh local bounds, so a shared skin
// must not return the first mesh's bounds to every render item.
class SkinnedBoundsCache {
public:
	void advanceFrame() noexcept;
	[[nodiscard]] eos::math::AABB query(
		uint32_t skin,
		uint32_t mesh,
		const eos::math::AABB& meshBounds,
		std::span<const eos::math::Mat4f> palette) noexcept;
	void clear() noexcept;

private:
	uint32_t frame_ = 0;
	std::vector<std::pair<uint64_t, eos::math::AABB>> entries_;
};

// Engine renderer: instanced forward rendering with a material-definition
// registry, mesh registry, depth/normal/ID prepass, 4x MSAA and an explicit
// output transform.
class Renderer {
public:
	Renderer() = default;
	~Renderer() = default;
	Renderer(const Renderer&) = delete;
	Renderer& operator=(const Renderer&) = delete;

	Result<void> initialize(const gpu::Context& context, const RendererConfig& config);
	Result<void> prepare(Scene& scene, wgpu::TextureFormat targetFormat);
	[[nodiscard]] bool ready(wgpu::TextureFormat targetFormat) const;
	[[nodiscard]] bool initialized() const noexcept { return device_ != nullptr; }

	Result<MeshHandle> addMesh(std::span<const Vertex> vertices, std::span<const uint32_t> indices);
	Result<MeshHandle> addMesh(const MeshDesc& desc);
	Result<void> destroyMesh(MeshHandle handle);
	Result<MaterialHandle> addMaterial(const MaterialDesc& desc);
	Result<void> destroyMaterial(MaterialHandle handle);
	Result<TextureHandle> addTexture(const MaterialTexture& texture);
	Result<void> retainTexture(TextureHandle handle);
	Result<void> releaseTexture(TextureHandle handle);
	Result<void> destroyTexture(TextureHandle handle);
	[[nodiscard]] uint32_t textureRefCount(TextureHandle handle) const noexcept;
	Result<void> setMaterialBaseColor(MaterialHandle handle, const eos::math::Vec4f& color);
	Result<void> setMaterialAlphaCutoff(MaterialHandle handle, float cutoff);
	Result<void>
	setMaterialParameter(MaterialHandle handle, std::string_view name, const MaterialParameterValue& value);
	template <class T>
	Result<void> setMaterialParameter(MaterialHandle handle, std::string_view name, const T& value) {
		return setMaterialParameter(handle, name, MaterialParameterValue{value});
	}
	Result<void> setOverride(std::string_view name, double value);

	// Checks mesh/material feature and pass compatibility without creating a
	// pipeline. Asset loaders and other add-time code call this before
	// RenderableManager::add so a bad pair is reported where it is introduced.
	Result<void> validateRenderable(const RenderableDesc& desc) const;

	// Allocates a dense screen-space edge group. Group 0 is reserved for "no
	// edges"; the post pass reads the group id from the prepass ID target.
	Result<EdgeGroupHandle> createEdgeGroup();
	Result<void> configureEdgeGroup(EdgeGroupHandle handle, const EdgeGroupDesc& desc);
	Result<void> destroyEdgeGroup(EdgeGroupHandle handle);

	// Allocates a per-instance joint palette. Palette 0 is the identity matrix
	// used by unskinned draws; setSkinPalette replaces one skin's matrices,
	// which are uploaded once per frame from the prepared render list.
	Result<SkinHandle> createSkin();
	Result<void> setSkinPalette(SkinHandle handle, std::span<const eos::math::Mat4f> palette);
	Result<void> destroySkin(SkinHandle handle);

	// Per-character light and pass overrides read from group 3.
	Result<CharacterHandle> createCharacter();
	Result<void> configureCharacter(CharacterHandle handle, const CharacterDesc& desc);
	Result<void> destroyCharacter(CharacterHandle handle);

	// The forward depth-stencil format chosen for this device.
	[[nodiscard]] wgpu::TextureFormat depthStencilFormat() const noexcept { return depthStencilFormat_; }
	[[nodiscard]] bool uses32BitDepth() const noexcept {
		return depthStencilFormat_ == wgpu::TextureFormat::Depth32FloatStencil8;
	}

	// Chooses the forward depth-stencil format from adapter capabilities:
	// Qualcomm prefers the portable 24-bit format, everything else uses the
	// 32-bit float format when the feature is present.
	[[nodiscard]] static wgpu::TextureFormat
	selectForwardDepthStencil(const eos::gpu::Capabilities& capabilities) noexcept;

	// Reloads every definition in a pack. Bindings and parameters must stay
	// compatible; a layout or uniform-size change requires a restart.
	Result<void> reloadMaterialPack(std::string_view json);
	Result<void> reloadMaterialPackFromFile(const std::string& path);

	Result<void> render(
		Scene& scene,
		const View& view,
		const wgpu::TextureView& target,
		wgpu::TextureFormat targetFormat,
		uint32_t width,
		uint32_t height);

	// Releases GPU resources. Call before destroying the Context/device.
	void shutdown();

	[[nodiscard]] const gpu::FrameStats& stats() const noexcept { return stats_; }

private:
	struct VertexStream {
		wgpu::Buffer buffer;
		uint32_t stride = 0;
		uint32_t count = 0;
	};

	struct MorphDeltaVertex {
		eos::math::Vec4f position;
		eos::math::Vec4f normal;
		eos::math::Vec4f tangent;
	};
	static_assert(sizeof(MorphDeltaVertex) == 48);

	struct Mesh {
		std::string name;
		std::array<VertexStream, kVertexStreamCount> streams;
		wgpu::Buffer indexBuffer;
		uint32_t indexCount = 0;
		std::vector<MeshSubmesh> submeshes;
		eos::math::AABB bounds = eos::math::AABB::empty();
		uint32_t featureMask = 0;
		uint32_t morphOffset = 0;
		uint32_t morphVertexCount = 0;
		uint32_t morphTargetCount = 0;
		std::vector<float> morphWeights;
		uint32_t maxJointIndex = 0;
	};

	struct TextureResource {
		std::string name;
		wgpu::Texture texture;
		wgpu::TextureView view;
	};

	struct MaterialTextureRef {
		std::string name;
		wgpu::TextureView view;
		TextureHandle handle;
	};

	struct SamplerResource {
		std::string name;
		wgpu::Sampler sampler;
	};

	struct SkinResource {
		std::vector<eos::math::Mat4f> palette;
	};

	struct CharacterResource {
		CharacterDesc desc;
	};

	struct CharacterData {
		eos::math::Vec4f lightDirIntensity{0.0f, 1.0f, 0.0f, 100000.0f};
		eos::math::Vec4f lightColor{1.0f, 1.0f, 1.0f, 0.0f};
		// x: key-light normalization, y: eyebrow push, z: outline scale, w: override flag.
		eos::math::Vec4f settings{0.0f, 0.0f, 1.0f, 0.0f};
	};
	static_assert(sizeof(CharacterData) == 48);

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
		std::vector<std::byte> parameters;
		// Cached specialization bits derived from the parameter block.
		uint32_t specializations = 0;
		eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
		float outlineWidth = 0.0f;
		std::string outlineEnableParameter;
		bool hasOutline = false;
	};

	struct MaterialTextureGuard {
		Renderer* renderer = nullptr;
		std::vector<TextureHandle> handles;
		~MaterialTextureGuard();
		void release() noexcept { handles.clear(); }
	};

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
	};

	struct Batch {
		uint32_t mesh = UINT32_MAX;
		uint32_t material = UINT32_MAX;
		uint32_t firstInstance = 0;
		uint32_t instanceCount = 0;
		uint32_t featureMask = 0;
		uint32_t stencilReference = UINT32_MAX;
	};

	struct ForwardDraw {
		Batch batch;
		eos::material::PassKind kind = eos::material::PassKind::Forward;
		ForwardSortKey key;
	};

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

	[[nodiscard]] const eos::material::PassDesc* forwardPass(const MaterialDefinition& definition) const noexcept;
	[[nodiscard]] const eos::material::PassDesc* prepassPass(const MaterialDefinition& definition) const noexcept;
	[[nodiscard]] uint32_t passIndex(const MaterialDefinition& definition, eos::material::PassKind kind) const noexcept;

	[[nodiscard]] static bool transparent(const MaterialInstance& material) noexcept {
		return material.renderState.blend != eos::material::BlendMode::Opaque;
	}
	[[nodiscard]] static bool prepassEligible(const MaterialInstance& material) noexcept {
		return !transparent(material) || material.renderState.depthWrite;
	}

	Result<void> requestOutputPipeline(wgpu::TextureFormat format, PipelineRef& out);
	Result<void> requestEdgePipeline(wgpu::TextureFormat format, PipelineRef& out);
	Result<void> requestEdgeMaskPipeline(wgpu::TextureFormat format, PipelineRef& out);
	Result<PipelineRef> requestPassPipeline(
		MaterialInstance& material,
		eos::material::PassKind kind,
		uint32_t featureMask,
		const Mesh* mesh = nullptr,
		uint32_t meshIndex = UINT32_MAX);
	Result<void> validatePassRequirement(
		const MaterialDefinition& definition,
		eos::material::PassKind kind,
		uint32_t featureMask,
		const Mesh* mesh,
		uint32_t meshIndex) const;
	[[nodiscard]] Result<uint32_t> resolveDrawFeatureMask(
		const MaterialDefinition& definition,
		const MaterialInstance& material,
		uint32_t required,
		const Mesh* mesh,
		uint32_t meshIndex) const;
	[[nodiscard]] std::vector<eos::material::PassKind>
	requiredPasses(const MaterialDefinition& definition, const MaterialInstance& material) const;
	[[nodiscard]] uint32_t
	variantMaskFor(const MaterialDefinition& definition, eos::material::PassKind kind) const noexcept;
	[[nodiscard]] static std::string meshDiagnostic(const Mesh* mesh, uint32_t meshIndex);
	[[nodiscard]] uint32_t resolvedStencilReference(const RenderItem& item) const noexcept;
	[[nodiscard]] eos::math::AABB worldBoundsFor(const RenderItem& item) const noexcept;
	Result<void> prepareScene(Scene& scene, wgpu::TextureFormat format, bool failFast = true);
	Result<void> resolvePreparedItems(Scene& scene, bool failFast);
	Result<void> requestPreparedPipelines();
	void eraseDefinitionPipelines(uint32_t definition);
	Result<void> createEngineLayouts();
	Result<MaterialDefinition> buildDefinition(size_t libraryIndex, const eos::material::MaterialDesc& description);
	Result<void> loadMaterialPacks(const RendererConfig& config);
	Result<void> uploadMaterialUniform(const MaterialInstance& material);
	Result<wgpu::BindGroup> createBindGroup(
		wgpu::BindGroupLayout layout,
		const eos::material::MaterialDesc& layoutSource,
		uint32_t group,
		const MaterialInstance& material,
		const char* label);
	Result<wgpu::Sampler> getSampler(const MaterialSampler& sampler, wgpu::SamplerBindingType type);
	Result<wgpu::Sampler> getDefaultSampler(std::string_view name, wgpu::SamplerBindingType type);
	Result<void> createTexture(const MaterialTexture& texture, TextureResource& out);
	void releaseMaterialTextures(MaterialInstance& material);
	[[nodiscard]] Mesh* findMesh(MeshHandle handle) noexcept;
	[[nodiscard]] const Mesh* findMesh(MeshHandle handle) const noexcept;
	[[nodiscard]] MaterialInstance* findMaterial(MaterialHandle handle) noexcept;
	[[nodiscard]] const MaterialInstance* findMaterial(MaterialHandle handle) const noexcept;
	[[nodiscard]] bool materialAlive(uint32_t index) const noexcept;
	[[nodiscard]] bool meshAlive(uint32_t index) const noexcept;
	Result<const TextureResource*> ensureDefaultTexture(std::string_view name);
	Result<void> bindMaterial(MaterialInstance& material);
	Result<void> buildMaterialBindGroups(
		const MaterialDefinition& definition,
		const MaterialInstance& material,
		wgpu::BindGroup& bindGroup,
		wgpu::BindGroup& prepassBindGroup,
		wgpu::BindGroup& shadowBindGroup);
	Result<MaterialDefinition>
	rebuildDefinition(const MaterialDefinition& definition, const eos::material::MaterialDesc& description);
	Result<void> ensureHdrBindGroup(const wgpu::TextureView& view);
	Result<void> ensureObjectBuffer(uint32_t count);
	Result<void> ensureSkinBuffer(uint32_t count);
	Result<void> ensureInstanceIndexBuffer(uint32_t count);
	Result<void> ensureMorphBuffer(uint32_t count);
	Result<void> ensureMorphWeightBuffer(uint32_t count);
	Result<void> ensureCharacterBuffer(uint32_t count);
	void rebuildObjectBindGroup();
	Result<void> ensureDefaultVertexBuffer(uint32_t vertexCount);
	void bindVertexStreams(
		wgpu::RenderPassEncoder& pass,
		const Mesh& mesh,
		const std::array<int8_t, kVertexStreamCount>& streamSlots) const;
	[[nodiscard]] const std::array<int8_t, kVertexStreamCount>*
	streamSlotsFor(const MaterialInstance& material, eos::material::PassKind kind, uint32_t featureMask) const noexcept;
	[[nodiscard]] const PipelineRef*
	pipelineFor(const MaterialInstance& material, eos::material::PassKind kind, uint32_t featureMask) const noexcept;
	void buildBatches(const Camera& camera);
	Result<void> updateFrameData(const Scene& scene, const View& view, uint32_t width, uint32_t height);
	void sortRenderItems(std::span<const RenderItem> items, const Camera& camera);
	[[nodiscard]] static MaterialInstance
	resolveInstanceState(const MaterialDefinition& definition, MaterialInstance material);
	void drawBatches(
		wgpu::RenderPassEncoder& pass,
		std::span<const Batch> batches,
		eos::material::PassKind kind,
		eos::gpu::FrameStats& stats);
	[[nodiscard]] const eos::material::RenderState&
	stateFor(const MaterialInstance& material, eos::material::PassKind kind) const noexcept;
	void renderShadow(PassContext& context);
	void
	renderPrepass(PassContext& context, FrameTextureHandle normal, FrameTextureHandle id, FrameTextureHandle depth);
	void renderForward(
		PassContext& context,
		FrameTextureHandle color,
		FrameTextureHandle resolved,
		FrameTextureHandle depth);
	void renderEdges(PassContext& context, FrameTextureHandle target);
	void renderEdgeMask(PassContext& context, FrameTextureHandle target);
	void renderOutput(PassContext& context, FrameTextureHandle target, const wgpu::RenderPipeline& pipeline);
	Result<void> ensureEdgeBindGroup(const wgpu::TextureView& mask);
	Result<void> ensureEdgeMaskBindGroup(
		const wgpu::TextureView& depth,
		const wgpu::TextureView& normal,
		const wgpu::TextureView& id);
	Result<void> ensureEdgeGroupBuffer(uint32_t count);

	wgpu::Device device_;
	wgpu::Queue queue_;

	std::vector<std::shared_ptr<eos::material::Library>> materialLibraries_;
	std::vector<MaterialDefinition> definitions_;

	eos::material::Library outputLibrary_;
	eos::material::Library prepassLibrary_;
	eos::material::Library shadowLibrary_;
	eos::material::Library edgeLibrary_;
	eos::material::Library edgeMaskLibrary_;
	const eos::material::MaterialDesc* output_ = nullptr;
	const eos::material::MaterialDesc* prepass_ = nullptr;
	const eos::material::MaterialDesc* shadow_ = nullptr;
	const eos::material::MaterialDesc* edge_ = nullptr;
	const eos::material::PassDesc* outputPass_ = nullptr;
	const eos::material::PassDesc* prepassPass_ = nullptr;
	const eos::material::PassDesc* shadowPass_ = nullptr;
	const eos::material::PassDesc* edgePass_ = nullptr;
	const eos::material::MaterialDesc* edgeMask_ = nullptr;
	const eos::material::PassDesc* edgeMaskPass_ = nullptr;

	std::vector<wgpu::ShaderModule> outputVertexModules_;
	std::vector<wgpu::ShaderModule> outputFragmentModules_;
	std::vector<wgpu::ShaderModule> prepassVertexModules_;
	std::vector<wgpu::ShaderModule> prepassFragmentModules_;
	std::vector<wgpu::ShaderModule> shadowVertexModules_;
	std::vector<wgpu::ShaderModule> shadowFragmentModules_;
	std::vector<wgpu::ShaderModule> edgeVertexModules_;
	std::vector<wgpu::ShaderModule> edgeFragmentModules_;
	std::vector<wgpu::ShaderModule> edgeMaskVertexModules_;
	std::vector<wgpu::ShaderModule> edgeMaskFragmentModules_;
	std::array<int8_t, kVertexStreamCount> prepassStreamSlots_{};
	std::array<int8_t, kVertexStreamCount> shadowStreamSlots_{};
	std::array<wgpu::Buffer, kVertexStreamCount> defaultVertexBuffers_{};
	std::array<uint64_t, kVertexStreamCount> defaultVertexBufferSizes_{};

	wgpu::BindGroupLayout viewLayout_;
	wgpu::BindGroupLayout passLayout_;
	wgpu::BindGroupLayout objectLayout_;
	wgpu::BindGroupLayout prepassMaterialLayout_;
	wgpu::BindGroupLayout outputGroup0Layout_;
	wgpu::BindGroupLayout outputGroup1Layout_;

	wgpu::PipelineLayout prepassPipelineLayout_;
	wgpu::PipelineLayout shadowPipelineLayout_;
	wgpu::PipelineLayout outputPipelineLayout_;

	PipelineRegistry pipelineRegistry_;
	eos::gpu::PipelineCache pipelines_;
	eos::gpu::UploadRing upload_;
	eos::gpu::FrameStats stats_;

	wgpu::Buffer viewBuffer_;
	wgpu::Buffer objectBuffer_;
	wgpu::Buffer skinBuffer_;
	wgpu::Buffer instanceIndexBuffer_;
	wgpu::Buffer morphBuffer_;
	wgpu::Buffer morphWeightBuffer_;
	wgpu::Buffer characterBuffer_;
	wgpu::Buffer outputBuffer_;
	wgpu::Buffer edgeParamsBuffer_;
	wgpu::Buffer edgeGroupBuffer_;
	uint32_t edgeGroupCapacity_ = 0;
	std::vector<EdgeGroupParams> edgeGroupData_;
	std::vector<SkinResource> skins_;
	std::vector<uint32_t> skinGenerations_;
	std::vector<CharacterResource> characters_;
	std::vector<uint32_t> characterGenerations_;
	std::vector<uint32_t> freeCharacters_;
	std::vector<CharacterData> characterData_;
	uint32_t characterCapacity_ = 0;
	std::vector<uint32_t> freeSkins_;
	std::vector<eos::math::Mat4f> skinData_;
	uint32_t skinCapacity_ = 0;
	std::vector<uint32_t> instanceIndices_;
	uint32_t instanceIndexCapacity_ = 0;
	FlatMap<uint32_t, uint32_t> objectSlots_;
	std::vector<uint32_t> objectSlotKeys_;
	std::vector<uint64_t> objectSlotLastFrame_;
	std::vector<uint32_t> freeObjectSlots_;
	uint64_t objectFrame_ = 0;
	mutable SkinnedBoundsCache skinBoundsCache_;
	std::vector<MorphDeltaVertex> morphData_;
	struct MorphRange {
		size_t offset = 0;
		size_t count = 0;
	};
	std::vector<MorphRange> freeMorphRanges_;
	uint32_t morphCapacity_ = 0;
	std::vector<float> morphWeightData_;
	uint32_t morphWeightCapacity_ = 0;
	wgpu::Buffer passParamsBuffer_;
	wgpu::BindGroup passParamsBindGroup_;
	uint32_t passParamsStride_ = 0;
	static constexpr uint32_t kPassParamsSlotCount = 8;
	std::array<uint32_t, kPassParamsSlotCount> passParamsOffsets_{};

	wgpu::Sampler hdrSampler_;
	wgpu::Sampler shadowSampler_;
	wgpu::Texture shadowTexture_;
	wgpu::TextureView shadowArrayView_;
	std::array<wgpu::TextureView, kShadowCascadeCount> shadowCascadeViews_{};
	wgpu::Texture shadowPlaceholderTexture_;
	wgpu::TextureView shadowPlaceholderView_;
	wgpu::BindGroup shadowCastingBindGroup_;
	std::vector<std::pair<SamplerKey, wgpu::Sampler>> samplerCache_;
	std::vector<TextureResource> defaultTextures_;

	wgpu::BindGroup viewBindGroup_;
	wgpu::BindGroup objectBindGroup_;
	wgpu::BindGroup outputParamsBindGroup_;
	wgpu::BindGroup edgeBindGroup_;
	wgpu::BindGroup edgeMaskBindGroup_;
	wgpu::BindGroupLayout edgeGroupLayout_;
	wgpu::BindGroupLayout edgeMaskGroupLayout_;
	wgpu::PipelineLayout edgePipelineLayout_;
	wgpu::PipelineLayout edgeMaskPipelineLayout_;
	wgpu::TextureView edgeDepthView_;
	wgpu::TextureView edgeNormalView_;
	wgpu::TextureView edgeIdView_;
	wgpu::TextureView edgeMaskView_;

	wgpu::TextureFormat depthStencilFormat_ = wgpu::TextureFormat::Depth32Float;
	eos::gpu::Capabilities capabilities_;
	std::vector<EdgeGroupDesc> edgeGroups_;
	std::vector<uint32_t> edgeGroupGenerations_;
	std::vector<uint32_t> freeEdgeGroups_;

	wgpu::TextureView hdrView_;
	wgpu::BindGroup hdrBindGroup_;

	eos::render::FrameGraph frameGraph_;
	std::vector<wgpu::TextureFormat> requestedOutputFormats_;

	struct PreparedRequirement {
		uint32_t material = UINT32_MAX;
		PassVariantKey key;
	};

	std::vector<Mesh> meshes_;
	std::vector<uint32_t> meshGenerations_;
	std::vector<uint8_t> meshAlive_;
	std::vector<uint32_t> freeMeshes_;
	std::vector<MaterialInstance> materials_;
	std::vector<uint32_t> materialGenerations_;
	std::vector<uint8_t> materialAlive_;
	std::vector<uint32_t> freeMaterials_;
	TextureRegistry textureRegistry_;
	std::vector<eos::render::RenderItem> preparedItems_;
	std::vector<PreparedRequirement> preparedRequirements_;
	FlatSet<uint64_t> reportedInvalidPairs_;
	FlatSet<uint32_t> reportedStaleRenderables_;
	wgpu::TextureFormat preparedFormat_ = wgpu::TextureFormat::Undefined;
	PipelineRef preparedOutput_;
	PipelineRef preparedEdge_;
	PipelineRef preparedEdgeMask_;
	std::vector<Batch> prepassBatches_;
	std::vector<ForwardDraw> forwardDraws_;
	std::vector<Batch> shadowBatches_;
	std::vector<eos::render::RenderItem> renderItems_;
	std::vector<ObjectData> objectData_;
	uint32_t objectCapacity_ = 0;
	std::vector<std::pair<std::string, double>> overrideValues_;
};

} // namespace eos::render
