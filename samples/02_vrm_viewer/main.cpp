#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_hints.h>

#include "capture.h"
#include "eos/assets/gltf.h"
#include "eos/core/log.h"
#include "eos/core/math.h"
#include "eos/gpu/context.h"
#include "eos/gpu/surface.h"
#include "eos/log/native.h"
#include "eos/platform/sdl3/app.h"
#include "eos/platform/sdl3/log.h"
#include "eos/platform/sdl3/surface.h"
#include "eos/render/renderer.h"
#include "sample_content.h"
#include "vrm_scene.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, eos_is_capture, (),
      { return new URLSearchParams(location.search).has('capture') ? 1 : 0; });

EM_JS(int, eos_deform_model_param, (), {
  return new URLSearchParams(location.search).get('model') === 'deform' ? 1 : 0;
});

EM_JS(double, eos_number_param, (const char* name, double fallback), {
  const text = new URLSearchParams(location.search).get(UTF8ToString(name));
  if (text === null) return fallback;
  const value = parseFloat(text);
  return Number.isFinite(value) ? value : fallback;
});

EM_JS(int, eos_flag_param, (const char* name, int fallback), {
  const params = new URLSearchParams(location.search);
  const key = UTF8ToString(name);
  if (!params.has(key)) return fallback;
  const text = params.get(key);
  return text === '0' || text === 'false' ? 0 : 1;
});

EM_JS(void, eos_set_ready, (), { window.eosReady = true; });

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
// clang-format on
#endif

namespace {

constexpr const char* kLogger = "eos.samples.vrm_viewer";
constexpr uint32_t kCaptureWidth = 512;
constexpr uint32_t kCaptureHeight = 512;

struct AppOptions {
	std::string model = EOS_DEFAULT_VRM;
	eos::samples::VrmViewerOptions viewer;
	bool dumpFrameGraph = false;
};

bool parseFloat(std::string_view text, float& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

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

bool parseArgs(int argc, char** argv, AppOptions& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--model" && i + 1 < argc) {
			options.model = argv[++i];
		} else if (arg == "--ev" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.ev100))
				return false;
		} else if (arg == "--illuminance" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.illuminance))
				return false;
		} else if (arg == "--ambient-fraction" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.ambientFraction))
				return false;
		} else if (arg == "--light-yaw" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.lightYaw))
				return false;
		} else if (arg == "--light-pitch" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.lightPitch))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.viewer.outputTransform))
				return false;
		} else if (arg == "--camera-yaw" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.cameraYaw))
				return false;
		} else if (arg == "--spring-steps" && i + 1 < argc) {
			int32_t count = 0;
			if (!parseI32(argv[++i], count))
				return false;
			options.viewer.springSteps = count;
		} else if (arg == "--animation-time" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.viewer.animationTime))
				return false;
		} else if (arg == "--animation-index" && i + 1 < argc) {
			uint32_t index = 0;
			if (!parseU32(argv[++i], index))
				return false;
			options.viewer.animationIndex = index;
		} else if (arg == "--no-outline") {
			options.viewer.outlines = false;
		} else if (arg == "--no-shadow") {
			options.viewer.shadows = false;
		} else if (arg == "--edges") {
			options.viewer.edges = true;
		} else if (arg == "--dump-frame-graph") {
			options.dumpFrameGraph = true;
		} else {
			std::fprintf(
				stderr,
				"usage: eos_vrm_viewer [--model FILE] [--ev EV100] [--illuminance F] "
				"[--ambient-fraction F] [--light-yaw F] [--light-pitch F] [--camera-yaw F] [--tonemap N] "
				"[--animation-time SECONDS] [--animation-index N] [--spring-steps N] [--no-outline] [--no-shadow] "
				"[--edges] [--dump-frame-graph]\n");
			return false;
		}
	}
	return true;
}

