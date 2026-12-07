#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "eos/core/handle.h"

namespace eos::render {

// Components are keyed by the core generational handle.
using eos::Entity;

// Allocates generational Entity handles. Components live in the other managers
// and are keyed by the same handle; destroy the entity's components before
// destroying the entity itself (Scene::destroy does this in order).
class EntityManager {
public:
	[[nodiscard]] Entity create();
	void destroy(Entity entity) noexcept;
	[[nodiscard]] bool valid(Entity entity) const noexcept;
	[[nodiscard]] std::size_t size() const noexcept { return alive_; }
	[[nodiscard]] bool empty() const noexcept { return alive_ == 0; }
	void clear() noexcept;

private:
	struct Slot {
		uint32_t generation = 0;
		bool alive = false;
	};

	std::vector<Slot> slots_;
	std::vector<uint32_t> free_;
	std::size_t alive_ = 0;
};

} // namespace eos::render
