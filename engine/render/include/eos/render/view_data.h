#pragma once

#include <cstdint>
#include <span>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/render/frame_data.h"

namespace eos::gpu {
class UploadRing;
}

namespace eos::render {

// Packs per-view camera/lighting/ambient data and the view-pass parameter
// slots. Shadow cascade data is supplied by ShadowSystem.
class ViewDataBuilder {
public:
	[[nodiscard]] Result<void> update(
		eos::gpu::UploadRing& upload,
		wgpu::Buffer viewBuffer,
		wgpu::Buffer passParamsBuffer,
		std::span<const uint32_t> passParamsOffsets,
		const eos::world::Camera& camera,
		const eos::world::DirectionalLight& light,
		float ambientFraction,
		const ShadowCascades& cascades,
		uint32_t width,
		uint32_t height,
		bool shadows) const;
};

} // namespace eos::render
