#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/context.h"
#include "eos/render/renderer.h"
#include "eos/render/scene_extractor.h"
#include "eos/world/scene.h"

namespace eos::samples {

[[nodiscard]] bool parseI32Arg(std::string_view text, int32_t& out);
[[nodiscard]] bool parseU32Arg(std::string_view text, uint32_t& out);
[[nodiscard]] bool parseFloatArg(std::string_view text, float& out);

struct HeadlessStatsExpectation {
	int32_t prepassDraws = -1;
	int32_t prepassInstances = -1;
	int32_t forwardDraws = -1;
	int32_t forwardInstances = -1;
	int32_t shadowInstances = -1;
};

// Shared native headless runner plumbing: GPU context/target creation,
// renderer config/init, pipeline-ready polling, render submission, PNG capture
// and stats/device-error checks. Samples keep only argument parsing and scene
// construction.
class HeadlessHarness {
public:
	HeadlessHarness(
		std::string_view appName,
		uint32_t width,
		uint32_t height,
		bool disableTimestampQuantization = false);
	~HeadlessHarness();
	HeadlessHarness(const HeadlessHarness&) = delete;
	HeadlessHarness& operator=(const HeadlessHarness&) = delete;

	[[nodiscard]] Result<void> initialize();
	[[nodiscard]] Result<void> initializeRenderer(const eos::render::RendererConfig& config = {});
	[[nodiscard]] Result<void> prepare(eos::world::Scene& scene);
	[[nodiscard]] Result<void>
	waitReady(std::string_view label, std::chrono::seconds timeout = std::chrono::seconds(20));
	[[nodiscard]] Result<void> waitReady(
		std::string_view label,
		const eos::render::View& view,
		std::chrono::seconds timeout = std::chrono::seconds(20));
	[[nodiscard]] Result<void> render(eos::world::Scene& scene, const eos::render::View& view);
	[[nodiscard]] Result<void> checkStats(const HeadlessStatsExpectation& expected, std::string_view label) const;
	[[nodiscard]] Result<void> checkDeviceErrors() const;
	[[nodiscard]] Result<std::vector<uint8_t>> capturePng();
	[[nodiscard]] Result<void> captureToFile(std::string_view path);
	[[nodiscard]] Result<void> writePng(std::string_view path, std::span<const uint8_t> png) const;
	void logStats(std::string_view logger) const;

	[[nodiscard]] eos::gpu::Context& context() noexcept { return context_; }
	[[nodiscard]] const eos::gpu::Context& context() const noexcept { return context_; }
	[[nodiscard]] eos::render::Renderer& renderer() noexcept { return renderer_; }
	[[nodiscard]] const eos::render::Renderer& renderer() const noexcept { return renderer_; }
	[[nodiscard]] const wgpu::Texture& target() const noexcept { return target_; }
	[[nodiscard]] const wgpu::TextureView& targetView() const noexcept { return targetView_; }
	[[nodiscard]] uint32_t width() const noexcept { return width_; }
	[[nodiscard]] uint32_t height() const noexcept { return height_; }

private:
	std::string_view appName_;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	wgpu::Instance instance_;
	eos::gpu::Context context_;
	wgpu::Texture target_;
	wgpu::TextureView targetView_;
	bool contextInitialized_ = false;
	bool rendererInitialized_ = false;
	bool disableTimestampQuantization_ = false;
	eos::render::Renderer renderer_;
};

} // namespace eos::samples
