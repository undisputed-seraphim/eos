#include "eos/render/sparse_morph.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace eos::render {
namespace {

[[nodiscard]] bool nonZero(const eos::math::Vec3f& value) noexcept {
	return value.x != 0.0f || value.y != 0.0f || value.z != 0.0f;
}

[[nodiscard]] uint32_t packHalf3(float x, float y, float z) noexcept {
	(void)z;
	return static_cast<uint32_t>(floatToHalf(x)) | (static_cast<uint32_t>(floatToHalf(y)) << 16);
}

[[nodiscard]] uint32_t packHalfZ(float z) noexcept { return static_cast<uint32_t>(floatToHalf(z)); }

} // namespace

uint16_t floatToHalf(float value) noexcept {
	uint32_t bits = 0;
	static_assert(sizeof(bits) == sizeof(value));
	std::memcpy(&bits, &value, sizeof(bits));
	const uint16_t sign = static_cast<uint16_t>((bits >> 16) & 0x8000u);
	const uint32_t exponent = (bits >> 23) & 0xFFu;
	const uint32_t mantissa = bits & 0x7FFFFFu;
	if (exponent == 0xFFu) {
		// Inf or NaN. Preserve quiet NaN payloads.
		if (mantissa == 0)
			return static_cast<uint16_t>(sign | 0x7C00u);
		return static_cast<uint16_t>(sign | 0x7E00u | std::min<uint32_t>(mantissa >> 13, 0x01FFu));
	}
	int32_t halfExponent = static_cast<int32_t>(exponent) - 127 + 15;
	if (halfExponent >= 31)
		return static_cast<uint16_t>(sign | 0x7C00u);
	if (halfExponent <= 0) {
		if (halfExponent < -10)
			return sign;
		const uint32_t normalized = mantissa | 0x00800000u;
		const uint32_t shift = static_cast<uint32_t>(14 - halfExponent);
		uint32_t halfMantissa = normalized >> shift;
		const uint32_t remainder = normalized & ((1u << shift) - 1u);
		const uint32_t halfway = 1u << (shift - 1u);
		if (remainder > halfway || (remainder == halfway && (halfMantissa & 1u) != 0))
			++halfMantissa;
		return static_cast<uint16_t>(sign | halfMantissa);
	}
	uint32_t halfMantissa = mantissa >> 13;
	const uint32_t remainder = mantissa & 0x1FFFu;
	if (remainder > 0x1000u || (remainder == 0x1000u && (halfMantissa & 1u) != 0)) {
		++halfMantissa;
		if (halfMantissa == 0x400u) {
			halfMantissa = 0;
			++halfExponent;
			if (halfExponent >= 31)
				return static_cast<uint16_t>(sign | 0x7C00u);
		}
	}
	return static_cast<uint16_t>(
		sign | (static_cast<uint16_t>(halfExponent) << 10) | static_cast<uint16_t>(halfMantissa));
}

float halfToFloat(uint16_t value) noexcept {
	const uint32_t sign = (static_cast<uint32_t>(value & 0x8000u)) << 16;
	const uint32_t exponent = (value >> 10) & 0x1Fu;
	const uint32_t mantissa = value & 0x3FFu;
	uint32_t bits = 0;
	if (exponent == 0) {
		if (mantissa == 0) {
			bits = sign;
		} else {
			uint32_t normalized = mantissa;
			int32_t shift = 0;
			while ((normalized & 0x400u) == 0) {
				normalized <<= 1;
				++shift;
			}
			normalized &= 0x3FFu;
			const int32_t floatExponent = 127 - 15 - shift + 1;
			bits = sign | static_cast<uint32_t>(floatExponent) << 23 | normalized << 13;
		}
	} else if (exponent == 0x1Fu) {
		bits = sign | 0x7F800000u | mantissa << 13;
	} else {
		const int32_t floatExponent = static_cast<int32_t>(exponent) - 15 + 127;
		bits = sign | static_cast<uint32_t>(floatExponent) << 23 | mantissa << 13;
	}
	float result = 0.0f;
	std::memcpy(&result, &bits, sizeof(result));
	return result;
}

Result<std::vector<PackedMorphDelta>> buildSparseMorphTarget(
	std::span<const eos::math::Vec3f> positions,
	std::span<const eos::math::Vec3f> normals,
	std::span<const eos::math::Vec3f> tangents) {
	if (positions.empty())
		return makeError("morph target has no vertices", "eos.render");
	if (!normals.empty() && normals.size() != positions.size())
		return makeError("morph target normal count does not match positions", "eos.render");
	if (!tangents.empty() && tangents.size() != positions.size())
		return makeError("morph target tangent count does not match positions", "eos.render");

	std::vector<PackedMorphDelta> result;
	result.reserve(positions.size() / 4);
	for (size_t vertex = 0; vertex < positions.size(); ++vertex) {
		const eos::math::Vec3f& position = positions[vertex];
		const eos::math::Vec3f normal = normals.empty() ? eos::math::Vec3f{0.0f, 0.0f, 0.0f} : normals[vertex];
		const eos::math::Vec3f tangent = tangents.empty() ? eos::math::Vec3f{0.0f, 0.0f, 0.0f} : tangents[vertex];
		if (!nonZero(position) && !nonZero(normal) && !nonZero(tangent))
			continue;
		PackedMorphDelta delta;
		delta.vertex = static_cast<uint32_t>(vertex);
		delta.positionXY = packHalf3(position.x, position.y, position.z);
		delta.positionZ = packHalfZ(position.z);
		delta.normalXY = packHalf3(normal.x, normal.y, normal.z);
		delta.normalZ = packHalfZ(normal.z);
		delta.tangentXY = packHalf3(tangent.x, tangent.y, tangent.z);
		delta.tangentZ = packHalfZ(tangent.z);
		result.push_back(delta);
	}
	return result;
}

std::vector<ActiveMorphTarget> buildActiveMorphTargets(std::span<const float> weights, uint32_t runBase) {
	std::vector<ActiveMorphTarget> result;
	result.reserve(weights.size());
	for (size_t target = 0; target < weights.size(); ++target) {
		const float weight = weights[target];
		if (weight == 0.0f || !std::isfinite(weight))
			continue;
		ActiveMorphTarget active;
		active.runIndex = runBase + static_cast<uint32_t>(target);
		active.weight = weight;
		result.push_back(active);
	}
	return result;
}

uint32_t morphDispatchWorkgroups(size_t activeTargetCount, uint32_t vertexCount, uint32_t workgroupSize) noexcept {
	if (activeTargetCount == 0 || vertexCount == 0 || workgroupSize == 0)
		return 0;
	return (vertexCount + workgroupSize - 1u) / workgroupSize;
}

} // namespace eos::render
