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
#include "eos/gpu/timestamp_queries.h"
#include "eos/gpu/upload_ring.h"
#include "eos/material/package.h"
#include "eos/render/character_registry.h"
#include "eos/render/deform_registry.h"
#include "eos/render/edge_group_registry.h"
#include "eos/render/frame_data.h"
#include "eos/render/frame_graph.h"
#include "eos/render/fullscreen_pass.h"
#include "eos/render/material_registry.h"
#include "eos/render/mesh_registry.h"
#include "eos/render/pipeline_desc.h"
#include "eos/render/render_item.h"
#include "eos/render/resource_handles.h"
#include "eos/render/scene_extractor.h"
#include "eos/render/shadow.h"
#include "eos/render/texture_registry.h"
#include "eos/world/scene.h"

namespace eos::render {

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

// Resolves required deformation bits and optional material specializations.
// The caller rejects required bits the definition does not declare.
[[nodiscard]] uint32_t resolveFeatureMask(uint32_t required, uint32_t declared, uint32_t specializations) noexcept;

// Per-pass specialization mask. Forward accepts every axis the pass declares;
// prepass, shadow and outline default to deformation axes only.
[[nodiscard]] uint32_t
resolvePassFeatureMask(uint32_t required, uint32_t specializations, uint32_t variantMask) noexcept;

// Human-readable bit names for feature-resolution errors.
[[nodiscard]] std::string featureMaskLabel(uint32_t mask);

// The forward depth-stencil format and the human-readable capability path that
// selected it, produced together so logs cannot drift from the chosen format.
struct ForwardDepthStencilSelection {
	wgpu::TextureFormat format = wgpu::TextureFormat::Depth24PlusStencil8;
	const char* path = "depth24plus-stencil8-fallback";
};

[[nodiscard]] ForwardDepthStencilSelection
selectForwardDepthStencilPath(const eos::gpu::Capabilities& capabilities) noexcept;

// Human-readable capability path selected for forward depth-stencil.
[[nodiscard]] const char* forwardDepthStencilPathName(const eos::gpu::Capabilities& capabilities) noexcept;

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

inline constexpr uint32_t kBloomMaxLevels = 8;

// Dual-filter bloom settings. Disabled by default so existing views keep their
// exact output; the renderer runs a down/up chain after screen-space edges and
// composites it into the resolved HDR image before the output transform.
// Intensity is normalised against the five-level 256px reference look so the
// screen-space glow radius and energy stay consistent across target sizes.
struct BloomSettings {
	bool enabled = false;
	float threshold = 1.0f;
	float knee = 0.5f;
	float intensity = 0.5f;
};

// Number of half-resolution bloom levels for a target size, derived from
// log2(min(width, height)) minus a constant and capped at kBloomMaxLevels.
// Zero means the target is too small to run the chain.
[[nodiscard]] uint32_t bloomLevelCount(uint32_t width, uint32_t height) noexcept;

// Per-view overrides only. The active camera, light and ambient environment
// live on Scene so a view cannot drift from the scene it renders.
struct View {
	uint32_t outputTransform = 1;
	// When false, shadow sampling returns fully lit and casters are skipped.
	bool shadows = true;
	BloomSettings bloom;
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
	// Dual-filter bloom post passes. Empty uses the built-in packs.
	std::string_view bloomDownJson;
	std::string_view bloomUpJson;
	std::string_view outputName = "lit_output";
	std::string_view prepassName = "lit_prepass";
	std::string_view shadowName = "lit_shadow";
	std::string_view edgeName = "lit_edges";
	std::string_view edgeMaskName = "lit_edge_mask";
	std::string_view bloomDownName = "lit_bloom_down";
	std::string_view bloomUpName = "lit_bloom_up";
};

// Per-definition pipeline accounting for the pipeline-count contract: declared
// entries are the compiler-emitted pass/variant combinations, cached entries
// are the live registrations owned by the definition.
struct DefinitionPipelineSummary {
	std::string name;
	// Compiler-emitted pass x feature-mask variants.
	uint32_t declaredVariants = 0;
	// Distinct (definition, passKind, featureMask) combinations among cached
	// pipelines. This is what the declared variant count bounds.
	uint32_t cachedVariants = 0;
	// Total cached PipelineDesc state permutations (cull/blend/depth/stencil/
	// vertex layout included). This may legitimately exceed declaredVariants.
	uint32_t statePermutations = 0;
};

// Soft warning threshold for state permutations per definition. Exceeding it is
// logged, not an error, because mixed double-sided/BLEND content multiplies
// state legitimately.
inline constexpr uint32_t kPipelineStatePermutationSoftBudget = 64;

enum class FullscreenPassId : uint32_t {
	Output,
	EdgeMask,
	Edges,
	BloomDown,
	BloomUp,
	Count,
};

inline constexpr size_t kFullscreenPassCount = static_cast<size_t>(FullscreenPassId::Count);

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

// Reflected material parameter location cached by per-instance binders.
struct MaterialParameterAddress {
	uint32_t offset = 0;
	uint32_t size = 0;
	eos::material::ParameterType type = eos::material::ParameterType::Unknown;
	bool outlineEnable = false;
};

// Engine renderer: instanced forward rendering with a material-definition
// registry, mesh registry, depth/normal/ID prepass, 4x MSAA and an explicit
// output transform.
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

// Per-frame CPU phase timings for the renderer. Only populated when timing is
// enabled through Renderer::setTimingsEnabled(true); fields are zero otherwise.
struct RendererTimings {
	double prepareMs = 0.0;
	double sortMs = 0.0;
	double batchMs = 0.0;
	double uploadMs = 0.0;
	double encodeMs = 0.0;
	double submitMs = 0.0;
	double renderMs = 0.0;

