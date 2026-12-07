add_library(eos_platform_sdl3 STATIC
  src/log.cpp
  src/surface.cpp)

eos_target_defaults(eos_platform_sdl3)
target_include_directories(eos_platform_sdl3 PUBLIC include)
target_link_libraries(eos_platform_sdl3 PUBLIC eos::core eos::gpu eos::sdl3)

add_library(eos::platform::sdl3 ALIAS eos_platform_sdl3)
