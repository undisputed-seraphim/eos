#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "depth_path.h"
#include "eos/assets/gltf.h"
#include "eos/core/log.h"
#include "eos/gpu/context.h"
#include "eos/render/renderer.h"
#include "sample_content.h"
#include "vrm_scene.h"

#ifndef EOS_DEFAULT_VRM
#define EOS_DEFAULT_VRM "tests/assets/Seed-san/vrm/Seed-san.vrm"
#endif

namespace {

struct Options {
	std::string model = EOS_DEFAULT_VRM;
	std::string output = "vrm_viewer.png";
	uint32_t width = 512;
	uint32_t height = 512;
	eos::samples::VrmViewerOptions viewer;
	int32_t expectForwardDraws = -1;
	int32_t expectPrepassDraws = -1;
	int32_t expectShadowInstances = -1;
};

bool parseI32(std::string_view text, int32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseU32(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseFloat(std::string_view text, float& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--model" && i + 1 < argc) {
			options.model = argv[++i];
		} else if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.height))
				return false;
		} else if (arg == "--ev" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.ev100))
				return false;
		} else if (arg == "--illuminance" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.illuminance))
				return false;
		} else if (arg == "--ambient-fraction" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.ambientFraction))
				return false;
		} else if (arg == "--light-yaw" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.lightYaw))
				return false;
		} else if (arg == "--light-pitch" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.lightPitch))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.viewer.outputTransform))
				return false;
		} else if (arg == "--camera-yaw" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.cameraYaw))
				return false;
		} else if (arg == "--spring-steps" && i + 1 < argc) {
			if (!parseI32(argv[++i], options.viewer.springSteps))
				return false;
		} else if (arg == "--animation-time" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.animationTime))
				return false;
		} else if (arg == "--animation-index" && i + 1 < argc) {
			uint32_t index = 0;
			if (!parseU32(argv[++i], index))
				return false;
			options.viewer.animationIndex = index;
		} else if (arg == "--no-outline") {
			options.viewer.outlines = false;
		} else if (arg == "--no-shadow") {
			options.viewer.shadows = false;
		} else if (arg == "--edges") {
			options.viewer.edges = true;
		} else if (arg == "--expect-forward-draws" && i + 1 < argc) {
			if (!parseI32(argv[++i], options.expectForwardDraws))
				return false;
		} else if (arg == "--expect-prepass-draws" && i + 1 < argc) {
			if (!parseI32(argv[++i], options.expectPrepassDraws))
				return false;
		} else if (arg == "--expect-shadow-instances" && i + 1 < argc) {
			if (!parseI32(argv[++i], options.expectShadowInstances))
				return false;
		} else {
			std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(arg.size()), arg.data());
			return false;
		}
	}
	return options.width > 0 && options.height > 0;
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parseArgs(argc, argv, options)) {
		std::fprintf(
			stderr,
			"usage: eos_vrm_viewer_headless [--model FILE] [--output FILE] "
			"[--width N] [--height N] [--ev EV100] [--illuminance F] "
			"[--ambient-fraction F] [--light-yaw F] [--light-pitch F] [--camera-yaw F] [--tonemap N] "
			"[--animation-time SECONDS] [--animation-index N] [--spring-steps N] [--no-outline] [--no-shadow] "
			"[--edges]\n");
		return 2;
	}
	eos::log::initFromEnvironment();

	auto asset = eos::assets::loadGltf(options.model);
	if (!asset) {
		std::fprintf(stderr, "VRM load failed: %s\n", asset.error().message.c_str());
		return 1;
	}
	if (asset->nodes.empty() || asset->meshes.empty()) {
		std::fprintf(stderr, "VRM has no renderable mesh\n");
		return 1;
	}

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-vrm-viewer");
	eos::gpu::Context context;
	context.begin(instance);
	context.wait();
	if (!context.ready()) {
		std::fprintf(
			stderr, "gpu context failed: %s\n", context.error() ? context.error()->message.c_str() : "unknown error");
		return 1;
	}

	wgpu::TextureDescriptor targetDescriptor{};
	targetDescriptor.label = "headless output";
	targetDescriptor.size = {options.width, options.height, 1};
	targetDescriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	targetDescriptor.usage = static_cast<wgpu::TextureUsage>(
		static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
		static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
	wgpu::Texture target = context.device().CreateTexture(&targetDescriptor);
	wgpu::TextureView targetView = target.CreateView();

	const eos::samples::MaterialAssets assets = eos::samples::materialAssets();
	eos::render::RendererConfig config;
	for (const eos::samples::MaterialPack& pack : assets.materialPacks)
		config.materialPacks.push_back({std::string(pack.name), pack.json});
	config.outputJson = assets.outputJson;
	config.prepassJson = assets.prepassJson;
	config.shadowJson = assets.shadowJson;
	config.edgeJson = assets.edgeJson;
	config.edgeMaskJson = assets.edgeMaskJson;
	eos::render::Renderer renderer;
	if (auto result = renderer.initialize(context, config); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!eos::samples::verifyDepthPath(context, renderer))
		return 1;

	auto built = eos::samples::buildVrmViewerScene(renderer, *asset, options.viewer);
	if (!built) {
		std::fprintf(stderr, "VRM scene setup failed: %s\n", built.error().message.c_str());
		return 1;
	}
	eos::render::View renderView = built->gltf.view;

	if (auto result = renderer.prepare(built->gltf.scene, wgpu::TextureFormat::RGBA8Unorm); !result) {
		std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
		return 1;
	}
	const auto pipelineDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < pipelineDeadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm)) {
		std::fprintf(stderr, "pipelines did not become ready\n");
		return 1;
	}
	if (auto result = renderer.render(
			built->gltf.scene, renderView, targetView, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
		!result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.stats().log("eos.samples.vrm_viewer");
	if (options.expectPrepassDraws >= 0 &&
		static_cast<int32_t>(renderer.stats().prepassDraws) != options.expectPrepassDraws) {
		std::fprintf(
			stderr,
			"prepass draw count mismatch: actual=%u expected=%d\n",
			renderer.stats().prepassDraws,
			options.expectPrepassDraws);
		return 1;
	}
	if (options.expectForwardDraws >= 0 &&
		static_cast<int32_t>(renderer.stats().forwardDraws) != options.expectForwardDraws) {
		std::fprintf(
			stderr,
			"forward draw count mismatch: actual=%u expected=%d\n",
			renderer.stats().forwardDraws,
			options.expectForwardDraws);
		return 1;
	}
	if (options.expectShadowInstances >= 0 &&
		static_cast<int32_t>(renderer.stats().shadowInstances) != options.expectShadowInstances) {
		std::fprintf(
			stderr,
			"shadow instance count mismatch: actual=%u expected=%d\n",
			renderer.stats().shadowInstances,
			options.expectShadowInstances);
		return 1;
	}
	if (context.errorCount() != 0) {
		std::fprintf(stderr, "WebGPU reported %u error(s)\n", context.errorCount());
		return 1;
	}

	std::vector<uint8_t> png;
	bool done = false;
	eos::samples::captureToPng(
		context.device(), context.queue(), target, options.width, options.height, [&](std::vector<uint8_t> bytes) {
			png = std::move(bytes);
			done = true;
		});
	const auto captureDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!done && std::chrono::steady_clock::now() < captureDeadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!done || png.empty()) {
		std::fprintf(stderr, "readback failed\n");
		return 1;
	}
	std::ofstream file(options.output, std::ios::binary);
	if (!file || !file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()))) {
		std::fprintf(stderr, "could not write %s\n", options.output.c_str());
		return 1;
	}
	const std::size_t draws = renderer.stats().forwardDraws;
	std::printf("wrote %s (%ux%u, %zu forward draws)\n", options.output.c_str(), options.width, options.height, draws);
	renderer.shutdown();
	return 0;
}
