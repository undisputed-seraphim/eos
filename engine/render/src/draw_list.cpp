#include "eos/render/draw_list.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>

namespace eos::render {
namespace {

constexpr uint64_t kShadowBridgeIndexBudget = 4096;

} // namespace

bool forwardSortLess(const ForwardSortKey& a, const ForwardSortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.transparent != b.transparent)
		return !a.transparent;
	if (a.transparent) {
		if (a.depth != b.depth)
			return a.depth > b.depth;
		if (a.item != b.item)
			return a.item < b.item;
		return a.passOrder < b.passOrder;
	}
	return false;
}

bool DrawListBuilder::updateStaticSlots(uint64_t sceneKey, uint64_t frame) {
	auto& segment = staticSegments_[sceneKey];
	segment.lastSeenFrame = frame;
	bool membershipChanged = false;
	size_t staticCount = 0;
	for (const DrawListEntry& entry : entries_) {
		if (!entry.staticItem)
			continue;
		++staticCount;
		if (segment.indexByObjectId.find(entry.item.objectId) == segment.indexByObjectId.end())
			membershipChanged = true;
	}
	if (staticCount != segment.keys.size())
		membershipChanged = true;

	if (membershipChanged) {
		activeStaticKeys_.clear();
		activeStaticKeys_.reserve(staticCount);
		for (const DrawListEntry& entry : entries_) {
			if (!entry.staticItem)
				continue;
			const DrawPassState& forward = entry.pass(eos::material::PassKind::Forward);
			StaticKey key;
			key.queue = forward.queue;
			key.priority = forward.priority;
			key.pipeline = forward.pipeline.pipelineId;
			key.material = entry.item.material.index;
			key.mesh = entry.item.mesh.index;
			key.stencil = entry.stencilReference;
			key.objectId = entry.item.objectId;
			activeStaticKeys_.push_back(key);
		}
		std::sort(activeStaticKeys_.begin(), activeStaticKeys_.end(), [](const StaticKey& a, const StaticKey& b) {
			if (a.queue != b.queue)
				return a.queue < b.queue;
			if (a.priority != b.priority)
				return a.priority > b.priority;
			if (a.pipeline != b.pipeline)
				return a.pipeline < b.pipeline;
			if (a.material != b.material)
				return a.material < b.material;
			if (a.mesh != b.mesh)
				return a.mesh < b.mesh;
			if (a.stencil != b.stencil)
				return a.stencil < b.stencil;
			return a.objectId < b.objectId;
		});
		segment.keys = activeStaticKeys_;
		segment.indexByObjectId.clear();
		for (size_t index = 0; index < segment.keys.size(); ++index)
			segment.indexByObjectId.emplace(segment.keys[index].objectId, static_cast<uint32_t>(index));
	}
	staticCount_ = static_cast<uint32_t>(segment.keys.size());
	for (DrawListEntry& entry : entries_) {
		if (!entry.staticItem)
			continue;
		const auto found = segment.indexByObjectId.find(entry.item.objectId);
		if (found != segment.indexByObjectId.end())
			entry.instanceIndex = found->second;
	}
	for (auto it = staticSegments_.begin(); it != staticSegments_.end();) {
		if (it->first != sceneKey && frame - it->second.lastSeenFrame > kStaticSegmentRetentionFrames)
			it = staticSegments_.erase(it);
		else
			++it;
	}
	return membershipChanged;
}

void DrawListBuilder::rebuildShadowStaticOrder() {
	shadowStaticOrder_.clear();
	shadowStaticOrder_.reserve(entries_.size());
	for (size_t index = 0; index < entries_.size(); ++index) {
		if (entries_[index].staticItem)
			shadowStaticOrder_.push_back(static_cast<uint32_t>(index));
	}
	const auto keyFor = [&](uint32_t index) {
		const DrawListEntry& entry = entries_[index];
		const DrawPassState& shadow = entry.pass(eos::material::PassKind::Shadow);
		return std::tuple<uint32_t, uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>(
			shadow.queue,
			shadow.priority,
			shadow.pipeline.pipelineId,
			entry.item.material.index,
			entry.item.mesh.index,
			entry.stencilReference,
			shadow.featureMask,
			entry.instanceIndex);
	};
	std::sort(shadowStaticOrder_.begin(), shadowStaticOrder_.end(), [&](uint32_t a, uint32_t b) {
		const auto ka = keyFor(a);
		const auto kb = keyFor(b);
		if (ka != kb)
			return ka < kb;
		return entries_[a].item.objectId < entries_[b].item.objectId;
	});
	shadowOrderValid_ = true;
}

