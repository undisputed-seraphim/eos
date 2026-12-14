#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/math.h"
#include "eos/world/component.h"
#include "eos/world/handles.h"
#include "eos/world/transform.h"

namespace eos::world {

// One joint binding. entity is the transform node and inverseBind comes from
// the source skin. world * inverseBind is the palette matrix handed to the GPU.
struct SkinJoint {
	Entity entity{};
	eos::math::Mat4f inverseBind = eos::math::Mat4f::identity();
};

// A palette that changed since the previous update. The span points into the
// skeleton manager and stays valid until the next update().
struct SkeletonUpdate {
	SkinHandle skin;
	std::span<const eos::math::Mat4f> palette;
};

// Per-character joint bindings. Palettes are rebuilt from TransformManager
// world matrices only when at least one transform changed, so a static or
// paused character does not redo skeletal math every frame.
class SkeletonManager : public Component {
public:
	// owner identifies the skeleton slot; adding the same owner replaces it.
	void add(Entity owner, SkinHandle skin, std::span<const SkinJoint> joints);
	void remove(Entity owner) noexcept override;
	void clear() noexcept override;
	[[nodiscard]] std::size_t size() const noexcept { return alive_; }

	// Updates world transforms and returns every palette that changed since the
	// last call.
	[[nodiscard]] std::span<const SkeletonUpdate> update(TransformManager& transforms);

private:
	struct Slot {
		uint32_t generation = 0;
		bool alive = false;
		SkinHandle skin{};
		std::vector<SkinJoint> joints;
		std::vector<eos::math::Mat4f> palette;
		std::vector<uint64_t> jointRevisions;
	};

	[[nodiscard]] Slot* find(Entity owner) noexcept;

	std::vector<Slot> slots_;
	std::vector<SkeletonUpdate> updates_;
	std::size_t alive_ = 0;
};

} // namespace eos::world
