#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

namespace eos::gpu {

constexpr wgpu::BufferUsage operator|(wgpu::BufferUsage a, wgpu::BufferUsage b) noexcept {
	return static_cast<wgpu::BufferUsage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

constexpr wgpu::TextureUsage operator|(wgpu::TextureUsage a, wgpu::TextureUsage b) noexcept {
	return static_cast<wgpu::TextureUsage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

constexpr wgpu::ShaderStage operator|(wgpu::ShaderStage a, wgpu::ShaderStage b) noexcept {
	return static_cast<wgpu::ShaderStage>(static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

} // namespace eos::gpu
