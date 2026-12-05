#pragma once

// SDL's callback-based entry points must be requested before SDL_main.h is
// included, and exactly one translation unit per executable may use
// EOS_DECLARE_SDL3_APP.
#ifndef SDL_MAIN_USE_CALLBACKS
#define SDL_MAIN_USE_CALLBACKS 1
#endif

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_main.h>

// The app type provides:
//   SDL_AppResult init(int argc, char** argv);
//   SDL_AppResult iterate();
//   SDL_AppResult event(const SDL_Event& event);
//   void          quit(SDL_AppResult result);
#define EOS_DECLARE_SDL3_APP(AppType)                                                                                  \
	namespace {                                                                                                        \
	AppType g_eos_sdl3_app;                                                                                            \
	}                                                                                                                  \
	extern "C" SDL_AppResult SDLCALL SDL_AppInit(void** appstate, int argc, char** argv) {                             \
		(void)appstate;                                                                                                \
		return g_eos_sdl3_app.init(argc, argv);                                                                        \
	}                                                                                                                  \
	extern "C" SDL_AppResult SDLCALL SDL_AppIterate(void* appstate) {                                                  \
		(void)appstate;                                                                                                \
		return g_eos_sdl3_app.iterate();                                                                               \
	}                                                                                                                  \
	extern "C" SDL_AppResult SDLCALL SDL_AppEvent(void* appstate, SDL_Event* event) {                                  \
		(void)appstate;                                                                                                \
		return g_eos_sdl3_app.event(*event);                                                                           \
	}                                                                                                                  \
	extern "C" void SDLCALL SDL_AppQuit(void* appstate, SDL_AppResult result) {                                        \
		(void)appstate;                                                                                                \
		g_eos_sdl3_app.quit(result);                                                                                   \
	}
