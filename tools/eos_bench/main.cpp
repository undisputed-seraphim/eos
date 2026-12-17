#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

#include "bench_report.h"
#include "bench_scenes.h"
#include "eos/core/log.h"
#include "eos/gpu/callback.h"
#include "eos/gpu/context.h"
#include "headless.h"

#ifndef EOS_DEFAULT_VRM
#define EOS_DEFAULT_VRM "tests/assets/Seed-san/vrm/Seed-san.vrm"
#endif

namespace {

struct Options {
	std::string scene = "scale";
	std::string asset = EOS_DEFAULT_VRM;
	std::string output;
	std::string machine;
	std::string driver;
	std::string browser;
	uint32_t width = 1920;
	uint32_t height = 1080;
	uint32_t warmup = 120;
	uint32_t frames = 600;
};

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--scene" && i + 1 < argc) {
			options.scene = argv[++i];
		} else if (arg == "--asset" && i + 1 < argc) {
			options.asset = argv[++i];
		} else if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--machine" && i + 1 < argc) {
			options.machine = argv[++i];
		} else if (arg == "--driver" && i + 1 < argc) {
			options.driver = argv[++i];
		} else if (arg == "--browser" && i + 1 < argc) {
			options.browser = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.height))
				return false;
		} else if (arg == "--warmup" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.warmup))
				return false;
		} else if (arg == "--frames" && i + 1 < argc) {
			if (!eos::samples::parseU32Arg(argv[++i], options.frames))
				return false;
		} else {
			std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(arg.size()), arg.data());
			return false;
		}
	}
	return options.width > 0 && options.height > 0 && options.frames > 0 && !options.scene.empty();
}

std::string stringViewToString(wgpu::StringView view) {
	if (view.data == nullptr)
		return {};
	if (view.length == WGPU_STRLEN)
		return std::string(view.data);
	return std::string(view.data, view.length);
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parseArgs(argc, argv, options)) {
		std::fprintf(
			stderr,
			"usage: eos_bench [--scene characters|scale] [--frames N] [--warmup N] "
			"[--width N] [--height N] [--asset FILE] [--output FILE] "
			"[--machine NAME] [--driver VERSION] [--browser VERSION]\n");
		return 2;
	}
	if (!eos::bench::isValidBenchSceneName(options.scene)) {
		std::fprintf(stderr, "unknown scene: %s\n", options.scene.c_str());
		return 2;
	}
	eos::log::initFromEnvironment();
	if (std::getenv("EOS_LOG_LEVEL") == nullptr) {
		// Keep benchmark output readable; errors still go to stderr.
		eos::log::setGlobalLevel(eos::log::Level::Warn);
	}

	eos::samples::HeadlessHarness harness("eos-bench", options.width, options.height);
	if (auto result = harness.initialize(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.initializeRenderer(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	eos::render::Renderer& renderer = harness.renderer();
	auto scene = eos::bench::createBenchScene(renderer, options.scene, options.asset);
	if (!scene) {
		std::fprintf(stderr, "bench scene setup failed: %s\n", scene.error().message.c_str());
		return 1;
	}
	if (auto result = harness.prepare(*scene->scene); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.waitReady("bench scene", scene->view); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = scene->update(0.0); !result) {
		std::fprintf(stderr, "bench scene update failed: %s\n", result.error().message.c_str());
		return 1;
	}

	const eos::gpu::Capabilities& capabilities = harness.context().capabilities();
	eos::bench::BenchAccumulator accumulator(
		options.scene, options.width, options.height, options.warmup, options.frames, capabilities.timestampQuery);
	renderer.setTimingsEnabled(true);
	renderer.setGpuTimingsEnabled(capabilities.timestampQuery);

	{
		wgpu::AdapterInfo info{};
		if (harness.context().adapter().GetInfo(&info) == wgpu::Status::Success) {
			accumulator.setAdapter(
				stringViewToString(info.vendor),
				stringViewToString(info.device),
				stringViewToString(info.description),
				stringViewToString(info.architecture),
				info.vendorID,
				info.deviceID,
				static_cast<uint32_t>(info.backendType));
		}
	}
	accumulator.setMetadata(options.machine, options.driver, options.browser);

	uint64_t lastGpuFrame = 0;
	const auto drainGpu = [&]() {
		for (const eos::gpu::FrameTiming& timing : renderer.takeGpuTimings()) {
			if (timing.frame > lastGpuFrame)
				lastGpuFrame = timing.frame;
			accumulator.recordGpu(timing);
		}
	};
	const auto pump = [&]() {
		harness.context().poll();
		drainGpu();
	};

	const uint32_t totalFrames = options.warmup + options.frames;
	uint32_t framesInFlight = 0;
	const auto waitForFlightSlot = [&]() {
		while (framesInFlight >= 2) {
			pump();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	};
	for (uint32_t frame = 0; frame < totalFrames; ++frame) {
		waitForFlightSlot();
		if (auto result = scene->update(static_cast<double>(frame) / 60.0); !result) {
			std::fprintf(stderr, "bench scene update failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const auto submitStart = std::chrono::steady_clock::now();
		if (auto result = harness.render(*scene->scene, scene->view); !result) {
			std::fprintf(stderr, "%s\n", result.error().message.c_str());
			return 1;
		}
		++framesInFlight;
		harness.context().queue().OnSubmittedWorkDone(
			eos::gpu::callbackMode(),
			[&accumulator, &framesInFlight, submitStart, frame, warmup = options.warmup](
				wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
				--framesInFlight;
				if (status != wgpu::QueueWorkDoneStatus::Success)
					return;
				const double milliseconds =
					std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - submitStart).count();
				if (frame >= warmup)
					accumulator.recordFrameTime(milliseconds);
			});
		pump();
		if (frame >= options.warmup)
			accumulator.recordFrame(frame, renderer.timings());
		if (harness.context().errorCount() != 0) {
			std::fprintf(stderr, "WebGPU reported %u error(s)\n", harness.context().errorCount());
			return 1;
		}
	}
	const auto drainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (framesInFlight != 0 && std::chrono::steady_clock::now() < drainDeadline) {
		pump();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Let the last timestamp readbacks complete after measurement without
	// blocking the measured loop.
	uint32_t idlePolls = 0;
	for (uint32_t attempts = 0; attempts < 500 && capabilities.timestampQuery; ++attempts) {
		const uint64_t before = lastGpuFrame;
		pump();
		if (lastGpuFrame >= totalFrames)
			break;
		if (lastGpuFrame == before) {
			if (++idlePolls > 40)
				break;
		} else {
			idlePolls = 0;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	accumulator.setStats(renderer.stats());
	const std::string json = accumulator.toJson();
	if (options.output.empty()) {
		std::fwrite(json.data(), 1, json.size(), stdout);
	} else {
		std::ofstream output(options.output, std::ios::binary);
		if (!output) {
			std::fprintf(stderr, "could not open %s\n", options.output.c_str());
			return 1;
		}
		output.write(json.data(), static_cast<std::streamsize>(json.size()));
		if (!output) {
			std::fprintf(stderr, "could not write %s\n", options.output.c_str());
			return 1;
		}
	}
	if (auto result = harness.checkDeviceErrors(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	return 0;
}
