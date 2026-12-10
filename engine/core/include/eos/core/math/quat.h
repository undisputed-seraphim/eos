#pragma once

#include <cmath>

#include "eos/core/math/constants.h"
#include "eos/core/math/vec.h"

namespace eos::math {

// Right-handed quaternion. q and -q represent the same rotation; The runtime does not
// enforce a hemisphere for interpolation.
struct Quat {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 1.0f;

	[[nodiscard]] static constexpr Quat identity() noexcept { return {}; }
};

[[nodiscard]] inline Quat normalize(const Quat& q) noexcept {
	const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	if (len <= epsilon)
		return Quat::identity();
	const float inv = 1.0f / len;
	return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

[[nodiscard]] constexpr Quat conjugate(const Quat& q) noexcept { return {-q.x, -q.y, -q.z, q.w}; }

[[nodiscard]] constexpr Quat operator*(const Quat& a, const Quat& b) noexcept {
	return {
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
	};
}

[[nodiscard]] inline Quat fromAxisAngle(const Vec3f& axis, float angleRadians) noexcept {
	const Vec3f normalized = normalize(axis);
	const float half = angleRadians * 0.5f;
	const float s = std::sin(half);
	return {normalized.x * s, normalized.y * s, normalized.z * s, std::cos(half)};
}

// Yaw around +Y, pitch around +X, roll around +Z. This matches the orbit
// camera and glTF/model conventions used in the samples.
[[nodiscard]] inline Quat fromEuler(float yaw, float pitch, float roll) noexcept {
	const Quat qy = fromAxisAngle({0.0f, 1.0f, 0.0f}, yaw);
	const Quat qx = fromAxisAngle({1.0f, 0.0f, 0.0f}, pitch);
	const Quat qz = fromAxisAngle({0.0f, 0.0f, 1.0f}, roll);
	return qy * qx * qz;
}

[[nodiscard]] inline Vec3f rotate(const Quat& q, const Vec3f& v) noexcept {
	// v' = v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v)
	const Vec3f qv{q.x, q.y, q.z};
	const Vec3f t = cross(qv, v) + v * q.w;
	return v + cross(qv, t) * 2.0f;
}

[[nodiscard]] inline Quat slerp(const Quat& a, Quat b, float t) noexcept {
	float cosTheta = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	if (cosTheta < 0.0f) {
		b = {-b.x, -b.y, -b.z, -b.w};
		cosTheta = -cosTheta;
	}
	if (cosTheta > 0.9995f) {
		return normalize(
			Quat{
				a.x + (b.x - a.x) * t,
				a.y + (b.y - a.y) * t,
				a.z + (b.z - a.z) * t,
				a.w + (b.w - a.w) * t,
			});
	}
	const float theta = std::acos(clamp(cosTheta, -1.0f, 1.0f));
	const float sinTheta = std::sin(theta);
	const float wa = std::sin((1.0f - t) * theta) / sinTheta;
	const float wb = std::sin(t * theta) / sinTheta;
	return {
		a.x * wa + b.x * wb,
		a.y * wa + b.y * wb,
		a.z * wa + b.z * wb,
		a.w * wa + b.w * wb,
	};
}

} // namespace eos::math