class VrmViewerApp {
public:
	SDL_AppResult init(int argc, char** argv) {
		if (!parseArgs(argc, argv, options_))
			return SDL_APP_FAILURE;
		eos::log::initFromEnvironment();
		eos::log::installNative();
		eos::platform::sdl3::installLogBridge();

#if defined(__EMSCRIPTEN__)
		SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR, "#canvas");
		options_.model = eos_deform_model_param() != 0 ? "/assets/VrmDeform.vrm" : "/assets/Seed-san.vrm";
		options_.viewer.ev100 = static_cast<float>(eos_number_param("ev", options_.viewer.ev100));
		options_.viewer.illuminance = static_cast<float>(eos_number_param("illuminance", options_.viewer.illuminance));
		options_.viewer.ambientFraction =
			static_cast<float>(eos_number_param("ambient_fraction", options_.viewer.ambientFraction));
		options_.viewer.lightYaw = static_cast<float>(eos_number_param("light_yaw", options_.viewer.lightYaw));
		options_.viewer.lightPitch = static_cast<float>(eos_number_param("light_pitch", options_.viewer.lightPitch));
		options_.viewer.outputTransform =
			static_cast<uint32_t>(eos_number_param("tonemap", options_.viewer.outputTransform));
		options_.viewer.outlines = eos_flag_param("outline", options_.viewer.outlines ? 1 : 0) != 0;
		options_.viewer.shadows = eos_flag_param("shadows", options_.viewer.shadows ? 1 : 0) != 0;
		options_.viewer.edges = eos_flag_param("edges", options_.viewer.edges ? 1 : 0) != 0;
		options_.viewer.cameraYaw = static_cast<float>(eos_number_param("camera_yaw", options_.viewer.cameraYaw));
		options_.viewer.animationTime = static_cast<float>(eos_number_param("animation_time", -1.0));
		options_.viewer.animationIndex = static_cast<size_t>(std::max(0.0, eos_number_param("animation_index", 0.0)));
		options_.viewer.springSteps =
			static_cast<int32_t>(std::max(0.0, eos_number_param("spring_steps", options_.viewer.springSteps)));
		options_.viewer.model = options_.model;
#endif

