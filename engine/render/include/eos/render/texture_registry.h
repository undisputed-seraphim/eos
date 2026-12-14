#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/core/slot_map.h"
#include "eos/world/handles.h"

namespace eos::render {

using eos::world::TextureHandle;

// One mip level for texture upload. The data must stay alive for the duration of
// the call that creates the texture.
struct TextureLevelView {
	const uint8_t* data = nullptr;
	uint32_t width = 0;
	uint32_t height = 0;
};

// A named texture resource. The name is informational for the registry caller;
// material bindings map it separately in MaterialDesc.
struct MaterialTexture {
	std::string_view name;
	std::span<const TextureLevelView> levels;
	bool srgb = true;
};

// Refcounted material texture registry backed by core::SlotMap. add() returns
// one caller reference; materials retain their own references through
// addMaterial and destroyMaterial. Releasing the last reference destroys the
// GPU texture and invalidates the handle.
class TextureRegistry {
public:
	TextureRegistry() = default;
	TextureRegistry(const TextureRegistry&) = delete;
	TextureRegistry& operator=(const TextureRegistry&) = delete;

	void initialize(wgpu::Device device, wgpu::Queue queue) noexcept;
	void clear() noexcept;

	[[nodiscard]] Result<TextureHandle> add(const MaterialTexture& texture);
	[[nodiscard]] Result<void> retain(TextureHandle handle);
	[[nodiscard]] Result<void> release(TextureHandle handle);
	[[nodiscard]] uint32_t refCount(TextureHandle handle) const noexcept;
	[[nodiscard]] wgpu::TextureView view(TextureHandle handle) const noexcept;
	[[nodiscard]] bool isSrgb(TextureHandle handle) const noexcept;

private:
	struct Slot {
		std::string name;
		wgpu::Texture texture;
		wgpu::TextureView view;
		uint32_t refCount = 0;
		bool srgb = true;
	};

	wgpu::Device device_;
	wgpu::Queue queue_;
	eos::SlotMap<Slot, eos::world::TextureTag> slots_;
};

} // namespace eos::render
