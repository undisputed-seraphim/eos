#include "eos/gpu/capabilities.h"

#include "eos/core/log.h"

namespace eos::gpu {
namespace {

[[nodiscard]] bool has(const wgpu::Adapter& adapter, wgpu::FeatureName feature) {
	return static_cast<bool>(adapter.HasFeature(feature));
}

} // namespace

Capabilities Capabilities::query(const wgpu::Adapter& adapter) {
	Capabilities caps;
	caps.textureCompressionBC = has(adapter, wgpu::FeatureName::TextureCompressionBC);
	caps.textureCompressionETC2 = has(adapter, wgpu::FeatureName::TextureCompressionETC2);
	caps.textureCompressionASTC = has(adapter, wgpu::FeatureName::TextureCompressionASTC);
	caps.timestampQuery = has(adapter, wgpu::FeatureName::TimestampQuery);
	caps.shaderF16 = has(adapter, wgpu::FeatureName::ShaderF16);
	caps.indirectFirstInstance = has(adapter, wgpu::FeatureName::IndirectFirstInstance);
	caps.coreFeaturesAndLimits = has(adapter, wgpu::FeatureName::CoreFeaturesAndLimits);

	wgpu::Limits limits{};
	if (adapter.GetLimits(&limits) == wgpu::Status::Success) {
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
	}

	// WebGPU Core minimums (the Vulkan 1.1 baseline). Keep this list conservative:
	// it is a hardware floor, not a feature wish list.
	constexpr uint64_t kMinStorageBinding = 128ull * 1024ull * 1024ull;
	constexpr uint64_t kMinBufferSize = 256ull * 1024ull * 1024ull;
	caps.coreLimits = caps.maxBindGroups >= 4 && caps.maxBindingsPerBindGroup >= 1000 &&
					  caps.maxColorAttachments >= 8 && caps.maxColorAttachmentBytesPerSample >= 32 &&
					  caps.maxTextureDimension2D >= 8192 && caps.maxSampledTexturesPerShaderStage >= 16 &&
					  caps.maxStorageBuffersPerShaderStage >= 8 && caps.maxVertexBuffers >= 8 &&
					  caps.maxStorageBufferBindingSize >= kMinStorageBinding && caps.maxBufferSize >= kMinBufferSize;
	return caps;
}

void Capabilities::log(const char* logger) const {
	EOS_LOG_INFO(
		logger,
		"caps: bc={} etc2={} astc={} ts={} f16={} indirect-first-instance={} core={}",
		textureCompressionBC,
		textureCompressionETC2,
		textureCompressionASTC,
		timestampQuery,
		shaderF16,
		indirectFirstInstance,
		coreFeaturesAndLimits);
	EOS_LOG_INFO(
		logger,
		"limits: bind-groups={} color-attachment-bytes={} tex2d={} storage-binding={} "
		"buffer={} core-floor={}",
		maxBindGroups,
		maxColorAttachmentBytesPerSample,
		maxTextureDimension2D,
		maxStorageBufferBindingSize,
		maxBufferSize,
		coreLimits);
}

} // namespace eos::gpu
