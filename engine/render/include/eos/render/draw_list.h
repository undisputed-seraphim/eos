#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <vector>

#include "eos/core/containers.h"
#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/material/package.h"
#include "eos/render/material_registry.h"
#include "eos/render/render_item.h"
#include "eos/render/shadow.h"
#include "eos/world/camera.h"

namespace eos::render {

struct Mesh;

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

struct Batch {
	uint32_t mesh = UINT32_MAX;
	uint32_t material = UINT32_MAX;
	uint32_t firstInstance = 0;
	uint32_t instanceCount = 0;
	uint32_t featureMask = 0;
	uint32_t stencilReference = UINT32_MAX;
	PipelineRef pipeline{};
	// Optional depth-prepass pair for opaque forward batches. Both refs must
	// be compiled and resident before the prepass and forward-at-Equal paths
	// activate; otherwise forward falls back to the normal pipeline.
	PipelineRef depthPrepassPipeline{};
	PipelineRef depthEqualForwardPipeline{};
	// Snapshot of the readiness decision taken during batch(): the prepass and
	// forward recorders read the same value, so a pipeline becoming ready
	// between recordings cannot make one skip what the other tests at Equal.
	bool depthPrepassActive = false;
};

struct ForwardDraw {
	Batch batch;
	eos::material::PassKind kind = eos::material::PassKind::Forward;
	ForwardSortKey key;
};

// Per-pass data resolved once per item in the resolve stage. Batch building and
// pass recording read only these cached values.
struct DrawPassState {
	bool eligible = false;
	uint32_t featureMask = 0;
	PipelineRef pipeline{};
	PipelineRef depthPrepassPipeline{};
	PipelineRef depthEqualForwardPipeline{};
	uint32_t queue = 0;
	uint32_t priority = 0;
};

struct DrawListEntry {
	RenderItem item;
	// Resolved mesh cached by the resolver so bounds/static hooks do not have
	// to look the handle up again.
	const Mesh* mesh = nullptr;
	eos::math::AABB bounds = eos::math::AABB::empty();
	float depth = 0.0f;
	uint32_t instanceIndex = 0;
	uint32_t stencilReference = UINT32_MAX;
	bool staticItem = true;
	bool deforming = false;
	bool transparent = false;
	bool depthWrite = true;
	// Conservative world-space pad for outline hulls that can extend beyond
	// the mesh AABB. World-space outline widths are scaled by the character's
	// outline scale.
	float cullPadding = 0.0f;
	// Screen-space outline width in NDC units (already scaled by the
	// character's outline scale). The camera frustum's lateral planes are
	// expanded by the maximum active value for the view.
	float cullNdcPadding = 0.0f;
	// Per-view camera frustum result. Hidden entries stay in the resolved list
	// so another view or cascade selection can re-evaluate them without
	// re-extracting the scene snapshot.
	bool inView = true;
	std::array<DrawPassState, eos::material::kPassKindCount> passes{};

	[[nodiscard]] DrawPassState& pass(eos::material::PassKind kind) noexcept {
		return passes[eos::material::passKindIndex(kind)];
	}
	[[nodiscard]] const DrawPassState& pass(eos::material::PassKind kind) const noexcept {
		return passes[eos::material::passKindIndex(kind)];
	}
};

// The renderer supplies these hooks so the draw-list builder stays independent
// of material, mesh and skin registries. resolveItem fills the cached pass
// states, masks, pipelines and drawable fields. Returning false skips the item.
struct DrawListResolver {
	std::function<Result<bool>(const RenderItem&, DrawListEntry&)> resolveItem;
	std::function<eos::math::AABB(const RenderItem&, const Mesh*)> worldBounds;
	std::function<uint32_t(const RenderItem&)> stencilReference;
	std::function<bool(const RenderItem&, const Mesh*)> isStatic;
	// Optional conservative world-space bounds pad (for example outline hulls).
	std::function<float(const DrawListEntry&)> cullPadding;
	// Optional scene-level rejection hook: returning false drops the resolved
	// entry before camera culling is evaluated. A culled static item leaves an
	// unmapped gap in the persistent static segment and is never bridged.
	std::function<bool(const DrawListEntry&)> cull;
	// Monotonic token bumped whenever cached pipeline identities can change.
	// Used to invalidate the cached static shadow order without rehashing
	// every static entry.
	uint64_t pipelineRevision = 0;
};

struct DrawListStats {
	uint32_t extractedItems = 0;
	uint32_t resolvedItems = 0;
	uint32_t boundsQueries = 0;
	uint32_t depthQueries = 0;
	uint32_t unresolvedItems = 0;
	uint32_t culledItems = 0;
	uint32_t culledCasters = 0;
	std::array<uint32_t, kShadowCascadeCount> culledCastersPerCascade{};
	uint32_t batches = 0;
	uint32_t forwardDraws = 0;
};

// Per-view draw-list builder: resolve once, cull, sort and batch. Static
// non-deforming renderables own a persistent segment of the instance-index map,
// keyed per scene snapshot and assigned from the pre-cull static set, so
// visibility/sort changes do not renumber it. Culled static items leave gaps in
// that segment; dynamic items occupy the per-frame segment after it.
class DrawListBuilder {
public:
	// Resolve a scene snapshot once: bounds/depth/feature masks/pipelines are
	// cached in the entries. sceneKey selects the persistent static-segment
	// state, so alternating scenes or views keep independent stable ranges.
	[[nodiscard]] Result<void> resolve(
		std::span<const RenderItem> items,
		const eos::world::Camera& camera,
		uint64_t sceneKey,
		const DrawListResolver& resolver,
		bool failFast = true);
	void sort();
	// buildPrepass=false skips building edge-prepass batches when no edge group
	// is active; the frame graph would cull that pass anyway.
	// depthPrepassReady snapshots whether a forward batch's depth-prepss pair is
	// resident; an empty callback leaves the optional path inactive.
	void batch(
		bool buildPrepass = true,
		const std::function<bool(const PipelineRef&, const PipelineRef&)>& depthPrepassReady = {});
	[[nodiscard]] Result<void> build(
		std::span<const RenderItem> items,
		const eos::world::Camera& camera,
		uint64_t sceneKey,
		const DrawListResolver& resolver,
		bool failFast = true);

