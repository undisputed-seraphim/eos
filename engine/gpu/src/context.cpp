#include "eos/gpu/context.h"

#include <chrono>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>

#include "eos/core/log.h"

#ifndef __EMSCRIPTEN__
#include <dawn/native/DawnNative.h>
#endif

namespace eos::gpu {
namespace {

constexpr const char* kLogger = "eos.gpu";

[[nodiscard]] std::string_view viewOf(wgpu::StringView text) noexcept {
	if (!text.data) {
		return {};
	}
	if (text.length == WGPU_STRLEN) {
		return std::string_view(text.data);
	}
	return std::string_view(text.data, text.length);
}

#ifndef __EMSCRIPTEN__
void logDawn(wgpu::LoggingType type, wgpu::StringView message) noexcept {
	const std::string_view text = viewOf(message);
	switch (type) {
	case wgpu::LoggingType::Verbose:
		EOS_LOG_TRACE("eos.gpu.dawn", "{}", text);
		break;
	case wgpu::LoggingType::Info:
		EOS_LOG_INFO("eos.gpu.dawn", "{}", text);
		break;
	case wgpu::LoggingType::Warning:
		EOS_LOG_WARN("eos.gpu.dawn", "{}", text);
		break;
	case wgpu::LoggingType::Error:
		EOS_LOG_ERROR("eos.gpu.dawn", "{}", text);
		break;
	}
}
#endif

} // namespace

wgpu::Instance Context::createInstance(std::string_view label) {
	wgpu::InstanceDescriptor descriptor{};
	EOS_LOG_DEBUG("eos.gpu", "creating instance {}", label);

#ifndef __EMSCRIPTEN__
	dawn::native::DawnInstanceDescriptor dawnDescriptor;
	dawnDescriptor.SetLoggingCallback(&logDawn);
	descriptor.nextInChain = &dawnDescriptor;
#endif

	return wgpu::CreateInstance(&descriptor);
}

void Context::begin(const wgpu::Instance& instance, const Options& options) {
	if (state_ != ContextState::Idle) {
		fail("begin", "Context::begin called more than once");
		return;
	}
	instance_ = instance;
	state_ = ContextState::RequestingAdapter;

	wgpu::RequestAdapterOptions request{};
	request.powerPreference = options.powerPreference;
	request.forceFallbackAdapter = options.forceFallbackAdapter;
	// The engine targets WebGPU Core, not Compatibility mode. On Vulkan this
	// means Vulkan 1.1-class hardware; older adapters are not accepted.
	request.featureLevel = wgpu::FeatureLevel::Core;

	instance_.RequestAdapter(
		&request,
		wgpu::CallbackMode::AllowSpontaneous,
		[this](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message) {
			onAdapterReady(status, std::move(adapter), message);
		});
}

void Context::onAdapterReady(wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message) {
	if (status != wgpu::RequestAdapterStatus::Success || !adapter) {
		fail("requestAdapter", viewOf(message));
		return;
	}
	adapter_ = std::move(adapter);
	state_ = ContextState::RequestingDevice;

	wgpu::AdapterInfo info{};
	if (adapter_.GetInfo(&info) == wgpu::Status::Success) {
		EOS_LOG_INFO(kLogger, "adapter: {} ({})", viewOf(info.device), viewOf(info.description));
	}

	requestDevice();
}

void Context::requestDevice() {
	wgpu::DeviceDescriptor descriptor{};
	descriptor.label = "eos device";
	descriptor.SetUncapturedErrorCallback(&Context::onUncapturedError, this);
	descriptor.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous, &Context::onDeviceLost, this);

	adapter_.RequestDevice(
		&descriptor,
		wgpu::CallbackMode::AllowSpontaneous,
		[this](wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message) {
			onDeviceReady(status, std::move(device), message);
		});
}

void Context::onDeviceReady(wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message) {
	if (status != wgpu::RequestDeviceStatus::Success || !device) {
		fail("requestDevice", viewOf(message));
		return;
	}
	device_ = std::move(device);
	queue_ = device_.GetQueue();
	capabilities_ = Capabilities::query(adapter_);
	capabilities_.log(kLogger);

	if (!capabilities_.coreLimits) {
		fail("adapter", "does not meet the WebGPU Core minimum limits (Vulkan 1.1+ required)");
		return;
	}

	state_ = ContextState::Ready;
}

void Context::poll() {
#ifndef __EMSCRIPTEN__
	if (instance_) {
		instance_.ProcessEvents();
	}
#endif
}

void Context::wait() {
#ifndef __EMSCRIPTEN__
	while (!ready() && !failed()) {
		poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
#endif
}

void Context::fail(std::string_view what, std::string_view detail) {
	state_ = ContextState::Failed;
	std::string text(what);
	if (!detail.empty()) {
		text += ": ";
		text += detail;
	}
	error_ = Error{std::move(text), "eos.gpu"};
	EOS_LOG_ERROR(kLogger, "{}", error_->message);
}

void Context::onUncapturedError(const wgpu::Device&, wgpu::ErrorType type, wgpu::StringView message, Context* self) {
	const std::string_view text = viewOf(message);
	if (type == wgpu::ErrorType::Validation) {
		EOS_LOG_ERROR("eos.gpu.validation", "{}", text);
	} else if (type == wgpu::ErrorType::OutOfMemory) {
		EOS_LOG_ERROR("eos.gpu", "out of memory: {}", text);
		if (self) {
			self->fail("device out of memory", text);
		}
	} else {
		EOS_LOG_WARN("eos.gpu", "uncaptured error: {}", text);
	}
}

void Context::onDeviceLost(
	const wgpu::Device&,
	wgpu::DeviceLostReason reason,
	wgpu::StringView message,
	Context* self) {
	const std::string_view text = viewOf(message);
	if (reason == wgpu::DeviceLostReason::Destroyed) {
		EOS_LOG_DEBUG(kLogger, "device destroyed: {}", text);
		return;
	}
	EOS_LOG_ERROR(kLogger, "device lost: {}", text);
	if (self) {
		self->fail("device lost", text);
	}
}

} // namespace eos::gpu
