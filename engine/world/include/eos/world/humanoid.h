#pragma once

#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "eos/core/math.h"
#include "eos/world/entity.h"
#include "eos/world/scene.h"

namespace eos::world {

// Humanoid bone mapping and rest-relative head axes. The rest world rotation
// is captured once at bind time so non-identity rest bone rotations in VRM
// rigs do not leak into headForward/headRight.
class Humanoid {
public:
	struct Bone {
		std::string name;
		Entity entity{};
	};

	std::vector<Bone> bones;
	Entity headEntity{};
	eos::math::Quat restHeadWorldRotation = eos::math::Quat::identity();

	[[nodiscard]] Entity find(std::string_view name) const noexcept {
		for (const Bone& bone : bones)
			if (bone.name == name)
				return bone.entity;
		return {};
	}

	[[nodiscard]] eos::math::Vec3f headForward(const Scene& scene) const noexcept {
		if (!headEntity)
			return {0.0f, 0.0f, 1.0f};
		const eos::math::Mat4f world = scene.transforms().world(headEntity);
		const eos::math::Quat relative =
			eos::math::normalize(eos::math::decomposeTrs(world).rotation * eos::math::conjugate(restHeadWorldRotation));
		const eos::math::Vec3f forward = eos::math::rotate(relative, {0.0f, 0.0f, 1.0f});
		const float length = eos::math::length(forward);
		return length > 1.0e-8f ? forward / length : eos::math::Vec3f{0.0f, 0.0f, 1.0f};
	}

	[[nodiscard]] eos::math::Vec3f headRight(const Scene& scene) const noexcept {
		if (!headEntity)
			return {-1.0f, 0.0f, 0.0f};
		const eos::math::Mat4f world = scene.transforms().world(headEntity);
		const eos::math::Quat relative =
			eos::math::normalize(eos::math::decomposeTrs(world).rotation * eos::math::conjugate(restHeadWorldRotation));
		const eos::math::Vec3f right = eos::math::rotate(relative, {-1.0f, 0.0f, 0.0f});
		const float length = eos::math::length(right);
		return length > 1.0e-8f ? right / length : eos::math::Vec3f{-1.0f, 0.0f, 0.0f};
	}
};

} // namespace eos::world
