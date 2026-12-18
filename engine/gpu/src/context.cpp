#include "eos/gpu/context.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "eos/core/log.h"
#include "eos/gpu/callback.h"

#ifndef __EMSCRIPTEN__
#include <dawn/native/DawnNative.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <filesystem>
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

[[nodiscard]] const char* backendName(wgpu::BackendType backend) noexcept {
	switch (backend) {
	case wgpu::BackendType::Null:
		return "null";
	case wgpu::BackendType::WebGPU:
		return "webgpu";
	case wgpu::BackendType::D3D11:
		return "d3d11";
	case wgpu::BackendType::D3D12:
		return "d3d12";
	case wgpu::BackendType::Metal:
		return "metal";
	case wgpu::BackendType::Vulkan:
		return "vulkan";
	case wgpu::BackendType::OpenGL:
		return "opengl";
	case wgpu::BackendType::OpenGLES:
		return "opengles";
	case wgpu::BackendType::Undefined:
		break;
	}
	return "default";
}

#if defined(_WIN32)
[[nodiscard]] wgpu::BackendType parseBackendName(std::string_view name) noexcept {
	if (name == "vulkan" || name == "vk") {
		return wgpu::BackendType::Vulkan;
	}
	if (name == "d3d12") {
		return wgpu::BackendType::D3D12;
	}
	if (name == "d3d11") {
		return wgpu::BackendType::D3D11;
	}
	if (name == "metal") {
		return wgpu::BackendType::Metal;
	}
	if (name == "opengl" || name == "gl") {
		return wgpu::BackendType::OpenGL;
	}
	if (name == "opengles" || name == "gles") {
		return wgpu::BackendType::OpenGLES;
	}
	if (name == "null") {
		return wgpu::BackendType::Null;
	}
	return wgpu::BackendType::Undefined;
}

#endif

// The prebuilt Dawn package is linked on Windows with both D3D12 and Vulkan.
// Prefer Vulkan by default: Tint emits SPIR-V directly, so no runtime HLSL
// compiler (DXC/FXC) has to be deployed next to the executable.
[[nodiscard]] wgpu::BackendType defaultBackend() noexcept {
#if defined(_WIN32)
#if defined(EOS_GPU_BACKEND_DEFAULT)
	const std::string_view configured = EOS_GPU_BACKEND_DEFAULT;
	if (configured == "default") {
		return wgpu::BackendType::Undefined;
	}
	const wgpu::BackendType backend = parseBackendName(configured);
	if (backend != wgpu::BackendType::Undefined) {
		return backend;
	}
#endif
	return wgpu::BackendType::Vulkan;
#else
	return wgpu::BackendType::Undefined;
#endif
}

[[nodiscard]] wgpu::BackendType resolveRequestedBackend(const Context::Options& options) {
	if (options.backend != wgpu::BackendType::Undefined) {
		return options.backend;
	}
#if defined(_WIN32)
	if (const char* value = std::getenv("EOS_GPU_BACKEND")) {
		if (std::string_view(value) != "default" && parseBackendName(value) == wgpu::BackendType::Undefined) {
			EOS_LOG_WARN(kLogger, "unknown EOS_GPU_BACKEND='{}'; using the Dawn default", value);
			return wgpu::BackendType::Undefined;
		}
		return parseBackendName(value);
	}
#endif
	return defaultBackend();
}

#if defined(_WIN32)
constexpr const char* kWindowsArchDir =
#if defined(_M_ARM64)
	"arm64";
#elif defined(_M_IX86)
	"x86";
#else
	"x64";
#endif

