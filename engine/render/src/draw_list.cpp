#include "eos/render/draw_list.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace eos::render {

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

void DrawListBuilder::updateStaticSlots(uint64_t sceneKey, uint64_t frame) {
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
	stats_.culledItems = 0;
	baseCulledItems_ = 0;
	cameraCulledItems_ = 0;
	depthNear_ = camera.nearPlane;
	depthFar_ = camera.shadowDistance;
	for (const RenderItem& source : items) {
		entries_.emplace_back();
		DrawListEntry& entry = entries_.back();
		entry.item = source;
		auto resolved = resolver.resolveItem(source, entry);
		if (!resolved) {
			entries_.pop_back();
			if (failFast)
				return makeError(resolved.error().message, resolved.error().code);
			++stats_.culledItems;
			continue;
		}
		if (!*resolved) {
			entries_.pop_back();
			++stats_.culledItems;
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
	}
	updateStaticSlots(sceneKey, ++frameCounter_);

	if (resolver.cull) {
		size_t write = 0;
		for (size_t read = 0; read < entries_.size(); ++read) {
			if (!resolver.cull(entries_[read])) {
				++stats_.culledItems;
				continue;
			}
			if (write != read)
				entries_[write] = std::move(entries_[read]);
			++write;
		}
		entries_.resize(write);
	}
	stats_.resolvedItems = static_cast<uint32_t>(entries_.size());
	baseCulledItems_ = stats_.culledItems;
	// Dynamic entries receive their per-frame indices during sort().
	const auto segment = staticSegments_.find(sceneKey);
	staticCount_ = segment != staticSegments_.end() ? static_cast<uint32_t>(segment->second.keys.size()) : 0u;
	instanceCount_ = staticCount_;
	return {};
}

void DrawListBuilder::cull(const eos::world::Camera& camera, float aspect, float drawDistance) {
	if (aspect <= 0.0f || !std::isfinite(aspect))
		aspect = 1.0f;
	depthNear_ = std::max(camera.nearPlane, 1.0e-4f);
	depthFar_ = drawDistance > depthNear_ ? drawDistance : camera.shadowDistance;
	if (!(depthFar_ > depthNear_))
		depthFar_ = depthNear_ * 1024.0f;

	eos::math::Frustum frustum = eos::math::Frustum::fromViewProj(camera.viewProjection(aspect));
	if (drawDistance > 0.0f && drawDistance < 1.0e30f) {
		eos::math::Vec3f forward = camera.target - camera.position;
		const float forwardLength = eos::math::length(forward);
		forward = forwardLength > 1.0e-6f ? forward / forwardLength : eos::math::Vec3f{0.0f, 0.0f, -1.0f};
		frustum.planes[5] = {-forward, eos::math::dot(forward, camera.position) + drawDistance};
	}

	cameraCulledItems_ = 0;
	for (DrawListEntry& entry : entries_) {
		entry.inView = !entry.bounds.valid() || frustum.intersects(entry.bounds);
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
			opaqueDepthBucket(entry.depth, depthNear_, depthFar_),
			entry.item.mesh.index,
			entry.depth,
		};
		if (entry.transparent)
			transparent_.push_back({index, key});
		else
			opaque_.push_back({index, key});
	}
	std::stable_sort(
		opaque_.begin(), opaque_.end(), [](const Sortable& a, const Sortable& b) { return opaqueLess(a.key, b.key); });
	std::stable_sort(transparent_.begin(), transparent_.end(), [](const Sortable& a, const Sortable& b) {
		return transparentLess(a.key, b.key);
	});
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

// Emits one batch per contiguous instance-index range in `indices`. The common
// all-same-group static case is detected without sorting.
void appendContiguousBatches(
	std::vector<Batch>& out,
	const DrawListEntry& first,
	const DrawPassState& state,
	eos::material::PassKind kind,
	std::vector<uint32_t>& indices,
	std::vector<uint32_t>& scratch) {
	if (indices.empty())
		return;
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
	if (maximum - minimum + 1 == static_cast<uint32_t>(indices.size())) {
		emit(static_cast<uint32_t>(indices.size()), minimum);
		indices.clear();
		return;
	}
	std::span<uint32_t> ordered(indices);
	if (!monotonic) {
		scratch.assign(indices.begin(), indices.end());
		std::sort(scratch.begin(), scratch.end());
		ordered = scratch;
	}
	size_t begin = 0;
	while (begin < ordered.size()) {
		size_t end = begin + 1;
		while (end < ordered.size() && ordered[end] == ordered[end - 1] + 1)
			++end;
		emit(static_cast<uint32_t>(end - begin), ordered[begin]);
		begin = end;
	}
	indices.clear();
	scratch.clear();
}

} // namespace