void DrawListBuilder::updateShadowOrderCache(uint64_t sceneKey, bool membershipChanged, uint64_t pipelineRevision) {
	if (shadowOrderValid_ && currentSceneKey_ == sceneKey && !membershipChanged &&
		shadowOrderPipelineRevision_ == pipelineRevision) {
		return;
	}
	currentSceneKey_ = sceneKey;
	shadowOrderPipelineRevision_ = pipelineRevision;
	rebuildShadowStaticOrder();
}

void DrawListBuilder::rebuildStaticSlotLive() {
	staticDeadPrefix_.assign(static_cast<size_t>(staticCount_) + 1u, 0);
	for (const DrawListEntry& entry : entries_) {
		if (!entry.staticItem || entry.instanceIndex >= staticCount_)
			continue;
		staticDeadPrefix_[entry.instanceIndex + 1u] = 1;
	}
	for (uint32_t slot = 0; slot < staticCount_; ++slot) {
		// A live slot contributes 0 dead count; an unmapped slot contributes 1.
		const uint32_t dead = staticDeadPrefix_[slot + 1u] == 0 ? 1u : 0u;
		staticDeadPrefix_[slot + 1u] = staticDeadPrefix_[slot] + dead;
	}
}

Result<void> DrawListBuilder::resolve(
	std::span<const RenderItem> items,
	const eos::world::Camera& camera,
	uint64_t sceneKey,
	const DrawListResolver& resolver,
	bool failFast) {
	if (!resolver.resolveItem || !resolver.worldBounds)
		return makeError("draw-list resolver hooks are incomplete", "eos.render");
	entries_.clear();
	sortedIndices_.clear();
	prepassBatches_.clear();
	for (auto& batches : shadowBatches_)
		batches.clear();
	forwardDraws_.clear();
	entries_.reserve(items.size());
	stats_ = {};
	stats_.extractedItems = static_cast<uint32_t>(items.size());
	stats_.resolvedItems = 0;
	stats_.boundsQueries = 0;
	stats_.depthQueries = 0;
	stats_.unresolvedItems = 0;
	stats_.culledItems = 0;
	baseCulledItems_ = 0;
	cameraCulledItems_ = 0;
	depthFar_ = camera.shadowDistance > camera.nearPlane ? camera.shadowDistance : camera.nearPlane * 1024.0f;
	depthNear_ = std::max(camera.nearPlane, std::min(0.5f, depthFar_ * 0.5f));
	for (const RenderItem& source : items) {
		entries_.emplace_back();
		DrawListEntry& entry = entries_.back();
		entry.item = source;
		auto resolved = resolver.resolveItem(source, entry);
		if (!resolved) {
			entries_.pop_back();
			if (failFast)
				return makeError(resolved.error().message, resolved.error().code);
			++stats_.unresolvedItems;
			continue;
		}
		if (!*resolved) {
			entries_.pop_back();
			++stats_.unresolvedItems;
			continue;
		}
		entry.bounds = resolver.worldBounds(entry.item, entry.mesh);
		++stats_.boundsQueries;
		entry.depth = sortDepth(entry.bounds, eos::math::Mat4f::identity(), camera.position);
		++stats_.depthQueries;
		if (resolver.stencilReference)
			entry.stencilReference = resolver.stencilReference(entry.item);
		if (resolver.isStatic)
			entry.staticItem = resolver.isStatic(entry.item, entry.mesh);
		if (resolver.cullPadding)
			entry.cullPadding = resolver.cullPadding(entry);
	}
	// Assign static slots from the pre-cull set so scene-level rejection does
	// not renumber surviving objects. Removed entries leave unmapped gaps that
	// bridging must never span.
	const bool membershipChanged = updateStaticSlots(sceneKey, ++frameCounter_);
	bool cullRemovedEntry = false;
	if (resolver.cull) {
		size_t write = 0;
		for (size_t read = 0; read < entries_.size(); ++read) {
			if (!resolver.cull(entries_[read])) {
				++stats_.culledItems;
				cullRemovedEntry = true;
				continue;
			}
			if (write != read)
				entries_[write] = std::move(entries_[read]);
			++write;
		}
		entries_.resize(write);
	}
	rebuildStaticSlotLive();
	stats_.resolvedItems = static_cast<uint32_t>(entries_.size());
	baseCulledItems_ = stats_.culledItems;
	updateShadowOrderCache(sceneKey, membershipChanged || cullRemovedEntry, resolver.pipelineRevision);
	// Dynamic entries receive their per-frame indices during sort().
	instanceCount_ = staticCount_;
	return {};
}

