#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

#include <emscripten/emscripten.h>

#include "bench_report.h"
#include "bench_scenes.h"
#include "eos/core/log.h"
#include "eos/gpu/callback.h"
#include "eos/gpu/context.h"
#include "eos/render/renderer.h"

namespace {

// clang-format off
EM_JS(int, eos_param_int, (const char* name, int fallback), {
  const value = new URLSearchParams(location.search).get(UTF8ToString(name));
  if (value === null) return fallback;
  const parsed = parseInt(value, 10);
  return Number.isFinite(parsed) ? parsed : fallback;
});

EM_JS(int, eos_scene_is_characters, (), {
  return new URLSearchParams(location.search).get('scene') === 'characters' ? 1 : 0;
});

EM_JS(int, eos_param_flag, (const char* name), {
  return new URLSearchParams(location.search).get(UTF8ToString(name)) === '1' ? 1 : 0;
});

EM_JS(void, eos_publish_bench, (const char* data), {
  const parsed = JSON.parse(UTF8ToString(data));
  const params = new URLSearchParams(location.search);
  parsed.browser = navigator.userAgent;
  if (params.has('machine')) parsed.machine = params.get('machine');
  if (params.has('driver')) parsed.driver = params.get('driver');
  window.eosBenchResult = parsed;
  window.eosBenchDone = true;
});

EM_JS(void, eos_publish_bench_error, (const char* message), {
  window.eosBenchError = UTF8ToString(message);
  window.eosBenchDone = true;
});

EM_JS(double, eos_now_ms, (), { return performance.now(); });
// clang-format on

std::string stringViewToString(wgpu::StringView view) {
	if (view.data == nullptr)
		return {};
	if (view.length == WGPU_STRLEN)
		return std::string(view.data);
	return std::string(view.data, view.length);
}

class BenchWebApp {
public:
	BenchWebApp() {
		options_.scene = "scale";
		options_.width = 1920;
		options_.height = 1080;
		options_.warmup = 120;
		options_.frames = 600;
	}

	void start() {
		options_.scene = eos_scene_is_characters() != 0 ? "characters" : "scale";
		options_.allowSwiftShader = eos_param_flag("allow_swiftshader") != 0;
		options_.width = static_cast<uint32_t>(std::max(1, eos_param_int("width", 1920)));
		options_.height = static_cast<uint32_t>(std::max(1, eos_param_int("height", 1080)));
		options_.warmup = static_cast<uint32_t>(std::max(0, eos_param_int("warmup", 120)));
		options_.frames = static_cast<uint32_t>(std::max(1, eos_param_int("frames", 600)));

		eos::log::initFromEnvironment();
		instance_ = eos::gpu::Context::createInstance("eos-bench-web");
		context_.begin(instance_);
		emscripten_set_main_loop_timing(EM_TIMING_SETTIMEOUT, 0);
		emscripten_set_main_loop_arg(
			[](void* userdata) { static_cast<BenchWebApp*>(userdata)->iterate(); }, this, 0, true);
	}

private:
	struct Options {
		std::string scene;
		uint32_t width = 1920;
		uint32_t height = 1080;
		uint32_t warmup = 120;
		uint32_t frames = 600;
		bool allowSwiftShader = false;
	};

