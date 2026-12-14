#include "eos/render/shadow.h"

#include <algorithm>
#include <cmath>

namespace eos::render {
namespace {

[[nodiscard]] eos::math::Vec3f cameraForward(const world::Camera& camera) noexcept {
	const eos::math::Vec3f forward = camera.target - camera.position;
	const float length = eos::math::length(forward);
	if (length <= 1.0e-6f)
		return {0.0f, 0.0f, -1.0f};
	return forward / length;
}

[[nodiscard]] eos::math::Vec3f chooseUp(const eos::math::Vec3f& forward) noexcept {
	const float upDot = std::abs(eos::math::dot(forward, {0.0f, 1.0f, 0.0f}));
	return upDot > 0.99f ? eos::math::Vec3f{0.0f, 0.0f, 1.0f} : eos::math::Vec3f{0.0f, 1.0f, 0.0f};
}

[[nodiscard]] std::array<eos::math::Vec3f, 8>
frustumCorners(const world::Camera& camera, float aspect, float nearPlane, float farPlane) {
	const eos::math::Vec3f forward = cameraForward(camera);
	const eos::math::Vec3f right = eos::math::normalize(eos::math::cross(forward, chooseUp(forward)));
	const eos::math::Vec3f up = eos::math::cross(right, forward);
	const float tanHalf = std::tan(camera.fovYRadians * 0.5f);

	std::array<eos::math::Vec3f, 8> corners{};
	uint32_t index = 0;
	for (const float distance : {nearPlane, farPlane}) {
		const float halfHeight = tanHalf * distance;
		const float halfWidth = halfHeight * aspect;
		const eos::math::Vec3f center = camera.position + forward * distance;
		for (const float x : {-1.0f, 1.0f}) {
			for (const float y : {-1.0f, 1.0f}) {
				corners[index++] = center + right * (halfWidth * x) + up * (halfHeight * y);
			}
		}
	}
	return corners;
}

} // namespace

std::array<float, kShadowCascadeCount> cascadeSplitDistances(float nearPlane, float farPlane, uint32_t cascadeCount) {
	cascadeCount = std::clamp(cascadeCount, 1u, kShadowCascadeCount);
	nearPlane = std::max(nearPlane, 1.0e-4f);
	farPlane = std::max(farPlane, nearPlane + 1.0e-3f);

	std::array<float, kShadowCascadeCount> splits{};
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
		if (index >= cascadeCount) {
			splits[index] = farPlane;
			continue;
		}
		const float ratio = static_cast<float>(index + 1) / static_cast<float>(cascadeCount);
		const float logarithmic = nearPlane * std::pow(farPlane / nearPlane, ratio);
		const float linear = nearPlane + (farPlane - nearPlane) * ratio;
		splits[index] = linear + (logarithmic - linear) * 0.75f;
	}
	splits[cascadeCount - 1] = farPlane;
	return splits;
}

