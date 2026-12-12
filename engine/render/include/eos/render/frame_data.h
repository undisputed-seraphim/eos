#pragma once

#include <array>
#include <cstdint>

#include "eos/core/math.h"
#include "eos/render/shadow.h"

namespace eos::render {

// Mirrors ViewParams in shaders/eos/view.slang. Keep the field order and the
// 512-byte size in sync; tests check that the renderer packs every cascade.
struct ViewParams {
	eos::math::Mat4f viewProj;
	eos::math::Mat4f view;
	eos::math::Vec4f lightDirIntensity;
	eos::math::Vec4f lightColor;
	eos::math::Vec4f cameraPosExposure;
	eos::math::Vec4f ambient;
	std::array<eos::math::Mat4f, kShadowCascadeCount> shadowMatrices{};
	eos::math::Vec4f cascadeSplits;
	eos::math::Vec4f cascadeTexelSize;
	eos::math::Vec4f cascadeDepthScale;
	eos::math::Vec4f shadowParams;
};

static_assert(sizeof(ViewParams) == 512);

// Mirrors PassParams in shaders/eos/pass.slang. One dynamic-offset slot per
// scene pass; passViewProj is authoritative for forward, prepass, outline and
// shadow.
struct PassParams {
	eos::math::Mat4f passViewProj;
	// x: width, y: height, z: 1/width, w: 1/height.
	eos::math::Vec4f viewport;
	// x: projection[1][1], y: outline scale, z: outline mode, w: unused.
	eos::math::Vec4f outline;
	uint32_t cascadeIndex = 0;
	// std140 aligns the following uint3 to 16 bytes and rounds the block to 128.
	uint32_t pad0 = 0;
	uint32_t pad1 = 0;
	uint32_t pad2 = 0;
	uint32_t pad3 = 0;
	uint32_t pad4 = 0;
	uint32_t pad5 = 0;
	uint32_t pad6 = 0;
};

static_assert(sizeof(PassParams) == 128);

// Constant receiver bias in shadow-map texels. The shader scales this by a
// slope term derived from the receiver's geometric N.L.
inline constexpr float kShadowDepthBiasTexels = 1.5f;
// Normal offset in shadow-map texels, also widened at grazing angles.
inline constexpr float kShadowNormalOffsetTexels = 1.5f;

// Packs the per-view uniform from the scene camera/light and the fitted cascade
// set. Every cascade field is written here rather than in Renderer so a unit
// test can check the uploaded contract.
[[nodiscard]] ViewParams
packViewParams(const Scene& scene, const ShadowCascades& cascades, uint32_t width, uint32_t height);

} // namespace eos::render
