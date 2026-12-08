#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <thread>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "eos/core/log.h"
#include "eos/core/math.h"
#include "eos/gpu/context.h"
#include "material_renderer.h"

namespace {

struct Options {
	std::string_view output = "lit_cube.png";
	uint32_t width = 512;
	uint32_t height = 512;
	uint32_t variant = 1;
	uint32_t tonemap = 1;
	double gain = 1.0;
};

bool parseF64(std::string_view text, double& out) {
	const std::string value(text);
	char* end = nullptr;
	out = std::strtod(value.c_str(), &end);
	return end != value.c_str() && *end == '\0';
}

bool parseU32(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.height))
				return false;
		} else if (arg == "--variant" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.variant))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.tonemap))
				return false;
		} else if (arg == "--gain" && i + 1 < argc) {
			if (!parseF64(argv[++i], options.gain))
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
			"usage: eos_lit_cube_headless [--output FILE] [--width N] [--height N] "
			"[--variant N] [--tonemap N] [--gain F]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-lit-cube");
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
	wgpu::TextureView view = target.CreateView();

	eos::samples::MaterialRenderer renderer;
	if (auto result = renderer.initialize(context); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}
	auto cube = eos::samples::makeCubeMesh();
	if (auto result = renderer.setMesh(cube.vertices, cube.indices); !result) {
		std::fprintf(stderr, "mesh setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	auto checker = eos::samples::makeCheckerTexture();
	if (auto result = renderer.setBaseColorTexture(checker.data(), 16, 16, true); !result) {
		std::fprintf(stderr, "texture setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = renderer.setBaseColor({1.0f, 0.6f, 0.45f, 1.0f}); !result) {
		std::fprintf(stderr, "material setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = renderer.setMaterialVariant(options.variant); !result) {
		std::fprintf(stderr, "variant setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = renderer.setOverride("kGain", options.gain); !result) {
		std::fprintf(stderr, "override setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.setOutputTransform(options.tonemap);
	eos::render::Scene scene;
	eos::samples::configureCubeScene(scene);
	renderer.setCamera(scene.camera);
	renderer.setLight(scene.light);
	if (auto result = renderer.setRenderItems(scene.buildRenderItems()); !result) {
		std::fprintf(stderr, "render item setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = renderer.prepare(wgpu::TextureFormat::RGBA8Unorm); !result) {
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

	if (auto result = renderer.render(view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height); !result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.stats().log("eos.samples.lit_cube");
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

	std::ofstream file(std::string(options.output), std::ios::binary);
	if (!file) {
		std::fprintf(stderr, "could not open %.*s\n", static_cast<int>(options.output.size()), options.output.data());
		return 1;
	}
	file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	if (!file) {
		std::fprintf(stderr, "failed to write %.*s\n", static_cast<int>(options.output.size()), options.output.data());
		return 1;
	}

	std::printf(
		"wrote %.*s (%ux%u)\n",
		static_cast<int>(options.output.size()),
		options.output.data(),
		options.width,
		options.height);
	return 0;
}
