#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/math.h"
#include "eos/world/component.h"
#include "eos/world/handles.h"

namespace eos::world {

// A renderable may override the material's queue/priority. UINT32_MAX means
// "use the material value"; any other value is an explicit override.
struct RenderableDesc {
	MeshHandle mesh{};
	MaterialHandle material{};
	uint32_t queue = UINT32_MAX;
	uint32_t priority = UINT32_MAX;
	EdgeGroupHandle edgeGroup{};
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

class RenderableManager : public Component {
public:
	void add(Entity entity, const RenderableDesc& desc);
	void remove(Entity entity) noexcept override;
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

	void clear() noexcept override;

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

} // namespace eos::world