	void reset() noexcept {
		prepareMs = 0.0;
		sortMs = 0.0;
		batchMs = 0.0;
		uploadMs = 0.0;
		encodeMs = 0.0;
		submitMs = 0.0;
		renderMs = 0.0;
	}
};

// Per-render-pass redundant-state tracker. A stack value is constructed from
// the pass encoder that owns the bindings, so pass state can never leak across
// encoders or parallel pass encodings. Skip counters are merged into FrameStats
// once after the pass finishes.
struct DrawStateFilter {
	explicit DrawStateFilter(wgpu::RenderPassEncoder& renderPass) noexcept
		: pass(&renderPass) {}

	[[nodiscard]] wgpu::RenderPassEncoder& encoder() const noexcept { return *pass; }

	wgpu::RenderPassEncoder* pass = nullptr;
	wgpu::RenderPipeline pipeline;
	wgpu::BindGroup materialGroup;
	uint32_t stencilReference = 0;
	std::array<wgpu::Buffer, kVertexStreamCount> vertexBuffers{};
	std::array<uint64_t, kVertexStreamCount> vertexBufferSizes{};
	std::array<bool, kVertexStreamCount> vertexStreamSet{};
	wgpu::Buffer indexBuffer;
	bool hasPipeline = false;
	bool hasMaterialGroup = false;
	bool hasStencilReference = false;
	bool hasIndexBuffer = false;
	uint32_t skippedPipelineBinds = 0;
	uint32_t skippedBindGroups = 0;
	uint32_t skippedStencilReferences = 0;
	uint32_t skippedVertexStreams = 0;
	uint32_t skippedIndexBindings = 0;

