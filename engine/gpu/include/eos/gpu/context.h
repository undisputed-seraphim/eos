#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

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
		// Adapter selection can be constrained to a surface so hybrid/multi-GPU
		// systems pick a device that can actually present to it.
		wgpu::Surface compatibleSurface = nullptr;
		// Native benchmark path: disable Dawn's timestamp quantization (and allow
		// the unsafe API needed by the toggle) for GPU profiling.
		bool disableTimestampQuantization = false;
	};

	Context() = default;
	~Context();
	Context(const Context&) = delete;
	Context& operator=(const Context&) = delete;

	// Creates an instance with Dawn logging (native) wired into eos.log.
	static wgpu::Instance createInstance(std::string_view label = "eos");

	void begin(const wgpu::Instance& instance, const Options& options);
	void begin(const wgpu::Instance& instance) { begin(instance, Options{}); }

	// Releases the device, queue and adapter. Release external holders of those
	// handles (renderers, surface configurations, application-owned devices)
	// before reset()/destruction: device error/lost callbacks carry a raw
	// pointer into the context's retired callback state.
	void reset();

	// Native only: pump Dawn callbacks. Safe to call on the web (no-op).
	void poll();

	// Native only: poll until ready/failed or the timeout expires.
	bool wait(std::chrono::milliseconds timeout = std::chrono::seconds(30));

	[[nodiscard]] ContextState state() const noexcept { return state_; }
	[[nodiscard]] bool ready() const noexcept { return state_ == ContextState::Ready; }
	[[nodiscard]] bool failed() const noexcept { return state_ == ContextState::Failed; }
	[[nodiscard]] const std::optional<Error>& error() const noexcept { return error_; }

	[[nodiscard]] const wgpu::Instance& instance() const noexcept { return instance_; }
	[[nodiscard]] const wgpu::Adapter& adapter() const noexcept { return adapter_; }
	[[nodiscard]] const wgpu::Device& device() const noexcept { return device_; }
	[[nodiscard]] const wgpu::Queue& queue() const noexcept { return queue_; }
	[[nodiscard]] const Capabilities& capabilities() const noexcept { return capabilities_; }
	[[nodiscard]] uint32_t errorCount() const noexcept { return errorCount_.load(std::memory_order_relaxed); }

private:
	// Shared with every pending adapter/device request and wired into the device
	// as callback userdata. reset() marks the current state dead and retires it
	// instead of freeing it, so a callback queued before reset() always finds
	// valid memory and becomes a no-op.
	struct CallbackState;

	void requestAdapter();
	bool tryFallbackBackend(std::string_view reason);
	void requestDevice();
	void fail(std::string_view what, std::string_view detail);
	void onAdapterReady(wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message);
	void onDeviceReady(wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message);

	static void
	onUncapturedError(const wgpu::Device& device, wgpu::ErrorType type, wgpu::StringView message, CallbackState* state);
	static void onDeviceLost(
		const wgpu::Device& device,
		wgpu::DeviceLostReason reason,
		wgpu::StringView message,
		CallbackState* state);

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
	std::atomic<uint32_t> errorCount_{0};

	std::shared_ptr<CallbackState> callbacks_;
	std::vector<std::shared_ptr<CallbackState>> retiredCallbacks_;
};

} // namespace eos::gpu
