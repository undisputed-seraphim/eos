#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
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
#include "eos/world/scene.h"
#include "gltf_scene.h"
#include "sample_content.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, eos_is_capture, (),
      { return new URLSearchParams(location.search).has('capture') ? 1 : 0; });

EM_JS(int, eos_alpha_model_param, (), {
  return new URLSearchParams(location.search).get('model') === 'alpha' ? 1 : 0;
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

constexpr const char* kLogger = "eos.samples.gltf_viewer";
constexpr uint32_t kCaptureWidth = 512;
constexpr uint32_t kCaptureHeight = 512;

struct ViewerOptions {
	std::string model = EOS_DEFAULT_MODEL;
	float ev100 = 14.0f;
	float animationTime = -1.0f;
	bool dumpFrameGraph = false;
};

bool parseFloat(std::string_view text, float& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseArgs(int argc, char** argv, ViewerOptions& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--model" && i + 1 < argc) {
			options.model = argv[++i];
		} else if (arg == "--ev" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.ev100))
				return false;
		} else if (arg == "--animation-time" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.animationTime))
				return false;
		} else if (arg == "--dump-frame-graph") {
			options.dumpFrameGraph = true;
		} else {
			std::fprintf(
				stderr,
				"usage: eos_gltf_viewer [--model FILE] [--ev EV100] [--animation-time SECONDS] [--dump-frame-graph]\n");
			return false;
		}
	}
	return true;
}

class GltfViewerApp {
public:
	SDL_AppResult init(int argc, char** argv) {
		if (!parseArgs(argc, argv, options_))
			return SDL_APP_FAILURE;
		eos::log::initFromEnvironment();
		eos::log::installNative();
		eos::platform::sdl3::installLogBridge();

#if defined(__EMSCRIPTEN__)
		SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR, "#canvas");
#endif

		if (!SDL_Init(SDL_INIT_VIDEO)) {
			std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
			return SDL_APP_FAILURE;
		}

		window_ = SDL_CreateWindow("eos - glTF viewer", 960, 540, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
		if (!window_) {
			std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
			return SDL_APP_FAILURE;
		}
		SDL_AddEventWatch(&GltfViewerApp::eventWatch, this);
		EOS_LOG_INFO(kLogger, "window created");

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

		eos::gpu::Context::Options options;
		options.compatibleSurface = surface_->handle();
		context_.begin(instance_, options);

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

#if defined(EOS_MATERIAL_JSON) && defined(EOS_FLAT_MATERIAL_JSON) && !defined(__EMSCRIPTEN__)
		hotReloadCheck();
#endif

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
		if (!renderer_.ready(view_, surface_->format())) {
			if (auto result = renderer_.prepare(*scene_, surface_->format()); !result) {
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

		renderer_.beginFrame();
		if (auto result = renderer_.render(*scene_, view_, frame->view, surface_->format(), width_, height_); !result) {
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
				outputTransform_ = outputTransform_ == 0 ? 1 : 0;
				view_.outputTransform = outputTransform_;
				EOS_LOG_INFO(kLogger, "output transform: {}", outputTransform_);
			} else if (event.key.key == SDLK_R) {
				resetCamera();
			} else if (event.key.key == SDLK_LEFTBRACKET || event.key.key == SDLK_RIGHTBRACKET) {
				const float step = event.key.key == SDLK_LEFTBRACKET ? -0.5f : 0.5f;
				scene_->camera.ev100 = std::clamp(scene_->camera.ev100 + step, -10.0f, 30.0f);
				EOS_LOG_INFO(kLogger, "EV100: {}", scene_->camera.ev100);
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
			orbitDistance_ = std::clamp(orbitDistance_ * std::exp(-event.wheel.y * 0.1f), 0.05f, 1.0e4f);
			updateCameraFromOrbit();
			return SDL_APP_CONTINUE;
		default:
			return SDL_APP_CONTINUE;
		}
	}

	void quit(SDL_AppResult result) {
		(void)result;
		if (window_)
			SDL_RemoveEventWatch(&GltfViewerApp::eventWatch, this);
		captureTexture_ = {};
		captureView_ = {};
		assetInstance_ = {};
		resources_.reset();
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
		auto* self = static_cast<GltfViewerApp*>(userdata);
		if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
			self->suspendRequested_.store(true, std::memory_order_release);
		} else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND || event->type == SDL_EVENT_WINDOW_RESTORED) {
			self->resumeRequested_.store(true, std::memory_order_release);
		}
		return true;
	}