	static bool isSwiftShader(const std::string& text) {
		std::string lower = text;
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
			return static_cast<char>(std::tolower(c));
		});
		return lower.find("swiftshader") != std::string::npos;
	}

	void fail(const std::string& message) {
		if (finished_)
			return;
		finished_ = true;
		emscripten_cancel_main_loop();
		eos_publish_bench_error(message.c_str());
	}

	void iterate() {
		if (finished_)
			return;
		context_.poll();
		if (context_.failed()) {
			fail(context_.error() ? context_.error()->message : std::string("gpu context failed"));
			return;
		}
		if (!context_.ready())
			return;

		if (!rendererInitialized_) {
			wgpu::TextureDescriptor descriptor{};
			descriptor.label = "bench output";
			descriptor.size = {options_.width, options_.height, 1};
			descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
			descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
			target_ = context_.device().CreateTexture(&descriptor);
			if (!target_) {
				fail("failed to create bench target");
				return;
			}
			targetView_ = target_.CreateView();
			if (auto result = renderer_.initialize(context_, {}); !result) {
				fail("renderer init failed: " + result.error().message);
				return;
			}
			const char* asset = options_.scene == "characters" ? "/assets/Seed-san.vrm" : "";
			auto built = eos::bench::createBenchScene(renderer_, options_.scene, asset);
			if (!built) {
				fail("bench scene setup failed: " + built.error().message);
				return;
			}
			scene_ = std::move(*built);
			if (auto result = renderer_.prepare(*scene_->scene, wgpu::TextureFormat::RGBA8Unorm); !result) {
				fail("renderer prepare failed: " + result.error().message);
				return;
			}
			rendererInitialized_ = true;
			return;
		}

		if (!ready_) {
			if (!renderer_.ready(scene_->view, wgpu::TextureFormat::RGBA8Unorm))
				return;
			ready_ = true;
			renderer_.setTimingsEnabled(true);
			accumulator_.emplace(
				options_.scene,
				options_.width,
				options_.height,
				options_.warmup,
				options_.frames,
				context_.capabilities().timestampQuery);
			std::string adapterDevice;
			std::string adapterDescription;
			{
				wgpu::AdapterInfo info{};
				if (context_.adapter().GetInfo(&info) == wgpu::Status::Success) {
					adapterDevice = stringViewToString(info.device);
					adapterDescription = stringViewToString(info.description);
					accumulator_->setAdapter(
						stringViewToString(info.vendor),
						adapterDevice,
						adapterDescription,
						stringViewToString(info.architecture),
						info.vendorID,
						info.deviceID,
						static_cast<uint32_t>(info.backendType));
				}
			}
			if (!options_.allowSwiftShader && (isSwiftShader(adapterDevice) || isSwiftShader(adapterDescription))) {
				fail("SwiftShader adapter is not a performance baseline target; pass allow_swiftshader=1 to override");
				return;
			}
			renderer_.setGpuTimingsEnabled(context_.capabilities().timestampQuery);
		}

		const auto drainGpu = [&]() {
			for (const eos::gpu::FrameTiming& timing : renderer_.takeGpuTimings()) {
				if (timing.frame > lastGpuFrame_)
					lastGpuFrame_ = timing.frame;
				accumulator_->recordGpu(timing);
			}
		};
		drainGpu();

		if (!finishing_) {
			if (frame_ >= options_.warmup + options_.frames) {
				finishing_ = true;
				return;
			}
			if (framesInFlight_ >= 2)
				return;
			if (auto result = scene_->update(static_cast<double>(frame_) / 60.0); !result) {
				fail("bench scene update failed: " + result.error().message);
				return;
			}
			renderer_.beginFrame();
			const double submitStart = eos_now_ms();
			if (auto result = renderer_.render(
					*scene_->scene,
					scene_->view,
					targetView_,
					wgpu::TextureFormat::RGBA8Unorm,
					options_.width,
					options_.height);
				!result) {
				fail("render failed: " + result.error().message);
				return;
			}
			const uint32_t renderedFrame = frame_;
			++frame_;
			++framesInFlight_;
			context_.queue().OnSubmittedWorkDone(
				eos::gpu::callbackMode(),
				[this, submitStart, renderedFrame](wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
					--framesInFlight_;
					if (status != wgpu::QueueWorkDoneStatus::Success)
						return;
					const double completionMs = eos_now_ms();
					accumulator_->recordFrameCompletion(renderedFrame, completionMs, completionMs - submitStart);
				});
			if (renderedFrame >= options_.warmup)
				accumulator_->recordFrame(renderedFrame, renderer_.timings());
			if (context_.errorCount() != 0) {
				fail("WebGPU reported validation/device errors");
				return;
			}
			return;
		}

		++finishWait_;
		const bool gpuDone = !renderer_.gpuTimingsEnabled() || lastGpuFrame_ >= frame_;
		if (framesInFlight_ == 0 && (gpuDone || finishWait_ > 120)) {
			accumulator_->setStats(renderer_.stats());
			const std::string json = accumulator_->toJson();
			finished_ = true;
			emscripten_cancel_main_loop();
			eos_publish_bench(json.c_str());
		}
	}

	Options options_;
	wgpu::Instance instance_;
	eos::gpu::Context context_;
	wgpu::Texture target_;
	wgpu::TextureView targetView_;
	eos::render::Renderer renderer_;
	std::optional<eos::bench::BenchScene> scene_;
	std::optional<eos::bench::BenchAccumulator> accumulator_;
	uint32_t frame_ = 0;
	uint64_t lastGpuFrame_ = 0;
	uint32_t finishWait_ = 0;
	uint32_t framesInFlight_ = 0;
	bool rendererInitialized_ = false;
	bool ready_ = false;
	bool finishing_ = false;
	bool finished_ = false;
};

} // namespace

int main() {
	auto* app = new BenchWebApp();
	app->start();
	return 0;
}