	void commit(eos::gpu::FrameStats& stats) noexcept {
		stats.skippedPipelineBinds += skippedPipelineBinds;
		stats.skippedBindGroups += skippedBindGroups;
		stats.skippedStencilReferences += skippedStencilReferences;
		stats.skippedVertexStreams += skippedVertexStreams;
		stats.skippedIndexBindings += skippedIndexBindings;
	}
};

// Narrow callback interface handed to frame-graph passes for drawing material
// batches. Replaces the old void*/function-pointer trampoline back into
// Renderer.
class DrawRecorder {
public:
	virtual ~DrawRecorder() = default;
	virtual void drawBatches(std::span<const Batch> batches, eos::material::PassKind kind, DrawStateFilter& filter) = 0;
};

class Renderer : private DrawRecorder {
public:
	Renderer() = default;
	~Renderer() = default;
	Renderer(const Renderer&) = delete;
	Renderer& operator=(const Renderer&) = delete;

	Result<void> initialize(const gpu::Context& context, const RendererConfig& config);
	Result<void> prepare(eos::world::Scene& scene, wgpu::TextureFormat targetFormat);
	[[nodiscard]] bool ready(wgpu::TextureFormat targetFormat) const;
	[[nodiscard]] bool ready(const View& view, wgpu::TextureFormat targetFormat) const;
	[[nodiscard]] bool initialized() const noexcept { return device_ != nullptr; }

	Result<MeshHandle> addMesh(std::span<const Vertex> vertices, std::span<const uint32_t> indices);
	Result<MeshHandle> addMesh(const MeshDesc& desc);
	Result<void> destroyMesh(MeshHandle handle);
	Result<MaterialHandle> addMaterial(const MaterialDesc& desc);
	Result<MaterialHandle> cloneMaterial(MaterialHandle handle);
	Result<void> destroyMaterial(MaterialHandle handle);
	Result<TextureHandle> addTexture(const MaterialTexture& texture);
	Result<void> retainTexture(TextureHandle handle);
	Result<void> releaseTexture(TextureHandle handle);
	[[nodiscard]] uint32_t textureRefCount(TextureHandle handle) const noexcept;
	Result<void> setMaterialBaseColor(MaterialHandle handle, const eos::math::Vec4f& color);
	Result<void> setMaterialAlphaCutoff(MaterialHandle handle, float cutoff);
	Result<void>
	setMaterialParameter(MaterialHandle handle, std::string_view name, const MaterialParameterValue& value);
	// Resolve a parameter name to its reflected address once; cached addresses
	// can be written without repeating the string lookup.
	[[nodiscard]] Result<MaterialParameterAddress>
	resolveMaterialParameter(MaterialHandle handle, std::string_view name) const;
	Result<void> setMaterialParameter(
		MaterialHandle handle,
		const MaterialParameterAddress& address,
		const MaterialParameterValue& value);
	[[nodiscard]] Result<MaterialParameterValue>
	getMaterialParameter(MaterialHandle handle, std::string_view name) const;
	template <class T>
	Result<void> setMaterialParameter(MaterialHandle handle, std::string_view name, const T& value) {
		return setMaterialParameter(handle, name, MaterialParameterValue{value});
	}
	Result<void> setOverride(std::string_view name, double value);

	// Checks mesh/material feature and pass compatibility without creating a
	// pipeline. Asset loaders and other add-time code call this before
	// RenderableManager::add so a bad pair is reported where it is introduced.
	Result<void> validateRenderable(const eos::world::RenderableDesc& desc) const;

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

	// Advances per-frame caches (fullscreen bind-group epochs). Call once per
	// application frame before one or more view renders.
	void beginFrame() noexcept;

	Result<void> render(
		eos::world::Scene& scene,
		const View& view,
		const wgpu::TextureView& target,
		wgpu::TextureFormat targetFormat,
		uint32_t width,
		uint32_t height);

	// Debug lifetime accounting used by asset_runtime::Instance so shutdown()
	// can assert that no instance-owned resources outlive their instance.
	void
	debugAdjustInstanceResources(int32_t materials, int32_t skins, int32_t characters, int32_t edgeGroups) noexcept;

	// Releases GPU resources. Call before destroying the Context/device.
	void shutdown();

