#include "eos/render/texture_registry.h"

#include <algorithm>
#include <utility>

namespace eos::render {

void TextureRegistry::initialize(wgpu::Device device, wgpu::Queue queue) noexcept {
	clear();
	device_ = std::move(device);
	queue_ = std::move(queue);
}

void TextureRegistry::clear() noexcept {
	slots_.clear();
	freeSlots_.clear();
	device_ = {};
	queue_ = {};
}

TextureRegistry::Slot* TextureRegistry::find(TextureHandle handle) noexcept {
	if (!handle || handle.index >= slots_.size() || !slots_[handle.index].alive ||
		slots_[handle.index].generation != handle.generation) {
		return nullptr;
	}
	return &slots_[handle.index];
}

const TextureRegistry::Slot* TextureRegistry::find(TextureHandle handle) const noexcept {
	if (!handle || handle.index >= slots_.size() || !slots_[handle.index].alive ||
		slots_[handle.index].generation != handle.generation) {
		return nullptr;
	}
	return &slots_[handle.index];
}

Result<TextureHandle> TextureRegistry::add(const MaterialTexture& materialTexture) {
	if (!device_ || !queue_)
		return makeError("renderer is not initialized", "eos.render");
	if (materialTexture.levels.empty() || materialTexture.levels.front().data == nullptr ||
		materialTexture.levels.front().width == 0 || materialTexture.levels.front().height == 0) {
		return makeError("material texture has no base level", "eos.render");
	}

	const uint32_t width = materialTexture.levels.front().width;
	const uint32_t height = materialTexture.levels.front().height;
	for (uint32_t index = 0; index < materialTexture.levels.size(); ++index) {
		const TextureLevelView& level = materialTexture.levels[index];
		const uint32_t expectedWidth = std::max(1u, width >> index);
		const uint32_t expectedHeight = std::max(1u, height >> index);
		if (level.data == nullptr || level.width != expectedWidth || level.height != expectedHeight)
			return makeError("invalid material mip chain", "eos.render");
	}

	wgpu::TextureDescriptor descriptor{};
	descriptor.label = "material texture";
	descriptor.size = {width, height, 1};
	descriptor.mipLevelCount = static_cast<uint32_t>(materialTexture.levels.size());
	descriptor.format = materialTexture.srgb ? wgpu::TextureFormat::RGBA8UnormSrgb : wgpu::TextureFormat::RGBA8Unorm;
	descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
	wgpu::Texture texture = device_.CreateTexture(&descriptor);
	if (!texture)
		return makeError("failed to create material texture", "eos.render");
	wgpu::TextureView view = texture.CreateView();

	for (uint32_t index = 0; index < materialTexture.levels.size(); ++index) {
		const TextureLevelView& level = materialTexture.levels[index];
		wgpu::TexelCopyTextureInfo destination{};
		destination.texture = texture;
		destination.mipLevel = index;
		destination.origin = {0, 0, 0};
		destination.aspect = wgpu::TextureAspect::All;
		wgpu::TexelCopyBufferLayout layout{};
		layout.offset = 0;
		layout.bytesPerRow = level.width * 4;
		layout.rowsPerImage = level.height;
		wgpu::Extent3D writeSize{level.width, level.height, 1};
		queue_.WriteTexture(
			&destination, level.data, static_cast<size_t>(level.width) * level.height * 4, &layout, &writeSize);
	}

	uint32_t slotIndex = UINT32_MAX;
	if (!freeSlots_.empty()) {
		slotIndex = freeSlots_.back();
		freeSlots_.pop_back();
	} else {
		slotIndex = static_cast<uint32_t>(slots_.size());
		slots_.push_back(Slot{});
		slots_[slotIndex].generation = 1;
	}
	Slot& slot = slots_[slotIndex];
	slot.name = std::string(materialTexture.name);
	slot.texture = std::move(texture);
	slot.view = std::move(view);
	slot.refCount = 1;
	slot.alive = true;
	return TextureHandle{slotIndex, slot.generation};
}

Result<void> TextureRegistry::retain(TextureHandle handle) {
	Slot* slot = find(handle);
	if (slot == nullptr)
		return makeError("invalid texture handle", "eos.render");
	++slot->refCount;
	return {};
}

Result<void> TextureRegistry::release(TextureHandle handle) {
	Slot* slot = find(handle);
	if (slot == nullptr)
		return makeError("invalid texture handle", "eos.render");
	if (slot->refCount > 1) {
		--slot->refCount;
		return {};
	}
	slot->refCount = 0;
	slot->alive = false;
	slot->name.clear();
	slot->texture = {};
	slot->view = {};
	slot->generation = slot->generation == 0 ? 1 : slot->generation + 1;
	freeSlots_.push_back(handle.index);
	return {};
}

uint32_t TextureRegistry::refCount(TextureHandle handle) const noexcept {
	const Slot* slot = find(handle);
	return slot != nullptr ? slot->refCount : 0;
}

wgpu::TextureView TextureRegistry::view(TextureHandle handle) const noexcept {
	const Slot* slot = find(handle);
	return slot != nullptr ? slot->view : wgpu::TextureView{};
}

} // namespace eos::render
