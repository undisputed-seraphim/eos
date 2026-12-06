#pragma once

#include <optional>
#include <string_view>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/capabilities.h"

namespace eos::gpu {

enum class ContextState {
	Idle,
	RequestingAdapter,
	RequestingDevice,
	Ready,
	Failed,
};

// Async instance -> adapter -> device state machine.
//
// On native, call poll() from the main loop; it pumps Dawn's event queue. On the
// web, callbacks are delivered by the browser event loop and poll() is a no-op,
// so there is no WaitAny/blocking path in shared code.
class Context {
public:
	struct Options {
		wgpu::PowerPreference powerPreference = wgpu::PowerPreference::HighPerformance;
		bool forceFallbackAdapter = false;
		// Native only: request a specific Dawn backend. Undefined lets Dawn pick
		// (D3D12 on Windows, Vulkan on Linux). The Windows build defaults to
		// Vulkan; EOS_GPU_BACKEND overrides it at runtime. Ignored on the web.
		wgpu::BackendType backend = wgpu::BackendType::Undefined;
	};

	Context() = default;
	~Context() = default;
	Context(const Context&) = delete;
	Context& operator=(const Context&) = delete;

	// Creates an instance with Dawn logging (native) wired into eos.log.
	static wgpu::Instance createInstance(std::string_view label = "eos");

	void begin(const wgpu::Instance& instance, const Options& options);
	void begin(const wgpu::Instance& instance) { begin(instance, Options{}); }

	// Native only: pump Dawn callbacks. Safe to call on the web (no-op).
	void poll();

	// Native only: poll until ready/failed. Never used by the web build.
	void wait();

	[[nodiscard]] ContextState state() const noexcept { return state_; }
	[[nodiscard]] bool ready() const noexcept { return state_ == ContextState::Ready; }
	[[nodiscard]] bool failed() const noexcept { return state_ == ContextState::Failed; }
	[[nodiscard]] const std::optional<Error>& error() const noexcept { return error_; }

	[[nodiscard]] const wgpu::Adapter& adapter() const noexcept { return adapter_; }
	[[nodiscard]] const wgpu::Device& device() const noexcept { return device_; }
	[[nodiscard]] const wgpu::Queue& queue() const noexcept { return queue_; }
	[[nodiscard]] const Capabilities& capabilities() const noexcept { return capabilities_; }

private:
	void requestAdapter();
	bool tryFallbackBackend(std::string_view reason);
	void requestDevice();
	void fail(std::string_view what, std::string_view detail);
	void onAdapterReady(wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message);
	void onDeviceReady(wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message);

	static void
	onUncapturedError(const wgpu::Device& device, wgpu::ErrorType type, wgpu::StringView message, Context* self);
	static void
	onDeviceLost(const wgpu::Device& device, wgpu::DeviceLostReason reason, wgpu::StringView message, Context* self);

	Options options_{};
	wgpu::BackendType requestedBackend_ = wgpu::BackendType::Undefined;
	bool fallbackAttempted_ = false;
	wgpu::Instance instance_;
	wgpu::Adapter adapter_;
	wgpu::Device device_;
	wgpu::Queue queue_;
	Capabilities capabilities_;
	ContextState state_ = ContextState::Idle;
	std::optional<Error> error_;
};

} // namespace eos::gpu
