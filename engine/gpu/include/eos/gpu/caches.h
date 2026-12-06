#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"

namespace eos::gpu {
namespace detail {

inline uint64_t hashSampler(const wgpu::SamplerDescriptor& descriptor) noexcept {
	size_t seed = 0;
	hashCombine(seed, static_cast<size_t>(descriptor.addressModeU));
	hashCombine(seed, static_cast<size_t>(descriptor.addressModeV));
	hashCombine(seed, static_cast<size_t>(descriptor.addressModeW));
	hashCombine(seed, static_cast<size_t>(descriptor.magFilter));
	hashCombine(seed, static_cast<size_t>(descriptor.minFilter));
	hashCombine(seed, static_cast<size_t>(descriptor.mipmapFilter));
	hashCombine(seed, std::hash<float>{}(descriptor.lodMinClamp));
	hashCombine(seed, std::hash<float>{}(descriptor.lodMaxClamp));
	hashCombine(seed, static_cast<size_t>(descriptor.compare));
	hashCombine(seed, static_cast<size_t>(descriptor.maxAnisotropy));
	return seed;
}

inline uint64_t hashLayout(std::span<const wgpu::BindGroupLayoutEntry> entries) noexcept {
	size_t seed = entries.size();
	for (const wgpu::BindGroupLayoutEntry& entry : entries) {
		hashCombine(seed, entry.binding);
		hashCombine(seed, static_cast<size_t>(entry.visibility));
		hashCombine(seed, static_cast<size_t>(entry.buffer.type));
		hashCombine(seed, entry.buffer.hasDynamicOffset ? 1 : 0);
		hashCombine(seed, static_cast<size_t>(entry.buffer.minBindingSize));
		hashCombine(seed, static_cast<size_t>(entry.sampler.type));
		hashCombine(seed, static_cast<size_t>(entry.texture.sampleType));
		hashCombine(seed, static_cast<size_t>(entry.texture.viewDimension));
		hashCombine(seed, entry.texture.multisampled ? 1 : 0);
		hashCombine(seed, static_cast<size_t>(entry.storageTexture.access));
		hashCombine(seed, static_cast<size_t>(entry.storageTexture.format));
		hashCombine(seed, static_cast<size_t>(entry.storageTexture.viewDimension));
	}
	return seed;
}

inline uint64_t hashPipelineLayout(std::span<const wgpu::BindGroupLayout> layouts) noexcept {
	size_t seed = layouts.size();
	for (const wgpu::BindGroupLayout& layout : layouts)
		hashCombine(seed, reinterpret_cast<uintptr_t>(layout.Get()));
	return seed;
}

inline uint64_t
hashBindGroup(const wgpu::BindGroupLayout& layout, std::span<const wgpu::BindGroupEntry> entries) noexcept {
	size_t seed = reinterpret_cast<uintptr_t>(layout.Get());
	hashCombine(seed, entries.size());
	for (const wgpu::BindGroupEntry& entry : entries) {
		hashCombine(seed, entry.binding);
		hashCombine(seed, reinterpret_cast<uintptr_t>(entry.buffer.Get()));
		hashCombine(seed, static_cast<size_t>(entry.offset));
		hashCombine(seed, static_cast<size_t>(entry.size));
		hashCombine(seed, reinterpret_cast<uintptr_t>(entry.sampler.Get()));
		hashCombine(seed, reinterpret_cast<uintptr_t>(entry.textureView.Get()));
	}
	return seed;
}

} // namespace detail

class SamplerCache {
public:
	wgpu::Sampler get(const wgpu::Device& device, const wgpu::SamplerDescriptor& descriptor) {
		const uint64_t key = detail::hashSampler(descriptor);
		if (auto it = samplers_.find(key); it != samplers_.end())
			return it->second;
		wgpu::Sampler sampler = device.CreateSampler(&descriptor);
		samplers_.emplace(key, sampler);
		return sampler;
	}

	void clear() { samplers_.clear(); }
	[[nodiscard]] size_t size() const noexcept { return samplers_.size(); }

private:
	FlatMap<uint64_t, wgpu::Sampler> samplers_;
};

class BindGroupLayoutCache {
public:
	wgpu::BindGroupLayout get(const wgpu::Device& device, std::span<const wgpu::BindGroupLayoutEntry> entries) {
		const uint64_t key = detail::hashLayout(entries);
		if (auto it = layouts_.find(key); it != layouts_.end())
			return it->second;

		wgpu::BindGroupLayoutDescriptor descriptor{};
		descriptor.entryCount = static_cast<uint32_t>(entries.size());
		descriptor.entries = entries.data();
		wgpu::BindGroupLayout layout = device.CreateBindGroupLayout(&descriptor);
		layouts_.emplace(key, layout);
		return layout;
	}

	void clear() { layouts_.clear(); }
	[[nodiscard]] size_t size() const noexcept { return layouts_.size(); }

private:
	FlatMap<uint64_t, wgpu::BindGroupLayout> layouts_;
};

class PipelineLayoutCache {
public:
	wgpu::PipelineLayout get(const wgpu::Device& device, std::span<const wgpu::BindGroupLayout> layouts) {
		const uint64_t key = detail::hashPipelineLayout(layouts);
		if (auto it = layouts_.find(key); it != layouts_.end())
			return it->second;

		wgpu::PipelineLayoutDescriptor descriptor{};
		descriptor.bindGroupLayoutCount = static_cast<uint32_t>(layouts.size());
		descriptor.bindGroupLayouts = layouts.data();
		wgpu::PipelineLayout layout = device.CreatePipelineLayout(&descriptor);
		layouts_.emplace(key, layout);
		return layout;
	}

	void clear() { layouts_.clear(); }
	[[nodiscard]] size_t size() const noexcept { return layouts_.size(); }

private:
	FlatMap<uint64_t, wgpu::PipelineLayout> layouts_;
};

class BindGroupCache {
public:
	wgpu::BindGroup
	get(const wgpu::Device& device,
		const wgpu::BindGroupLayout& layout,
		std::span<const wgpu::BindGroupEntry> entries) {
		const uint64_t key = detail::hashBindGroup(layout, entries);
		if (auto it = groups_.find(key); it != groups_.end())
			return it->second;

		wgpu::BindGroupDescriptor descriptor{};
		descriptor.layout = layout;
		descriptor.entryCount = static_cast<uint32_t>(entries.size());
		descriptor.entries = entries.data();
		wgpu::BindGroup group = device.CreateBindGroup(&descriptor);
		groups_.emplace(key, group);
		return group;
	}

	void clear() { groups_.clear(); }
	[[nodiscard]] size_t size() const noexcept { return groups_.size(); }

private:
	FlatMap<uint64_t, wgpu::BindGroup> groups_;
};

} // namespace eos::gpu
