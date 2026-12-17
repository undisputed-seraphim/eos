#pragma once

#include <cstddef>
#include <cstdint>

#include "eos/core/math.h"
#include "eos/core/slot_map.h"
#include "eos/world/handles.h"

namespace eos::render {

// Per-character screen-space edge styling. The edge pass reads these values
// from its own storage buffer; group 0 is the reserved "no edges" handle.
struct EdgeGroupDesc {
	eos::math::Vec4f color{0.0f, 0.0f, 0.0f, 1.0f};
	// Width in NDC units, matching screen-space outlines. One NDC unit spans
	// half the viewport height, so the edge stays resolution-relative.
	float width = 0.01f;
	float threshold = 0.02f;
	bool enabled = true;
};

class EdgeGroupRegistry {
public:
	using Handle = eos::world::EdgeGroupHandle;

	[[nodiscard]] Handle create() { return slots_.emplace(); }
	[[nodiscard]] EdgeGroupDesc* get(Handle handle) noexcept { return slots_.get(handle); }
	[[nodiscard]] const EdgeGroupDesc* get(Handle handle) const noexcept { return slots_.get(handle); }
	[[nodiscard]] uint32_t resolve(Handle handle) const noexcept { return slots_.resolve(handle); }
	[[nodiscard]] bool destroy(Handle handle) noexcept { return slots_.destroy(handle); }
	[[nodiscard]] std::size_t slotCount() const noexcept { return slots_.slotCount(); }
	[[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }
	[[nodiscard]] bool empty() const noexcept { return slots_.empty(); }
	[[nodiscard]] EdgeGroupDesc& at(uint32_t slot) noexcept { return slots_.at(slot); }
	[[nodiscard]] const EdgeGroupDesc& at(uint32_t slot) const noexcept { return slots_.at(slot); }
	[[nodiscard]] EdgeGroupDesc& operator[](uint32_t slot) noexcept { return slots_.at(slot); }
	[[nodiscard]] const EdgeGroupDesc& operator[](uint32_t slot) const noexcept { return slots_.at(slot); }
	[[nodiscard]] bool occupied(uint32_t slot) const noexcept { return slots_.occupied(slot); }
	[[nodiscard]] bool anyEnabled() const noexcept {
		bool enabled = false;
		slots_.forEach([&](Handle, const EdgeGroupDesc& group) { enabled = enabled || group.enabled; });
		return enabled;
	}

	template <class Fn>
	void forEach(Fn&& fn) {
		slots_.forEach(std::forward<Fn>(fn));
	}
	template <class Fn>
	void forEach(Fn&& fn) const {
		slots_.forEach(std::forward<Fn>(fn));
	}

	void clear() noexcept { slots_.clear(); }

private:
	eos::SlotMap<EdgeGroupDesc, eos::world::EdgeGroupTag> slots_;
};

} // namespace eos::render
