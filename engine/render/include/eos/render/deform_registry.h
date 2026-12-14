#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/core/slot_map.h"
#include "eos/world/handles.h"

namespace eos::render {

struct SkinResource {
	std::vector<eos::math::Mat4f> palette;
};

// Owns joint palettes and the per-frame skin/morph-weight upload staging that
// later pre-deform compute buffers will join.
class DeformRegistry {
public:
	using Handle = eos::world::SkinHandle;

	[[nodiscard]] Handle create();
	[[nodiscard]] Result<void> setPalette(Handle handle, std::span<const eos::math::Mat4f> palette);
	[[nodiscard]] bool destroy(Handle handle) noexcept;
	[[nodiscard]] SkinResource* get(Handle handle) noexcept { return slots_.get(handle); }
	[[nodiscard]] const SkinResource* get(Handle handle) const noexcept { return slots_.get(handle); }
	[[nodiscard]] uint32_t resolve(Handle handle) const noexcept { return slots_.resolve(handle); }
	[[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }
	[[nodiscard]] bool empty() const noexcept { return slots_.empty(); }

	// Per-frame upload staging. Slot 0 is reserved for the identity palette /
	// zero morph weights; handles are resolved to 1-based indices before use.
	void beginFrame();
	[[nodiscard]] uint32_t appendSkinPalette(std::span<const eos::math::Mat4f> palette);
	[[nodiscard]] uint32_t appendMorphWeights(std::span<const float> weights);
	[[nodiscard]] std::span<const eos::math::Mat4f> skinData() const noexcept { return skinData_; }
	[[nodiscard]] std::span<const float> morphWeightData() const noexcept { return morphWeightData_; }

	void clear() noexcept;

private:
	eos::SlotMap<SkinResource, eos::world::SkinTag> slots_;
	std::vector<eos::math::Mat4f> skinData_;
	std::vector<float> morphWeightData_;
};

} // namespace eos::render
