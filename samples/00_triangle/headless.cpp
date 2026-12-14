#include <cstdio>
#include <string_view>

#include "eos/core/log.h"
#include "headless.h"
#include "triangle_renderer.h"

namespace {

struct Options {
	std::string_view output = "triangle.png";
	uint32_t width = 256;
	uint32_t height = 256;
};

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.height))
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
	eos::samples::HeadlessHarness harness("eos-headless", options.width, options.height);
	if (auto result = harness.initialize(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	eos::samples::TriangleRenderer renderer;
	if (auto result = renderer.initialize(harness.context()); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result =
			renderer.render(harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
		!result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.checkDeviceErrors(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.captureToFile(options.output); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	return 0;
}
