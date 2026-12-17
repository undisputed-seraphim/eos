#include "eos/render/draw_list.h"

#include <algorithm>
#include <cstddef>
#include <numeric>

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

Result<std::span<const RenderItem>> DrawListBuilder::extract(eos::world::Scene& scene) {
	const std::span<const RenderItem> items = sceneExtractor_.extract(scene);
	stats_ = {};
	stats_.extractedItems = static_cast<uint32_t>(items.size());
	return items;
}

void DrawListBuilder::updateStaticSlots() {
	activeStaticKeys_.clear();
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

	std::vector<uint32_t> oldIds;
	std::vector<uint32_t> newIds;
	oldIds.reserve(staticKeys_.size());
	newIds.reserve(activeStaticKeys_.size());
	for (const StaticKey& key : staticKeys_)
		oldIds.push_back(key.objectId);
	for (const StaticKey& key : activeStaticKeys_)
		newIds.push_back(key.objectId);
	std::sort(oldIds.begin(), oldIds.end());
	std::sort(newIds.begin(), newIds.end());

	if (oldIds != newIds) {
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
		staticKeys_ = activeStaticKeys_;
		staticIndexByObjectId_.clear();
		for (size_t index = 0; index < staticKeys_.size(); ++index)
			staticIndexByObjectId_.emplace(staticKeys_[index].objectId, static_cast<uint32_t>(index));
	}
	staticCount_ = static_cast<uint32_t>(staticKeys_.size());

	for (DrawListEntry& entry : entries_) {
		if (!entry.staticItem)
			continue;
		const auto found = staticIndexByObjectId_.find(entry.item.objectId);
		if (found != staticIndexByObjectId_.end())
			entry.instanceIndex = found->second;
	}
}

Result<void> DrawListBuilder::resolve(const DrawListResolver& resolver, bool failFast) {
	(void)failFast;
	if (!resolver.resolveItem || !resolver.worldBounds)
		return makeError("draw-list resolver hooks are incomplete", "eos.render");
	entries_.clear();
	sortedIndices_.clear();
	prepassBatches_.clear();
	shadowBatches_.clear();
	forwardDraws_.clear();
	const std::span<const RenderItem> items = sceneExtractor_.items();
	entries_.reserve(items.size());
	stats_.resolvedItems = 0;
	stats_.boundsQueries = 0;
	stats_.depthQueries = 0;
	stats_.culledItems = 0;
	const eos::world::Camera& camera = sceneExtractor_.camera();
	for (const RenderItem& source : items) {
		DrawListEntry entry;
		entry.item = source;
		auto resolved = resolver.resolveItem(source, entry);
		if (!resolved) {
			if (failFast)
				return makeError(resolved.error().message, resolved.error().code);
			++stats_.culledItems;
			continue;
		}
		if (!*resolved) {
			++stats_.culledItems;
			continue;
		}
		entry.bounds = resolver.worldBounds(source);
		++stats_.boundsQueries;
		entry.depth = sortDepth(entry.bounds, eos::math::Mat4f::identity(), camera.position);
		++stats_.depthQueries;
		if (resolver.stencilReference)
			entry.stencilReference = resolver.stencilReference(source);
		if (resolver.isStatic)
			entry.staticItem = resolver.isStatic(source);
		if (resolver.cull && !resolver.cull(entry)) {
			++stats_.culledItems;
			continue;
		}
		entries_.push_back(std::move(entry));
		++stats_.resolvedItems;
	}
	updateStaticSlots();
	// Dynamic entries receive their per-frame indices during sort().
	instanceCount_ = staticCount_;
	return {};
}

