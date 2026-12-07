#pragma once

#include <cstdint>
#include <string>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"

namespace eos::gpu {

class Context;

struct SurfaceFrame {
	wgpu::Texture texture;
	wgpu::TextureView view;
};

enum class SurfaceStatus {
	Outdated,
	Lost,
	Timeout,
	Error,
};

struct SurfaceError {
	SurfaceStatus status = SurfaceStatus::Error;
	std::string message;
};

using SurfaceResult = std::expected<SurfaceFrame, SurfaceError>;

// Owns a wgpu::Surface and its configuration.
//
// The swapchain format is always non-sRGB: the output-transform pass encodes
// sRGB explicitly, so native and web produce identical pixels.
class Surface {
public:
	Surface() = default;
	~Surface() = default;
	Surface(const Surface&) = delete;
	Surface& operator=(const Surface&) = delete;
	Surface(Surface&&) noexcept = default;
	Surface& operator=(Surface&&) noexcept = default;

	static Result<Surface> create(wgpu::Instance instance, wgpu::Surface surface);

	Result<void> configure(const Context& context, uint32_t width, uint32_t height);
	void unconfigure();

	// Android can destroy the native window while the app is backgrounded. The
	// device survives; only the surface/configuration is rebuilt.
	void suspend() { unconfigure(); }
	Result<void> resume(const Context& context, uint32_t width, uint32_t height) {
		return configure(context, width, height);
	}
	void reset(wgpu::Surface surface);

	// Outdated and lost surfaces should be reconfigured; timeouts should skip the
	// frame. The status is an enum so callers do not branch on error strings.
	SurfaceResult acquire();
	Result<void> present();

	[[nodiscard]] bool configured() const noexcept { return configured_; }
	[[nodiscard]] bool needsReconfigure() const noexcept { return needsReconfigure_; }
	[[nodiscard]] wgpu::TextureFormat format() const noexcept { return format_; }
	[[nodiscard]] uint32_t width() const noexcept { return width_; }
	[[nodiscard]] uint32_t height() const noexcept { return height_; }
	[[nodiscard]] const wgpu::Surface& handle() const noexcept { return surface_; }

private:
	wgpu::Surface surface_;
	wgpu::TextureFormat format_ = wgpu::TextureFormat::Undefined;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	bool configured_ = false;
	bool needsReconfigure_ = false;
};

[[nodiscard]] bool isSrgbFormat(wgpu::TextureFormat format) noexcept;

} // namespace eos::gpu
