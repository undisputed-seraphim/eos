#include "headless.h"

#include <charconv>
#include <fstream>
#include <thread>

#include "capture.h"
#include "depth_path.h"
#include "eos/core/log.h"

namespace eos::samples {

bool parseI32Arg(std::string_view text, int32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseU32Arg(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseFloatArg(std::string_view text, float& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

HeadlessHarness::HeadlessHarness(
	std::string_view appName,
	uint32_t width,
	uint32_t height,
	bool disableTimestampQuantization)
	: appName_(appName)
	, width_(width)
	, height_(height)
	, disableTimestampQuantization_(disableTimestampQuantization) {}

HeadlessHarness::~HeadlessHarness() {
	if (rendererInitialized_)
		renderer_.shutdown();
}

Result<void> HeadlessHarness::initialize() {
	instance_ = eos::gpu::Context::createInstance(std::string(appName_));
	eos::gpu::Context::Options options;
	options.disableTimestampQuantization = disableTimestampQuantization_;
	context_.begin(instance_, options);
	context_.wait();
	if (!context_.ready()) {
		const std::string message = context_.error() ? context_.error()->message : std::string("unknown error");
		return makeError("gpu context failed: " + message, "eos.samples.headless");
	}
	contextInitialized_ = true;
	wgpu::TextureDescriptor descriptor{};
	descriptor.label = "headless output";
	descriptor.size = {width_, height_, 1};
	descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	descriptor.usage = static_cast<wgpu::TextureUsage>(
		static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
		static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
	target_ = context_.device().CreateTexture(&descriptor);
	if (!target_)
		return makeError("failed to create headless target", "eos.samples.headless");
	targetView_ = target_.CreateView();
	return {};
}

Result<void> HeadlessHarness::initializeRenderer(const eos::render::RendererConfig& config) {
	if (!contextInitialized_)
		return makeError("headless harness is not initialized", "eos.samples.headless");
	if (auto result = renderer_.initialize(context_, config); !result)
		return makeError("renderer init failed: " + result.error().message, result.error().code);
	rendererInitialized_ = true;
	if (!verifyDepthPath(context_, renderer_))
		return makeError("depth path verification failed", "eos.samples.headless");
	return {};
}

Result<void> HeadlessHarness::prepare(eos::world::Scene& scene) {
	if (!rendererInitialized_)
		return makeError("renderer is not initialized", "eos.samples.headless");
	if (auto result = renderer_.prepare(scene, wgpu::TextureFormat::RGBA8Unorm); !result)
		return makeError("renderer prepare failed: " + result.error().message, result.error().code);
	return {};
}

Result<void> HeadlessHarness::waitReady(std::string_view label, std::chrono::seconds timeout) {
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	while (!renderer_.ready(wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < deadline) {
		context_.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!renderer_.ready(wgpu::TextureFormat::RGBA8Unorm))
		return makeError(std::string(label) + " pipelines did not become ready", "eos.samples.headless");
	return {};
}

Result<void>
HeadlessHarness::waitReady(std::string_view label, const eos::render::View& view, std::chrono::seconds timeout) {
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	while (!renderer_.ready(view, wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < deadline) {
		context_.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!renderer_.ready(view, wgpu::TextureFormat::RGBA8Unorm))
		return makeError(std::string(label) + " pipelines did not become ready", "eos.samples.headless");
	return {};
}

Result<void> HeadlessHarness::render(eos::world::Scene& scene, const eos::render::View& view) {
	if (!rendererInitialized_)
		return makeError("renderer is not initialized", "eos.samples.headless");
	renderer_.beginFrame();
	if (auto result = renderer_.render(scene, view, targetView_, wgpu::TextureFormat::RGBA8Unorm, width_, height_);
		!result) {
		return makeError("render failed: " + result.error().message, result.error().code);
	}
	return {};
}

Result<void> HeadlessHarness::checkStats(const HeadlessStatsExpectation& expected, std::string_view label) const {
	const eos::gpu::FrameStats& stats = renderer_.stats();
	const auto check = [&](int32_t expectedValue, uint32_t actual, const char* name) -> Result<void> {
		if (expectedValue >= 0 && static_cast<int32_t>(actual) != expectedValue) {
			return makeError(
				std::string(label) + " " + name + " mismatch: actual=" + std::to_string(actual) +
					" expected=" + std::to_string(expectedValue),
				"eos.samples.headless");
		}
		return {};
	};
	if (auto result = check(expected.prepassDraws, stats.prepassDraws, "prepass draw count"); !result)
		return result;
	if (auto result = check(expected.prepassInstances, stats.prepassInstances, "prepass instance count"); !result)
		return result;
	if (auto result = check(expected.forwardDraws, stats.forwardDraws, "forward draw count"); !result)
		return result;
	if (auto result = check(expected.forwardInstances, stats.forwardInstances, "forward instance count"); !result)
		return result;
	if (auto result = check(expected.shadowInstances, stats.shadowInstances, "shadow instance count"); !result)
		return result;
	return {};
}

Result<void> HeadlessHarness::checkDeviceErrors() const {
	if (context_.errorCount() != 0)
		return makeError(
			"WebGPU reported " + std::to_string(context_.errorCount()) + " error(s)", "eos.samples.headless");
	return {};
}

Result<std::vector<uint8_t>> HeadlessHarness::capturePng() {
	std::vector<uint8_t> png;
	bool done = false;
	captureToPng(context_.device(), context_.queue(), target_, width_, height_, [&](std::vector<uint8_t> bytes) {
		png = std::move(bytes);
		done = true;
	});
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!done && std::chrono::steady_clock::now() < deadline) {
		context_.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!done || png.empty())
		return makeError("readback failed", "eos.samples.headless");
	return png;
}

Result<void> HeadlessHarness::writePng(std::string_view path, std::span<const uint8_t> png) const {
	std::ofstream file(std::string(path), std::ios::binary);
	if (!file)
		return makeError("could not open " + std::string(path), "eos.samples.headless");
	file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	if (!file)
		return makeError("failed to write " + std::string(path), "eos.samples.headless");
	std::printf("wrote %.*s (%ux%u)\n", static_cast<int>(path.size()), path.data(), width_, height_);
	return {};
}

Result<void> HeadlessHarness::captureToFile(std::string_view path) {
	auto captured = capturePng();
	if (!captured)
		return makeError(captured.error().message, captured.error().code);
	return writePng(path, *captured);
}

void HeadlessHarness::logStats(std::string_view logger) const {
	const std::string owned(logger);
	renderer_.stats().log(owned.c_str());
}

} // namespace eos::samples
