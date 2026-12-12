#pragma once

#include <cstdint>
#include <string>

#include <webgpu/webgpu_cpp.h>

namespace eos::gpu {

// A small snapshot of what the device actually enables. The adapter is only
// used to reject hardware below the engine's core floor; capabilities are
// reported from the device so they match what pipelines may use.
struct Capabilities {
	bool textureCompressionBC = false;
	bool textureCompressionETC2 = false;
	bool textureCompressionASTC = false;
	bool timestampQuery = false;
	bool shaderF16 = false;
	bool indirectFirstInstance = false;
	bool coreFeaturesAndLimits = false;
	// Depth32FloatStencil8 is the preferred forward depth-stencil format when
	// the adapter exposes it.
	bool depth32FloatStencil8 = false;

	// Adapter identity used for the Qualcomm depth24plus-stencil8 fallback.
	std::string adapterVendor;
	uint32_t adapterVendorID = 0;
	wgpu::BackendType backend = wgpu::BackendType::Undefined;

	// True when the device meets the WebGPU Core minimum limits. On Vulkan this
	// is the proxy for "Vulkan 1.1 class or newer"; compatibility-mode/older
	// adapters are rejected before device creation.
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
	uint32_t minUniformBufferOffsetAlignment = 256;

	// Checks the adapter limits before RequestDevice so unsupported hardware is
	// rejected without creating a device.
	static bool adapterMeetsCoreFloor(const wgpu::Adapter& adapter);

	static Capabilities query(const wgpu::Device& device);

	void log(const char* logger) const;
};

} // namespace eos::gpu
