#pragma once

#include <cstdint>
#include <vector>

namespace eos::assets {

struct TextureLevel {
	uint32_t width = 0;
	uint32_t height = 0;
	std::vector<uint8_t> rgba8;
};

struct Texture {
	bool srgb = false;
	std::vector<TextureLevel> levels;

	[[nodiscard]] uint32_t width() const noexcept { return levels.empty() ? 0 : levels.front().width; }
	[[nodiscard]] uint32_t height() const noexcept { return levels.empty() ? 0 : levels.front().height; }
	[[nodiscard]] uint32_t mipLevelCount() const noexcept { return static_cast<uint32_t>(levels.size()); }
};

// Builds a full mip chain from level 0 with an integer 2x2 box filter on the
// stored encoding. This keeps native and wasm byte-identical; sRGB-aware
// filtering can replace it without changing the API.
[[nodiscard]] std::vector<TextureLevel> buildMipChain(TextureLevel level0);

} // namespace eos::assets
