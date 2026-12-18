#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "eos/core/math.h"
#include "eos/world/scene.h"

namespace eos::render {

inline constexpr uint32_t kShadowCascadeCount = 4;
inline constexpr uint32_t kShadowMapSize = 1024;

struct ShadowCascade {
	eos::math::Mat4f lightViewProjection = eos::math::Mat4f::identity();
	float splitDistance = 0.0f;
	float texelWorldSize = 0.0f;
	// NDC depth change per world unit along the light direction.
	float depthScale = 0.0f;
	eos::math::Vec3f center{};
	float radius = 0.0f;
};

struct ShadowCascades {
	std::array<ShadowCascade, kShadowCascadeCount> cascades{};
	uint32_t count = kShadowCascadeCount;
	uint32_t mapSize = 1024;
};

// Fits a stable CSM cascade set. Cascade centres are snapped in the light's
// x/y plane to whole shadow-map texels, so small camera motion does not slide
// the shadow pattern.
[[nodiscard]] ShadowCascades computeShadowCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount = kShadowCascadeCount,
	uint32_t mapSize = 1024,
	float casterReach = 0.0f);

// Fits cascades using the actual world-space caster bounds. Each cascade's
// depth range is extended toward the light by the furthest caster that lies
// outside its sphere, so off-centre casters are not clipped.
[[nodiscard]] ShadowCascades computeShadowCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	std::span<const eos::math::AABB> casterBounds);

// Practical split distances with a logarithmic/linear blend.
[[nodiscard]] std::array<float, kShadowCascadeCount>
cascadeSplitDistances(float nearPlane, float farPlane, uint32_t cascadeCount = kShadowCascadeCount);

// Precomputed affine clip-space rows for one cascade's orthographic light
// projection. Transforming an AABB centre once and its half-extents with the
// absolute rows gives the exact clip-space interval without corner transforms
// or perspective divides.
struct ShadowCascadeSliceTest {
	eos::math::Vec4f rows[3]{};
	eos::math::Vec3f absoluteRows[3]{};

	void initialize(const ShadowCascade& cascade) noexcept;
	[[nodiscard]] bool intersects(const eos::math::AABB& bounds) const noexcept;
};

// Tests a world-space caster AABB against one cascade's fitted light-space
// slice box. The projection already spans the cascade sphere and the caster
// reach toward the light, so overlap is a simple clip-space box test.
[[nodiscard]] bool casterIntersectsCascadeSlice(const eos::math::AABB& bounds, const ShadowCascade& cascade) noexcept;

// Precomputed camera-frustum geometry for shadow-receiver-aware caster
// rejection. The caster is extruded along the light direction (away from the
// light); if that extrusion never touches the finite camera slice that can
// receive shadows, the caster is skipped for every cascade.
struct ShadowCameraCull {
	struct Axis {
		eos::math::Vec3f direction{};
		float cameraMin = 0.0f;
		float cameraMax = 0.0f;
	};

	eos::math::Frustum cameraFrustum{};
	eos::math::Vec3f side{};
	eos::math::Vec3f up{};
	eos::math::Vec3f forward{};
	eos::math::Vec3f absSide{};
	eos::math::Vec3f absUp{};
	eos::math::Vec3f absForward{};
	float cameraMaxForward = 0.0f;
	uint32_t axisCount = 0;
	std::array<Axis, 48> axes{};

	void initialize(
		const eos::world::Camera& camera,
		const eos::world::DirectionalLight& light,
		float aspect,
		float receiverDistance) noexcept;
	[[nodiscard]] bool extrusionHits(const eos::math::AABB& bounds) const noexcept;
};

} // namespace eos::render
