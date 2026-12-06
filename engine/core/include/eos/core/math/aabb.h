#pragma once

#include "eos/core/math/mat.h"
#include "eos/core/math/vec.h"

namespace eos::math {

struct AABB {
	Vec3f min{0.0f, 0.0f, 0.0f};
	Vec3f max{0.0f, 0.0f, 0.0f};

	[[nodiscard]] static constexpr AABB empty() noexcept {
		constexpr float inf = 3.402823466e+38f;
		return {{inf, inf, inf}, {-inf, -inf, -inf}};
	}

	[[nodiscard]] constexpr bool valid() const noexcept { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }

	[[nodiscard]] constexpr Vec3f center() const noexcept { return (min + max) * 0.5f; }
	[[nodiscard]] constexpr Vec3f extents() const noexcept { return (max - min) * 0.5f; }

	[[nodiscard]] constexpr AABB merged(const AABB& other) const noexcept {
		return {eos::math::min(min, other.min), eos::math::max(max, other.max)};
	}

	[[nodiscard]] constexpr bool contains(const Vec3f& point) const noexcept {
		return point.x >= min.x && point.x <= max.x && point.y >= min.y && point.y <= max.y && point.z >= min.z &&
			   point.z <= max.z;
	}
};

[[nodiscard]] inline AABB transformed(const AABB& box, const Mat4f& matrix) noexcept {
	if (!box.valid())
		return box;
	AABB result = AABB::empty();
	for (int corner = 0; corner < 8; ++corner) {
		const Vec3f point{
			(corner & 1) ? box.max.x : box.min.x,
			(corner & 2) ? box.max.y : box.min.y,
			(corner & 4) ? box.max.z : box.min.z,
		};
		const Vec3f world = transformPointAffine(matrix, point);
		result = result.merged({world, world});
	}
	return result;
}

} // namespace eos::math