		if (!SDL_Init(SDL_INIT_VIDEO)) {
			std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
			return SDL_APP_FAILURE;
		}
		window_ = SDL_CreateWindow("eos - VRM viewer", 960, 540, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
		if (!window_) {
			std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
			return SDL_APP_FAILURE;
		}
		SDL_AddEventWatch(&VrmViewerApp::eventWatch, this);

		instance_ = eos::gpu::Context::createInstance("eos");
		auto surface = eos::platform::sdl3::makeSurface(instance_, window_);
		if (!surface) {
			std::fprintf(stderr, "surface creation failed: %s\n", surface.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		auto ownedSurface = eos::gpu::Surface::create(instance_, std::move(*surface));
		if (!ownedSurface) {
			std::fprintf(stderr, "surface creation failed: %s\n", ownedSurface.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		surface_.emplace(std::move(*ownedSurface));

		eos::gpu::Context::Options contextOptions;
		contextOptions.compatibleSurface = surface_->handle();
		context_.begin(instance_, contextOptions);

#if defined(__EMSCRIPTEN__)
		captureMode_ = eos_is_capture() != 0;
#else
		captureMode_ = std::getenv("EOS_CAPTURE") != nullptr;
#endif
		updatePixelSize();
		return SDL_APP_CONTINUE;
	}

	SDL_AppResult iterate() {
		context_.poll();
		if (context_.failed()) {
			std::fprintf(
				stderr,
				"gpu context failed: %s\n",
				context_.error() ? context_.error()->message.c_str() : "unknown error");
			return SDL_APP_FAILURE;
		}
		if (!context_.ready())
			return SDL_APP_CONTINUE;
		if (context_.errorCount() != 0) {
			std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
			return SDL_APP_FAILURE;
		}

		if (suspendRequested_.exchange(false, std::memory_order_acquire)) {
			if (surface_)
				surface_->suspend();
		}
		if (resumeRequested_.exchange(false, std::memory_order_acquire)) {
			if (surface_) {
				surface_->suspend();
#if defined(__ANDROID__)
				auto raw = eos::platform::sdl3::makeSurface(instance_, window_);
				if (!raw) {
					std::fprintf(stderr, "surface recreation failed: %s\n", raw.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				surface_->reset(std::move(*raw));
#endif
			}
			updatePixelSize();
		}

		if (!renderer_.initialized()) {
			eos::render::RendererConfig config;
			if (auto result = renderer_.initialize(context_, config); !result) {
				std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			if (!configureScene())
				return SDL_APP_FAILURE;
		}

		if (captureMode_)
			return captureIterate();

		if (window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0) {
			if (surface_ && surface_->configured())
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		}
		if (minimized_ || width_ == 0 || height_ == 0)
			return SDL_APP_CONTINUE;
		if (!surface_->configured()) {
			if (auto result = surface_->configure(context_, width_, height_); !result) {
				std::fprintf(stderr, "surface configure failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
		}
		if (!renderer_.ready(viewerScene_.view, surface_->format())) {
			if (auto result = renderer_.prepare(*viewerScene_.scene, surface_->format()); !result) {
				std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			return SDL_APP_CONTINUE;
		}
		auto frame = surface_->acquire();
		if (!frame) {
			const auto& error = frame.error();
			switch (error.status) {
			case eos::gpu::SurfaceStatus::Timeout:
				return SDL_APP_CONTINUE;
			case eos::gpu::SurfaceStatus::Outdated:
			case eos::gpu::SurfaceStatus::Lost:
				surface_->unconfigure();
				return SDL_APP_CONTINUE;
			case eos::gpu::SurfaceStatus::Error:
			default:
				std::fprintf(stderr, "acquire failed: %s\n", error.message.c_str());
				return SDL_APP_FAILURE;
			}
		}
		if (viewerScene_.instance.hasSpringBones())
			viewerScene_.instance.stepSpringBones(*viewerScene_.scene, 1.0f / 60.0f);
		renderer_.beginFrame();
		if (auto result = renderer_.render(
				*viewerScene_.scene, viewerScene_.view, frame->view, surface_->format(), width_, height_);
			!result) {
			std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		if (options_.dumpFrameGraph) {
			options_.dumpFrameGraph = false;
			std::fputs(renderer_.frameGraphJson().c_str(), stdout);
		}
		if (auto result = surface_->present(); !result) {
			surface_->unconfigure();
			return SDL_APP_CONTINUE;
		}
		if (surface_->needsReconfigure())
			surface_->unconfigure();
		if (context_.errorCount() != 0) {
			std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
			return SDL_APP_FAILURE;
		}
#if defined(__EMSCRIPTEN__)
		if (!announcedReady_) {
			announcedReady_ = true;
			eos_set_ready();
		}
#endif
		return SDL_APP_CONTINUE;
	}

	SDL_AppResult event(const SDL_Event& event) {
		switch (event.type) {
		case SDL_EVENT_QUIT:
			return SDL_APP_SUCCESS;
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
			updatePixelSize();
			if (surface_)
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		case SDL_EVENT_WINDOW_MINIMIZED:
			minimized_ = true;
			if (surface_)
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		case SDL_EVENT_WINDOW_RESTORED:
			minimized_ = false;
			updatePixelSize();
			if (surface_)
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		case SDL_EVENT_KEY_DOWN:
			if (event.key.key == SDLK_ESCAPE)
				return SDL_APP_SUCCESS;
			if (event.key.key == SDLK_T) {
				options_.viewer.outputTransform = options_.viewer.outputTransform == 0 ? 1 : 0;
				viewerScene_.view.outputTransform = options_.viewer.outputTransform;
				EOS_LOG_INFO(kLogger, "output transform: {}", options_.viewer.outputTransform);
			} else if (event.key.key == SDLK_O) {
				options_.viewer.outlines = !options_.viewer.outlines;
				eos::render::CharacterDesc desc;
				desc.outlineWidthScale = options_.viewer.outlines ? 1.0f : 0.0f;
				if (auto result = renderer_.configureCharacter(viewerScene_.instance.character, desc); !result)
					EOS_LOG_WARN(kLogger, "outline toggle failed: {}", result.error().message);
				EOS_LOG_INFO(kLogger, "outlines: {}", options_.viewer.outlines);
			} else if (event.key.key == SDLK_S) {
				options_.viewer.shadows = !options_.viewer.shadows;
				viewerScene_.view.shadows = options_.viewer.shadows;
				EOS_LOG_INFO(kLogger, "shadows: {}", options_.viewer.shadows);
			} else if (event.key.key == SDLK_R) {
				resetCamera();
			} else if (event.key.key == SDLK_LEFT || event.key.key == SDLK_RIGHT) {
				options_.viewer.lightYaw += event.key.key == SDLK_LEFT ? -0.08f : 0.08f;
				eos::samples::applyVrmLight(*viewerScene_.scene, options_.viewer);
				EOS_LOG_INFO(kLogger, "light yaw: {}", options_.viewer.lightYaw);
			} else if (event.key.key == SDLK_UP || event.key.key == SDLK_DOWN) {
				options_.viewer.lightPitch =
					std::clamp(options_.viewer.lightPitch + (event.key.key == SDLK_UP ? 0.08f : -0.08f), -1.5f, 1.5f);
				eos::samples::applyVrmLight(*viewerScene_.scene, options_.viewer);
				EOS_LOG_INFO(kLogger, "light pitch: {}", options_.viewer.lightPitch);
			} else if (event.key.key == SDLK_Z || event.key.key == SDLK_X) {
				options_.viewer.illuminance =
					std::clamp(options_.viewer.illuminance * (event.key.key == SDLK_Z ? 0.8f : 1.25f), 0.01f, 100.0f);
				eos::samples::applyVrmLight(*viewerScene_.scene, options_.viewer);
				EOS_LOG_INFO(kLogger, "light illuminance: {}", options_.viewer.illuminance);
			}
			return SDL_APP_CONTINUE;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (event.button.button == SDL_BUTTON_LEFT)
				orbiting_ = true;
			return SDL_APP_CONTINUE;
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event.button.button == SDL_BUTTON_LEFT)
				orbiting_ = false;
			return SDL_APP_CONTINUE;
		case SDL_EVENT_MOUSE_MOTION:
			if (orbiting_) {
				orbitYaw_ -= event.motion.xrel * 0.005f;
				orbitPitch_ = std::clamp(orbitPitch_ + event.motion.yrel * 0.005f, -1.5f, 1.5f);
				updateCameraFromOrbit();
			}
			return SDL_APP_CONTINUE;
		case SDL_EVENT_MOUSE_WHEEL:
			orbitDistance_ = std::clamp(orbitDistance_ * std::exp(-event.wheel.y * 0.1f), 0.2f, 100.0f);
			updateCameraFromOrbit();
			return SDL_APP_CONTINUE;
		default:
			return SDL_APP_CONTINUE;
		}
	}

	void quit(SDL_AppResult result) {
		(void)result;
		if (window_)
			SDL_RemoveEventWatch(&VrmViewerApp::eventWatch, this);
		captureTexture_ = {};
		captureView_ = {};
		viewerScene_.instance = {};
		viewerScene_.scene.reset();
		viewerScene_.resources.reset();
		renderer_.shutdown();
		if (surface_)
			surface_->unconfigure();
		surface_.reset();
		context_.reset();
		instance_ = nullptr;
		if (window_) {
			SDL_DestroyWindow(window_);
			window_ = nullptr;
		}
		SDL_Quit();
		eos::log::shutdownNative();
	}

private:
	static bool SDLCALL eventWatch(void* userdata, SDL_Event* event) {
		auto* self = static_cast<VrmViewerApp*>(userdata);
		if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
			self->suspendRequested_.store(true, std::memory_order_release);
		} else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND || event->type == SDL_EVENT_WINDOW_RESTORED) {
			self->resumeRequested_.store(true, std::memory_order_release);
		}
		return true;
	}

	bool configureScene() {
		auto asset = eos::assets::loadGltf(options_.model);
		if (!asset) {
			std::fprintf(stderr, "VRM load failed: %s\n", asset.error().message.c_str());
			return false;
		}
		options_.viewer.model = options_.model;
		auto built = eos::samples::buildVrmViewerScene(renderer_, *asset, options_.viewer);
		if (!built) {
			std::fprintf(stderr, "VRM scene setup failed: %s\n", built.error().message.c_str());
			return false;
		}
		viewerScene_.instance = {};
		viewerScene_.scene = std::move(built->scene);
		viewerScene_.instance = std::move(built->instance);
		viewerScene_.resources = std::move(built->resources);
		viewerScene_.view = built->view;
		initOrbit();
		return true;
	}

	void initOrbit() {
		orbitTarget_ = viewerScene_.scene->camera.target;
		const eos::math::Vec3f offset = viewerScene_.scene->camera.position - orbitTarget_;
		orbitDistance_ = std::max(eos::math::length(offset), 1.0e-3f);
		orbitYaw_ = std::atan2(offset.x, offset.z);
		orbitPitch_ = std::asin(std::clamp(offset.y / orbitDistance_, -1.0f, 1.0f));
		initialTarget_ = orbitTarget_;
		initialDistance_ = orbitDistance_;
		initialYaw_ = orbitYaw_;
		initialPitch_ = orbitPitch_;
	}

	void updateCameraFromOrbit() {
		const float cosPitch = std::cos(orbitPitch_);
		viewerScene_.scene->camera.position = orbitTarget_ + eos::math::Vec3f{
																 orbitDistance_ * cosPitch * std::sin(orbitYaw_),
																 orbitDistance_ * std::sin(orbitPitch_),
																 orbitDistance_ * cosPitch * std::cos(orbitYaw_)};
		viewerScene_.scene->camera.target = orbitTarget_;
	}

	void resetCamera() {
		orbitTarget_ = initialTarget_;
		orbitDistance_ = initialDistance_;
		orbitYaw_ = initialYaw_;
		orbitPitch_ = initialPitch_;
		updateCameraFromOrbit();
		EOS_LOG_INFO(kLogger, "camera reset");
	}

	void updatePixelSize() {
		int width = 0;
		int height = 0;
		if (window_)
			SDL_GetWindowSizeInPixels(window_, &width, &height);
		width_ = width > 0 ? static_cast<uint32_t>(width) : 0;
		height_ = height > 0 ? static_cast<uint32_t>(height) : 0;
		const bool windowMinimized = window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
		minimized_ = windowMinimized || width_ == 0 || height_ == 0;
	}

	SDL_AppResult captureIterate() {
		if (captureDone_) {
			if (context_.errorCount() != 0) {
				std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
				return SDL_APP_FAILURE;
			}
			return SDL_APP_SUCCESS;
		}
		if (!captureStarted_) {
			captureStarted_ = true;
			if (auto result = renderer_.prepare(*viewerScene_.scene, wgpu::TextureFormat::RGBA8Unorm); !result) {
				std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			wgpu::TextureDescriptor descriptor{};
			descriptor.label = "web capture";
			descriptor.size = {kCaptureWidth, kCaptureHeight, 1};
			descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
			descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
			captureTexture_ = context_.device().CreateTexture(&descriptor);
			captureView_ = captureTexture_.CreateView();
		}
		if (!renderer_.ready(viewerScene_.view, wgpu::TextureFormat::RGBA8Unorm))
			return SDL_APP_CONTINUE;
		if (captureRendered_)
			return SDL_APP_CONTINUE;
		captureRendered_ = true;
		renderer_.beginFrame();
		if (auto result = renderer_.render(
				*viewerScene_.scene,
				viewerScene_.view,
				captureView_,
				wgpu::TextureFormat::RGBA8Unorm,
				kCaptureWidth,
				kCaptureHeight);
			!result) {
			std::fprintf(stderr, "capture render failed: %s\n", result.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		if (options_.dumpFrameGraph) {
			options_.dumpFrameGraph = false;
			std::fputs(renderer_.frameGraphJson().c_str(), stdout);
		}
		renderer_.stats().log(kLogger);
		eos::samples::captureToPng(
			context_.device(),
			context_.queue(),
			captureTexture_,
			kCaptureWidth,
			kCaptureHeight,
			[this](std::vector<uint8_t> png) {
#if defined(__EMSCRIPTEN__)
				if (context_.errorCount() != 0) {
					EM_ASM({
						window.eosCaptureError = "WebGPU reported validation/device errors";
						window.eosCaptureDone = true;
					});
				} else if (!png.empty()) {
					eos_publish_capture(png.data(), static_cast<int>(png.size()));
				} else {
					EM_ASM({
						window.eosCaptureError = "readback returned no pixels";
						window.eosCaptureDone = true;
					});
				}
#else
				if (context_.errorCount() != 0)
					std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
				std::printf("captured %zu bytes (native EOS_CAPTURE)\n", png.size());
#endif
				captureDone_ = true;
			});
		return SDL_APP_CONTINUE;
	}

	AppOptions options_;
	SDL_Window* window_ = nullptr;
	wgpu::Instance instance_;
	eos::gpu::Context context_;
	std::optional<eos::gpu::Surface> surface_;
	eos::render::Renderer renderer_;
	eos::samples::VrmViewerScene viewerScene_;
	wgpu::Texture captureTexture_;
	wgpu::TextureView captureView_;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	bool captureMode_ = false;
	bool captureStarted_ = false;
	bool captureRendered_ = false;
	bool captureDone_ = false;
	bool minimized_ = false;
	eos::math::Vec3f orbitTarget_{};
	float orbitDistance_ = 1.0f;
	float orbitYaw_ = 0.0f;
	float orbitPitch_ = 0.0f;
	eos::math::Vec3f initialTarget_{};
	float initialDistance_ = 1.0f;
	float initialYaw_ = 0.0f;
	float initialPitch_ = 0.0f;
	bool orbiting_ = false;
	std::atomic<bool> suspendRequested_{false};
	std::atomic<bool> resumeRequested_{false};
#if defined(__EMSCRIPTEN__)
	bool announcedReady_ = false;
#endif
};

} // namespace

EOS_DECLARE_SDL3_APP(VrmViewerApp)
