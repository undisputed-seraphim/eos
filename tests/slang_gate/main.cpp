#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "eos/core/log.h"
#include "eos/gpu/context.h"
#include "gate_renderer.h"

namespace {

struct Options {
	uint32_t variant = 0;
	uint32_t width = 256;
	uint32_t height = 256;
	float gain = 1.0f;
	std::string_view output = "slang_gate.png";
};

bool parseU32(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseFloat(std::string_view text, float& out) {
	std::string copy(text);
	char* end = nullptr;
	const float value = std::strtof(copy.c_str(), &end);
	if (end == copy.c_str() || *end != '\0') {
		return false;
	}
	out = value;
	return true;
}

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--variant" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.variant) || options.variant > 1)
				return false;
		} else if (arg == "--width" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.height))
				return false;
		} else if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--gain" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.gain)) {
				return false;
			}
		} else {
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
			"usage: eos_slang_gate [--variant 0|1] [--gain G] [--output FILE] "
			"[--width N] [--height N]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-slang-gate");
	eos::gpu::Context context;
	context.begin(instance);
	context.wait();
	if (!context.ready()) {
		std::fprintf(
			stderr, "gpu context failed: %s\n", context.error() ? context.error()->message.c_str() : "unknown error");
		return 1;
	}

	eos::slang_gate::GateRenderer renderer;
	if (auto result = renderer.initialize(context); !result) {
		std::fprintf(stderr, "gate renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}

	wgpu::TextureDescriptor targetDescriptor{};
	targetDescriptor.label = "slang gate output";
	targetDescriptor.size = {options.width, options.height, 1};
	targetDescriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	targetDescriptor.usage = static_cast<wgpu::TextureUsage>(
		static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
		static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
	wgpu::Texture target = context.device().CreateTexture(&targetDescriptor);
	wgpu::TextureView view = target.CreateView();

	if (auto result = renderer.render(
			options.variant, view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height, options.gain);
		!result) {
		std::fprintf(stderr, "gate render failed: %s\n", result.error().message.c_str());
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

	std::ofstream file{std::string(options.output), std::ios::binary};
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
		"wrote %.*s (variant %u, gain %.3f, %ux%u)\n",
		static_cast<int>(options.output.size()),
		options.output.data(),
		options.variant,
		static_cast<double>(options.gain),
		options.width,
		options.height);
	return 0;
}