	[[nodiscard]] const gpu::FrameStats& stats() const noexcept { return stats_; }
	[[nodiscard]] const RendererTimings& timings() const noexcept { return timings_; }
	void setTimingsEnabled(bool enabled) noexcept { timingsEnabled_ = enabled; }
	[[nodiscard]] bool timingsEnabled() const noexcept { return timingsEnabled_; }
	// GPU timestamp collection is opt-in and off by default.
	void setGpuTimingsEnabled(bool enabled) noexcept { timestamps_.setEnabled(enabled); }
	[[nodiscard]] bool gpuTimingsEnabled() const noexcept { return timestamps_.enabled(); }
	[[nodiscard]] std::vector<gpu::FrameTiming> takeGpuTimings() { return timestamps_.takeResults(); }
	[[nodiscard]] uint64_t droppedTimestampFrames() const noexcept { return timestamps_.droppedFrames(); }
	[[nodiscard]] PipelineRef preparedPostPipeline(FullscreenPassId id) const noexcept {
		return preparedPostPipelines_[static_cast<size_t>(id)];
	}
	[[nodiscard]] size_t postBindGroupCacheSize(FullscreenPassId id, uint32_t group) const noexcept {
		return postPasses_[static_cast<size_t>(id)].cachedBindGroupCount(group);
	}
	[[nodiscard]] std::vector<DefinitionPipelineSummary> pipelineSummaries() const;

private:
	struct CharacterData {
		eos::math::Vec4f lightDirIntensity{0.0f, 1.0f, 0.0f, 100000.0f};
		eos::math::Vec4f lightColor{1.0f, 1.0f, 1.0f, 0.0f};
		// x: key-light normalization, y: eyebrow push, z: outline scale, w: override flag.
		eos::math::Vec4f settings{0.0f, 0.0f, 1.0f, 0.0f};
	};
	static_assert(sizeof(CharacterData) == 48);

	[[nodiscard]] static bool transparent(const MaterialInstance& material) noexcept {
		return material.renderState.blend != eos::material::BlendMode::Opaque;
	}
	[[nodiscard]] static bool prepassEligible(const MaterialInstance& material) noexcept {
		return !transparent(material) || material.renderState.depthWrite;
	}

