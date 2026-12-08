#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"

namespace eos::render {

struct RenderableDesc {
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	uint32_t queue = 0;
	uint32_t priority = 0;
	bool visible = true;
};

struct Renderable {
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	uint32_t queue = 0;
	uint32_t priority = 0;
	bool visible = true;
};

// Ascending key: queue, priority, material, then a quantized front-to-back
// depth. Lower queues sort first and higher priorities sort first (the priority
// field is inverted). Pipeline grouping joins the low bits in M2 when a draw
// pass has more than one pipeline.
[[nodiscard]] constexpr uint64_t
makeSortKey(uint32_t queue, uint32_t priority, uint32_t material, uint32_t depth) noexcept {
	const uint64_t priorityBits = 0xFFu - static_cast<uint64_t>(priority > 0xFFu ? 0xFFu : priority);
	return (static_cast<uint64_t>(queue & 0xFFu) << 56) | (priorityBits << 48) |
		   (static_cast<uint64_t>(material & 0xFFFFu) << 32) | depth;
}

// One instance submitted to the renderer. objectId is written to the prepass ID
// target and must be non-zero.
struct RenderItem {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t objectId = 1;
	uint32_t mesh = UINT32_MAX;
	uint32_t material = UINT32_MAX;
	uint64_t sortKey = 0;
};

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
