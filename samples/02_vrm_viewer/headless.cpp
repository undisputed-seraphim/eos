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

#include "eos/assets/gltf.h"
#include "eos/core/log.h"
#include "eos/render/renderer.h"
#include "headless.h"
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
	bool dumpFrameGraph = false;
};

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--model" && i + 1 < argc) {
			options.model = argv[++i];
		} else if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.height))
				return false;
		} else if (arg == "--ev" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.ev100))
				return false;
		} else if (arg == "--illuminance" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.illuminance))
				return false;
		} else if (arg == "--ambient-fraction" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.ambientFraction))
				return false;
		} else if (arg == "--light-yaw" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.lightYaw))
				return false;
		} else if (arg == "--light-pitch" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.lightPitch))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.viewer.outputTransform))
				return false;
		} else if (arg == "--camera-yaw" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.cameraYaw))
				return false;
		} else if (arg == "--spring-steps" && i + 1 < argc) {
			if (!eos::samples::parseI32Arg(argv[++i], options.viewer.springSteps))
				return false;
		} else if (arg == "--animation-time" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.viewer.animationTime))
				return false;
		} else if (arg == "--animation-index" && i + 1 < argc) {
			uint32_t index = 0;
			if (!eos::samples::parseU32Arg(argv[++i], index))
				return false;
			options.viewer.animationIndex = index;
		} else if (arg == "--no-outline") {
			options.viewer.outlines = false;
		} else if (arg == "--no-shadow") {
			options.viewer.shadows = false;
		} else if (arg == "--edges") {
			options.viewer.edges = true;
		} else if (arg == "--expect-forward-draws" && i + 1 < argc) {
			if (!eos::samples::parseI32Arg(argv[++i], options.expectForwardDraws))
				return false;
		} else if (arg == "--expect-prepass-draws" && i + 1 < argc) {
			if (!eos::samples::parseI32Arg(argv[++i], options.expectPrepassDraws))
				return false;
		} else if (arg == "--expect-shadow-instances" && i + 1 < argc) {
			if (!eos::samples::parseI32Arg(argv[++i], options.expectShadowInstances))
				return false;
		} else if (arg == "--dump-frame-graph") {
			options.dumpFrameGraph = true;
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
			"[--edges] [--dump-frame-graph]\n");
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

	eos::samples::HeadlessHarness harness("eos-vrm-viewer", options.width, options.height);
	if (auto result = harness.initialize(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.initializeRenderer(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	auto built = eos::samples::buildVrmViewerScene(harness.renderer(), *asset, options.viewer);
	if (!built) {
		std::fprintf(stderr, "VRM scene setup failed: %s\n", built.error().message.c_str());
		return 1;
	}
	if (auto result = harness.prepare(*built->scene); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.waitReady("vrm viewer", built->view); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.render(*built->scene, built->view); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (options.dumpFrameGraph)
		std::fputs(harness.renderer().frameGraphJson().c_str(), stdout);
	harness.logStats("eos.samples.vrm_viewer");
	eos::samples::HeadlessStatsExpectation expected;
	expected.prepassDraws = options.expectPrepassDraws;
	expected.forwardDraws = options.expectForwardDraws;
	expected.shadowInstances = options.expectShadowInstances;
	if (auto result = harness.checkStats(expected, "vrm viewer"); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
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
