#include <cstdint>
#include <cstdio>
#include <vector>

#include <emscripten/emscripten.h>
#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "eos/core/log.h"
#include "eos/gpu/context.h"
#include "gate_renderer.h"

// clang-format off
EM_JS(int, eos_variant, (), {
  const value = new URLSearchParams(location.search).get('variant');
  return value === '1' ? 1 : 0;
});

EM_JS(double, eos_gain, (), {
  const value = parseFloat(new URLSearchParams(location.search).get('gain'));
  return Number.isFinite(value) ? value : 1.0;
});

EM_JS(void, eos_publish_capture, (const unsigned char* data, int size), {
  let binary = "";
  const chunk = 0x8000;
  for (let i = 0; i < size; i += chunk) {
    binary += String.fromCharCode.apply(
        null, HEAPU8.subarray(data + i, data + Math.min(i + chunk, size)));
  }
  window.eosCapture = btoa(binary);
  window.eosCaptureDone = true;
});

EM_JS(void, eos_publish_error, (const char* message), {
  window.eosCaptureError = UTF8ToString(message);
  window.eosCaptureDone = true;
});
// clang-format on

namespace {

struct State {
	wgpu::Instance instance;
	eos::gpu::Context context;
	eos::slang_gate::GateRenderer renderer;
	wgpu::Texture target;
	uint32_t variant = 0;
	float gain = 1.0f;
	bool started = false;
	bool done = false;
};

void tick(void* userdata) {
	auto* state = static_cast<State*>(userdata);
	state->context.poll();

	if (state->context.failed()) {
		const char* message = state->context.error() ? state->context.error()->message.c_str() : "unknown error";
		eos_publish_error(message);
		emscripten_cancel_main_loop();
		return;
	}
	if (!state->context.ready()) {
		return;
	}

	if (!state->started) {
		state->started = true;

		if (auto result = state->renderer.initialize(state->context); !result) {
			eos_publish_error(result.error().message.c_str());
			emscripten_cancel_main_loop();
			return;
		}

		wgpu::TextureDescriptor descriptor{};
		descriptor.label = "slang gate web output";
		descriptor.size = {256, 256, 1};
		descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
		descriptor.usage = static_cast<wgpu::TextureUsage>(
			static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
			static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
		state->target = state->context.device().CreateTexture(&descriptor);
		wgpu::TextureView view = state->target.CreateView();

		if (auto result =
				state->renderer.render(state->variant, view, wgpu::TextureFormat::RGBA8Unorm, 256, 256, state->gain);
			!result) {
			eos_publish_error(result.error().message.c_str());
			emscripten_cancel_main_loop();
			return;
		}

		eos::samples::captureToPng(
			state->context.device(),
			state->context.queue(),
			state->target,
			256,
			256,
			[state](std::vector<uint8_t> png) {
				if (state->context.errorCount() != 0) {
					eos_publish_error("WebGPU reported validation/device errors");
				} else if (png.empty()) {
					eos_publish_error("readback returned no pixels");
				} else {
					eos_publish_capture(png.data(), static_cast<int>(png.size()));
				}
				state->done = true;
			});
		return;
	}

	if (state->done) {
		emscripten_cancel_main_loop();
	}
}

} // namespace

int main() {
	eos::log::initFromEnvironment();

	static State state;
	state.variant = static_cast<uint32_t>(eos_variant());
	state.gain = static_cast<float>(eos_gain());
	state.instance = eos::gpu::Context::createInstance("eos-slang-gate-web");
	state.context.begin(state.instance);
	emscripten_set_main_loop_arg(&tick, &state, 0, false);
	return 0;
}
