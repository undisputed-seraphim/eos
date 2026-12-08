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

// Builds a full mip chain from level 0 with an integer 2x2 box filter. Color
// channels of an sRGB texture are filtered in linear space through integer
// lookup tables; alpha and linear textures stay in the stored encoding.
[[nodiscard]] std::vector<TextureLevel> buildMipChain(TextureLevel level0, bool srgb);

} // namespace eos::assets
