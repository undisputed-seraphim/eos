#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"

namespace eos::render {

// Dense refcounted material texture. addTexture returns one caller reference;
// materials retain their own references through addMaterial and destroyMaterial.
struct TextureHandle {
	uint32_t index = UINT32_MAX;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const TextureHandle&, const TextureHandle&) noexcept = default;
};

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

// Refcounted, generational material texture registry. Handles are stable across
// slot reuse; destroying the last reference releases the GPU texture.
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

private:
	struct Slot {
		std::string name;
		wgpu::Texture texture;
		wgpu::TextureView view;
		uint32_t generation = 0;
		uint32_t refCount = 0;
		bool alive = false;
	};

	[[nodiscard]] Slot* find(TextureHandle handle) noexcept;
	[[nodiscard]] const Slot* find(TextureHandle handle) const noexcept;

	wgpu::Device device_;
	wgpu::Queue queue_;
	std::vector<Slot> slots_;
	std::vector<uint32_t> freeSlots_;
};

} // namespace eos::render
