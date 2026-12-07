#include "eos/render/entity.h"

namespace eos::render {

Entity EntityManager::create() {
	uint32_t index;
	if (!free_.empty()) {
		index = free_.back();
		free_.pop_back();
	} else {
		index = static_cast<uint32_t>(slots_.size());
		slots_.emplace_back();
	}

	Slot& slot = slots_[index];
	if (slot.generation == 0)
		slot.generation = 1;
	slot.alive = true;
	++alive_;
	return {index, slot.generation};
}

void EntityManager::destroy(Entity entity) noexcept {
	if (!valid(entity))
		return;
	Slot& slot = slots_[entity.index];
	slot.alive = false;
	++slot.generation;
	if (slot.generation == 0)
		slot.generation = 1;
	free_.push_back(entity.index);
	--alive_;
}

bool EntityManager::valid(Entity entity) const noexcept {
	if (!entity || entity.index >= slots_.size())
		return false;
	const Slot& slot = slots_[entity.index];
	return slot.alive && slot.generation == entity.generation;
}

void EntityManager::clear() noexcept {
	slots_.clear();
	free_.clear();
	alive_ = 0;
}

} // namespace eos::render
