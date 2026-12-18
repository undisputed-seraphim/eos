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
#include "eos/gpu/compute_pipeline_cache.h"
#include "eos/gpu/context.h"
#include "eos/gpu/pipeline_cache.h"
#include "eos/gpu/stats.h"
#include "eos/gpu/timestamp_queries.h"
#include "eos/gpu/upload_ring.h"
#include "eos/material/package.h"
#include "eos/render/character_registry.h"
#include "eos/render/deform_registry.h"
#include "eos/render/deform_types.h"
#include "eos/render/draw_list.h"
#include "eos/render/draw_submit.h"
#include "eos/render/edge_group_registry.h"
#include "eos/render/frame_data.h"
#include "eos/render/frame_graph.h"
#include "eos/render/fullscreen_pass.h"
#include "eos/render/material_registry.h"
#include "eos/render/mesh_registry.h"
#include "eos/render/pipeline_desc.h"
#include "eos/render/post_stack.h"
#include "eos/render/render_item.h"
#include "eos/render/renderer_config.h"
#include "eos/render/resource_handles.h"
#include "eos/render/scene_extractor.h"
#include "eos/render/shadow.h"
#include "eos/render/shadow_system.h"
#include "eos/render/sparse_morph.h"
#include "eos/render/texture_registry.h"
#include "eos/render/view.h"
#include "eos/render/view_data.h"
#include "eos/world/scene.h"

namespace eos::render {

// Resolves required deformation bits and optional material specializations.
// The caller rejects required bits the definition does not declare.
[[nodiscard]] uint32_t resolveFeatureMask(uint32_t required, uint32_t declared, uint32_t specializations) noexcept;

// Per-pass specialization mask. Forward accepts every axis the pass declares;
// prepass, shadow and outline default to deformation axes only.
[[nodiscard]] uint32_t
resolvePassFeatureMask(uint32_t required, uint32_t specializations, uint32_t variantMask) noexcept;

// Human-readable bit names for feature-resolution errors.
[[nodiscard]] std::string featureMaskLabel(uint32_t mask);

// True when every @builtin(position) attribute in a vertex WGSL module is
// marked @invariant. Used to reject stale material packs for depth prepass.
[[nodiscard]] bool hasInvariantClipPosition(std::string_view vertexWgsl) noexcept;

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
	// Deformation compute variants are engine-owned and reported separately
	// from the per-definition draw variant budget.
	uint32_t computeVariants = 0;
};

// Soft warning threshold for state permutations per definition. Exceeding it is
// logged, not an error, because mixed double-sided/BLEND content multiplies
// state legitimately.
inline constexpr uint32_t kPipelineStatePermutationSoftBudget = 64;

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
	uint32_t pad = 0;
};

static_assert(sizeof(ObjectData) == 144);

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
// Per-frame CPU phase timings for the renderer. Only populated when timing is
// enabled through Renderer::setTimingsEnabled(true); fields are zero otherwise.
struct RendererTimings {
	double prepareMs = 0.0;
	double cullMs = 0.0;
	double sortMs = 0.0;
	double batchMs = 0.0;
	double uploadMs = 0.0;
	double encodeMs = 0.0;
	double submitMs = 0.0;
	double renderMs = 0.0;

	void reset() noexcept {
		prepareMs = 0.0;
		cullMs = 0.0;
		sortMs = 0.0;
		batchMs = 0.0;
		uploadMs = 0.0;
		encodeMs = 0.0;
		submitMs = 0.0;
		renderMs = 0.0;
	}
};

struct BoundsReadbackState;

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
		return post_.preparedPipeline(id);
	}
	[[nodiscard]] size_t postBindGroupCacheSize(FullscreenPassId id, uint32_t group) const noexcept {
		return post_.bindGroupCacheSize(id, group);
	}
	[[nodiscard]] uint32_t postBindGroupCacheCapacity(FullscreenPassId id) const noexcept {
		return post_.bindGroupCacheCapacity(id);
	}
	[[nodiscard]] uint64_t frameGraphTextureCreations() const noexcept { return frameGraph_.textureCreations(); }
	[[nodiscard]] std::string frameGraphJson() const { return frameGraph_.dumpJson(); }
	[[nodiscard]] std::vector<DefinitionPipelineSummary> pipelineSummaries() const;
	[[nodiscard]] uint32_t computePipelineVariants() const noexcept { return computePipelineVariants_; }

	// Test/debug view of the current frame's deformed arena stream for an item.
	struct DeformStreamDebug {
		wgpu::Buffer arena;
		uint32_t vertexCount = 0;
		uint32_t positionByteOffset = 0;
		uint32_t normalByteOffset = 0;
		uint32_t outlineByteOffset = 0;
		bool hasOutline = false;
	};
	[[nodiscard]] std::optional<DeformStreamDebug> deformStreamDebug(uint32_t objectId) const;
	[[nodiscard]] bool hasDeformedBounds(uint32_t objectId) const noexcept;
	[[nodiscard]] uint64_t deformedBoundsGeneration() const noexcept { return deformedBoundsGeneration_; }