	Result<void> requestPostPipeline(FullscreenPassId id, wgpu::TextureFormat format);
	Result<void> requestPostPipelines(wgpu::TextureFormat format);
	Result<void> reportPipelineBudgets();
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
	[[nodiscard]] static std::string meshDiagnostic(const Mesh* mesh, uint32_t meshIndex);
	[[nodiscard]] uint32_t resolvedStencilReference(const RenderItem& item) const noexcept;
	[[nodiscard]] bool anyEdgeGroupEnabled() const noexcept;
	[[nodiscard]] eos::math::AABB worldBoundsFor(const RenderItem& item) const noexcept;
	Result<void> prepareScene(eos::world::Scene& scene, wgpu::TextureFormat format, bool failFast = true);
	Result<void> resolvePreparedItems(bool failFast);
	Result<void> requestPreparedPipelines();
	void eraseDefinitionPipelines(uint32_t definition);
	void eraseOwnerPipelines(PipelineOwner owner);
	Result<void> createEngineLayouts();
	Result<MaterialDefinition> buildDefinition(size_t libraryIndex, const eos::material::MaterialDesc& description);
	Result<void> loadMaterialPacks(const RendererConfig& config);
	[[nodiscard]] Mesh* findMesh(MeshHandle handle) noexcept;
	[[nodiscard]] const Mesh* findMesh(MeshHandle handle) const noexcept;
	[[nodiscard]] MaterialInstance* findMaterial(MaterialHandle handle) noexcept;
	[[nodiscard]] const MaterialInstance* findMaterial(MaterialHandle handle) const noexcept;
	[[nodiscard]] bool materialAlive(uint32_t index) const noexcept;
	[[nodiscard]] bool meshAlive(uint32_t index) const noexcept;
	Result<MaterialDefinition>
	rebuildDefinition(const MaterialDefinition& definition, const eos::material::MaterialDesc& description);
	Result<void> ensureObjectBuffer(uint32_t count);
	Result<void> ensureSkinBuffer(uint32_t count);
	Result<void> ensureInstanceIndexBuffer(uint32_t count);
	Result<void> ensureMorphWeightBuffer(uint32_t count);
	Result<void> ensureCharacterBuffer(uint32_t count);
	void rebuildObjectBindGroup();
	Result<void> ensureDefaultVertexBuffer(uint32_t vertexCount);
	void drawBatches(std::span<const Batch> batches, eos::material::PassKind kind, DrawStateFilter& filter) override;
	void bindVertexStreams(
		DrawStateFilter& filter,
		const Mesh& mesh,
		const std::array<int8_t, kVertexStreamCount>& streamSlots);
	[[nodiscard]] bool
	bindVertexBuffer(DrawStateFilter& filter, uint32_t slot, const wgpu::Buffer& buffer, uint64_t size);
	[[nodiscard]] const std::array<int8_t, kVertexStreamCount>*
	streamSlotsFor(const MaterialInstance& material, eos::material::PassKind kind, uint32_t featureMask) const noexcept;
	[[nodiscard]] const PipelineRef*
	pipelineFor(const MaterialInstance& material, eos::material::PassKind kind, uint32_t featureMask) const noexcept;
	void buildBatches();
	Result<void> updateFrameData(const View& view, uint32_t width, uint32_t height);
	void sortRenderItems(std::span<const RenderItem> items, const eos::world::Camera& camera);
	struct ResolvedItem {
		RenderItem item;
		eos::math::AABB bounds = eos::math::AABB::empty();
		float depth = 0.0f;
	};
	struct SortScratch {
		struct Sortable {
			size_t index = 0;
			SortKey key;
		};
		std::vector<Sortable> opaque;
		std::vector<Sortable> transparentItems;
		std::vector<uint32_t> sortedIndices;
		std::vector<eos::math::AABB> casterBounds;
	};
	[[nodiscard]] const eos::material::RenderState&
	stateFor(const MaterialInstance& material, eos::material::PassKind kind) const noexcept;
	Result<void> ensureEdgeGroupBuffer(uint32_t count);

	wgpu::Device device_;
	wgpu::Queue queue_;

	std::vector<std::shared_ptr<eos::material::Library>> materialLibraries_;
	std::vector<MaterialDefinition> definitions_;

	eos::material::Library prepassLibrary_;
	eos::material::Library shadowLibrary_;
	const eos::material::MaterialDesc* prepass_ = nullptr;
	const eos::material::MaterialDesc* shadow_ = nullptr;
	const eos::material::PassDesc* prepassPass_ = nullptr;
	const eos::material::PassDesc* shadowPass_ = nullptr;
	std::array<FullscreenPass, kFullscreenPassCount> postPasses_{};
	std::vector<wgpu::ShaderModule> prepassVertexModules_;
	std::vector<wgpu::ShaderModule> prepassFragmentModules_;
	std::vector<wgpu::ShaderModule> shadowVertexModules_;
	std::vector<wgpu::ShaderModule> shadowFragmentModules_;
	std::array<int8_t, kVertexStreamCount> prepassStreamSlots_{};
	std::array<int8_t, kVertexStreamCount> shadowStreamSlots_{};
	std::array<wgpu::Buffer, kVertexStreamCount> defaultVertexBuffers_{};
	std::array<uint64_t, kVertexStreamCount> defaultVertexBufferSizes_{};

	wgpu::BindGroupLayout viewLayout_;
	wgpu::BindGroupLayout passLayout_;
	wgpu::BindGroupLayout objectLayout_;
	wgpu::BindGroupLayout prepassMaterialLayout_;

