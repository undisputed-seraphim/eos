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
#include "gltf_scene.h"
#include "sample_content.h"

#ifndef EOS_DEFAULT_MODEL
#define EOS_DEFAULT_MODEL "tests/assets/DamagedHelmet/DamagedHelmet.gltf"
#endif

namespace {

struct Options {
	std::string model = EOS_DEFAULT_MODEL;
	std::string output = "gltf_viewer.png";
	uint32_t width = 512;
	uint32_t height = 512;
	float ev100 = 14.0f;
	float animationTime = -1.0f;
	uint32_t tonemap = 1;
	bool reloadMaterial = false;
	std::string reloadMaterialPath = EOS_MATERIAL_JSON;
	int32_t expectPrepassDraws = -1;
	int32_t expectPrepassInstances = -1;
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
			if (!parseFloat(argv[++i], options.ev100))
				return false;
		} else if (arg == "--animation-time" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.animationTime))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.tonemap))
				return false;
		} else if (arg == "--reload-material") {
			options.reloadMaterial = true;
		} else if (arg == "--reload-material-path" && i + 1 < argc) {
			options.reloadMaterial = true;
			options.reloadMaterialPath = argv[++i];
		} else if (arg == "--expect-prepass-draws" && i + 1 < argc) {
			if (!parseI32(argv[++i], options.expectPrepassDraws))
				return false;
		} else if (arg == "--expect-prepass-instances" && i + 1 < argc) {
			if (!parseI32(argv[++i], options.expectPrepassInstances))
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
			"usage: eos_gltf_viewer_headless [--model FILE] [--output FILE] "
			"[--width N] [--height N] [--ev EV100] [--tonemap N] "
			"[--reload-material] [--reload-material-path FILE] "
			"[--expect-prepass-draws N] [--expect-prepass-instances N]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	auto asset = eos::assets::loadGltf(options.model);
	if (!asset) {
		std::fprintf(stderr, "glTF load failed: %s\n", asset.error().message.c_str());
		return 1;
	}
	if (asset->nodes.empty() || asset->meshes.empty()) {
		std::fprintf(stderr, "glTF has no renderable mesh\n");
		return 1;
	}

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-gltf-viewer");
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

	auto built = eos::samples::buildGltfScene(renderer, *asset, options.ev100, options.animationTime);
	if (!built) {
		std::fprintf(stderr, "glTF scene setup failed: %s\n", built.error().message.c_str());
		return 1;
	}
	eos::render::View renderView = built->view;
	renderView.outputTransform = options.tonemap;

	if (auto result = renderer.prepare(built->scene, wgpu::TextureFormat::RGBA8Unorm); !result) {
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
			built->scene, renderView, targetView, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
		!result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (options.reloadMaterial) {
		if (auto result = renderer.reloadMaterialPackFromFile(options.reloadMaterialPath); !result) {
			std::fprintf(stderr, "material reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const auto reloadDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
		while (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < reloadDeadline) {
			context.poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		if (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm)) {
			std::fprintf(stderr, "reloaded pipeline did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(
				built->scene, renderView, targetView, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
			!result) {
			std::fprintf(stderr, "render after reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
	}
	renderer.stats().log("eos.samples.gltf_viewer");
	if (options.expectPrepassDraws >= 0 &&
		static_cast<int32_t>(renderer.stats().prepassDraws) != options.expectPrepassDraws) {
		std::fprintf(
			stderr,
			"prepass draw count mismatch: actual=%u expected=%d\n",
			renderer.stats().prepassDraws,
			options.expectPrepassDraws);
		return 1;
	}
	if (options.expectPrepassInstances >= 0 &&
		static_cast<int32_t>(renderer.stats().prepassInstances) != options.expectPrepassInstances) {
		std::fprintf(
			stderr,
			"prepass instance count mismatch: actual=%u expected=%d\n",
			renderer.stats().prepassInstances,
			options.expectPrepassInstances);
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
	if (!file) {
		std::fprintf(stderr, "could not open %s\n", options.output.c_str());
		return 1;
	}
	file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	if (!file) {
		std::fprintf(stderr, "failed to write %s\n", options.output.c_str());
		return 1;
	}

	std::printf(
		"wrote %s (%ux%u, %zu meshes)\n", options.output.c_str(), options.width, options.height, asset->meshes.size());
	return 0;
}
