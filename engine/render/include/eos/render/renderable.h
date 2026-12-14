#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"
#include "eos/render/resource_handles.h"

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

// Dense joint-palette handle. 0 means "no skin"; palette 0 is reserved for the
// identity matrix so unskinned draws can share the same storage layout.
struct SkinHandle {
	uint32_t index = 0;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != 0; }
	[[nodiscard]] friend constexpr bool operator==(const SkinHandle&, const SkinHandle&) noexcept = default;
};

// Stale skin handles resolve to 0, which makes the shader use the identity
// matrix at palette offset 0 instead of another character's joints.
[[nodiscard]] inline uint32_t skinIndex(SkinHandle handle, std::span<const uint32_t> generations) noexcept {
	if (!handle || handle.index > generations.size())
		return 0;
	return handle.generation == generations[handle.index - 1] ? handle.index : 0;
}

// Dense per-character override handle. 0 uses the scene key light and material
// values unchanged.
struct CharacterHandle {
	uint32_t index = 0;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != 0; }
	[[nodiscard]] friend constexpr bool operator==(const CharacterHandle&, const CharacterHandle&) noexcept = default;
};

[[nodiscard]] inline uint32_t characterIndex(CharacterHandle handle, std::span<const uint32_t> generations) noexcept {
	if (!handle || handle.index > generations.size())
		return 0;
	return handle.generation == generations[handle.index - 1] ? handle.index : 0;
}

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

// A renderable may override the material's queue/priority. UINT32_MAX means
// "use the material value"; any other value is an explicit override.
struct RenderableDesc {
	MeshHandle mesh{};
	MaterialHandle material{};
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	// 0 means no screen-space edge group.
	EdgeGroupHandle edgeGroup{};
	// 0 means no joint palette; a skinned mesh falls back to the identity.
	SkinHandle skin{};
	CharacterHandle character{};
	// Empty keeps the mesh's default morph weights.
	std::span<const float> morphWeights{};
	// UINT32_MAX keeps the material's authored stencil reference.
	uint32_t stencilReference = UINT32_MAX;
	bool visible = true;
};

struct Renderable {
	MeshHandle mesh{};
	MaterialHandle material{};
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	EdgeGroupHandle edgeGroup{};
	SkinHandle skin{};
	CharacterHandle character{};
	std::vector<float> morphWeights{};
	uint32_t stencilReference = UINT32_MAX;
	bool visible = true;
};

// One instance submitted to the renderer. objectId is written to the prepass ID
// target and must be non-zero. The renderer computes per-pass depth from the
// active scene camera and the mesh bounds.
struct RenderItem {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t objectId = 1;
	MeshHandle mesh{};
	MaterialHandle material{};
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	EdgeGroupHandle edgeGroup{};
	SkinHandle skin{};
	CharacterHandle character{};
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
