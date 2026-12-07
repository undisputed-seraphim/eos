#include "eos/gpu/capabilities.h"

#include "eos/core/log.h"

namespace eos::gpu {
namespace {

template <typename T>
[[nodiscard]] bool has(const T& object, wgpu::FeatureName feature) {
	return static_cast<bool>(object.HasFeature(feature));
}

[[nodiscard]] bool coreLimitsSatisfied(const wgpu::Limits& limits) {
	// WebGPU Core minimums (the Vulkan 1.1 baseline). Keep this list
	// conservative: it is a hardware floor, not a feature wish list.
	constexpr uint64_t kMinStorageBinding = 128ull * 1024ull * 1024ull;
	constexpr uint64_t kMinBufferSize = 256ull * 1024ull * 1024ull;
	return limits.maxBindGroups >= 4 && limits.maxBindingsPerBindGroup >= 1000 && limits.maxColorAttachments >= 8 &&
		   limits.maxColorAttachmentBytesPerSample >= 32 && limits.maxTextureDimension2D >= 8192 &&
		   limits.maxSampledTexturesPerShaderStage >= 16 && limits.maxStorageBuffersPerShaderStage >= 8 &&
		   limits.maxVertexBuffers >= 8 && limits.maxStorageBufferBindingSize >= kMinStorageBinding &&
		   limits.maxBufferSize >= kMinBufferSize;
}

} // namespace

bool Capabilities::adapterMeetsCoreFloor(const wgpu::Adapter& adapter) {
	wgpu::Limits limits{};
	if (adapter.GetLimits(&limits) != wgpu::Status::Success) {
		return false;
	}
	return coreLimitsSatisfied(limits);
}

Capabilities Capabilities::query(const wgpu::Device& device) {
	Capabilities caps;
	caps.textureCompressionBC = has(device, wgpu::FeatureName::TextureCompressionBC);
	caps.textureCompressionETC2 = has(device, wgpu::FeatureName::TextureCompressionETC2);
	caps.textureCompressionASTC = has(device, wgpu::FeatureName::TextureCompressionASTC);
	caps.timestampQuery = has(device, wgpu::FeatureName::TimestampQuery);
	caps.shaderF16 = has(device, wgpu::FeatureName::ShaderF16);
	caps.indirectFirstInstance = has(device, wgpu::FeatureName::IndirectFirstInstance);
	caps.coreFeaturesAndLimits = has(device, wgpu::FeatureName::CoreFeaturesAndLimits);

	wgpu::Limits limits{};
	if (device.GetLimits(&limits) == wgpu::Status::Success) {
		caps.maxBindGroups = limits.maxBindGroups;
		caps.maxBindingsPerBindGroup = limits.maxBindingsPerBindGroup;
		caps.maxColorAttachments = limits.maxColorAttachments;
		caps.maxColorAttachmentBytesPerSample = limits.maxColorAttachmentBytesPerSample;
		caps.maxTextureDimension2D = limits.maxTextureDimension2D;
		caps.maxSampledTexturesPerShaderStage = limits.maxSampledTexturesPerShaderStage;
		caps.maxStorageBuffersPerShaderStage = limits.maxStorageBuffersPerShaderStage;
		caps.maxVertexBuffers = limits.maxVertexBuffers;
		caps.maxStorageBufferBindingSize = limits.maxStorageBufferBindingSize;
		caps.maxBufferSize = limits.maxBufferSize;
		caps.coreLimits = coreLimitsSatisfied(limits);
	}
	return caps;
}

void Capabilities::log(const char* logger) const {
	EOS_LOG_INFO(
		logger,
		"device caps: bc={} etc2={} astc={} ts={} f16={} indirect-first-instance={} core={}",
		textureCompressionBC,
		textureCompressionETC2,
		textureCompressionASTC,
		timestampQuery,
		shaderF16,
		indirectFirstInstance,
		coreFeaturesAndLimits);
	EOS_LOG_INFO(
		logger,
		"device limits: bind-groups={} color-attachment-bytes={} tex2d={} storage-binding={} "
		"buffer={} core-floor={}",
		maxBindGroups,
		maxColorAttachmentBytesPerSample,
		maxTextureDimension2D,
		maxStorageBufferBindingSize,
		maxBufferSize,
		coreLimits);
}

} // namespace eos::gpu
