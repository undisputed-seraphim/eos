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
	void collectCasters(
		std::span<const DrawListEntry> entries,
		const ShadowCameraCull& cameraCull,
		bool shadows,
		bool cullingEnabled = true);
	[[nodiscard]] std::span<const eos::math::AABB> casterBounds() const noexcept { return casterBounds_; }
	[[nodiscard]] std::span<const uint8_t> extrusionHits() const noexcept { return extrusionHits_; }

	// Fits cascades from the collected casters. ViewDataBuilder packs the view
	// uniform and view-pass slots; the shadow system uploads only cascade slots.
	[[nodiscard]] ShadowCascades fitCascades(
		const eos::world::Camera& camera,
		const eos::world::DirectionalLight& light,
		float aspect,
		bool shadows);
	[[nodiscard]] Result<void> uploadCascadeParams(
		eos::gpu::UploadRing& upload,
		wgpu::Buffer passParamsBuffer,
		std::span<const uint32_t> passParamsOffsets,
		const eos::world::Camera& camera,
		float aspect,
		uint32_t width,
		uint32_t height,
		const ShadowCascades& cascades);

	// Declares the four cascade passes with an explicit write edge on the
	// imported CSM array resource.
	[[nodiscard]] Result<void> addPasses(
		FrameGraph& graph,
		FrameTextureHandle csm,
		wgpu::BindGroup passParamsBindGroup,
		std::span<const uint32_t> passParamsOffsets,
		wgpu::BindGroup objectBindGroup,
		std::span<const std::span<const Batch>> cascadeBatches,
		DrawRecorder* drawRecorder,
		eos::gpu::FrameStats* stats,
		FrameBufferHandle deformArena = {});
	// Commits the per-cascade clear state only after a successful submit.
	void commitPasses() noexcept;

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
	std::vector<uint8_t> extrusionHits_;
	std::array<bool, kShadowCascadeCount> cascadeDirty_{};
	std::array<bool, kShadowCascadeCount> pendingCascadeDirty_{};
	bool passesPending_ = false;
	ShadowCascades cascades_;
};

} // namespace eos::render
