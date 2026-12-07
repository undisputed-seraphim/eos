#pragma once

// SDL's callback-based entry points must be requested before SDL_main.h is
// included, and exactly one translation unit per executable may use
// EOS_DECLARE_SDL3_APP.
#ifndef SDL_MAIN_USE_CALLBACKS
#define SDL_MAIN_USE_CALLBACKS 1
#endif

#include <memory>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_main.h>

// The app type provides:
//   SDL_AppResult init(int argc, char** argv);
//   SDL_AppResult iterate();
//   SDL_AppResult event(const SDL_Event& event);
//   void          quit(SDL_AppResult result);
//
// The instance is owned by SDL through appstate, so it is destroyed in
// SDL_AppQuit before SDL_Quit and before static destruction.
#define EOS_DECLARE_SDL3_APP(AppType)                                                                                  \
	extern "C" SDL_AppResult SDLCALL SDL_AppInit(void** appstate, int argc, char** argv) {                             \
		auto app = std::make_unique<AppType>();                                                                        \
		const SDL_AppResult result = app->init(argc, argv);                                                            \
		if (result == SDL_APP_FAILURE) {                                                                               \
			app->quit(result);                                                                                         \
			return result;                                                                                             \
		}                                                                                                              \
		*appstate = app.release();                                                                                     \
		return result;                                                                                                 \
	}                                                                                                                  \
	extern "C" SDL_AppResult SDLCALL SDL_AppIterate(void* appstate) {                                                  \
		auto* app = static_cast<AppType*>(appstate);                                                                   \
		return app ? app->iterate() : SDL_APP_CONTINUE;                                                                \
	}                                                                                                                  \
	extern "C" SDL_AppResult SDLCALL SDL_AppEvent(void* appstate, SDL_Event* event) {                                  \
		auto* app = static_cast<AppType*>(appstate);                                                                   \
		return app ? app->event(*event) : SDL_APP_CONTINUE;                                                            \
	}                                                                                                                  \
	extern "C" void SDLCALL SDL_AppQuit(void* appstate, SDL_AppResult result) {                                        \
		auto* app = static_cast<AppType*>(appstate);                                                                   \
		if (app == nullptr) {                                                                                          \
			return;                                                                                                    \
		}                                                                                                              \
		app->quit(result);                                                                                             \
		delete app;                                                                                                    \
	}
