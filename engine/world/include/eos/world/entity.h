#pragma once

#include <cstddef>

#include "eos/core/handle.h"
#include "eos/core/slot_map.h"

namespace eos::world {

// Components are keyed by the core generational handle.
using eos::Entity;

// Allocates generational Entity handles through the shared core::SlotMap.
class EntityManager {
public:
	[[nodiscard]] Entity create() { return slots_.emplace(0); }
	void destroy(Entity entity) noexcept { (void)slots_.destroy(entity); }
	[[nodiscard]] bool valid(Entity entity) const noexcept { return slots_.valid(entity); }
	[[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }
	[[nodiscard]] bool empty() const noexcept { return slots_.empty(); }
	void clear() noexcept { slots_.clear(); }

private:
	eos::SlotMap<uint8_t, eos::EntityTag> slots_;
};

} // namespace eos::world
