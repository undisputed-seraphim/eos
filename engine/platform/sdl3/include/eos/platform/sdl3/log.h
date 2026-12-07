#pragma once

namespace eos::platform::sdl3 {

// Routes SDL_Log through eos::log. Call once after log::initFromEnvironment().
void installLogBridge();

} // namespace eos::platform::sdl3
