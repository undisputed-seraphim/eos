#pragma once

#include <algorithm>

#include "eos/core/math.h"

namespace eos::render {

// A directional light in physical units. direction points from the surface
// towards the light, matching the shading convention in view.slang.
struct DirectionalLight {
	eos::math::Vec3f direction{0.0f, 1.0f, 0.0f};
	eos::math::Vec3f color{1.0f, 1.0f, 1.0f};
	float illuminance = 100000.0f;
};

// Minimal light manager for M2: one active key light plus the scene ambient
// fraction. Clustered lights, additional light types and shadow casters join
// in later phases.
class LightManager {
public:
	[[nodiscard]] DirectionalLight& keyLight() noexcept { return keyLight_; }
	[[nodiscard]] const DirectionalLight& keyLight() const noexcept { return keyLight_; }
	void setKeyLight(const DirectionalLight& light) noexcept { keyLight_ = light; }

	// Fraction of the key light's illuminance that contributes as ambient.
	// Negative values clamp to zero.
	void setAmbientFraction(float fraction) noexcept { ambientFraction_ = std::max(0.0f, fraction); }
	[[nodiscard]] float ambientFraction() const noexcept { return ambientFraction_; }

	void clear() noexcept {
		keyLight_ = {};
		ambientFraction_ = 0.05f;
	}

private:
	DirectionalLight keyLight_{};
	float ambientFraction_ = 0.05f;
};

} // namespace eos::render
