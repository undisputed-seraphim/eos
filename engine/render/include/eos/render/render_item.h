#pragma once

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

// Queue and priority order draws across the whole pass. Blend mode breaks ties
// within an equal queue so opaque geometry stays ahead of transparent geometry.
// Keeping the fields unpacked avoids artificial field widths; the comparator
// supplies the direction for each pass.
struct SortKey {
	uint32_t queue = 0;
	uint32_t priority = 0;
	uint64_t pipeline = 0;
	uint32_t material = 0;
	uint32_t mesh = 0;
	float depth = 0.0f;
};

// Opaque order: queue, priority, pipeline, material, mesh, then front-to-back
// depth. Lower queues sort first; higher priorities sort first. This is the
// bucket-local order used before the final queue-first forward sort.
[[nodiscard]] constexpr bool opaqueLess(const SortKey& a, const SortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.pipeline != b.pipeline)
		return a.pipeline < b.pipeline;
	if (a.material != b.material)
		return a.material < b.material;
	if (a.mesh != b.mesh)
		return a.mesh < b.mesh;
	return a.depth < b.depth;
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
