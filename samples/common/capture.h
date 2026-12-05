#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include <webgpu/webgpu_cpp.h>

namespace eos::samples {

// Copies a rendered texture back and encodes it as PNG. The callback runs when
// the map completes: on native during Context::poll(); on the web from the
// browser event loop. An empty vector means the readback failed.
using PngCallback = std::function<void(std::vector<uint8_t>)>;

void captureToPng(
	const wgpu::Device& device,
	const wgpu::Queue& queue,
	const wgpu::Texture& texture,
	uint32_t width,
	uint32_t height,
	PngCallback done);

} // namespace eos::samples