void DrawListBuilder::batch() {
	prepassBatches_.clear();
	for (auto& batches : shadowBatches_)
		batches.clear();
	forwardDraws_.clear();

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
				indexScratch_.push_back(candidate.instanceIndex);
				++next;
			}
			appendContiguousBatches(out, first, state, kind, indexScratch_, sortedScratch_);
			cursor = next;
		}
	};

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
					candidateState.queue != state.queue || candidateState.priority != state.priority) {
					break;
				}
				indexScratch_.push_back(candidate.instanceIndex);
				++next;
			}
			batchScratch_.clear();
			appendContiguousBatches(batchScratch_, first, state, kind, indexScratch_, sortedScratch_);
			for (const Batch& batch : batchScratch_) {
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
	const ShadowCameraCull& cameraCull,
	bool shadows) {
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
	for (size_t index = 0; index < entries_.size(); ++index) {
		const DrawListEntry& entry = entries_[index];
		if (!entry.item.drawable || !entry.pass(eos::material::PassKind::Shadow).eligible || !entry.bounds.valid())
			continue;
		if (!cameraCull.extrusionHits(entry.bounds)) {
			for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade)
				++stats_.culledCastersPerCascade[cascade];
			continue;
		}
		for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade) {
			if (!casterIntersectsCascadeSlice(entry.bounds, cascades.cascades[cascade])) {
				++stats_.culledCastersPerCascade[cascade];
				continue;
			}
			const DrawPassState& state = entry.pass(eos::material::PassKind::Shadow);
			shadowCasterScratch_[cascade].push_back({
				static_cast<uint32_t>(index),
				entry.instanceIndex,
				entry.item.mesh.index,
				entry.item.material.index,
				entry.stencilReference,
				state.featureMask,
				state.pipeline.pipelineId,
			});
		}
	}

	for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade) {
		auto& refs = shadowCasterScratch_[cascade];
		std::sort(refs.begin(), refs.end(), [&](const ShadowCasterRef& a, const ShadowCasterRef& b) {
			if (a.mesh != b.mesh)
				return a.mesh < b.mesh;
			if (a.material != b.material)
				return a.material < b.material;
			if (a.stencil != b.stencil)
				return a.stencil < b.stencil;
			if (a.featureMask != b.featureMask)
				return a.featureMask < b.featureMask;
			if (a.pipeline != b.pipeline)
				return a.pipeline < b.pipeline;
			return a.instanceIndex < b.instanceIndex;
		});
		auto& out = shadowBatches_[cascade];
		Batch current;
		bool haveCurrent = false;
		uint32_t currentLast = 0;
		for (const ShadowCasterRef& ref : refs) {
			const DrawListEntry& entry = entries_[ref.entry];
			const bool continues = haveCurrent && current.mesh == ref.mesh && current.material == ref.material &&
								   current.stencilReference == ref.stencil && current.featureMask == ref.featureMask &&
								   current.pipeline.pipelineId == ref.pipeline && ref.instanceIndex == currentLast + 1;
			if (!continues) {
				if (haveCurrent)
					out.push_back(current);
				current = {};
				current.mesh = ref.mesh;
				current.material = ref.material;
				current.firstInstance = ref.instanceIndex;
				current.instanceCount = 1;
				current.featureMask = ref.featureMask;
				current.stencilReference = ref.stencil;
				current.pipeline = entry.pass(eos::material::PassKind::Shadow).pipeline;
				haveCurrent = true;
			} else {
				++current.instanceCount;
			}
			currentLast = ref.instanceIndex;
		}
		if (haveCurrent)
			out.push_back(current);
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
