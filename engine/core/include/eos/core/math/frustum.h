#pragma once

#include "eos/core/math/aabb.h"
#include "eos/core/math/mat.h"
#include "eos/core/math/vec.h"

namespace eos::math {

struct Plane {
	Vec3f normal{0.0f, 0.0f, 0.0f};
	float distance = 0.0f;

	[[nodiscard]] static Plane fromEquation(const Vec4f& equation) noexcept {
		const Vec3f n = equation.xyz();
		const float len = length(n);
		if (len <= epsilon)
			return {};
		return {n / len, equation.w / len};
	}

	[[nodiscard]] constexpr float signedDistance(const Vec3f& point) const noexcept {
		return dot(normal, point) + distance;
	}
};

// Planes extracted for WebGPU clip space with reverse-Z (near -> 1, far -> 0).
struct Frustum {
	Plane planes[6]{};

	// Expands the four lateral planes by the given world-space-aligned NDC
	// offsets: a clip-space xy offset of up to sidePad * w is accepted. This
	// keeps screen-space outline hulls visible when their base mesh leaves the
	// viewport even though the offset is applied in NDC rather than world space.
	[[nodiscard]] static Frustum fromViewProjExpanded(const Mat4f& m, float sidePadX, float sidePadY) noexcept {
		auto row = [&](size_t index) { return Vec4f{m(0, index), m(1, index), m(2, index), m(3, index)}; };
		const Vec4f r0 = row(0);
		const Vec4f r1 = row(1);
		const Vec4f r2 = row(2);
		const Vec4f r3 = row(3);
		const Vec4f r3x = r3 * (1.0f + sidePadX);
		const Vec4f r3y = r3 * (1.0f + sidePadY);

		Frustum result;
		result.planes[0] = Plane::fromEquation(r3x + r0); // left
		result.planes[1] = Plane::fromEquation(r3x - r0); // right
		result.planes[2] = Plane::fromEquation(r3y + r1); // bottom
		result.planes[3] = Plane::fromEquation(r3y - r1); // top
		result.planes[4] = Plane::fromEquation(r3 - r2);  // near
		result.planes[5] = Plane::fromEquation(r2);		  // far
		return result;
	}

	[[nodiscard]] static Frustum fromViewProj(const Mat4f& m) noexcept { return fromViewProjExpanded(m, 0.0f, 0.0f); }

	[[nodiscard]] bool intersects(const AABB& box) const noexcept {
		if (!box.valid())
			return false;
		for (const Plane& plane : planes) {
			const Vec3f positive{
				plane.normal.x >= 0.0f ? box.max.x : box.min.x,
				plane.normal.y >= 0.0f ? box.max.y : box.min.y,
				plane.normal.z >= 0.0f ? box.max.z : box.min.z,
			};
			if (plane.signedDistance(positive) < 0.0f)
				return false;
		}
		return true;
	}
};

} // namespace eos::math
