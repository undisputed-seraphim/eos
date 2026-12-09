#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"

namespace eos::render {

// A renderable may override the material's queue/priority. UINT32_MAX means
// "use the material value"; any other value is an explicit override.
struct RenderableDesc {
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	bool visible = true;
};

struct Renderable {
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	bool visible = true;
};

// One instance submitted to the renderer. objectId is written to the prepass ID
// target and must be non-zero. depth is a quantized camera distance; the
// renderer turns it into the per-pass sort direction.
struct RenderItem {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t objectId = 1;
	uint32_t mesh = UINT32_MAX;
	uint32_t material = UINT32_MAX;
	uint32_t depth = 0;
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
};

// Per-pass ordering. Keeping the fields unpacked avoids artificial field
// widths; the comparator supplies the direction for each pass.
struct SortKey {
	uint32_t queue = 0;
	uint32_t priority = 0;
	uint32_t pipeline = 0;
	uint32_t material = 0;
	uint32_t depth = 0;
};

// Opaque order: queue, priority, pipeline, material, then front-to-back depth.
// Lower queues sort first; higher priorities sort first.
[[nodiscard]] constexpr bool opaqueLess(const SortKey& a, const SortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.pipeline != b.pipeline)
		return a.pipeline < b.pipeline;
	if (a.material != b.material)
		return a.material < b.material;
	return a.depth < b.depth;
}

// Transparent order: queue, priority, pipeline, then back-to-front depth and
// material. Depth comes before material so blending remains correct across
// material changes.
[[nodiscard]] constexpr bool transparentLess(const SortKey& a, const SortKey& b) noexcept {
	if (a.queue != b.queue)
		return a.queue < b.queue;
	if (a.priority != b.priority)
		return a.priority > b.priority;
	if (a.pipeline != b.pipeline)
		return a.pipeline < b.pipeline;
	if (a.depth != b.depth)
		return a.depth > b.depth;
	return a.material < b.material;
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
