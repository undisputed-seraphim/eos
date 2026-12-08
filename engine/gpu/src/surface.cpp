#include "eos/gpu/surface.h"

#include <cstdio>
#include <optional>

#include "eos/core/log.h"
#include "eos/gpu/context.h"

namespace eos::gpu {
namespace {

constexpr const char* kLogger = "eos.gpu.surface";

[[nodiscard]] std::optional<wgpu::TextureFormat> chooseFormat(const wgpu::SurfaceCapabilities& caps) {
	const auto available = [&](wgpu::TextureFormat format) {
		for (size_t i = 0; i < caps.formatCount; ++i) {
			if (caps.formats[i] == format) {
				return true;
			}
		}
		return false;
	};

	// Prefer the 8-bit canvas formats. The first advertised format is not
	// always one: it can be RGBA16Float or RGB10A2Unorm, and writing sRGB-
	// encoded output into a float swapchain is interpreted as linear scRGB on
	// Windows.
#if defined(__EMSCRIPTEN__)
	for (wgpu::TextureFormat preferred : {wgpu::TextureFormat::RGBA8Unorm, wgpu::TextureFormat::BGRA8Unorm}) {
#else
	for (wgpu::TextureFormat preferred : {wgpu::TextureFormat::BGRA8Unorm, wgpu::TextureFormat::RGBA8Unorm}) {
#endif
		if (available(preferred) && !isSrgbFormat(preferred)) {
			return preferred;
		}
	}

	// Fall back to the platform's first non-sRGB format, then any non-sRGB one.
	if (caps.formatCount > 0 && !isSrgbFormat(caps.formats[0])) {
		return caps.formats[0];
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
	EOS_LOG_DEBUG(
		kLogger, "surface capabilities: usages={} formats={}", static_cast<uint64_t>(caps.usages), caps.formatCount);
	if (caps.usages == wgpu::TextureUsage::None) {
		// emdawnwebgpu currently leaves the usage flags empty for canvas surfaces.
		// Every WebGPU canvas supports render attachments, so proceed.
		EOS_LOG_DEBUG(kLogger, "surface usages unavailable; assuming render attachment");
	} else if (!(caps.usages & wgpu::TextureUsage::RenderAttachment)) {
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
	needsReconfigure_ = false;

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
	needsReconfigure_ = false;
}

void Surface::reset(wgpu::Surface surface) {
	unconfigure();
	surface_ = std::move(surface);
	format_ = wgpu::TextureFormat::Undefined;
	width_ = 0;
	height_ = 0;
}

SurfaceResult Surface::acquire() {
	if (!configured_) {
		return std::unexpected(SurfaceError{SurfaceStatus::Outdated, "surface is not configured"});
	}
	wgpu::SurfaceTexture current{};
	surface_.GetCurrentTexture(&current);
	switch (current.status) {
	case wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal:
		break;
	case wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal:
		needsReconfigure_ = true;
		break;
	case wgpu::SurfaceGetCurrentTextureStatus::Outdated:
		return std::unexpected(SurfaceError{SurfaceStatus::Outdated, "surface is outdated"});
	case wgpu::SurfaceGetCurrentTextureStatus::Lost:
		return std::unexpected(SurfaceError{SurfaceStatus::Lost, "surface was lost"});
	case wgpu::SurfaceGetCurrentTextureStatus::Timeout:
		return std::unexpected(SurfaceError{SurfaceStatus::Timeout, "surface acquire timed out"});
	case wgpu::SurfaceGetCurrentTextureStatus::Error:
	default:
		return std::unexpected(SurfaceError{SurfaceStatus::Error, "surface acquire failed"});
	}
	if (!current.texture) {
		return std::unexpected(SurfaceError{SurfaceStatus::Error, "surface returned no texture"});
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
