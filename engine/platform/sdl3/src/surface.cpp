#include "eos/platform/sdl3/surface.h"

#include <string>

#include <SDL3/SDL_properties.h>

#if defined(__APPLE__)
#include <SDL3/SDL_metal.h>
#endif

#include "eos/core/log.h"

namespace eos::platform::sdl3 {
namespace {

constexpr const char* kLogger = "eos.platform.sdl3";

[[nodiscard]] Result<wgpu::Surface> finish(const wgpu::Instance& instance, const wgpu::SurfaceDescriptor& descriptor) {
	wgpu::Surface surface = instance.CreateSurface(&descriptor);
	if (!surface) {
		return makeError("wgpuInstanceCreateSurface failed", "eos.platform.sdl3");
	}
	return surface;
}

} // namespace

Result<wgpu::Surface> makeSurface(const wgpu::Instance& instance, SDL_Window* window) {
	if (!window) {
		return makeError("null SDL window", "eos.platform.sdl3");
	}

	const SDL_PropertiesID properties = SDL_GetWindowProperties(window);

#if defined(__EMSCRIPTEN__)
	const char* canvas_id = SDL_GetStringProperty(properties, SDL_PROP_WINDOW_EMSCRIPTEN_CANVAS_ID_STRING, nullptr);
	std::string selector = canvas_id ? canvas_id : "canvas";
	if (!selector.empty() && selector.front() != '#' && selector.front() != '.') {
		selector.insert(selector.begin(), '#');
	}
	const std::string_view selectorView = selector;

	wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector source{};
	source.selector = selectorView;
	wgpu::SurfaceDescriptor descriptor{};
	descriptor.label = "eos-sdl3-canvas";
	descriptor.nextInChain = &source;
	EOS_LOG_DEBUG(kLogger, "creating canvas surface {}", selector);
	return finish(instance, descriptor);

#elif defined(_WIN32)
	void* hwnd = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
	void* hinstance = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER, nullptr);
	if (!hwnd) {
		return makeError("SDL3 window has no HWND", "eos.platform.sdl3");
	}
	wgpu::SurfaceSourceWindowsHWND source{};
	source.hinstance = hinstance;
	source.hwnd = hwnd;
	wgpu::SurfaceDescriptor descriptor{};
	descriptor.label = "eos-sdl3-hwnd";
	descriptor.nextInChain = &source;
	return finish(instance, descriptor);

#elif defined(__ANDROID__)
	void* native_window = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
	if (!native_window) {
		return makeError("SDL3 window has no ANativeWindow", "eos.platform.sdl3");
	}
	wgpu::SurfaceSourceAndroidNativeWindow source{};
	source.window = native_window;
	wgpu::SurfaceDescriptor descriptor{};
	descriptor.label = "eos-sdl3-android";
	descriptor.nextInChain = &source;
	return finish(instance, descriptor);

#elif defined(__APPLE__)
	SDL_MetalView view = SDL_Metal_CreateView(window);
	if (!view) {
		return makeError("SDL_Metal_CreateView failed", "eos.platform.sdl3");
	}
	void* layer = SDL_Metal_GetLayer(view);
	if (!layer) {
		SDL_Metal_DestroyView(view);
		return makeError("SDL_Metal_GetLayer failed", "eos.platform.sdl3");
	}
	// TODO(M1): own the SDL_MetalView together with the surface so it can be
	// destroyed with the swapchain. SDL has no window property for the layer.
	wgpu::SurfaceSourceMetalLayer source{};
	source.layer = layer;
	wgpu::SurfaceDescriptor descriptor{};
	descriptor.label = "eos-sdl3-metal";
	descriptor.nextInChain = &source;
	return finish(instance, descriptor);

#else
	// Linux: SDL can run on Wayland or X11 (or both via XWayland). Ask the
	// window which native handles actually exist.
	void* wayland_display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
	void* wayland_surface = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
	if (wayland_display && wayland_surface) {
		wgpu::SurfaceSourceWaylandSurface source{};
		source.display = wayland_display;
		source.surface = wayland_surface;
		wgpu::SurfaceDescriptor descriptor{};
		descriptor.label = "eos-sdl3-wayland";
		descriptor.nextInChain = &source;
		EOS_LOG_DEBUG(kLogger, "creating Wayland surface");
		return finish(instance, descriptor);
	}

	void* x11_display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
	const Sint64 x11_window = SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
	if (x11_display && x11_window != 0) {
		wgpu::SurfaceSourceXlibWindow source{};
		source.display = x11_display;
		source.window = static_cast<uint64_t>(x11_window);
		wgpu::SurfaceDescriptor descriptor{};
		descriptor.label = "eos-sdl3-x11";
		descriptor.nextInChain = &source;
		EOS_LOG_DEBUG(kLogger, "creating X11 surface");
		return finish(instance, descriptor);
	}

	return makeError(
		"SDL3 window has neither Wayland nor X11 handles; is a video driver selected?", "eos.platform.sdl3");
#endif
}

} // namespace eos::platform::sdl3
