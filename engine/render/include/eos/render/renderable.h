#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"

namespace eos::render {

// Dense screen-space edge group handle. 0 means "no edges"; groups are
// allocated only when edges are enabled, one group per character in M2.8.
struct EdgeGroupHandle {
	uint32_t index = 0;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != 0; }
	[[nodiscard]] friend constexpr bool operator==(const EdgeGroupHandle&, const EdgeGroupHandle&) noexcept = default;
};

// Resolves a handle to the GPU group index at the point of consumption. A
// destroyed or stale handle resolves to 0 ("no edges") so a recycled slot can
// never silently attach another character's edge configuration.
[[nodiscard]] inline uint32_t edgeGroupIndex(EdgeGroupHandle handle, std::span<const uint32_t> generations) noexcept {
	if (!handle || handle.index > generations.size())
		return 0;
	return handle.generation == generations[handle.index - 1] ? handle.index : 0;
}

// A renderable may override the material's queue/priority. UINT32_MAX means
// "use the material value"; any other value is an explicit override.
struct RenderableDesc {
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	// 0 means no screen-space edge group.
	EdgeGroupHandle edgeGroup{};
	// UINT32_MAX keeps the material's authored stencil reference.
	uint32_t stencilReference = UINT32_MAX;
	bool visible = true;
};

struct Renderable {
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	EdgeGroupHandle edgeGroup{};
	uint32_t stencilReference = UINT32_MAX;
	bool visible = true;
};

// One instance submitted to the renderer. objectId is written to the prepass ID
// target and must be non-zero. The renderer computes per-pass depth from the
// active scene camera and the mesh bounds.
struct RenderItem {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t objectId = 1;
	uint32_t mesh = UINT32_MAX;
	uint32_t material = UINT32_MAX;
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	EdgeGroupHandle edgeGroup{};
	// UINT32_MAX keeps the material's authored stencil reference.
	uint32_t stencilReference = UINT32_MAX;
	// Filled by Renderer::prepare/resolvePreparedItems; callers leave them zero.
	uint32_t featureMask = 0;
	uint32_t forwardPipeline = UINT32_MAX;
};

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

// Blend mode selects the opaque or transparent bucket. Queue and priority only
// order within a bucket, so an opaque item at queue 3000 still draws before
// every transparent item. Keeping the fields unpacked avoids artificial field
// widths; the comparator supplies the direction for each pass.
struct SortKey {
	uint32_t queue = 0;
	uint32_t priority = 0;
	uint64_t pipeline = 0;
	uint32_t material = 0;
	uint32_t mesh = 0;
	float depth = 0.0f;
};

// Opaque order: queue, priority, pipeline, material, mesh, then front-to-back
// depth. Lower queues sort first; higher priorities sort first.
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

class RenderableManager {
public:
	void add(Entity entity, const RenderableDesc& desc);
	void remove(Entity entity) noexcept;
	[[nodiscard]] Renderable* get(Entity entity) noexcept;
	[[nodiscard]] const Renderable* get(Entity entity) const noexcept;
	[[nodiscard]] std::size_t size() const noexcept { return alive_; }

	template <class Fn>
	void forEach(Fn&& fn) {
		for (uint32_t index = 0; index < slots_.size(); ++index) {
			Slot& slot = slots_[index];
			if (slot.alive)
				fn(Entity{index, slot.generation}, slot.renderable);
		}
	}

	template <class Fn>
	void forEach(Fn&& fn) const {
		for (uint32_t index = 0; index < slots_.size(); ++index) {
			const Slot& slot = slots_[index];
			if (slot.alive)
				fn(Entity{index, slot.generation}, slot.renderable);
		}
	}

	void clear() noexcept;

private:
	struct Slot {
		uint32_t generation = 0;
		bool alive = false;
		Renderable renderable;
	};

	[[nodiscard]] Slot* find(Entity entity) noexcept;
	[[nodiscard]] const Slot* find(Entity entity) const noexcept;

	std::vector<Slot> slots_;
	std::size_t alive_ = 0;
};

} // namespace eos::render
