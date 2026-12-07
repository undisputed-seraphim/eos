#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string_view>
#include <thread>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "eos/core/log.h"
#include "eos/gpu/context.h"
#include "triangle_renderer.h"

namespace {

struct Options {
	std::string_view output = "triangle.png";
	uint32_t width = 256;
	uint32_t height = 256;
};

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
		std::fprintf(stderr, "usage: eos_triangle_headless [--output FILE] [--width N] [--height N]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-headless");
	eos::gpu::Context context;
	context.begin(instance);
	context.wait();
	if (!context.ready()) {
		std::fprintf(
			stderr, "gpu context failed: %s\n", context.error() ? context.error()->message.c_str() : "unknown error");
		return 1;
	}

	eos::samples::TriangleRenderer renderer;
	if (auto result = renderer.initialize(context); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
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

	if (auto result = renderer.render(view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height); !result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}

	std::vector<uint8_t> png;
	bool done = false;
	eos::samples::captureToPng(
		context.device(), context.queue(), target, options.width, options.height, [&](std::vector<uint8_t> bytes) {
			png = std::move(bytes);
			done = true;
		});

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!done && std::chrono::steady_clock::now() < deadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!done || png.empty()) {
		std::fprintf(stderr, "readback failed\n");
		return 1;
	}
	if (context.errorCount() != 0) {
		std::fprintf(stderr, "WebGPU reported %u error(s)\n", context.errorCount());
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
