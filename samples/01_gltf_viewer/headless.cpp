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
#include "gltf_scene.h"
#include "headless.h"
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
			if (!eos::samples::parseFloatArg(argv[++i], options.ev100))
				return false;
		} else if (arg == "--animation-time" && i + 1 < argc) {
			if (!eos::samples::parseFloatArg(argv[++i], options.animationTime))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.tonemap))
				return false;
		} else if (arg == "--reload-material") {
			options.reloadMaterial = true;
		} else if (arg == "--reload-material-path" && i + 1 < argc) {
			options.reloadMaterial = true;
			options.reloadMaterialPath = argv[++i];
		} else if (arg == "--expect-prepass-draws" && i + 1 < argc) {
			if (!eos::samples::parseI32Arg(argv[++i], options.expectPrepassDraws))
				return false;
		} else if (arg == "--expect-prepass-instances" && i + 1 < argc) {
			if (!eos::samples::parseI32Arg(argv[++i], options.expectPrepassInstances))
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
			"usage: eos_gltf_viewer_headless [--model FILE] [--output FILE] "
			"[--width N] [--height N] [--ev EV100] [--tonemap N] "
			"[--reload-material] [--reload-material-path FILE] "
			"[--expect-prepass-draws N] [--expect-prepass-instances N] [--dump-frame-graph]\n");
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

	eos::samples::HeadlessHarness harness("eos-gltf-viewer", options.width, options.height);
	if (auto result = harness.initialize(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.initializeRenderer(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	auto built = eos::samples::buildGltfScene(harness.renderer(), *asset, options.ev100, options.animationTime);
	if (!built) {
		std::fprintf(stderr, "glTF scene setup failed: %s\n", built.error().message.c_str());
		return 1;
	}
	eos::render::View renderView = built->view;
	renderView.outputTransform = options.tonemap;
	if (auto result = harness.prepare(*built->scene); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.waitReady("gltf viewer", renderView); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.render(*built->scene, renderView); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (options.reloadMaterial) {
		if (auto result = harness.renderer().reloadMaterialPackFromFile(options.reloadMaterialPath); !result) {
			std::fprintf(stderr, "material reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (auto result = harness.waitReady("reloaded gltf viewer", renderView); !result) {
			std::fprintf(stderr, "%s\n", result.error().message.c_str());
			return 1;
		}
		if (auto result = harness.render(*built->scene, renderView); !result) {
			std::fprintf(stderr, "%s\n", result.error().message.c_str());
			return 1;
		}
	}
	if (options.dumpFrameGraph)
		std::fputs(harness.renderer().frameGraphJson().c_str(), stdout);
	harness.logStats("eos.samples.gltf_viewer");
	eos::samples::HeadlessStatsExpectation expected;
	expected.prepassDraws = options.expectPrepassDraws;
	expected.prepassInstances = options.expectPrepassInstances;
	if (auto result = harness.checkStats(expected, "gltf viewer"); !result) {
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