private:
	struct CharacterData {
		eos::math::Vec4f lightDirIntensity{0.0f, 1.0f, 0.0f, 100000.0f};
		eos::math::Vec4f lightColor{1.0f, 1.0f, 1.0f, 0.0f};
		// x: key-light normalization, y: eyebrow push, z: outline scale, w: override flag.
		eos::math::Vec4f settings{0.0f, 0.0f, 1.0f, 0.0f};
	};
	static_assert(sizeof(CharacterData) == 48);

	struct ResolveMemoKey {
		uint32_t mesh = 0;
		uint32_t material = 0;
		uint32_t queue = 0;
		uint32_t priority = 0;
		uint32_t stencil = 0;
		uint32_t outlineScaleBits = 0;

		[[nodiscard]] bool operator==(const ResolveMemoKey&) const noexcept = default;
	};

	struct ResolveMemoKeyHash {
		[[nodiscard]] size_t operator()(const ResolveMemoKey& key) const noexcept {
			size_t seed = 0;
			eos::hashCombine(seed, key.mesh);
			eos::hashCombine(seed, key.material);
			eos::hashCombine(seed, key.queue);
			eos::hashCombine(seed, key.priority);
			eos::hashCombine(seed, key.stencil);
			eos::hashCombine(seed, key.outlineScaleBits);
			return seed;
		}
	};

	struct ResolveMemoValue {
		std::array<DrawPassState, eos::material::kPassKindCount> passes{};
		const Mesh* mesh = nullptr;
		bool transparent = false;
		bool depthWrite = true;
		float cullPadding = 0.0f;
		float cullNdcPadding = 0.0f;
		uint32_t featureMask = 0;
		uint32_t requiredFeatureMask = 0;
		uint32_t specializationMask = 0;
		uint32_t forwardPipeline = UINT32_MAX;
	};

	using ResolveMemo = boost::unordered_flat_map<ResolveMemoKey, ResolveMemoValue, ResolveMemoKeyHash>;
	using ResolvedMaterialMap = FlatMap<uint32_t, FlatMap<PassVariantKey, PipelineRef>>;
	using MaterialPassCache = FlatMap<uint32_t, std::vector<eos::material::PassKind>>;

	[[nodiscard]] static bool transparent(const MaterialInstance& material) noexcept {
		return material.renderState.blend != eos::material::BlendMode::Opaque;
	}
	[[nodiscard]] static bool prepassEligible(const MaterialInstance& material) noexcept {
		return !transparent(material) || material.renderState.depthWrite;
	}

	Result<void> reportPipelineBudgets();
	Result<PipelineRef> requestPassPipeline(
		MaterialInstance& material,
		eos::material::PassKind kind,
		uint32_t featureMask,
		const Mesh* mesh = nullptr,
		uint32_t meshIndex = UINT32_MAX,
		ForwardDepthMode depthMode = ForwardDepthMode::Default);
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
	[[nodiscard]] float characterOutlineScale(const RenderItem& item) const noexcept;
	[[nodiscard]] eos::math::AABB worldBoundsFor(const RenderItem& item, const Mesh* mesh) const noexcept;
	Result<void> prepareScene(eos::world::Scene& scene, wgpu::TextureFormat format, bool failFast = true);
	[[nodiscard]] static bool depthPrepassEligible(const MaterialInstance& material) noexcept;
	Result<void> updateFrameData(const View& view, uint32_t width, uint32_t height);
	Result<bool> resolveDrawItem(
		const RenderItem& source,
		DrawListEntry& entry,
		bool failFast,
		FlatMap<uint32_t, FlatMap<PassVariantKey, PipelineRef>>& resolved,
		FlatMap<uint32_t, std::vector<eos::material::PassKind>>& materialPasses,
		ResolveMemo& memo);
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
	Result<void> ensureCharacterBuffer(uint32_t count);
	void rebuildObjectBindGroup();
	Result<void> initializeDeformSystem();
	void releaseDeformSystem() noexcept;
	struct PendingDeform;
	Result<void> updateDeformFrame(std::span<const PendingDeform> pending);
	void rebuildDeformBindGroup();
	void drainBoundsReadback();
	void issueBoundsReadback(wgpu::CommandEncoder& encoder, uint32_t instanceCount);
	void afterBoundsSubmit();
	Result<void> ensureDefaultVertexBuffer(uint32_t vertexCount);
	void drawBatches(
		std::span<const Batch> batches,
		eos::material::PassKind kind,
		DrawStateFilter& filter,
		ForwardDepthMode depthMode = ForwardDepthMode::Default) override;
	struct DeformDrawInfo;
	void bindVertexStreams(
		DrawStateFilter& filter,
		const Mesh& mesh,
		const std::array<int8_t, kVertexStreamCount>& streamSlots,
		const DeformDrawInfo* deform);
	[[nodiscard]] bool bindVertexBuffer(
		DrawStateFilter& filter,
		uint32_t slot,
		const wgpu::Buffer& buffer,
		uint64_t offset,
		uint64_t size);
	[[nodiscard]] const std::array<int8_t, kVertexStreamCount>*
	streamSlotsFor(const MaterialInstance& material, eos::material::PassKind kind, uint32_t featureMask) const noexcept;
	[[nodiscard]] const PipelineRef*
	pipelineFor(const MaterialInstance& material, eos::material::PassKind kind, uint32_t featureMask) const noexcept;
	[[nodiscard]] const eos::material::RenderState&
	stateFor(const MaterialInstance& material, eos::material::PassKind kind) const noexcept;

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
	uint64_t applicationFrame_ = 0;
	uint64_t sceneSnapshotFrame_ = 0;
	const void* sceneSnapshotScene_ = nullptr;
	wgpu::TextureFormat sceneSnapshotFormat_ = wgpu::TextureFormat::Undefined;
	bool sceneSnapshotValid_ = false;
	bool applicationFrameCaching_ = false;
	uint32_t rendersSincePostFrame_ = 0;
	RendererTimings timings_;
	bool timingsEnabled_ = false;
	bool debugDisableCulling_ = false;
	// Depth-prepass pipelines compile lazily the first time a view opts in.
	bool depthPrepassRequested_ = false;

	wgpu::Buffer viewBuffer_;
	wgpu::Buffer objectBuffer_;
	wgpu::Buffer skinBuffer_;
	wgpu::Buffer instanceIndexBuffer_;
	wgpu::Buffer characterBuffer_;
	std::vector<CharacterData> characterData_;
	uint32_t characterCapacity_ = 0;
	uint32_t skinCapacity_ = 0;
	std::vector<uint32_t> instanceIndices_;
	uint32_t instanceIndexCapacity_ = 0;
	std::vector<uint32_t> activeMorphEntries_;
	FlatMap<uint32_t, uint32_t> objectSlots_;
	std::vector<uint32_t> objectSlotKeys_;
	std::vector<uint64_t> objectSlotLastFrame_;
	std::vector<uint32_t> freeObjectSlots_;
	uint64_t objectFrame_ = 0;
	wgpu::Buffer passParamsBuffer_;
	wgpu::BindGroup passParamsBindGroup_;
	uint32_t passParamsStride_ = 0;
	static constexpr uint32_t kPassParamsSlotCount = 8;
	std::array<uint32_t, kPassParamsSlotCount> passParamsOffsets_{};

	wgpu::BindGroup viewBindGroup_;
	wgpu::BindGroup objectBindGroup_;

	wgpu::TextureFormat preparedFormat_ = wgpu::TextureFormat::Undefined;
	wgpu::TextureFormat depthStencilFormat_ = wgpu::TextureFormat::Depth32Float;
	eos::gpu::Capabilities capabilities_;

	eos::render::FrameGraph frameGraph_;
	PostStack post_;
	ShadowSystem shadowSystem_;
	ViewDataBuilder viewData_{};
	DrawListBuilder drawList_;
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
	std::vector<PreparedRequirement> preparedRequirements_;
	ResolvedMaterialMap resolvedMaterialCache_;
	MaterialPassCache materialPassCache_;
	ResolveMemo resolveMemo_;
	FlatSet<uint64_t> reportedInvalidPairs_;
	FlatSet<uint64_t> reportedDepthPrepassErrors_;
	FlatSet<uint32_t> reportedStaleRenderables_;
	FlatSet<uint32_t> reportedStateBudget_;
	int32_t debugInstanceMaterials_ = 0;
	int32_t debugInstanceSkins_ = 0;
	int32_t debugInstanceCharacters_ = 0;
	int32_t debugInstanceEdgeGroups_ = 0;
	std::vector<ObjectData> objectData_;
	uint32_t objectCapacity_ = 0;
	std::vector<std::pair<std::string, double>> overrideValues_;

	// Pre-deform compute system.
	struct PendingDeform {
		uint32_t instanceIndex = 0;
		uint32_t objectId = 0;
		const Mesh* mesh = nullptr;
		uint32_t variant = 0;
		uint32_t paletteBase = 0;
		uint32_t activeMorphOffset = 0;
		uint32_t activeMorphCount = 0;
		bool skinned = false;
		bool hasOutline = false;
		eos::math::Mat4f transform = eos::math::Mat4f::identity();
	};
	struct DeformDrawInfo {
		uint32_t vertexCount = 0;
		uint32_t positionByteOffset = 0;
		uint32_t normalByteOffset = 0;
		uint32_t outlineByteOffset = 0;
		bool active = false;
		bool hasOutline = false;
		bool requiresDeform = false;
	};
	struct DeformFrameMeta {
		uint32_t objectId = 0;
		eos::math::Mat4f transform = eos::math::Mat4f::identity();
	};
	struct CachedDeformedBounds {
		eos::math::AABB bounds = eos::math::AABB::empty();
		uint64_t frame = 0;
	};
	wgpu::BindGroupLayout deformLayout_;
	wgpu::PipelineLayout deformPipelineLayout_;
	std::array<wgpu::ShaderModule, 4> deformShaderModules_{};
	wgpu::ShaderModule deformBoundsShaderModule_;
	eos::gpu::ComputePipelineCache deformPipelines_;
	uint32_t computePipelineVariants_ = 0;
	wgpu::Buffer deformArena_;
	uint64_t deformArenaCapacity_ = 0;
	wgpu::Buffer deformInstanceBuffer_;
	uint32_t deformInstanceCapacity_ = 0;
	wgpu::Buffer activeMorphBuffer_;
	uint32_t activeMorphCapacity_ = 0;
	wgpu::Buffer deformBoundsBuffer_;
	uint32_t deformBoundsCapacity_ = 0;
	wgpu::Buffer deformDispatchBuffer_;
	uint32_t deformDispatchStride_ = 0;
	std::array<uint32_t, 4> deformDispatchOffsets_{};
	wgpu::BindGroup deformBindGroup_;
	std::vector<DeformDrawInfo> deformDraws_;
	std::vector<DeformInstanceGpu> deformInstances_;
	std::vector<ActiveMorphTarget> activeMorphTargets_;
	std::vector<DeformDispatchParams> deformDispatchData_;
	std::array<uint32_t, 4> deformGroupCounts_{};
	std::array<uint32_t, 4> deformGroupOffsets_{};
	std::array<uint32_t, 4> deformGroupMaxVertex_{};
	uint32_t deformMaxWorkgroups_ = 0;
	std::vector<DeformFrameMeta> deformFrameMeta_;
	std::array<wgpu::Buffer, 3> boundsReadbackBuffers_{};
	std::array<uint32_t, 3> boundsReadbackCapacities_{};
	std::array<uint8_t, 3> boundsReadbackSlotBusy_{};
	std::shared_ptr<BoundsReadbackState> boundsReadbackState_;
	uint64_t boundsReadbackFrame_ = 0;
	eos::FlatMap<uint32_t, CachedDeformedBounds> cachedDeformedBounds_;
	uint64_t deformedBoundsGeneration_ = 0;
	uint64_t sceneSnapshotBoundsGeneration_ = 0;
	bool deformSystemReady_ = false;
	bool deformFrameActive_ = false;
	int32_t boundsPendingSlot_ = -1;
	uint64_t boundsPendingFrame_ = 0;
	uint32_t boundsPendingCount_ = 0;
	uint64_t boundsSequence_ = 0;
};

} // namespace eos::render