void DrawListBuilder::cull(const eos::world::Camera& camera, float aspect, float drawDistance, bool cullingEnabled) {
	if (aspect <= 0.0f || !std::isfinite(aspect))
		aspect = 1.0f;
	const float nearPlane = std::max(camera.nearPlane, 1.0e-4f);
	depthFar_ = drawDistance > nearPlane ? drawDistance : camera.shadowDistance;
	if (!(depthFar_ > nearPlane))
		depthFar_ = nearPlane * 1024.0f;
	depthNear_ = std::max(nearPlane, std::min(0.5f, depthFar_ * 0.5f));
	if (!cullingEnabled) {
		for (DrawListEntry& entry : entries_)
			entry.inView = true;
		cameraCulledItems_ = 0;
		stats_.culledItems = baseCulledItems_;
		return;
	}

	float maxNdcPadding = 0.0f;
	for (const DrawListEntry& entry : entries_)
		maxNdcPadding = std::max(maxNdcPadding, entry.cullNdcPadding);
	// Screen-space outline widths are added to clip-space xy before the
	// perspective divide, so they scale with clip w. Expand the lateral frustum
	// planes by the maximum NDC width instead of padding each AABB in world
	// space; the x axis carries the viewport aspect conversion used by
	// outline.slang.
	const float ndcPadX = maxNdcPadding / aspect;
	const float ndcPadY = maxNdcPadding;
	eos::math::Frustum frustum =
		eos::math::Frustum::fromViewProjExpanded(camera.viewProjection(aspect), ndcPadX, ndcPadY);
	if (drawDistance > 0.0f && drawDistance < 1.0e30f) {
		eos::math::Vec3f forward = camera.target - camera.position;
		const float forwardLength = eos::math::length(forward);
		forward = forwardLength > 1.0e-6f ? forward / forwardLength : eos::math::Vec3f{0.0f, 0.0f, -1.0f};
		frustum.planes[5] = {-forward, eos::math::dot(forward, camera.position) + drawDistance};
	}

	cameraCulledItems_ = 0;
	for (DrawListEntry& entry : entries_) {
		eos::math::AABB bounds = entry.bounds;
		if (bounds.valid() && entry.cullPadding > 0.0f) {
			const eos::math::Vec3f padding{entry.cullPadding, entry.cullPadding, entry.cullPadding};
			bounds.min -= padding;
			bounds.max += padding;
		}
		entry.inView = !bounds.valid() || frustum.intersects(bounds);
		if (!entry.inView)
			++cameraCulledItems_;
	}
	stats_.culledItems = baseCulledItems_ + cameraCulledItems_;
}

void DrawListBuilder::sort() {
	opaque_.clear();
	transparent_.clear();
	sortedIndices_.clear();
	const uint64_t fallbackPipeline = 0;
	for (DrawListEntry& entry : entries_) {
		if (!entry.staticItem)
			entry.instanceIndex = UINT32_MAX;
	}
	for (size_t index = 0; index < entries_.size(); ++index) {
		const DrawListEntry& entry = entries_[index];
		if (!entry.inView)
			continue;
		const DrawPassState& forward = entry.pass(eos::material::PassKind::Forward);
		const uint64_t pipeline =
			forward.pipeline ? forward.pipeline.pipelineId : static_cast<uint64_t>(fallbackPipeline);
		const SortKey key{
			forward.queue,
			forward.priority,
			pipeline,
			entry.item.material.index,
			entry.item.mesh.index,
			opaqueDepthBucket(entry.depth, depthNear_, depthFar_),
			entry.depth,
		};
		if (entry.transparent)
			transparent_.push_back({index, key});
		else
			opaque_.push_back({index, key});
	}
	const auto opaqueOrder = [](const Sortable& a, const Sortable& b) {
		if (opaqueLess(a.key, b.key))
			return true;
		if (opaqueLess(b.key, a.key))
			return false;
		return a.index < b.index;
	};
	const auto transparentOrder = [](const Sortable& a, const Sortable& b) {
		if (transparentLess(a.key, b.key))
			return true;
		if (transparentLess(b.key, a.key))
			return false;
		return a.index < b.index;
	};
	std::sort(opaque_.begin(), opaque_.end(), opaqueOrder);
	std::sort(transparent_.begin(), transparent_.end(), transparentOrder);
	sortedIndices_.reserve(opaque_.size() + transparent_.size());
	for (const Sortable& item : opaque_)
		sortedIndices_.push_back(static_cast<uint32_t>(item.index));
	for (const Sortable& item : transparent_)
		sortedIndices_.push_back(static_cast<uint32_t>(item.index));

	uint32_t dynamicIndex = staticCount_;
	for (const uint32_t index : sortedIndices_) {
		if (!entries_[index].staticItem)
			entries_[index].instanceIndex = dynamicIndex++;
	}
	// Camera-culled dynamic items still get unique per-frame indices so the
	// shared object buffer stays valid for shadow casters and for a later view
	// that includes them.
	for (DrawListEntry& entry : entries_) {
		if (!entry.staticItem && entry.instanceIndex == UINT32_MAX)
			entry.instanceIndex = dynamicIndex++;
	}
	instanceCount_ = dynamicIndex;
}