namespace {

template <class ReachFn>
[[nodiscard]] ShadowCascades fitCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	ReachFn&& reachFor) {
	ShadowCascades result;
	result.count = std::clamp(cascadeCount, 1u, kShadowCascadeCount);
	result.mapSize = std::max(mapSize, 1u);

	const std::array<float, kShadowCascadeCount> splits =
		cascadeSplitDistances(camera.nearPlane, camera.shadowDistance, result.count);
	const float splitNear = camera.nearPlane;
	aspect = std::max(aspect, 1.0e-3f);

	eos::math::Vec3f lightForward = -light.direction;
	const float lightLength = eos::math::length(lightForward);
	lightForward = lightLength > 1.0e-6f ? lightForward / lightLength : eos::math::Vec3f{0.0f, -1.0f, 0.0f};
	const eos::math::Vec3f lightUp = chooseUp(lightForward);
	// A camera-independent orientation keeps the texel grid fixed as the view
	// camera moves.
	const eos::math::Vec3f lightSide = eos::math::normalize(eos::math::cross(lightForward, lightUp));
	const eos::math::Vec3f lightTrueUp = eos::math::cross(lightSide, lightForward);

	for (uint32_t index = 0; index < result.count; ++index) {
		const float nearPlane = index == 0 ? splitNear : splits[index - 1];
		const float farPlane = splits[index];
		const std::array<eos::math::Vec3f, 8> corners = frustumCorners(camera, aspect, nearPlane, farPlane);

		eos::math::Vec3f center{};
		for (const eos::math::Vec3f& corner : corners)
			center += corner;
		center /= static_cast<float>(corners.size());

		float radius = 0.0f;
		for (const eos::math::Vec3f& corner : corners)
			radius = std::max(radius, eos::math::length(corner - center));
		radius = std::max(radius * 1.05f, 1.0e-3f);

		const float texelWorld = 2.0f * radius / static_cast<float>(result.mapSize);
		const float centerSide = eos::math::dot(center, lightSide);
		const float centerUp = eos::math::dot(center, lightTrueUp);
		const float centerForward = eos::math::dot(center, lightForward);
		const float snappedX = std::floor(centerSide / texelWorld) * texelWorld;
		const float snappedY = std::floor(centerUp / texelWorld) * texelWorld;

		// The light eye has no side/up component: the projection window is
		// centred on the snapped light-space coordinate, so it only ever jumps
		// by whole texels. The z offset includes any caster reach toward the
		// light that lies outside the cascade sphere.
		const float casterReach = std::max(reachFor(center, radius, lightForward, lightSide, lightTrueUp), 0.0f);
		const float eyeOffset = 2.0f * radius + casterReach;
		const eos::math::Vec3f eye = lightForward * (centerForward - eyeOffset);
		const eos::math::Mat4f lightView = eos::math::lookAt(eye, eye + lightForward, lightUp);
		const float nearDistance = 1.0e-3f;
		const float farDistance = eyeOffset + radius;
		const eos::math::Mat4f projection = eos::math::orthographicReverseZ(
			snappedX - radius, snappedX + radius, snappedY - radius, snappedY + radius, nearDistance, farDistance);

		ShadowCascade& cascade = result.cascades[index];
		cascade.lightViewProjection = projection * lightView;
		cascade.splitDistance = farPlane;
		cascade.texelWorldSize = texelWorld;
		cascade.depthScale = 1.0f / (farDistance - nearDistance);
		cascade.center = center;
		cascade.radius = radius;
	}

	return result;
}

} // namespace

ShadowCascades computeShadowCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	float casterReach) {
	return fitCascades(
		camera,
		light,
		aspect,
		cascadeCount,
		mapSize,
		[casterReach](
			const eos::math::Vec3f&, float, const eos::math::Vec3f&, const eos::math::Vec3f&, const eos::math::Vec3f&) {
			return casterReach;
		});
}

ShadowCascades computeShadowCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	std::span<const eos::math::AABB> casterBounds) {
	return fitCascades(
		camera,
		light,
		aspect,
		cascadeCount,
		mapSize,
		[casterBounds](
			const eos::math::Vec3f& center,
			float radius,
			const eos::math::Vec3f& lightForward,
			const eos::math::Vec3f& lightSide,
			const eos::math::Vec3f& lightTrueUp) {
			const float centerSide = eos::math::dot(center, lightSide);
			const float centerUp = eos::math::dot(center, lightTrueUp);
			const eos::math::Vec3f absSide{std::abs(lightSide.x), std::abs(lightSide.y), std::abs(lightSide.z)};
			const eos::math::Vec3f absUp{std::abs(lightTrueUp.x), std::abs(lightTrueUp.y), std::abs(lightTrueUp.z)};
			float reach = 0.0f;
			for (const eos::math::AABB& bounds : casterBounds) {
				if (!bounds.valid())
					continue;
				const eos::math::Vec3f boundsCenter = (bounds.min + bounds.max) * 0.5f;
				const eos::math::Vec3f boundsHalf = (bounds.max - bounds.min) * 0.5f;
				const float sideRadius = eos::math::dot(boundsHalf, absSide);
				const float upRadius = eos::math::dot(boundsHalf, absUp);
				const float side = eos::math::dot(boundsCenter, lightSide);
				const float up = eos::math::dot(boundsCenter, lightTrueUp);
				if (side + sideRadius < centerSide - radius || side - sideRadius > centerSide + radius ||
					up + upRadius < centerUp - radius || up - upRadius > centerUp + radius) {
					continue;
				}
				float minAlong = 3.402823466e+38f;
				for (int corner = 0; corner < 8; ++corner) {
					const eos::math::Vec3f point{
						(corner & 1) ? bounds.max.x : bounds.min.x,
						(corner & 2) ? bounds.max.y : bounds.min.y,
						(corner & 4) ? bounds.max.z : bounds.min.z,
					};
					minAlong = std::min(minAlong, eos::math::dot(point - center, lightForward));
				}
				reach = std::max(reach, -minAlong - radius);
			}
			return reach;
		});
}

} // namespace eos::render
