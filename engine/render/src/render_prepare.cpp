#include "eos/render/renderer.h"

#include <span>

#include "eos/core/math.h"

namespace eos::render {

eos::math::AABB Renderer::worldBoundsFor(const RenderItem& item) const noexcept {
	const Mesh* mesh = findMesh(item.mesh);
	if (mesh == nullptr)
		return eos::math::AABB::empty();
	const uint32_t skin = deform_.resolve(item.skin);
	const SkinResource* skinResource = deform_.get(item.skin);
	const bool skinned = skin != 0 && skinResource != nullptr && !skinResource->palette.empty() &&
						 mesh->maxJointIndex < skinResource->palette.size();
	if (!skinned)
		return eos::math::transformed(mesh->bounds, item.transform);
	return skinBoundsCache_.query(skin, item.mesh.index, mesh->bounds, skinResource->palette);
}

void Renderer::sortRenderItems(std::span<const RenderItem> items, const world::Camera& camera) {
	resolvedItems_.clear();
	resolvedItems_.reserve(items.size());
	for (const RenderItem& item : items) {
		if (!item.drawable || findMaterial(item.material) == nullptr || findMesh(item.mesh) == nullptr)
			continue;
		const eos::math::AABB bounds = worldBoundsFor(item);
		const float depth = sortDepth(bounds, eos::math::Mat4f::identity(), camera.position);
		resolvedItems_.push_back({item, bounds, depth});
	}

	auto& opaque = sortScratch_.opaque;
	auto& transparentItems = sortScratch_.transparentItems;
	opaque.clear();
	transparentItems.clear();
	opaque.reserve(resolvedItems_.size());
	transparentItems.reserve(resolvedItems_.size());
	for (size_t index = 0; index < resolvedItems_.size(); ++index) {
		const ResolvedItem& resolved = resolvedItems_[index];
		const RenderItem& item = resolved.item;
		const MaterialInstance& material = *findMaterial(item.material);
		const uint32_t baseQueue =
			item.queue != UINT32_MAX ? item.queue : applyQueueOffset(material.renderState.queue, material.queueOffset);
		const SortKey key{
			baseQueue,
			item.priority != UINT32_MAX ? item.priority : material.renderState.priority,
			item.forwardPipeline,
			item.material.index,
			item.mesh.index,
			resolved.depth,
		};
		if (transparent(material))
			transparentItems.push_back({index, key});
		else
			opaque.push_back({index, key});
	}

	std::stable_sort(opaque.begin(), opaque.end(), [](const SortScratch::Sortable& a, const SortScratch::Sortable& b) {
		return opaqueLess(a.key, b.key);
	});
	std::stable_sort(
		transparentItems.begin(),
		transparentItems.end(),
		[](const SortScratch::Sortable& a, const SortScratch::Sortable& b) { return transparentLess(a.key, b.key); });

	sortScratch_.sortedIndices.clear();
	sortScratch_.sortedIndices.reserve(opaque.size() + transparentItems.size());
	for (const SortScratch::Sortable& entry : opaque)
		sortScratch_.sortedIndices.push_back(static_cast<uint32_t>(entry.index));
	for (const SortScratch::Sortable& entry : transparentItems)
		sortScratch_.sortedIndices.push_back(static_cast<uint32_t>(entry.index));
}

} // namespace eos::render