namespace {

[[nodiscard]] bool sameSimpleBatchKey(const DrawListEntry& a, const DrawListEntry& b) noexcept {
	return a.item.mesh.index == b.item.mesh.index && a.item.material.index == b.item.material.index &&
		   a.stencilReference == b.stencilReference;
}

// Emits batches for the instance-index set in `indices`. Dense static ranges
// use a bitset instead of sorting, and short culling gaps inside one static
// group are bridged (extra same-group instances are clipped by the GPU) so
// fragments do not explode draw counts.
void appendContiguousBatches(
	std::vector<Batch>& out,
	const DrawListEntry& first,
	const DrawPassState& state,
	eos::material::PassKind kind,
	std::vector<uint32_t>& indices,
	std::vector<uint32_t>& scratch,
	std::vector<uint8_t>& bitset,
	std::span<const uint32_t> deadPrefix,
	uint32_t mergeLimit,
	bool perInstance = false) {
	if (indices.empty())
		return;
	const auto gapAllLive = [&](uint32_t runEnd, uint32_t next) {
		const uint32_t begin = runEnd + 1;
		if (next >= deadPrefix.size() || begin >= deadPrefix.size())
			return false;
		return deadPrefix[next] == deadPrefix[begin];
	};
	uint32_t minimum = indices.front();
	uint32_t maximum = minimum;
	bool monotonic = true;
	for (size_t index = 1; index < indices.size(); ++index) {
		minimum = std::min(minimum, indices[index]);
		maximum = std::max(maximum, indices[index]);
		if (indices[index] < indices[index - 1])
			monotonic = false;
	}
	const auto emit = [&](uint32_t count, uint32_t firstInstance) {
		Batch batch;
		batch.mesh = first.item.mesh.index;
		batch.material = first.item.material.index;
		batch.firstInstance = firstInstance;
		batch.instanceCount = count;
		batch.featureMask = state.featureMask;
		batch.stencilReference = first.stencilReference;
		batch.pipeline = state.pipeline;
		(void)kind;
		out.push_back(batch);
	};
	if (perInstance) {
		for (const uint32_t index : indices)
			emit(1, index);
		indices.clear();
		return;
	}
	if (maximum - minimum + 1 == static_cast<uint32_t>(indices.size())) {
		emit(static_cast<uint32_t>(indices.size()), minimum);
		indices.clear();
		return;
	}

	const auto mergeGap = [&](uint32_t runEnd, uint32_t next, uint32_t selected) {
		const uint32_t gap = next - runEnd - 1;
		return gap > 0 && runEnd < mergeLimit && next < mergeLimit && gap <= std::max<uint32_t>(8u, selected / 4u) &&
			   gapAllLive(runEnd, next);
	};
	const auto emitSorted = [&](std::span<const uint32_t> ordered) {
		uint32_t runStart = ordered[0];
		uint32_t runEnd = ordered[0];
		uint32_t selected = 1;
		for (size_t index = 1; index < ordered.size(); ++index) {
			const uint32_t next = ordered[index];
			if (next == runEnd + 1) {
				runEnd = next;
				++selected;
			} else if (mergeGap(runEnd, next, selected)) {
				runEnd = next;
				++selected;
			} else {
				emit(runEnd - runStart + 1, runStart);
				runStart = next;
				runEnd = next;
				selected = 1;
			}
		}
		emit(runEnd - runStart + 1, runStart);
	};

	if (monotonic) {
		emitSorted(indices);
		indices.clear();
		return;
	}

	const uint32_t range = maximum - minimum + 1;
	if (maximum < mergeLimit && range <= std::max<uint32_t>(static_cast<uint32_t>(indices.size()) * 8u, 256u)) {
		bitset.assign(range, 0);
		for (const uint32_t index : indices)
			bitset[index - minimum] = 1;
		uint32_t runStart = UINT32_MAX;
		uint32_t runEnd = UINT32_MAX;
		uint32_t selected = 0;
		for (uint32_t offset = 0; offset < range; ++offset) {
			if (bitset[offset] == 0)
				continue;
			const uint32_t value = minimum + offset;
			if (runStart == UINT32_MAX) {
				runStart = runEnd = value;
				selected = 1;
			} else if (value == runEnd + 1) {
				runEnd = value;
				++selected;
			} else if (mergeGap(runEnd, value, selected)) {
				runEnd = value;
				++selected;
			} else {
				emit(runEnd - runStart + 1, runStart);
				runStart = runEnd = value;
				selected = 1;
			}
		}
		if (runStart != UINT32_MAX)
			emit(runEnd - runStart + 1, runStart);
		indices.clear();
		return;
	}

	scratch.assign(indices.begin(), indices.end());
	std::sort(scratch.begin(), scratch.end());
	emitSorted(scratch);
	indices.clear();
	scratch.clear();
}
} // namespace

