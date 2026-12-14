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
			eos::math::normalize(decomposeRotation(world) * eos::math::conjugate(restHeadWorldRotation));
		const eos::math::Vec3f forward = eos::math::rotate(relative, {0.0f, 0.0f, 1.0f});
		const float length = eos::math::length(forward);
		return length > 1.0e-8f ? forward / length : eos::math::Vec3f{0.0f, 0.0f, 1.0f};
	}

	[[nodiscard]] eos::math::Vec3f headRight(const Scene& scene) const noexcept {
		if (!headEntity)
			return {-1.0f, 0.0f, 0.0f};
		const eos::math::Mat4f world = scene.transforms().world(headEntity);
		const eos::math::Quat relative =
			eos::math::normalize(decomposeRotation(world) * eos::math::conjugate(restHeadWorldRotation));
		const eos::math::Vec3f right = eos::math::rotate(relative, {-1.0f, 0.0f, 0.0f});
		const float length = eos::math::length(right);
		return length > 1.0e-8f ? right / length : eos::math::Vec3f{-1.0f, 0.0f, 0.0f};
	}

	static eos::math::Quat decomposeRotation(const eos::math::Mat4f& matrix) noexcept {
		eos::math::Vec3f x{matrix(0, 0), matrix(0, 1), matrix(0, 2)};
		eos::math::Vec3f y{matrix(1, 0), matrix(1, 1), matrix(1, 2)};
		eos::math::Vec3f z{matrix(2, 0), matrix(2, 1), matrix(2, 2)};
		const float sx = eos::math::length(x);
		const float sy = eos::math::length(y);
		const float sz = eos::math::length(z);
		if (sx > 1.0e-8f)
			x = x / sx;
		if (sy > 1.0e-8f)
			y = y / sy;
		if (sz > 1.0e-8f)
			z = z / sz;
		if (eos::math::dot(eos::math::cross(x, y), z) < 0.0f)
			x = x * -1.0f;
		const float trace = x.x + y.y + z.z;
		eos::math::Quat rotation;
		if (trace > 0.0f) {
			const float s = std::sqrt(trace + 1.0f) * 2.0f;
			rotation = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
		} else if (x.x > y.y && x.x > z.z) {
			const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
			rotation = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
		} else if (y.y > z.z) {
			const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
			rotation = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
		} else {
			const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
			rotation = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
		}
		return eos::math::normalize(rotation);
	}
};

} // namespace eos::world