	// Marks entries visible/invisible for a camera view using math::Frustum
	// against world AABBs. A positive drawDistance replaces the disabled far
	// plane of the infinite reverse-Z projection. cullingEnabled=false is a
	// debug switch that leaves every item visible.
	void cull(const eos::world::Camera& camera, float aspect, float drawDistance = 0.0f, bool cullingEnabled = true);

	// Builds one batch list per shadow cascade from a per-entry extrusion-hit
	// scratch vector. Casters are rejected when their light-space extrusion
	// misses the camera or when they miss that cascade's fitted light-space
	// slice box. cullingEnabled=false includes every caster in every cascade.
	void buildShadowBatches(
		const ShadowCascades& cascades,
		std::span<const uint8_t> extrusionHits,
		bool shadows,
		bool cullingEnabled = true);

	void clear() noexcept;

	[[nodiscard]] std::span<const DrawListEntry> entries() const noexcept { return entries_; }
	[[nodiscard]] std::span<const uint32_t> sortedIndices() const noexcept { return sortedIndices_; }
	[[nodiscard]] std::span<const Batch> prepassBatches() const noexcept { return prepassBatches_; }
	[[nodiscard]] std::span<const Batch> shadowBatches(uint32_t cascade) const noexcept {
		return cascade < kShadowCascadeCount ? std::span<const Batch>(shadowBatches_[cascade])
											 : std::span<const Batch>{};
	}
	[[nodiscard]] const std::array<std::vector<Batch>, kShadowCascadeCount>& shadowBatchesByCascade() const noexcept {
		return shadowBatches_;
	}
	[[nodiscard]] std::span<const ForwardDraw> forwardDraws() const noexcept { return forwardDraws_; }
	[[nodiscard]] const DrawListStats& stats() const noexcept { return stats_; }
	[[nodiscard]] uint32_t staticInstanceCount() const noexcept { return staticCount_; }
	[[nodiscard]] uint32_t dynamicInstanceStart() const noexcept { return staticCount_; }
	[[nodiscard]] uint32_t instanceCount() const noexcept { return instanceCount_; }
	[[nodiscard]] size_t staticSegmentCount() const noexcept { return staticSegments_.size(); }

private:
	static constexpr uint64_t kStaticSegmentRetentionFrames = 120;
	struct Sortable {
		size_t index = 0;
		SortKey key;
	};
	struct StaticKey {
		uint32_t queue = 0;
		uint32_t priority = 0;
		uint64_t pipeline = 0;
		uint32_t material = 0;
		uint32_t mesh = 0;
		uint32_t stencil = UINT32_MAX;
		uint32_t objectId = 0;
	};
	struct StaticSegment {
		std::vector<StaticKey> keys;
		FlatMap<uint32_t, uint32_t> indexByObjectId;
		uint64_t lastSeenFrame = 0;
	};

	struct ShadowCasterRef {
		uint32_t entry = 0;
		uint32_t instanceIndex = 0;
		uint32_t mesh = 0;
		uint32_t material = 0;
		uint32_t stencil = UINT32_MAX;
		uint32_t featureMask = 0;
		uint64_t pipeline = 0;
		uint32_t queue = 0;
		uint32_t priority = 0;
	};

	bool updateStaticSlots(uint64_t sceneKey, uint64_t frame);
	void rebuildStaticSlotLive();
	void updateShadowOrderCache(uint64_t sceneKey, bool membershipChanged, uint64_t pipelineRevision);
	void rebuildShadowStaticOrder();
	void rebuildShadowBatchStats() noexcept;

	std::vector<DrawListEntry> entries_;
	std::vector<uint32_t> sortedIndices_;
	std::vector<Sortable> opaque_;
	std::vector<Sortable> transparent_;
	std::map<uint64_t, StaticSegment> staticSegments_;
	uint64_t frameCounter_ = 0;
	float depthNear_ = 0.5f;
	float depthFar_ = 100.0f;
	uint32_t baseCulledItems_ = 0;
	uint32_t cameraCulledItems_ = 0;
	uint64_t currentSceneKey_ = 0;
	bool shadowOrderValid_ = false;
	uint64_t shadowOrderPipelineRevision_ = 0;
	std::vector<uint32_t> shadowStaticOrder_;
	std::vector<uint8_t> shadowCascadeMask_;
	// Prefix count of unmapped static slots at each boundary: staticDeadPrefix_[i]
	// counts dead slots in [0, i). A span is safe to bridge only when both
	// prefix entries are equal.
	std::vector<uint32_t> staticDeadPrefix_;
	std::vector<StaticKey> activeStaticKeys_;
	std::vector<uint32_t> indexScratch_;
	std::vector<uint32_t> sortedScratch_;
	std::vector<uint8_t> bitScratch_;
	std::vector<Batch> batchScratch_;
	std::vector<Batch> prepassBatches_;
	std::array<std::vector<Batch>, kShadowCascadeCount> shadowBatches_;
	std::array<std::vector<ShadowCasterRef>, kShadowCascadeCount> shadowCasterScratch_;
	std::vector<ForwardDraw> forwardDraws_;
	uint32_t staticCount_ = 0;
	uint32_t instanceCount_ = 0;
	DrawListStats stats_;
};

} // namespace eos::render
