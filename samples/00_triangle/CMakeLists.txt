add_library(eos_triangle_renderer STATIC
  triangle_renderer.cpp)

eos_target_defaults(eos_triangle_renderer)
target_include_directories(eos_triangle_renderer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(eos_triangle_renderer PUBLIC eos::gpu eos::render eos::sample::common)

if(NOT EMSCRIPTEN)
  add_executable(eos_triangle_headless headless.cpp)
  eos_target_defaults(eos_triangle_headless)
  target_link_libraries(eos_triangle_headless PRIVATE eos_triangle_renderer eos::sample::common)
endif()

if(EOS_BUILD_WINDOWED)
  add_executable(eos_triangle main.cpp)
  eos_target_defaults(eos_triangle)
  target_link_libraries(eos_triangle PRIVATE
    eos_triangle_renderer
    eos::log
    eos::platform::sdl3
    eos::sdl3
    eos::sample::common)

  if(EMSCRIPTEN)
    set_target_properties(eos_triangle PROPERTIES SUFFIX ".html")
    target_link_options(eos_triangle PRIVATE
      "-sALLOW_MEMORY_GROWTH=1"
      "-sEXIT_RUNTIME=0"
      "-sENVIRONMENT=web"
      "-sASSERTIONS=$<IF:$<CONFIG:Debug>,2,0>")
  endif()
endif()