	wgpu::PipelineLayout prepassPipelineLayout_;
	wgpu::PipelineLayout shadowPipelineLayout_;

	PipelineRegistry pipelineRegistry_;
	eos::gpu::PipelineCache pipelines_;
	eos::gpu::UploadRing upload_;
	eos::gpu::FrameStats stats_;
	eos::gpu::TimestampQueries timestamps_;
	uint64_t renderFrame_ = 0;
	uint32_t rendersSincePostFrame_ = 0;
	RendererTimings timings_;
	bool timingsEnabled_ = false;
	SortScratch sortScratch_;

	wgpu::Buffer viewBuffer_;
	wgpu::Buffer objectBuffer_;
	wgpu::Buffer skinBuffer_;
	wgpu::Buffer instanceIndexBuffer_;
	wgpu::Buffer morphWeightBuffer_;
	wgpu::Buffer characterBuffer_;
	wgpu::Buffer outputBuffer_;
	wgpu::Buffer bloomParamsBuffer_;
	uint32_t bloomParamsStride_ = 0;
	wgpu::Buffer edgeParamsBuffer_;
	wgpu::Buffer edgeGroupBuffer_;
	uint32_t edgeGroupCapacity_ = 0;
	std::vector<EdgeGroupParams> edgeGroupData_;
	std::vector<CharacterData> characterData_;
	uint32_t characterCapacity_ = 0;
	uint32_t skinCapacity_ = 0;
	std::vector<uint32_t> instanceIndices_;
	uint32_t instanceIndexCapacity_ = 0;
	FlatMap<uint32_t, uint32_t> objectSlots_;
	std::vector<uint32_t> objectSlotKeys_;
	std::vector<uint64_t> objectSlotLastFrame_;
	std::vector<uint32_t> freeObjectSlots_;
	uint64_t objectFrame_ = 0;
	mutable SkinnedBoundsCache skinBoundsCache_;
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

	wgpu::BindGroup viewBindGroup_;
	wgpu::BindGroup objectBindGroup_;

	wgpu::TextureFormat depthStencilFormat_ = wgpu::TextureFormat::Depth32Float;
	eos::gpu::Capabilities capabilities_;

	eos::render::FrameGraph frameGraph_;
	std::vector<wgpu::TextureFormat> requestedOutputFormats_;

	struct PreparedRequirement {
		uint32_t material = UINT32_MAX;
		PassVariantKey key;
	};

	MeshRegistry meshes_;
	MaterialRegistry materials_;
	DeformRegistry deform_;
	CharacterRegistry characters_;
	EdgeGroupRegistry edgeGroups_;
	TextureRegistry textureRegistry_;
	SceneExtractor sceneExtractor_;
	std::vector<eos::render::RenderItem> preparedItems_;
	std::vector<PreparedRequirement> preparedRequirements_;
	FlatSet<uint64_t> reportedInvalidPairs_;
	FlatSet<uint32_t> reportedStaleRenderables_;
	FlatSet<uint32_t> reportedStateBudget_;
	int32_t debugInstanceMaterials_ = 0;
	int32_t debugInstanceSkins_ = 0;
	int32_t debugInstanceCharacters_ = 0;
	int32_t debugInstanceEdgeGroups_ = 0;
	wgpu::TextureFormat preparedFormat_ = wgpu::TextureFormat::Undefined;
	std::array<PipelineRef, kFullscreenPassCount> preparedPostPipelines_{};
	std::vector<Batch> prepassBatches_;
	std::vector<ForwardDraw> forwardDraws_;
	std::vector<Batch> shadowBatches_;
	std::vector<ResolvedItem> resolvedItems_;
	std::vector<ObjectData> objectData_;
	uint32_t objectCapacity_ = 0;
	std::vector<std::pair<std::string, double>> overrideValues_;
};

} // namespace eos::render
