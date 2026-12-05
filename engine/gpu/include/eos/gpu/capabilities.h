#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

namespace eos::gpu {

// A small snapshot of what the adapter can do. Native-only features are
// reported here so later passes can opt in behind capability checks rather than
// assuming them.
struct Capabilities {
	bool textureCompressionBC = false;
	bool textureCompressionETC2 = false;
	bool textureCompressionASTC = false;
	bool timestampQuery = false;
	bool shaderF16 = false;
	bool indirectFirstInstance = false;
	bool coreFeaturesAndLimits = false;

	// True when the adapter meets the WebGPU Core minimum limits. On Vulkan this
	// is the proxy for "Vulkan 1.1 class or newer"; compatibility-mode/older
	// adapters are rejected.
	bool coreLimits = false;

	uint32_t maxBindGroups = 0;
	uint32_t maxBindingsPerBindGroup = 0;
	uint32_t maxColorAttachments = 0;
	uint32_t maxColorAttachmentBytesPerSample = 0;
	uint32_t maxTextureDimension2D = 0;
	uint32_t maxSampledTexturesPerShaderStage = 0;
	uint32_t maxStorageBuffersPerShaderStage = 0;
	uint32_t maxVertexBuffers = 0;
	uint64_t maxStorageBufferBindingSize = 0;
	uint64_t maxBufferSize = 0;

	static Capabilities query(const wgpu::Adapter& adapter);

	void log(const char* logger) const;
};

} // namespace eos::gpu
