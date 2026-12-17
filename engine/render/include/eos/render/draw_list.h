#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "eos/core/containers.h"
#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/material/package.h"
#include "eos/render/material_registry.h"
#include "eos/render/render_item.h"
#include "eos/render/scene_extractor.h"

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

struct Batch {
	uint32_t mesh = UINT32_MAX;
	uint32_t material = UINT32_MAX;
	uint32_t firstInstance = 0;
	uint32_t instanceCount = 0;
	uint32_t featureMask = 0;
	uint32_t stencilReference = UINT32_MAX;
	PipelineRef pipeline{};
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
	uint32_t queue = 0;
	uint32_t priority = 0;
};

struct DrawListEntry {
	RenderItem item;
	eos::math::AABB bounds = eos::math::AABB::empty();
	float depth = 0.0f;
	uint32_t instanceIndex = 0;
	uint32_t stencilReference = UINT32_MAX;
	bool staticItem = true;
	bool transparent = false;
	bool depthWrite = true;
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
	std::function<eos::math::AABB(const RenderItem&)> worldBounds;
	std::function<uint32_t(const RenderItem&)> stencilReference;
	std::function<bool(const RenderItem&)> isStatic;
	// Culling hook (camera/cascade culling lands here): returning false drops
	// the resolved entry. Null keeps every item.
	std::function<bool(const DrawListEntry&)> cull;
};

struct DrawListStats {
	uint32_t extractedItems = 0;
	uint32_t resolvedItems = 0;
	uint32_t boundsQueries = 0;
	uint32_t depthQueries = 0;
	uint32_t culledItems = 0;
	uint32_t batches = 0;
	uint32_t forwardDraws = 0;
};

// Per-view draw-list builder: extract, (future) cull, resolve once, sort and
// batch. Static non-deforming renderables own a persistent segment of the
// instance-index map; dynamic items occupy the per-frame segment after it.
class DrawListBuilder {
public:
	[[nodiscard]] Result<std::span<const RenderItem>> extract(eos::world::Scene& scene);
	[[nodiscard]] Result<void> resolve(const DrawListResolver& resolver, bool failFast = true);
	void sort();
	void batch();
	[[nodiscard]] Result<void> build(eos::world::Scene& scene, const DrawListResolver& resolver, bool failFast = true);

	void clear() noexcept;

	[[nodiscard]] std::span<const DrawListEntry> entries() const noexcept { return entries_; }
	[[nodiscard]] std::span<const uint32_t> sortedIndices() const noexcept { return sortedIndices_; }
	[[nodiscard]] std::span<const Batch> prepassBatches() const noexcept { return prepassBatches_; }
	[[nodiscard]] std::span<const Batch> shadowBatches() const noexcept { return shadowBatches_; }
	[[nodiscard]] std::span<const ForwardDraw> forwardDraws() const noexcept { return forwardDraws_; }
	[[nodiscard]] const DrawListStats& stats() const noexcept { return stats_; }
	[[nodiscard]] uint32_t staticInstanceCount() const noexcept { return staticCount_; }
	[[nodiscard]] uint32_t dynamicInstanceStart() const noexcept { return staticCount_; }
	[[nodiscard]] uint32_t instanceCount() const noexcept { return instanceCount_; }

	[[nodiscard]] const eos::world::Camera& camera() const noexcept { return sceneExtractor_.camera(); }
	[[nodiscard]] const eos::world::LightManager& lights() const noexcept { return sceneExtractor_.lights(); }
	[[nodiscard]] std::span<const eos::world::SkeletonUpdate> skeletonUpdates() const noexcept {
		return sceneExtractor_.skeletonUpdates();
	}

private:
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

	void updateStaticSlots();

	SceneExtractor sceneExtractor_;
	std::vector<DrawListEntry> entries_;
	std::vector<uint32_t> sortedIndices_;
	std::vector<Sortable> opaque_;
	std::vector<Sortable> transparent_;
	std::vector<StaticKey> staticKeys_;
	std::vector<StaticKey> activeStaticKeys_;
	FlatMap<uint32_t, uint32_t> staticIndexByObjectId_;
	std::vector<Batch> prepassBatches_;
	std::vector<Batch> shadowBatches_;
	std::vector<ForwardDraw> forwardDraws_;
	uint32_t staticCount_ = 0;
	uint32_t instanceCount_ = 0;
	DrawListStats stats_;
};

} // namespace eos::render
