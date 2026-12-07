#pragma once

#include <webgpu/webgpu_cpp.h>

namespace eos::gpu {

// Native callbacks fire only while ProcessEvents() is pumping, keeping all wgpu
// work on the GPU thread. The browser delivers callbacks on its own event loop.
[[nodiscard]] constexpr wgpu::CallbackMode callbackMode() noexcept {
#if defined(__EMSCRIPTEN__)
	return wgpu::CallbackMode::AllowSpontaneous;
#else
	return wgpu::CallbackMode::AllowProcessEvents;
#endif
}

} // namespace eos::gpu
