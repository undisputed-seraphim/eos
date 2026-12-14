#pragma once

#include <cstddef>
#include <cstdint>

#include "eos/core/math.h"
#include "eos/core/slot_map.h"
#include "eos/world/handles.h"

namespace eos::render {

struct CharacterDesc {
	// Multiplies the material's physical light before the toon ramp.
	float keyLightNormalization = 0.0f;
	// Extra outline width scale; 1 keeps the material value.
	float outlineWidthScale = 1.0f;
	// Added to the material's eyebrow depth push.
	float eyebrowDepthPush = 0.0f;
	// UINT32_MAX keeps the material/renderable stencil reference.
	uint32_t stencilReference = UINT32_MAX;
	// Optional key-light override. Shadows continue to use the scene light.
	bool overrideKeyLight = false;
	eos::math::Vec3f lightDirection{0.0f, 1.0f, 0.0f};
	eos::math::Vec3f lightColor{1.0f, 1.0f, 1.0f};
	float illuminance = 100000.0f;
};

struct CharacterResource {
	CharacterDesc desc;
};

class CharacterRegistry {
public:
	using Handle = eos::world::CharacterHandle;

	[[nodiscard]] Handle create() { return slots_.emplace(); }
	[[nodiscard]] CharacterResource* get(Handle handle) noexcept { return slots_.get(handle); }
	[[nodiscard]] const CharacterResource* get(Handle handle) const noexcept { return slots_.get(handle); }
	[[nodiscard]] uint32_t resolve(Handle handle) const noexcept { return slots_.resolve(handle); }
	[[nodiscard]] bool destroy(Handle handle) noexcept { return slots_.destroy(handle); }
	[[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }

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
	eos::SlotMap<CharacterResource, eos::world::CharacterTag> slots_;
};

} // namespace eos::render