	bool configureScene() {
#if defined(__EMSCRIPTEN__)
		const std::string path = eos_alpha_model_param() != 0 ? "/assets/AlphaBlendModeTest/AlphaBlendModeTest.gltf"
															  : "/assets/DamagedHelmet/DamagedHelmet.gltf";
#else
		const std::string path = options_.model;
#endif
		auto asset = eos::assets::loadGltf(path);
		if (!asset) {
			std::fprintf(stderr, "glTF load failed: %s\n", asset.error().message.c_str());
			return false;
		}

		auto built = eos::samples::buildGltfScene(renderer_, *asset, options_.ev100, options_.animationTime);
		if (!built) {
			std::fprintf(stderr, "glTF scene setup failed: %s\n", built.error().message.c_str());
			return false;
		}
		assetInstance_ = {};
		scene_ = std::move(built->scene);
		assetInstance_ = std::move(built->instance);
		resources_ = std::move(built->resources);
		view_ = built->view;
		view_.outputTransform = outputTransform_;
		initOrbit();
		return true;
	}

	void initOrbit() {
		orbitTarget_ = scene_->camera.target;
		const eos::math::Vec3f offset = scene_->camera.position - orbitTarget_;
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
		scene_->camera.position = orbitTarget_ + eos::math::Vec3f{
													 orbitDistance_ * cosPitch * std::sin(orbitYaw_),
													 orbitDistance_ * std::sin(orbitPitch_),
													 orbitDistance_ * cosPitch * std::cos(orbitYaw_)};
		scene_->camera.target = orbitTarget_;
	}

	void resetCamera() {
		orbitTarget_ = initialTarget_;
		orbitDistance_ = initialDistance_;
		orbitYaw_ = initialYaw_;
		orbitPitch_ = initialPitch_;
		updateCameraFromOrbit();
		EOS_LOG_INFO(kLogger, "camera reset");
	}

#if defined(EOS_MATERIAL_JSON) && defined(EOS_FLAT_MATERIAL_JSON) && !defined(__EMSCRIPTEN__)
	void hotReloadCheck() {
		const char* paths[2] = {EOS_MATERIAL_JSON, EOS_FLAT_MATERIAL_JSON};
		for (size_t index = 0; index < 2; ++index) {
			std::error_code error;
			const auto writeTime = std::filesystem::last_write_time(paths[index], error);
			if (error || writeTime == lastMaterialWrite_[index])
				continue;
			lastMaterialWrite_[index] = writeTime;
			if (auto result = renderer_.reloadMaterialPackFromFile(paths[index]); !result) {
				EOS_LOG_WARN(kLogger, "hot reload failed: {}", result.error().message);
			}
		}
	}
#endif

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
			if (auto result = renderer_.prepare(*scene_, wgpu::TextureFormat::RGBA8Unorm); !result) {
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
		if (!renderer_.ready(view_, wgpu::TextureFormat::RGBA8Unorm))
			return SDL_APP_CONTINUE;
		if (captureRendered_)
			return SDL_APP_CONTINUE;

		captureRendered_ = true;
		renderer_.beginFrame();
		if (auto result = renderer_.render(
				*scene_, view_, captureView_, wgpu::TextureFormat::RGBA8Unorm, kCaptureWidth, kCaptureHeight);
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

	ViewerOptions options_;
	SDL_Window* window_ = nullptr;
	wgpu::Instance instance_;
	eos::gpu::Context context_;
	std::optional<eos::gpu::Surface> surface_;
	eos::render::Renderer renderer_;
	eos::render::View view_;
	std::unique_ptr<eos::world::Scene> scene_ = std::make_unique<eos::world::Scene>();
	eos::asset_runtime::Instance assetInstance_;
	std::shared_ptr<eos::asset_runtime::AssetResources> resources_;
	wgpu::Texture captureTexture_;
	wgpu::TextureView captureView_;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	std::array<std::filesystem::file_time_type, 2> lastMaterialWrite_{};
	bool captureMode_ = false;
	bool captureStarted_ = false;
	bool captureRendered_ = false;
	bool captureDone_ = false;
	bool minimized_ = false;
	uint32_t outputTransform_ = 1;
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

EOS_DECLARE_SDL3_APP(GltfViewerApp)