void DrawListBuilder::batch(
	bool buildPrepass,
	const std::function<bool(const PipelineRef&, const PipelineRef&)>& depthPrepassReady) {
	prepassBatches_.clear();
	forwardDraws_.clear();
	const auto depthActiveFor = [&](const DrawPassState& state) {
		if (!depthPrepassReady || !state.depthPrepassPipeline || !state.depthEqualForwardPipeline)
			return false;
		return depthPrepassReady(state.depthPrepassPipeline, state.depthEqualForwardPipeline);
	};

	const auto buildSimple = [&](std::vector<Batch>& out, eos::material::PassKind kind) {
		size_t cursor = 0;
		while (cursor < sortedIndices_.size()) {
			const DrawListEntry& first = entries_[sortedIndices_[cursor]];
			const DrawPassState& state = first.pass(kind);
			if (!state.eligible) {
				++cursor;
				continue;
			}
			indexScratch_.clear();
			size_t next = cursor;
			if (first.deforming) {
				indexScratch_.push_back(first.instanceIndex);
				next = cursor + 1;
			} else {
				// Collect adjacent entries with the same batch key. An ineligible
				// entry ends the run, matching the old state-filter grouping.
				while (next < sortedIndices_.size()) {
					const DrawListEntry& candidate = entries_[sortedIndices_[next]];
					const DrawPassState& candidateState = candidate.pass(kind);
					if (!candidateState.eligible)
						break;
					if (!sameSimpleBatchKey(first, candidate) || candidateState.featureMask != state.featureMask ||
						candidateState.pipeline.pipelineId != state.pipeline.pipelineId) {
						break;
					}
					if (candidate.deforming)
						break;
					indexScratch_.push_back(candidate.instanceIndex);
					++next;
				}
			}
			appendContiguousBatches(
				out,
				first,
				state,
				kind,
				indexScratch_,
				sortedScratch_,
				bitScratch_,
				staticDeadPrefix_,
				staticCount_,
				first.deforming);
			cursor = next;
		}
	};

	if (buildPrepass)
		buildSimple(prepassBatches_, eos::material::PassKind::Prepass);

	const auto appendPass = [&](eos::material::PassKind kind, bool transparentPass) {
		size_t cursor = 0;
		while (cursor < sortedIndices_.size()) {
			const uint32_t sortedPosition = static_cast<uint32_t>(cursor);
			const DrawListEntry& first = entries_[sortedIndices_[cursor]];
			const DrawPassState& state = first.pass(kind);
			if (!state.eligible) {
				++cursor;
				continue;
			}
			const bool transparentDraw = transparentPass && first.transparent;
			if (transparentDraw) {
				ForwardDraw draw;
				draw.batch.mesh = first.item.mesh.index;
				draw.batch.material = first.item.material.index;
				draw.batch.firstInstance = first.instanceIndex;
				draw.batch.instanceCount = 1;
				draw.batch.featureMask = state.featureMask;
				draw.batch.stencilReference = first.stencilReference;
				draw.batch.pipeline = state.pipeline;
				if (kind == eos::material::PassKind::Forward) {
					const DrawPassState& forward = first.pass(eos::material::PassKind::Forward);
					draw.batch.depthPrepassPipeline = forward.depthPrepassPipeline;
					draw.batch.depthEqualForwardPipeline = forward.depthEqualForwardPipeline;
					draw.batch.depthPrepassActive = depthActiveFor(forward);
				}
				draw.kind = kind;
				uint32_t passOrder = kind == eos::material::PassKind::Outline ? 1u : 0u;
				if (!first.depthWrite)
					passOrder = kind == eos::material::PassKind::Forward ? 1u : 0u;
				draw.key = {state.queue, state.priority, first.depth, sortedPosition, passOrder, true};
				forwardDraws_.push_back(draw);
				++cursor;
				continue;
			}

			indexScratch_.clear();
			size_t next = cursor;
			if (first.deforming) {
				indexScratch_.push_back(first.instanceIndex);
				next = cursor + 1;
			} else {
				while (next < sortedIndices_.size()) {
					const DrawListEntry& candidate = entries_[sortedIndices_[next]];
					const DrawPassState& candidateState = candidate.pass(kind);
					if (!candidateState.eligible || candidate.transparent != first.transparent)
						break;
					if (candidate.item.mesh.index != first.item.mesh.index ||
						candidate.item.material.index != first.item.material.index ||
						candidate.stencilReference != first.stencilReference ||
						candidateState.featureMask != state.featureMask ||
						candidateState.pipeline.pipelineId != state.pipeline.pipelineId ||
						candidateState.queue != state.queue || candidateState.priority != state.priority ||
						candidate.deforming) {
						break;
					}
					indexScratch_.push_back(candidate.instanceIndex);
					++next;
				}
			}
			batchScratch_.clear();
			appendContiguousBatches(
				batchScratch_,
				first,
				state,
				kind,
				indexScratch_,
				sortedScratch_,
				bitScratch_,
				staticDeadPrefix_,
				staticCount_,
				first.deforming);
			for (Batch& batch : batchScratch_) {
				if (kind == eos::material::PassKind::Forward) {
					const DrawPassState& forward = first.pass(eos::material::PassKind::Forward);
					batch.depthPrepassPipeline = forward.depthPrepassPipeline;
					batch.depthEqualForwardPipeline = forward.depthEqualForwardPipeline;
					batch.depthPrepassActive = depthActiveFor(forward);
				}
				ForwardDraw draw;
				draw.batch = batch;
				draw.kind = kind;
				uint32_t passOrder = kind == eos::material::PassKind::Outline ? 1u : 0u;
				if (!first.depthWrite)
					passOrder = kind == eos::material::PassKind::Forward ? 1u : 0u;
				draw.key = {state.queue, state.priority, first.depth, sortedPosition, passOrder, false};
				forwardDraws_.push_back(draw);
			}
			cursor = next;
		}
	};

	appendPass(eos::material::PassKind::Forward, true);
	appendPass(eos::material::PassKind::Outline, true);
	appendPass(eos::material::PassKind::Overlay, false);
	appendPass(eos::material::PassKind::Eyebrow, false);

	std::stable_sort(forwardDraws_.begin(), forwardDraws_.end(), [](const ForwardDraw& a, const ForwardDraw& b) {
		return forwardSortLess(a.key, b.key);
	});
	rebuildShadowBatchStats();
	stats_.forwardDraws = static_cast<uint32_t>(forwardDraws_.size());
}

