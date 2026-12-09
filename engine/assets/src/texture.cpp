#include "eos/assets/texture.h"

#include <algorithm>
#include <utility>

#include "srgb_tables.h"

namespace eos::assets {
namespace {

[[nodiscard]] std::vector<uint8_t> downsample(const TextureLevel& source, bool srgb) {
	const uint32_t width = std::max(1u, source.width / 2);
	const uint32_t height = std::max(1u, source.height / 2);
	std::vector<uint8_t> result(static_cast<size_t>(width) * height * 4);

	for (uint32_t y = 0; y < height; ++y) {
		const uint32_t y0 = std::min(y * 2, source.height - 1);
		const uint32_t y1 = std::min(y * 2 + 1, source.height - 1);
		for (uint32_t x = 0; x < width; ++x) {
			const uint32_t x0 = std::min(x * 2, source.width - 1);
			const uint32_t x1 = std::min(x * 2 + 1, source.width - 1);
			for (uint32_t channel = 0; channel < 4; ++channel) {
				const uint8_t a = source.rgba8[(static_cast<size_t>(y0) * source.width + x0) * 4 + channel];
				const uint8_t b = source.rgba8[(static_cast<size_t>(y0) * source.width + x1) * 4 + channel];
				const uint8_t c = source.rgba8[(static_cast<size_t>(y1) * source.width + x0) * 4 + channel];
				const uint8_t d = source.rgba8[(static_cast<size_t>(y1) * source.width + x1) * 4 + channel];
				uint8_t value;
				if (srgb && channel < 3) {
					const uint32_t sum = static_cast<uint32_t>(detail::kSrgbToLinear[a]) + detail::kSrgbToLinear[b] +
										 detail::kSrgbToLinear[c] + detail::kSrgbToLinear[d];
					value = detail::kLinearToSrgb[((sum + 2) / 4) >> 4];
				} else {
					value = static_cast<uint8_t>((static_cast<uint32_t>(a) + b + c + d + 2) / 4);
				}
				result[(static_cast<size_t>(y) * width + x) * 4 + channel] = value;
			}
		}
	}
	return result;
}

} // namespace

std::vector<TextureLevel> buildMipChain(TextureLevel level0, bool srgb) {
	std::vector<TextureLevel> levels;
	levels.push_back(std::move(level0));
	while (levels.back().width > 1 || levels.back().height > 1) {
		const TextureLevel& source = levels.back();
		TextureLevel next;
		next.width = std::max(1u, source.width / 2);
		next.height = std::max(1u, source.height / 2);
		next.rgba8 = downsample(source, srgb);
		levels.push_back(std::move(next));
	}
	return levels;
}

} // namespace eos::assets
