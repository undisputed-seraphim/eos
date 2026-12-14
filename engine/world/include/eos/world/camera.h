#pragma once

#include <cmath>

#include "eos/core/math.h"

namespace eos::world {

// Physical camera with a reverse-Z projection and photographic exposure.
struct Camera {
	eos::math::Vec3f position{0.0f, 0.0f, 5.0f};
	eos::math::Vec3f target{0.0f, 0.0f, 0.0f};
	eos::math::Vec3f up{0.0f, 1.0f, 0.0f};
	float fovYRadians = eos::math::radians(60.0f);
	float nearPlane = 0.1f;
	// Distance covered by the shadow cascade range. The camera projection is
	// infinite far; this only bounds CSM fitting.
	float shadowDistance = 100.0f;
	float ev100 = 15.0f;

	// Filament-style photographic exposure: EV100 = log2(N^2 / t * 100 / S).
	// Assigning ev100 directly remains the override path.
	void setExposure(float fNumber, float shutterTime, float iso) noexcept {
		const float aperture = fNumber > 0.0f ? fNumber : 1.0f;
		const float shutter = shutterTime > 0.0f ? shutterTime : 1.0f;
		const float sensitivity = iso > 0.0f ? iso : 100.0f;
		ev100 = std::log2((aperture * aperture) / shutter * (100.0f / sensitivity));
	}

	[[nodiscard]] float exposure() const noexcept { return 1.0f / (1.2f * std::exp2(ev100)); }
	[[nodiscard]] eos::math::Mat4f view() const noexcept { return eos::math::lookAt(position, target, up); }
	[[nodiscard]] eos::math::Mat4f projection(float aspect) const noexcept {
		return eos::math::perspectiveReverseZ(fovYRadians, aspect, nearPlane);
	}
	[[nodiscard]] eos::math::Mat4f viewProjection(float aspect) const noexcept { return projection(aspect) * view(); }
};

} // namespace eos::world