void DrawListBuilder::rebuildShadowBatchStats() noexcept {
	size_t shadowCount = 0;
	for (const auto& batches : shadowBatches_)
		shadowCount += batches.size();
	stats_.batches = static_cast<uint32_t>(prepassBatches_.size() + shadowCount + forwardDraws_.size());
	uint32_t totalCulled = 0;
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index)
		totalCulled += stats_.culledCastersPerCascade[index];
	stats_.culledCasters = totalCulled;
}

void DrawListBuilder::buildShadowBatches(
	const ShadowCascades& cascades,
	std::span<const uint8_t> extrusionHits,
	bool shadows,
	bool cullingEnabled) {
	for (auto& batches : shadowBatches_)
		batches.clear();
	for (auto& refs : shadowCasterScratch_)
		refs.clear();
	stats_.culledCasters = 0;
	stats_.culledCastersPerCascade = {};
	if (!shadows) {
		rebuildShadowBatchStats();
		return;
	}
	const uint32_t cascadeCount = std::clamp(cascades.count, 0u, kShadowCascadeCount);
	if (!shadowOrderValid_)
		rebuildShadowStaticOrder();

	std::array<ShadowCascadeSliceTest, kShadowCascadeCount> sliceTests{};
	for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade)
		sliceTests[cascade].initialize(cascades.cascades[cascade]);

	shadowCascadeMask_.assign(entries_.size(), 0);
	std::array<uint32_t, kShadowCascadeCount> selectedPerCascade{};
	bool anyDynamicCaster = false;
	for (size_t index = 0; index < entries_.size(); ++index) {
		const DrawListEntry& entry = entries_[index];
		if (!entry.item.drawable || !entry.pass(eos::material::PassKind::Shadow).eligible || !entry.bounds.valid())
			continue;
		const bool hit = !cullingEnabled || index >= extrusionHits.size() || extrusionHits[index] != 0;
		if (!hit) {
			for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade)
				++stats_.culledCastersPerCascade[cascade];
			continue;
		}
		uint8_t mask = 0;
		for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade) {
			if (cullingEnabled && !sliceTests[cascade].intersects(entry.bounds)) {
				++stats_.culledCastersPerCascade[cascade];
				continue;
			}
			mask |= static_cast<uint8_t>(1u << cascade);
			++selectedPerCascade[cascade];
		}
		shadowCascadeMask_[index] = mask;
		anyDynamicCaster = anyDynamicCaster || (!entry.staticItem && mask != 0);
	}

	struct Emitter {
		Emitter(std::vector<Batch>& target, std::span<const uint32_t> dead)
			: out(target)
			, deadPrefix(dead) {}

		std::vector<Batch>& out;
		std::span<const uint32_t> deadPrefix;
		Batch current;
		uint32_t currentQueue = 0;
		uint32_t currentPriority = 0;
		bool haveCurrent = false;
		uint32_t lastInstance = 0;

		[[nodiscard]] bool gapAllLive(uint32_t runEnd, uint32_t next) const noexcept {
			const uint32_t begin = runEnd + 1;
			if (next >= deadPrefix.size() || begin >= deadPrefix.size())
				return false;
			return deadPrefix[next] == deadPrefix[begin];
		}
		void flush() {
			if (haveCurrent)
				out.push_back(current);
			haveCurrent = false;
		}
		void offer(
			uint32_t queue,
			uint32_t priority,
			uint32_t mesh,
			uint32_t material,
			uint32_t stencil,
			uint32_t featureMask,
			PipelineRef pipeline,
			uint32_t instanceIndex,
			uint32_t indexCount,
			uint32_t mergeLimit,
			bool perInstance = false) {
			const bool sameKey = haveCurrent && current.mesh == mesh && current.material == material &&
								 current.stencilReference == stencil && current.featureMask == featureMask &&
								 current.pipeline == pipeline && currentQueue == queue && currentPriority == priority;
			const uint32_t gap = haveCurrent && instanceIndex > lastInstance ? instanceIndex - lastInstance - 1 : 0;
			const bool contiguous = haveCurrent && instanceIndex == lastInstance + 1;
			const bool merge = !perInstance && sameKey && haveCurrent && lastInstance < mergeLimit &&
							   instanceIndex < mergeLimit && gap > 0 && indexCount > 0 &&
							   gapAllLive(lastInstance, instanceIndex) &&
							   static_cast<uint64_t>(gap) * indexCount <= kShadowBridgeIndexBudget;
			if (!sameKey || (!contiguous && !merge)) {
				flush();
				current = {};
				current.mesh = mesh;
				current.material = material;
				current.firstInstance = instanceIndex;
				current.instanceCount = 1;
				current.featureMask = featureMask;
				current.stencilReference = stencil;
				current.pipeline = pipeline;
				currentQueue = queue;
				currentPriority = priority;
				haveCurrent = true;
				lastInstance = instanceIndex;
				return;
			}
			lastInstance = instanceIndex;
			current.instanceCount = lastInstance - current.firstInstance + 1;
		}
	};

	for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade) {
		if (selectedPerCascade[cascade] == 0)
			continue;
		Emitter emitter{shadowBatches_[cascade], staticDeadPrefix_};
		const uint8_t bit = static_cast<uint8_t>(1u << cascade);
		for (const uint32_t index : shadowStaticOrder_) {
			if ((shadowCascadeMask_[index] & bit) == 0)
				continue;
			const DrawListEntry& entry = entries_[index];
			const DrawPassState& state = entry.pass(eos::material::PassKind::Shadow);
			emitter.offer(
				state.queue,
				state.priority,
				entry.item.mesh.index,
				entry.item.material.index,
				entry.stencilReference,
				state.featureMask,
				state.pipeline,
				entry.instanceIndex,
				entry.mesh != nullptr ? entry.mesh->indexCount : 0u,
				staticCount_);
		}
		auto& dynamicRefs = shadowCasterScratch_[cascade];
		for (size_t index = 0; anyDynamicCaster && index < entries_.size(); ++index) {
			if ((shadowCascadeMask_[index] & bit) == 0 || entries_[index].staticItem)
				continue;
			const DrawListEntry& entry = entries_[index];
			const DrawPassState& state = entry.pass(eos::material::PassKind::Shadow);
			dynamicRefs.push_back({
				static_cast<uint32_t>(index),
				entry.instanceIndex,
				entry.item.mesh.index,
				entry.item.material.index,
				entry.stencilReference,
				state.featureMask,
				state.pipeline.pipelineId,
				state.queue,
				state.priority,
			});
		}
		std::sort(dynamicRefs.begin(), dynamicRefs.end(), [](const ShadowCasterRef& a, const ShadowCasterRef& b) {
			if (a.queue != b.queue)
				return a.queue < b.queue;
			if (a.priority != b.priority)
				return a.priority > b.priority;
			if (a.pipeline != b.pipeline)
				return a.pipeline < b.pipeline;
			if (a.material != b.material)
				return a.material < b.material;
			if (a.mesh != b.mesh)
				return a.mesh < b.mesh;
			if (a.stencil != b.stencil)
				return a.stencil < b.stencil;
			if (a.featureMask != b.featureMask)
				return a.featureMask < b.featureMask;
			return a.instanceIndex < b.instanceIndex;
		});
		for (const ShadowCasterRef& ref : dynamicRefs) {
			const DrawListEntry& entry = entries_[ref.entry];
			emitter.offer(
				ref.queue,
				ref.priority,
				ref.mesh,
				ref.material,
				ref.stencil,
				ref.featureMask,
				entry.pass(eos::material::PassKind::Shadow).pipeline,
				ref.instanceIndex,
				entry.mesh != nullptr ? entry.mesh->indexCount : 0u,
				0,
				entry.deforming);
		}
		emitter.flush();
	}
	rebuildShadowBatchStats();
}

