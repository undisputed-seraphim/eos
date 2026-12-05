#include "eos/gpu/surface.h"

#include <cstdio>
#include <optional>

#include "eos/core/log.h"
#include "eos/gpu/context.h"

namespace eos::gpu {
namespace {

constexpr const char* kLogger = "eos.gpu.surface";

[[nodiscard]] uint64_t usageBits(wgpu::TextureUsage usage) noexcept { return static_cast<uint64_t>(usage); }

[[nodiscard]] std::optional<wgpu::TextureFormat> chooseFormat(const wgpu::SurfaceCapabilities& caps) {
	const auto available = [&](wgpu::TextureFormat format) {
		for (size_t i = 0; i < caps.formatCount; ++i) {
			if (caps.formats[i] == format) {
				return true;
			}
		}
		return false;
	};

	// Prefer the canvas format the platform asks for. Chrome on Linux prefers
	// rgba8unorm while desktop Vulkan surfaces usually prefer bgra8unorm.
#if defined(__EMSCRIPTEN__)
	for (wgpu::TextureFormat preferred : {wgpu::TextureFormat::RGBA8Unorm, wgpu::TextureFormat::BGRA8Unorm}) {
#else
	for (wgpu::TextureFormat preferred : {wgpu::TextureFormat::BGRA8Unorm, wgpu::TextureFormat::RGBA8Unorm}) {
#endif
		if (available(preferred) && !isSrgbFormat(preferred)) {
			return preferred;
		}
	}
	for (size_t i = 0; i < caps.formatCount; ++i) {
		if (!isSrgbFormat(caps.formats[i])) {
			return caps.formats[i];
		}
	}
	return std::nullopt;
}

} // namespace

bool isSrgbFormat(wgpu::TextureFormat format) noexcept {
	switch (format) {
	case wgpu::TextureFormat::RGBA8UnormSrgb:
	case wgpu::TextureFormat::BGRA8UnormSrgb:
		return true;
	default:
		return false;
	}
}

Result<Surface> Surface::create(wgpu::Instance instance, wgpu::Surface surface) {
	(void)instance;
	if (!surface) {
		return makeError("could not create a WebGPU surface", "eos.gpu.surface");
	}
	Surface result;
	result.surface_ = std::move(surface);
	return result;
}

Result<void> Surface::configure(const Context& context, uint32_t width, uint32_t height) {
	if (!surface_) {
		return makeError("surface is null", "eos.gpu.surface");
	}
	if (width == 0 || height == 0) {
		return makeError("cannot configure a zero-sized surface", "eos.gpu.surface");
	}

	wgpu::SurfaceCapabilities caps{};
	if (surface_.GetCapabilities(context.adapter(), &caps) != wgpu::Status::Success) {
		return makeError("surface.GetCapabilities failed", "eos.gpu.surface");
	}
	const uint64_t surfaceUsages = usageBits(caps.usages);
	EOS_LOG_DEBUG(kLogger, "surface capabilities: usages={} formats={}", surfaceUsages, caps.formatCount);
	if (surfaceUsages == 0) {
		// emdawnwebgpu currently leaves the usage flags empty for canvas surfaces.
		// Every WebGPU canvas supports render attachments, so proceed.
		EOS_LOG_DEBUG(kLogger, "surface usages unavailable; assuming render attachment");
	} else if ((surfaceUsages & usageBits(wgpu::TextureUsage::RenderAttachment)) == 0) {
		return makeError("surface does not support render attachments", "eos.gpu.surface");
	}

	const auto chosen = chooseFormat(caps);
	if (!chosen) {
		return makeError("surface offers no non-sRGB format", "eos.gpu.surface");
	}

	const wgpu::TextureFormat chosenFormat = *chosen;
	wgpu::PresentMode presentMode = wgpu::PresentMode::Fifo;
	bool foundFifo = false;
	for (size_t i = 0; i < caps.presentModeCount; ++i) {
		if (caps.presentModes[i] == wgpu::PresentMode::Fifo) {
			foundFifo = true;
			break;
		}
	}
	if (!foundFifo && caps.presentModeCount > 0) {
		presentMode = caps.presentModes[0];
	}

	wgpu::SurfaceConfiguration config{};
	config.device = context.device();
	config.format = chosenFormat;
	config.usage = wgpu::TextureUsage::RenderAttachment;
	config.width = width;
	config.height = height;
	config.alphaMode = wgpu::CompositeAlphaMode::Auto;
	config.presentMode = presentMode;

	surface_.Configure(&config);
	format_ = chosenFormat;
	width_ = width;
	height_ = height;
	configured_ = true;

	EOS_LOG_INFO(
		kLogger,
		"configured {}x{} format={} present={}",
		width,
		height,
		static_cast<int>(format_),
		static_cast<int>(presentMode));
	return {};
}

void Surface::unconfigure() {
	if (surface_ && configured_) {
		surface_.Unconfigure();
	}
	configured_ = false;
}

void Surface::reset(wgpu::Surface surface) {
	unconfigure();
	surface_ = std::move(surface);
	format_ = wgpu::TextureFormat::Undefined;
	width_ = 0;
	height_ = 0;
}

Result<SurfaceFrame> Surface::acquire() {
	if (!configured_) {
		return makeError("surface is not configured", "surface-outdated");
	}
	wgpu::SurfaceTexture current{};
	surface_.GetCurrentTexture(&current);
	switch (current.status) {
	case wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal:
	case wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal:
		break;
	case wgpu::SurfaceGetCurrentTextureStatus::Outdated:
		return makeError("surface is outdated", "surface-outdated");
	case wgpu::SurfaceGetCurrentTextureStatus::Lost:
		return makeError("surface was lost", "surface-lost");
	case wgpu::SurfaceGetCurrentTextureStatus::Timeout:
		return makeError("surface acquire timed out", "surface-timeout");
	case wgpu::SurfaceGetCurrentTextureStatus::Error:
	default:
		return makeError("surface acquire failed", "surface-error");
	}
	if (!current.texture) {
		return makeError("surface returned no texture", "eos.gpu.surface");
	}

	SurfaceFrame frame;
	frame.texture = std::move(current.texture);
	frame.view = frame.texture.CreateView();
	return frame;
}

Result<void> Surface::present() {
	if (!configured_) {
		return makeError("surface is not configured", "eos.gpu.surface");
	}
#if defined(__EMSCRIPTEN__)
	// The browser composites the canvas at the end of the rAF callback; there is
	// no explicit present call in emdawnwebgpu (and wgpuSurfacePresent aborts).
	return {};
#else
	if (surface_.Present() != wgpu::Status::Success) {
		return makeError("surface present failed", "surface-lost");
	}
	return {};
#endif
}

} // namespace eos::gpu
