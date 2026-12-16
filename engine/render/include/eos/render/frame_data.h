#pragma once

#include <array>
#include <cstdint>

#include "eos/core/math.h"
#include "eos/render/shadow.h"
#include "eos/world/camera.h"
#include "eos/world/light.h"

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

// Screen-space edge post-pass parameters. Mirrors EdgeParams in
// shaders/eos/edges.slang. Group 0 is reserved for "no edges"; entries are
// indexed by EdgeGroupHandle - 1 and live in a growable storage buffer.
struct EdgeGroupParams {
	eos::math::Vec4f color{0.0f, 0.0f, 0.0f, 1.0f};
	// x: enabled, y: width in NDC units (same scale as screen outlines),
	// z: depth/normal threshold, w: unused.
	eos::math::Vec4f settings{1.0f, 0.01f, 0.02f, 0.0f};
};

struct EdgeParams {
	// x: width, y: height, z: 1/width, w: 1/height.
	eos::math::Vec4f viewport{};
	uint32_t groupCount = 0;
	// std140 aligns the following uint3 to 16 bytes and rounds the block to 48.
	std::array<uint32_t, 7> pad{};
};

static_assert(sizeof(EdgeGroupParams) == 32);
static_assert(sizeof(EdgeParams) == 48);

// Per-pass bloom constants. Mirrors BloomParams in bloom_down/up.slang.
struct BloomParams {
	// x: threshold, y: knee, z: final intensity, w: level-0 prefilter/Karis enabled.
	eos::math::Vec4f settings{1.0f, 0.5f, 0.5f, 1.0f};
	// xy: source texel size (1/width, 1/height).
	eos::math::Vec4f texel{1.0f, 1.0f, 0.0f, 0.0f};
};

static_assert(sizeof(BloomParams) == 32);

// Constant receiver bias in shadow-map texels. The shader scales this by a
// slope term derived from the receiver's geometric N.L.
inline constexpr float kShadowDepthBiasTexels = 1.5f;
// Normal offset in shadow-map texels, also widened at grazing angles.
inline constexpr float kShadowNormalOffsetTexels = 1.5f;

// Packs the per-view uniform from extracted camera/light data and the fitted
// cascade set. Every cascade field is written here rather than in Renderer so a
// unit test can check the uploaded contract.
[[nodiscard]] ViewParams packViewParams(
	const eos::world::Camera& camera,
	const eos::world::DirectionalLight& light,
	float ambientFraction,
	const ShadowCascades& cascades,
	uint32_t width,
	uint32_t height);

} // namespace eos::render