Result<void> DrawListBuilder::build(
	std::span<const RenderItem> items,
	const eos::world::Camera& camera,
	uint64_t sceneKey,
	const DrawListResolver& resolver,
	bool failFast) {
	if (auto result = resolve(items, camera, sceneKey, resolver, failFast); !result)
		return result;
	sort();
	batch();
	return {};
}

void DrawListBuilder::clear() noexcept {
	entries_.clear();
	sortedIndices_.clear();
	opaque_.clear();
	transparent_.clear();
	staticSegments_.clear();
	frameCounter_ = 0;
	activeStaticKeys_.clear();
	indexScratch_.clear();
	sortedScratch_.clear();
	bitScratch_.clear();
	shadowStaticOrder_.clear();
	shadowCascadeMask_.clear();
	staticDeadPrefix_.clear();
	shadowOrderValid_ = false;
	shadowOrderPipelineRevision_ = 0;
	currentSceneKey_ = 0;
	batchScratch_.clear();
	prepassBatches_.clear();
	for (auto& batches : shadowBatches_)
		batches.clear();
	for (auto& refs : shadowCasterScratch_)
		refs.clear();
	forwardDraws_.clear();
	staticCount_ = 0;
	instanceCount_ = 0;
	baseCulledItems_ = 0;
	cameraCulledItems_ = 0;
	stats_ = {};
}

} // namespace eos::render
