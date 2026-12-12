#pragma once

#include <algorithm>
#include <cmath>

#include "eos/core/math.h"

namespace eos::render {

// Small CPU mirror of the MToon 1.0 equations used by the shader. The
// conformance harness can compare this against three-vrm without parsing WGSL.
[[nodiscard]] inline float mtoonLinearStep(float a, float b, float t) noexcept {
	const float denominator = b - a;
	if (std::abs(denominator) < 1.0e-5f)
		return t >= a ? 1.0f : 0.0f;
	return std::clamp((t - a) / denominator, 0.0f, 1.0f);
}

[[nodiscard]] inline float mtoonShading(float dotNL, float shadow, float shift, float toony) noexcept {
	// three-vrm's getShading():
	//   shading = dotNL + shadingShift
	//   shading = linearstep(-1 + toony, 1 - toony, shading)
	//   shading *= shadow
	const float clampedToony = std::clamp(toony, 0.0f, 1.0f);
	const float shading = mtoonLinearStep(-1.0f + clampedToony, 1.0f - clampedToony, dotNL + shift);
	return shading * std::clamp(shadow, 0.0f, 1.0f);
}

[[nodiscard]] inline eos::math::Vec3f
mtoonDiffuse(const eos::math::Vec3f& shadeColor, const eos::math::Vec3f& baseColor, float shading) noexcept {
	return shadeColor + (baseColor - shadeColor) * shading;
}

[[nodiscard]] inline float mtoonParametricRim(float ndv, float lift, float power) noexcept {
	return std::pow(std::clamp(1.0f - ndv + lift, 0.0f, 1.0f), std::max(power, 1.0e-3f));
}

[[nodiscard]] inline eos::math::Vec3f mtoonRim(
	const eos::math::Vec3f& rimColor,
	const eos::math::Vec3f& matcapColor,
	const eos::math::Vec3f& rimMultiply,
	float parametricRim,
	const eos::math::Vec3f& lightFactor,
	float rimLightingMix) noexcept {
	eos::math::Vec3f rim = rimColor * parametricRim + matcapColor;
	rim = {rim.x * rimMultiply.x, rim.y * rimMultiply.y, rim.z * rimMultiply.z};
	const eos::math::Vec3f mix = {1.0f, 1.0f, 1.0f};
	const eos::math::Vec3f lightMix = mix + (lightFactor - mix) * std::clamp(rimLightingMix, 0.0f, 1.0f);
	return {rim.x * lightMix.x, rim.y * lightMix.y, rim.z * lightMix.z};
}

} // namespace eos::render
