#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

#include "eos/core/math.h"
#include "eos/world/handles.h"

namespace eos::render {

// One instance submitted to the renderer. objectId is written to the prepass ID
// target and must be non-zero. The renderer computes per-pass depth from the
// active scene camera and the mesh bounds.
struct RenderItem {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t objectId = 1;
	eos::world::MeshHandle mesh{};
	eos::world::MaterialHandle material{};
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	eos::world::EdgeGroupHandle edgeGroup{};
	eos::world::SkinHandle skin{};
	eos::world::CharacterHandle character{};
	std::span<const float> morphWeights{};
	// UINT32_MAX keeps the material's authored stencil reference.
	uint32_t stencilReference = UINT32_MAX;
	// Filled by Renderer::prepare/resolvePreparedItems; callers leave them zero.
	// featureMask is the forward-pass mask. requiredFeatureMask and
	// specializationMask feed the per-pass mask resolver.
	uint32_t featureMask = 0;
	uint32_t requiredFeatureMask = 0;
	uint32_t specializationMask = 0;
	uint32_t forwardPipeline = UINT32_MAX;
	bool drawable = true;
};

// Applies a per-renderable queue/priority override as a shift of the forward
// base. This keeps authored per-pass offsets such as outline +450 and eyebrow
// +500 instead of flattening every pass to the override.
[[nodiscard]] constexpr uint32_t offsetOrderValue(uint32_t base, uint32_t passValue, uint32_t forwardValue) noexcept {
	const int64_t shifted =
		static_cast<int64_t>(base) + static_cast<int64_t>(passValue) - static_cast<int64_t>(forwardValue);
	if (shifted < 0)
		return 0;
	if (shifted > static_cast<int64_t>(UINT32_MAX))
		return UINT32_MAX;
	return static_cast<uint32_t>(shifted);
}

// Distance from the active camera to the world-space mesh-bounds centre. A
// bounds-less mesh falls back to its transformed origin. Keeping this here
// makes the camera dependency explicit and directly testable.
[[nodiscard]] inline float sortDepth(
	const eos::math::AABB& bounds,
	const eos::math::Mat4f& transform,
	const eos::math::Vec3f& cameraPosition) noexcept {
	const eos::math::Vec3f origin = bounds.valid() ? eos::math::transformed(bounds, transform).center()
												   : eos::math::transformPointAffine(transform, {0.0f, 0.0f, 0.0f});
	return eos::math::length(origin - cameraPosition);
}

inline constexpr uint32_t kOpaqueDepthBuckets = 8;

// Eight logarithmic front-to-back depth buckets. The first bucket starts at the
// near plane and the last covers everything at or beyond the far limit. An
// infinite reverse-Z camera has no far plane, so callers supply a practical
// limit (the view draw distance, or the shadow distance fallback).
[[nodiscard]] inline uint32_t opaqueDepthBucket(float depth, float nearPlane, float farPlane) noexcept {
	const float near = std::max(nearPlane, 1.0e-4f);
	const float far = farPlane > near ? farPlane : near * 1024.0f;
	if (!std::isfinite(depth) || depth >= far)
		return kOpaqueDepthBuckets - 1;
	if (depth <= near)
		return 0;
	const float t = std::log2(depth / near) / std::log2(far / near);
	const uint32_t bucket = static_cast<uint32_t>(std::max(t, 0.0f) * static_cast<float>(kOpaqueDepthBuckets));
	return std::min(bucket, kOpaqueDepthBuckets - 1);
}

// Queue and priority order draws across the whole pass. Blend mode breaks ties
// within an equal queue so opaque geometry stays ahead of transparent geometry.
// Keeping the fields unpacked avoids artificial field widths; the comparator
// supplies the direction for each pass.
struct SortKey {
	uint32_t queue = 0;
	uint32_t priority = 0;
	uint64_t pipeline = 0;
	uint32_t material = 0;
	uint32_t depthBucket = 0;
	uint32_t mesh = 0;
	float depth = 0.0f;
};

// Opaque order: queue, priority, pipeline, material, coarse front-to-back depth
// bucket, then mesh. Lower queues sort first; higher priorities sort first.
// Keeping state and mesh together before the depth bucket keeps state changes
// rare while early-Z still gets useful front-to-back groups.
[[nodiscard]] constexpr bool opaqueLess(const SortKey& a, const SortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.pipeline != b.pipeline)
		return a.pipeline < b.pipeline;
	if (a.material != b.material)
		return a.material < b.material;
	if (a.depthBucket != b.depthBucket)
		return a.depthBucket < b.depthBucket;
	return a.mesh < b.mesh;
}

// Transparent order: queue, priority, back-to-front depth, pipeline, material
// and mesh. Depth comes directly after queue/priority so blended geometry
// composites correctly across definitions and blend modes.
[[nodiscard]] constexpr bool transparentLess(const SortKey& a, const SortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.depth != b.depth)
		return a.depth > b.depth;
	if (a.pipeline != b.pipeline)
		return a.pipeline < b.pipeline;
	if (a.material != b.material)
		return a.material < b.material;
	return a.mesh < b.mesh;
}

} // namespace eos::render
