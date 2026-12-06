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

} // namespace eos::math
