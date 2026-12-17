#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/gpu/stats.h"
#include "eos/render/frame_data.h"
#include "eos/render/frame_graph.h"
#include "eos/render/shadow.h"

namespace eos::gpu {
class UploadRing;
}

namespace eos::render {

class DrawRecorder;
struct Batch;
struct DrawListEntry;

// Owns the cascaded shadow-map resources, caster list/reach input, packed view
// and shadow pass parameters, and the shadow frame-graph pass inputs.
class ShadowSystem {
public:
	[[nodiscard]] Result<void>
	initialize(wgpu::Device device, wgpu::BindGroupLayout viewLayout, wgpu::Buffer viewBuffer);
	void release() noexcept;

	// Clears the per-frame caster list. Call once per view before collectCasters.
	void beginFrame() noexcept;
	void collectCasters(std::span<const DrawListEntry> entries, bool shadows);
	[[nodiscard]] std::span<const eos::math::AABB> casterBounds() const noexcept { return casterBounds_; }

	// Fits cascades from the collected casters, packs ViewParams and all PassParams
	// slots (0-3 view passes, 4-7 shadow cascades) and uploads them through the
	// upload ring.
	[[nodiscard]] Result<void> update(
		eos::gpu::UploadRing& upload,
		wgpu::Buffer viewBuffer,
		wgpu::Buffer passParamsBuffer,
		std::span<const uint32_t> passParamsOffsets,
		const eos::world::Camera& camera,
		const eos::world::DirectionalLight& light,
		float ambientFraction,
		float aspect,
		uint32_t width,
		uint32_t height,
		bool shadows);

	// Declares the four cascade passes with an explicit write edge on the
	// imported CSM array resource.
	[[nodiscard]] Result<void> addPasses(
		FrameGraph& graph,
		FrameTextureHandle csm,
		wgpu::BindGroup passParamsBindGroup,
		std::span<const uint32_t> passParamsOffsets,
		wgpu::BindGroup objectBindGroup,
		std::span<const Batch> batches,
		DrawRecorder* drawRecorder,
		eos::gpu::FrameStats* stats);

	[[nodiscard]] wgpu::Texture arrayTexture() const noexcept { return shadowTexture_; }
	[[nodiscard]] wgpu::TextureView arrayView() const noexcept { return shadowArrayView_; }
	[[nodiscard]] wgpu::Sampler sampler() const noexcept { return shadowSampler_; }
	[[nodiscard]] const ShadowCascades& cascades() const noexcept { return cascades_; }
	[[nodiscard]] bool initialized() const noexcept { return static_cast<bool>(shadowTexture_); }

private:
	wgpu::Device device_;
	wgpu::Texture shadowTexture_;
	wgpu::TextureView shadowArrayView_;
	std::array<wgpu::TextureView, kShadowCascadeCount> shadowCascadeViews_{};
	wgpu::Texture shadowPlaceholderTexture_;
	wgpu::TextureView shadowPlaceholderView_;
	wgpu::Sampler shadowSampler_;
	wgpu::BindGroup shadowCastingBindGroup_;
	std::vector<eos::math::AABB> casterBounds_;
	ShadowCascades cascades_;
};

} // namespace eos::render
