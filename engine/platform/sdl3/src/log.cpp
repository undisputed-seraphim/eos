#include "eos/platform/sdl3/log.h"

#include <SDL3/SDL_log.h>

#include "eos/core/log.h"

namespace eos::platform::sdl3 {
namespace {

void SDLCALL bridge(void*, int category, SDL_LogPriority priority, const char* message) {
	const char* text = message != nullptr ? message : "(null)";
	switch (priority) {
	case SDL_LOG_PRIORITY_VERBOSE:
		EOS_LOG_TRACE("eos.sdl", "[{}] {}", category, text);
		break;
	case SDL_LOG_PRIORITY_DEBUG:
		EOS_LOG_DEBUG("eos.sdl", "[{}] {}", category, text);
		break;
	case SDL_LOG_PRIORITY_INFO:
		EOS_LOG_INFO("eos.sdl", "[{}] {}", category, text);
		break;
	case SDL_LOG_PRIORITY_WARN:
		EOS_LOG_WARN("eos.sdl", "[{}] {}", category, text);
		break;
	case SDL_LOG_PRIORITY_ERROR:
	case SDL_LOG_PRIORITY_CRITICAL:
		EOS_LOG_ERROR("eos.sdl", "[{}] {}", category, text);
		break;
	default:
		EOS_LOG_DEBUG("eos.sdl", "[{}] {}", category, text);
		break;
	}
}

} // namespace

void installLogBridge() { SDL_SetLogOutputFunction(&bridge, nullptr); }

} // namespace eos::platform::sdl3