void DrawListBuilder::sort() {
	opaque_.clear();
	transparent_.clear();
	sortedIndices_.clear();
	const uint64_t fallbackPipeline = 0;
	for (size_t index = 0; index < entries_.size(); ++index) {
		const DrawListEntry& entry = entries_[index];
		const DrawPassState& forward = entry.pass(eos::material::PassKind::Forward);
		const uint64_t pipeline =
			forward.pipeline ? forward.pipeline.pipelineId : static_cast<uint64_t>(fallbackPipeline);
		const SortKey key{
			forward.queue,
			forward.priority,
			pipeline,
			entry.item.material.index,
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
	instanceCount_ = dynamicIndex;
}

namespace {

[[nodiscard]] bool sameSimpleBatchKey(const DrawListEntry& a, const DrawListEntry& b) noexcept {
	return a.item.mesh.index == b.item.mesh.index && a.item.material.index == b.item.material.index &&
		   a.stencilReference == b.stencilReference;
}

} // namespace

void DrawListBuilder::batch() {
	prepassBatches_.clear();
	shadowBatches_.clear();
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
			std::vector<size_t> indices;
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
				indices.push_back(candidate.instanceIndex);
				++next;
			}
			std::vector<Batch> runs;
			std::vector<size_t> sorted = indices;
			std::sort(sorted.begin(), sorted.end());
			size_t begin = 0;
			while (begin < sorted.size()) {
				size_t end = begin + 1;
				while (end < sorted.size() && sorted[end] == sorted[end - 1] + 1)
					++end;
				Batch batch;
				batch.mesh = first.item.mesh.index;
				batch.material = first.item.material.index;
				batch.firstInstance = static_cast<uint32_t>(sorted[begin]);
				batch.instanceCount = static_cast<uint32_t>(end - begin);
				batch.featureMask = state.featureMask;
				batch.stencilReference = first.stencilReference;
				batch.pipeline = state.pipeline;
				out.push_back(batch);
				begin = end;
			}
			cursor = next;
		}
	};

	buildSimple(prepassBatches_, eos::material::PassKind::Prepass);
	buildSimple(shadowBatches_, eos::material::PassKind::Shadow);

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

			std::vector<size_t> indices;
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
				indices.push_back(candidate.instanceIndex);
				++next;
			}
			std::sort(indices.begin(), indices.end());
			size_t begin = 0;
			while (begin < indices.size()) {
				size_t end = begin + 1;
				while (end < indices.size() && indices[end] == indices[end - 1] + 1)
					++end;
				ForwardDraw draw;
				draw.batch.mesh = first.item.mesh.index;
				draw.batch.material = first.item.material.index;
				draw.batch.firstInstance = static_cast<uint32_t>(indices[begin]);
				draw.batch.instanceCount = static_cast<uint32_t>(end - begin);
				draw.batch.featureMask = state.featureMask;
				draw.batch.stencilReference = first.stencilReference;
				draw.batch.pipeline = state.pipeline;
				draw.kind = kind;
				uint32_t passOrder = kind == eos::material::PassKind::Outline ? 1u : 0u;
				if (!first.depthWrite)
					passOrder = kind == eos::material::PassKind::Forward ? 1u : 0u;
				draw.key = {state.queue, state.priority, first.depth, sortedPosition, passOrder, false};
				forwardDraws_.push_back(draw);
				begin = end;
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
	stats_.batches = static_cast<uint32_t>(prepassBatches_.size() + shadowBatches_.size() + forwardDraws_.size());
	stats_.forwardDraws = static_cast<uint32_t>(forwardDraws_.size());
}

Result<void> DrawListBuilder::build(eos::world::Scene& scene, const DrawListResolver& resolver, bool failFast) {
	auto extracted = extract(scene);
	if (!extracted)
		return makeError(extracted.error().message, extracted.error().code);
	if (auto result = resolve(resolver, failFast); !result)
		return result;
	sort();
	batch();
	return {};
}

void DrawListBuilder::clear() noexcept {
	sceneExtractor_ = SceneExtractor{};
	entries_.clear();
	sortedIndices_.clear();
	opaque_.clear();
	transparent_.clear();
	staticKeys_.clear();
	activeStaticKeys_.clear();
	staticIndexByObjectId_.clear();
	prepassBatches_.clear();
	shadowBatches_.clear();
	forwardDraws_.clear();
	staticCount_ = 0;
	instanceCount_ = 0;
	stats_ = {};
}

} // namespace eos::render
