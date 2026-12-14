#include "eos/render/renderable.h"

namespace eos::render {

void RenderableManager::add(Entity entity, const RenderableDesc& desc) {
	if (!entity)
		return;
	if (entity.index >= slots_.size())
		slots_.resize(entity.index + 1);

	Slot& slot = slots_[entity.index];
	if (!slot.alive || slot.generation != entity.generation) {
		slot = Slot{};
		slot.generation = entity.generation;
		slot.alive = true;
		++alive_;
	}
	slot.renderable = {
		desc.mesh,
		desc.material,
		desc.queue,
		desc.priority,
		desc.edgeGroup,
		desc.skin,
		desc.character,
		{desc.morphWeights.begin(), desc.morphWeights.end()},
		desc.stencilReference,
		desc.visible,
	};
}

void RenderableManager::remove(Entity entity) noexcept {
	Slot* slot = find(entity);
	if (slot == nullptr)
		return;
	slot->alive = false;
	slot->generation = 0;
	--alive_;
}

Renderable* RenderableManager::get(Entity entity) noexcept {
	Slot* slot = find(entity);
	return slot != nullptr ? &slot->renderable : nullptr;
}

const Renderable* RenderableManager::get(Entity entity) const noexcept {
	const Slot* slot = find(entity);
	return slot != nullptr ? &slot->renderable : nullptr;
}

void RenderableManager::clear() noexcept {
	slots_.clear();
	alive_ = 0;
}

RenderableManager::Slot* RenderableManager::find(Entity entity) noexcept {
	if (!entity || entity.index >= slots_.size())
		return nullptr;
	Slot& slot = slots_[entity.index];
	if (!slot.alive || slot.generation != entity.generation)
		return nullptr;
	return &slot;
}

const RenderableManager::Slot* RenderableManager::find(Entity entity) const noexcept {
	if (!entity || entity.index >= slots_.size())
		return nullptr;
	const Slot& slot = slots_[entity.index];
	if (!slot.alive || slot.generation != entity.generation)
		return nullptr;
	return &slot;
}

} // namespace eos::render