[[nodiscard]] std::string utf8FromWide(const wchar_t* text) {
	if (text == nullptr || *text == L'\0') {
		return {};
	}
	const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
	if (length <= 1) {
		return {};
	}
	std::string result(static_cast<size_t>(length - 1), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
	return result;
}

[[nodiscard]] std::string environmentValue(const char* name) {
	const char* value = std::getenv(name);
	return value != nullptr ? std::string(value) : std::string();
}

void addSearchPath(std::vector<std::string>& paths, std::string path) {
	if (path.empty()) {
		return;
	}
	const char last = path.back();
	if (last != '\\' && last != '/') {
		path.push_back('\\');
	}
	if (std::find(paths.begin(), paths.end(), path) == paths.end()) {
		paths.push_back(std::move(path));
	}
}

// Dawn loads its runtime DLLs from these directories. Without a fully qualified
// path its Windows loader hits ERROR_INVALID_PARAMETER (87) for bare names, so
// the system directory (vulkan-1.dll) and the Windows SDK bins (DXC/FXC) have
// to be provided explicitly.
void addInstalledWindowsSdkPaths(std::vector<std::string>& paths) {
	const std::string sdkDir = environmentValue("WindowsSdkDir");
	std::string version = environmentValue("WindowsSDKVersion");
	while (!version.empty() && (version.back() == '\\' || version.back() == '/')) {
		version.pop_back();
	}
	if (!sdkDir.empty() && !version.empty()) {
		addSearchPath(paths, sdkDir + "bin\\" + version + "\\" + kWindowsArchDir);
	}

	std::string programFiles = environmentValue("ProgramFiles(x86)");
	if (programFiles.empty()) {
		programFiles = environmentValue("ProgramFiles");
	}
	if (programFiles.empty()) {
		return;
	}

	const std::filesystem::path binDir = std::filesystem::path(programFiles) / "Windows Kits" / "10" / "bin";
	std::error_code error;
	std::vector<std::filesystem::path> versions;
	for (std::filesystem::directory_iterator it(binDir, error), end; !error && it != end; it.increment(error)) {
		if (it->is_directory(error)) {
			versions.push_back(it->path());
		}
	}
	std::sort(versions.begin(), versions.end());

	// Newest SDKs first; a few candidates are enough to find DXC.
	size_t added = 0;
	for (auto it = versions.rbegin(); it != versions.rend() && added < 3; ++it) {
		const std::filesystem::path archDir = *it / kWindowsArchDir;
		if (std::filesystem::is_directory(archDir, error)) {
			addSearchPath(paths, utf8FromWide(archDir.c_str()));
			++added;
		}
	}
}

// Additional search paths are tried before Dawn's own executable-directory
// entry, so only probe installed SDKs when the app does not ship its own DXC.
[[nodiscard]] bool hasLocalDxc() {
	wchar_t modulePath[MAX_PATH] = {};
	const DWORD length = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
	if (length == 0 || length == MAX_PATH) {
		return false;
	}
	const std::filesystem::path dir = std::filesystem::path(modulePath).parent_path();
	std::error_code error;
	return std::filesystem::exists(dir / "dxcompiler.dll", error) && std::filesystem::exists(dir / "dxil.dll", error);
}

[[nodiscard]] std::vector<std::string> windowsRuntimeSearchPaths() {
	std::vector<std::string> paths;

	wchar_t systemDir[MAX_PATH] = {};
	if (GetSystemDirectoryW(systemDir, MAX_PATH) > 0) {
		addSearchPath(paths, utf8FromWide(systemDir));
	}
	if (const std::string vulkanSdk = environmentValue("VULKAN_SDK"); !vulkanSdk.empty()) {
		addSearchPath(paths, vulkanSdk + "\\Bin");
	}
	if (const std::string dxcDir = environmentValue("EOS_DXC_DIR"); !dxcDir.empty()) {
		addSearchPath(paths, dxcDir);
	}
	if (!hasLocalDxc()) {
		addInstalledWindowsSdkPaths(paths);
	}

	return paths;
}
#endif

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

struct Context::CallbackState {
	Context* context = nullptr;
	std::atomic<bool> alive{true};
};

wgpu::Instance Context::createInstance(std::string_view label) {
	wgpu::InstanceDescriptor descriptor{};
	EOS_LOG_DEBUG("eos.gpu", "creating instance {}", label);

#ifndef __EMSCRIPTEN__
#if defined(_WIN32)
	std::vector<std::string> runtimePathStorage = windowsRuntimeSearchPaths();
	std::vector<std::string_view> runtimePaths;
	runtimePaths.reserve(runtimePathStorage.size());
	for (const std::string& path : runtimePathStorage) {
		runtimePaths.emplace_back(path);
		EOS_LOG_DEBUG(kLogger, "dawn runtime search path: {}", path);
	}
#endif

	dawn::native::DawnInstanceDescriptor dawnDescriptor;
	dawnDescriptor.SetLoggingCallback(&logDawn);
#if defined(_WIN32)
	dawnDescriptor.additionalRuntimeSearchPaths = runtimePaths;
#endif
	descriptor.nextInChain = &dawnDescriptor;
	const wgpu::InstanceFeatureName requiredFeature = wgpu::InstanceFeatureName::TimedWaitAny;
	wgpu::InstanceLimits requiredLimits{};
	requiredLimits.timedWaitAnyMaxCount = 4;
	descriptor.requiredFeatureCount = 1;
	descriptor.requiredFeatures = &requiredFeature;
	descriptor.requiredLimits = &requiredLimits;
#endif

	return wgpu::CreateInstance(&descriptor);
}

void Context::begin(const wgpu::Instance& instance, const Options& options) {
	if (state_ != ContextState::Idle) {
		EOS_LOG_ERROR(kLogger, "Context::begin called more than once");
		return;
	}
	instance_ = instance;
	options_ = options;
	fallbackAttempted_ = false;
	requestedBackend_ = resolveRequestedBackend(options);
	callbacks_ = std::make_shared<CallbackState>();
	callbacks_->context = this;
	state_ = ContextState::RequestingAdapter;
	requestAdapter();
}

Context::~Context() { reset(); }

void Context::reset() {
	// Retire the callback state before releasing the device: a device-lost
	// callback triggered by the release observes a dead state and returns.
	if (callbacks_) {
		callbacks_->alive.store(false, std::memory_order_release);
		retiredCallbacks_.push_back(std::move(callbacks_));
		callbacks_ = nullptr;
	}

	// The queue must go before the device, and external device/adapter/instance
	// holders (renderers, surface configurations) must be released by the caller
	// first: device callbacks carry a raw pointer into the retired state above.
	queue_ = nullptr;
	device_ = nullptr;
	adapter_ = nullptr;
	instance_ = nullptr;
	capabilities_ = {};
	state_ = ContextState::Idle;
	error_.reset();
	errorCount_.store(0, std::memory_order_relaxed);
	options_ = {};
	requestedBackend_ = wgpu::BackendType::Undefined;
	fallbackAttempted_ = false;
}

void Context::requestAdapter() {
	wgpu::RequestAdapterOptions request{};
	request.powerPreference = options_.powerPreference;
	request.forceFallbackAdapter = options_.forceFallbackAdapter;
	// The engine targets WebGPU Core, not Compatibility mode. On Vulkan this
	// means Vulkan 1.1-class hardware; older adapters are not accepted.
	request.featureLevel = wgpu::FeatureLevel::Core;
	request.compatibleSurface = options_.compatibleSurface;

	EOS_LOG_DEBUG(kLogger, "requesting {} adapter", backendName(requestedBackend_));
#if !defined(__EMSCRIPTEN__)
	request.backendType = requestedBackend_;
#endif

	// The lambda owns the shared state, so a request that completes after
	// reset() still has valid memory to inspect (and then ignores).
	std::shared_ptr<CallbackState> state = callbacks_;
	instance_.RequestAdapter(
		&request,
		callbackMode(),
		[state](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message) {
			if (!state->alive.load(std::memory_order_acquire))
				return;
			state->context->onAdapterReady(status, std::move(adapter), message);
		});
}

bool Context::tryFallbackBackend(std::string_view reason) {
	if (fallbackAttempted_ || requestedBackend_ == wgpu::BackendType::Undefined) {
		return false;
	}
	fallbackAttempted_ = true;
	EOS_LOG_WARN(
		kLogger,
		"{} adapter unavailable ({}); falling back to Dawn's default backend",
		backendName(requestedBackend_),
		reason);
	requestedBackend_ = wgpu::BackendType::Undefined;
	state_ = ContextState::RequestingAdapter;
	requestAdapter();
	return true;
}

void Context::onAdapterReady(wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message) {
	if (status != wgpu::RequestAdapterStatus::Success || !adapter) {
		if (tryFallbackBackend(viewOf(message))) {
			return;
		}
		fail("requestAdapter", viewOf(message));
		return;
	}
	if (!Capabilities::adapterMeetsCoreFloor(adapter)) {
		fail("adapter", "does not meet the WebGPU Core minimum limits (Vulkan 1.1+ required)");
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
	constexpr wgpu::FeatureName kWantedFeatures[] = {
		wgpu::FeatureName::TextureCompressionBC,
		wgpu::FeatureName::TextureCompressionETC2,
		wgpu::FeatureName::TextureCompressionASTC,
		wgpu::FeatureName::ShaderF16,
		wgpu::FeatureName::IndirectFirstInstance,
		wgpu::FeatureName::TimestampQuery,
		wgpu::FeatureName::Depth32FloatStencil8,
	};

	std::array<wgpu::FeatureName, std::size(kWantedFeatures)> features{};
	size_t featureCount = 0;
	for (wgpu::FeatureName feature : kWantedFeatures) {
		if (adapter_.HasFeature(feature))
			features[featureCount++] = feature;
	}

	// Raise the two limits the asset pipeline is most likely to need above the
	// WebGPU defaults. Other limits stay at the portable baseline.
	wgpu::Limits adapterLimits{};
	wgpu::Limits requiredLimits{};
	if (adapter_.GetLimits(&adapterLimits) == wgpu::Status::Success) {
		requiredLimits.maxStorageBufferBindingSize = adapterLimits.maxStorageBufferBindingSize;
		requiredLimits.maxBufferSize = adapterLimits.maxBufferSize;
	}

	wgpu::DeviceDescriptor descriptor{};
	descriptor.label = "eos device";
	descriptor.requiredFeatureCount = featureCount;
	descriptor.requiredFeatures = featureCount != 0 ? features.data() : nullptr;
	descriptor.requiredLimits = &requiredLimits;
	descriptor.SetUncapturedErrorCallback(&Context::onUncapturedError, callbacks_.get());
	descriptor.SetDeviceLostCallback(callbackMode(), &Context::onDeviceLost, callbacks_.get());

#if !defined(__EMSCRIPTEN__)
	wgpu::DawnTogglesDescriptor toggles;
	const char* disabledToggles[] = {"timestamp_quantization"};
	const char* enabledToggles[] = {"allow_unsafe_apis"};
	if (options_.disableTimestampQuantization) {
		toggles.disabledToggleCount = 1;
		toggles.disabledToggles = disabledToggles;
		toggles.enabledToggleCount = 1;
		toggles.enabledToggles = enabledToggles;
		descriptor.nextInChain = &toggles;
	}
#endif

	std::shared_ptr<CallbackState> state = callbacks_;
	adapter_.RequestDevice(
		&descriptor,
		callbackMode(),
		[state](wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message) {
			if (!state->alive.load(std::memory_order_acquire))
				return;
			state->context->onDeviceReady(status, std::move(device), message);
		});
}

void Context::onDeviceReady(wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message) {
	if (status != wgpu::RequestDeviceStatus::Success || !device) {
		fail("requestDevice", viewOf(message));
		return;
	}
	device_ = std::move(device);
	queue_ = device_.GetQueue();
	capabilities_ = Capabilities::query(device_);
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

bool Context::wait(std::chrono::milliseconds timeout) {
#ifndef __EMSCRIPTEN__
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	while (!ready() && !failed() && std::chrono::steady_clock::now() < deadline) {
		poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!ready() && !failed()) {
		fail("wait", "timed out waiting for GPU initialization");
	}
	return ready();
#else
	(void)timeout;
	return ready();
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

void Context::onUncapturedError(
	const wgpu::Device&,
	wgpu::ErrorType type,
	wgpu::StringView message,
	CallbackState* state) {
	if (state == nullptr || !state->alive.load(std::memory_order_acquire))
		return;

	const std::string_view text = viewOf(message);
	Context* self = state->context;
	self->errorCount_.fetch_add(1, std::memory_order_relaxed);
	if (type == wgpu::ErrorType::Validation) {
		EOS_LOG_ERROR("eos.gpu.validation", "{}", text);
	} else if (type == wgpu::ErrorType::OutOfMemory) {
		EOS_LOG_ERROR("eos.gpu", "out of memory: {}", text);
		self->fail("device out of memory", text);
	} else {
		EOS_LOG_WARN("eos.gpu", "uncaptured error: {}", text);
	}
}

void Context::onDeviceLost(
	const wgpu::Device&,
	wgpu::DeviceLostReason reason,
	wgpu::StringView message,
	CallbackState* state) {
	if (state == nullptr || !state->alive.load(std::memory_order_acquire))
		return;

	const std::string_view text = viewOf(message);
	if (reason == wgpu::DeviceLostReason::Destroyed) {
		EOS_LOG_DEBUG(kLogger, "device destroyed: {}", text);
		return;
	}
	EOS_LOG_ERROR(kLogger, "device lost: {}", text);
	Context* self = state->context;
	self->errorCount_.fetch_add(1, std::memory_order_relaxed);
	self->fail("device lost", text);
}

} // namespace eos::gpu
