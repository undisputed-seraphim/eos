#pragma once

#include <cstdint>

namespace eos::render {

inline constexpr uint32_t kBloomMaxLevels = 8;

// Dual-filter bloom settings. Disabled by default so existing views keep their
// exact output; the renderer runs a down/up chain after screen-space edges and
// composites it into the resolved HDR image before the output transform.
// Intensity is normalised against the five-level 256px reference look so the
// screen-space glow radius and energy stay consistent across target sizes.
struct BloomSettings {
	bool enabled = false;
	float threshold = 1.0f;
	float knee = 0.5f;
	float intensity = 0.5f;
};

// Number of half-resolution bloom levels for a target size, derived from
// log2(min(width, height)) minus a constant and capped at kBloomMaxLevels.
// Zero means the target is too small to run the chain.
[[nodiscard]] uint32_t bloomLevelCount(uint32_t width, uint32_t height) noexcept;

// Per-view overrides only. The active camera, light and ambient environment
// live on Scene so a view cannot drift from the scene it renders.
struct View {
	uint32_t outputTransform = 1;
	// When false, shadow sampling returns fully lit and casters are skipped.
	bool shadows = true;
	// Maximum camera distance drawn by this view. Zero means unlimited (the
	// camera projection is infinite reverse-Z).
	float drawDistance = 0.0f;
	// Optional 4x MSAA depth-only prepass for opaque forward draws. Forward
	// then tests at Equal without writing depth.
	bool depthPrepass = false;
	BloomSettings bloom;
};

enum class FullscreenPassId : uint32_t {
	Output,
	EdgeMask,
	Edges,
	BloomDown,
	BloomUp,
	Count,
};

inline constexpr size_t kFullscreenPassCount = static_cast<size_t>(FullscreenPassId::Count);

} // namespace eos::render
