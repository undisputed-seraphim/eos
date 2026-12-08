#include "eos/assets/texture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace eos::assets {
namespace {

struct SrgbTables {
	std::array<uint16_t, 256> toLinear;
	std::array<uint8_t, 4096> toSrgb;
};

[[nodiscard]] const SrgbTables& srgbTables() {
	static const SrgbTables tables = [] {
		SrgbTables result{};
		for (size_t index = 0; index < result.toLinear.size(); ++index) {
			const float encoded = static_cast<float>(index) / 255.0f;
			const float linear = encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
			result.toLinear[index] = static_cast<uint16_t>(std::lround(linear * 65535.0f));
		}
		for (size_t index = 0; index < result.toSrgb.size(); ++index) {
			const float linear = static_cast<float>(index) / 4095.0f;
			const float encoded =
				linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
			result.toSrgb[index] = static_cast<uint8_t>(std::lround(std::clamp(encoded, 0.0f, 1.0f) * 255.0f));
		}
		return result;
	}();
	return tables;
}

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
					const SrgbTables& tables = srgbTables();
					const uint32_t sum = static_cast<uint32_t>(tables.toLinear[a]) + tables.toLinear[b] +
										 tables.toLinear[c] + tables.toLinear[d];
					value = tables.toSrgb[((sum + 2) / 4) >> 4];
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
