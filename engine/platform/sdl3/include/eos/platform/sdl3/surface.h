#pragma once

#include <expected>

#include <SDL3/SDL_video.h>
#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"

namespace eos::platform::sdl3 {

// The only place in the repository that translates SDL's native window handles
// into a WebGPU surface source. The engine core never sees SDL types.
[[nodiscard]] Result<wgpu::Surface> makeSurface(const wgpu::Instance& instance, SDL_Window* window);

} // namespace eos::platform::sdl3
