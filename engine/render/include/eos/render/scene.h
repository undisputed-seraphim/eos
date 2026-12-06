#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include "eos/core/math.h"

namespace eos::render {

// Physical camera with a reverse-Z projection and photographic exposure.
struct Camera {
	eos::math::Vec3f position{0.0f, 0.0f, 5.0f};
	eos::math::Vec3f target{0.0f, 0.0f, 0.0f};
	eos::math::Vec3f up{0.0f, 1.0f, 0.0f};
	float fovYRadians = eos::math::radians(60.0f);
	float nearPlane = 0.1f;
	float ev100 = 15.0f;

	[[nodiscard]] float exposure() const noexcept { return 1.0f / (1.2f * std::exp2(ev100)); }
	[[nodiscard]] eos::math::Mat4f view() const noexcept { return eos::math::lookAt(position, target, up); }
	[[nodiscard]] eos::math::Mat4f projection(float aspect) const noexcept {
		return eos::math::perspectiveReverseZ(fovYRadians, aspect, nearPlane);
	}
	[[nodiscard]] eos::math::Mat4f viewProjection(float aspect) const noexcept { return projection(aspect) * view(); }
};

struct DirectionalLight {
	eos::math::Vec3f direction{0.0f, 1.0f, 0.0f};
	eos::math::Vec3f color{1.0f, 1.0f, 1.0f};
	float illuminance = 100000.0f;
};

struct Renderable {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
};

struct Scene {
	Camera camera;
	DirectionalLight light;
	std::vector<Renderable> renderables;
	eos::math::AABB bounds = eos::math::AABB::empty();
};

} // namespace eos::render
