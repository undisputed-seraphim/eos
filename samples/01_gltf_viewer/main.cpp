#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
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
#include "eos/render/scene.h"
#include "material_renderer.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, eos_is_capture, (),
      { return new URLSearchParams(location.search).has('capture') ? 1 : 0; });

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

class GltfViewerApp {
public:
	SDL_AppResult init(int argc, char** argv) {
		(void)argc;
		(void)argv;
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
			if (auto result = renderer_.initialize(context_); !result) {
				std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			if (!configureScene())
				return SDL_APP_FAILURE;
		}

#if defined(EOS_MATERIAL_JSON) && !defined(__EMSCRIPTEN__)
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
		if (!renderer_.ready(surface_->format())) {
			if (auto result = renderer_.prepare(surface_->format()); !result) {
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

		if (auto result = renderer_.render(frame->view, surface_->format(), width_, height_); !result) {
			std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
			return SDL_APP_FAILURE;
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
				renderer_.setOutputTransform(outputTransform_);
				EOS_LOG_INFO(kLogger, "output transform: {}", outputTransform_);
			}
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
		const std::string path = "/assets/DamagedHelmet/DamagedHelmet.gltf";
#else
		const std::string path = EOS_DEFAULT_MODEL;
#endif
		auto asset = eos::assets::loadGltf(path);
		if (!asset) {
			std::fprintf(stderr, "glTF load failed: %s\n", asset.error().message.c_str());
			return false;
		}
		if (asset->nodes.empty() || asset->meshes.empty()) {
			std::fprintf(stderr, "glTF has no renderable mesh\n");
			return false;
		}

		const eos::assets::RenderNode& node = asset->nodes[0];
		const eos::assets::Mesh& mesh = asset->meshes[node.mesh];
		eos::assets::Material material;
		if (node.material < asset->materials.size())
			material = asset->materials[node.material];

		std::vector<eos::samples::MeshVertex> vertices;
		vertices.reserve(mesh.vertices.size());
		for (const eos::assets::MeshVertex& vertex : mesh.vertices) {
			vertices.push_back({
				{vertex.position.x, vertex.position.y, vertex.position.z},
				{vertex.normal.x, vertex.normal.y, vertex.normal.z},
				{vertex.uv.x, vertex.uv.y},
			});
		}

		if (auto result = renderer_.setMesh(vertices, mesh.indices); !result) {
			std::fprintf(stderr, "mesh setup failed: %s\n", result.error().message.c_str());
			return false;
		}
		if (auto result = renderer_.setBaseColor(material.baseColor); !result) {
			std::fprintf(stderr, "material setup failed: %s\n", result.error().message.c_str());
			return false;
		}
		if (material.baseColorTexture < asset->textures.size()) {
			const eos::assets::Texture& texture = asset->textures[material.baseColorTexture];
			std::vector<eos::samples::TextureLevelView> levels;
			levels.reserve(texture.levels.size());
			for (const eos::assets::TextureLevel& level : texture.levels)
				levels.push_back({level.rgba8.data(), level.width, level.height});
			if (auto result = renderer_.setBaseColorTexture(levels, texture.srgb); !result) {
				std::fprintf(stderr, "texture setup failed: %s\n", result.error().message.c_str());
				return false;
			}
		} else {
			const uint8_t white[4] = {255, 255, 255, 255};
			if (auto result = renderer_.setBaseColorTexture(white, 1, 1, true); !result) {
				std::fprintf(stderr, "texture setup failed: %s\n", result.error().message.c_str());
				return false;
			}
		}

		eos::render::Camera camera;
		camera.position = asset->bounds.center();
		const eos::math::Vec3f extents = asset->bounds.extents();
		const float radius = std::max({extents.x, extents.y, extents.z});
		camera.fovYRadians = eos::math::radians(45.0f);
		const float distance = radius / std::tan(camera.fovYRadians * 0.5f) * 1.7f;
		camera.position += eos::math::normalize(eos::math::Vec3f{0.6f, 0.35f, 1.0f}) * distance;
		camera.target = asset->bounds.center();
		camera.ev100 = 14.0f;

		eos::render::DirectionalLight light;
		light.direction = {0.4f, 0.8f, 0.6f};
		light.color = {1.0f, 0.96f, 0.9f};
		light.illuminance = 100000.0f;

		eos::render::Scene scene;
		scene.camera = camera;
		scene.light = light;
		// The uploaded mesh/material belongs to the first node; instance every
		// node that shares them so the manager path is exercised.
		for (const eos::assets::RenderNode& candidate : asset->nodes) {
			if (candidate.mesh != node.mesh || candidate.material != node.material)
				continue;
			const eos::render::Entity entity = scene.create();
			scene.transforms().setLocal(entity, candidate.transform);
			scene.renderables().add(entity, {.mesh = 0, .material = 0});
		}
		scene_ = std::move(scene);
		renderer_.setCamera(scene_.camera);
		renderer_.setLight(scene_.light);
		if (auto result = renderer_.setRenderItems(scene_.buildRenderItems()); !result) {
			std::fprintf(stderr, "render item setup failed: %s\n", result.error().message.c_str());
			return false;
		}
		return true;
	}

#if defined(EOS_MATERIAL_JSON) && !defined(__EMSCRIPTEN__)
	void hotReloadCheck() {
		std::error_code error;
		const auto writeTime = std::filesystem::last_write_time(EOS_MATERIAL_JSON, error);
		if (error)
			return;
		if (writeTime == lastMaterialWrite_)
			return;
		lastMaterialWrite_ = writeTime;
		if (auto result = renderer_.reloadMaterialFromFile(EOS_MATERIAL_JSON); !result) {
			EOS_LOG_WARN(kLogger, "hot reload failed: {}", result.error().message);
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
			if (auto result = renderer_.prepare(wgpu::TextureFormat::RGBA8Unorm); !result) {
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
		if (!renderer_.ready(wgpu::TextureFormat::RGBA8Unorm))
			return SDL_APP_CONTINUE;
		if (captureRendered_)
			return SDL_APP_CONTINUE;

		captureRendered_ = true;
		if (auto result =
				renderer_.render(captureView_, wgpu::TextureFormat::RGBA8Unorm, kCaptureWidth, kCaptureHeight);
			!result) {
			std::fprintf(stderr, "capture render failed: %s\n", result.error().message.c_str());
			return SDL_APP_FAILURE;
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

	SDL_Window* window_ = nullptr;
	wgpu::Instance instance_;
	eos::gpu::Context context_;
	std::optional<eos::gpu::Surface> surface_;
	eos::samples::MaterialRenderer renderer_;
	eos::render::Scene scene_;
	wgpu::Texture captureTexture_;
	wgpu::TextureView captureView_;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	std::filesystem::file_time_type lastMaterialWrite_{};
	bool captureMode_ = false;
	bool captureStarted_ = false;
	bool captureRendered_ = false;
	bool captureDone_ = false;
	bool minimized_ = false;
	uint32_t outputTransform_ = 1;
	std::atomic<bool> suspendRequested_{false};
	std::atomic<bool> resumeRequested_{false};
#if defined(__EMSCRIPTEN__)
	bool announcedReady_ = false;
#endif
};

} // namespace

EOS_DECLARE_SDL3_APP(GltfViewerApp)
