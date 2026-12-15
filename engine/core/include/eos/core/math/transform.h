#pragma once

#include "eos/core/math/mat.h"
#include "eos/core/math/quat.h"
#include "eos/core/math/vec.h"

namespace eos::math {

struct Transform {
	Vec3f translation{0.0f, 0.0f, 0.0f};
	Quat rotation{};
	Vec3f scale{1.0f, 1.0f, 1.0f};

	[[nodiscard]] Mat4f matrix() const noexcept { return compose(translation, rotation, scale); }
};

[[nodiscard]] inline Transform combine(const Transform& parent, const Transform& local) noexcept {
	Transform result;
	result.translation = transformPointAffine(parent.matrix(), local.translation);
	result.rotation = normalize(parent.rotation * local.rotation);
	result.scale = parent.scale * local.scale;
	return result;
}

// Splits an affine matrix back into translation, rotation and scale. A
// reflected basis folds the handedness into a negative X scale, matching the
// glTF/VRM node decomposition used by animation, springs and poses.
[[nodiscard]] inline Transform decomposeTrs(const Mat4f& matrix) noexcept {
	Transform result;
	result.translation = {matrix(3, 0), matrix(3, 1), matrix(3, 2)};
	Vec3f x{matrix(0, 0), matrix(0, 1), matrix(0, 2)};
	Vec3f y{matrix(1, 0), matrix(1, 1), matrix(1, 2)};
	Vec3f z{matrix(2, 0), matrix(2, 1), matrix(2, 2)};
	const float sx = length(x);
	const float sy = length(y);
	const float sz = length(z);
	result.scale = {sx, sy, sz};
	if (sx > 1.0e-8f)
		x = x / sx;
	if (sy > 1.0e-8f)
		y = y / sy;
	if (sz > 1.0e-8f)
		z = z / sz;
	if (dot(cross(x, y), z) < 0.0f) {
		result.scale.x = -result.scale.x;
		x = x * -1.0f;
	}
	const float trace = x.x + y.y + z.z;
	if (trace > 0.0f) {
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		result.rotation = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
	} else if (x.x > y.y && x.x > z.z) {
		const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
		result.rotation = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
	} else if (y.y > z.z) {
		const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
		result.rotation = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
	} else {
		const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
		result.rotation = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
	}
	result.rotation = normalize(result.rotation);
	return result;
}

} // namespace eos::math
