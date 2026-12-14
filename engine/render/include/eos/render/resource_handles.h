#pragma once

#include <cstdint>

namespace eos::render {

// Generational mesh handle. A default-constructed handle is invalid.
struct MeshHandle {
	uint32_t index = UINT32_MAX;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const MeshHandle&, const MeshHandle&) noexcept = default;
};

// Generational material handle. A default-constructed handle is invalid.
struct MaterialHandle {
	uint32_t index = UINT32_MAX;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const MaterialHandle&, const MaterialHandle&) noexcept = default;
};

} // namespace eos::render
