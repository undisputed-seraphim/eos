#pragma once

#include <array>
#include <cstdint>

#include "eos/core/math.h"
#include "eos/render/scene.h"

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
	const Camera& camera,
	const DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount = kShadowCascadeCount,
	uint32_t mapSize = 1024,
	float casterReach = 0.0f);

// Practical split distances with a logarithmic/linear blend.
[[nodiscard]] std::array<float, kShadowCascadeCount>
cascadeSplitDistances(float nearPlane, float farPlane, uint32_t cascadeCount = kShadowCascadeCount);

} // namespace eos::render
