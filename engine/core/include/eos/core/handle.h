#pragma once

#include <cstdint>

namespace eos {

// Generational handle. A default-constructed handle is invalid because the
// generation starts at 1 for every live slot.
template <class Tag>
struct Handle {
	uint32_t index = 0;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return generation != 0; }
	[[nodiscard]] friend constexpr bool operator==(const Handle&, const Handle&) noexcept = default;
};

struct EntityTag {};
using Entity = Handle<EntityTag>;

} // namespace eos
