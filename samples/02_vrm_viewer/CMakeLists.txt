if(NOT EMSCRIPTEN)
  add_executable(eos_vrm_viewer_headless headless.cpp vrm_scene.cpp)
  eos_target_defaults(eos_vrm_viewer_headless)
  target_link_libraries(eos_vrm_viewer_headless PRIVATE
    eos_lit_cube_content
    eos::assets
    eos::asset_runtime
    eos::sample::common)
  target_compile_definitions(eos_vrm_viewer_headless PRIVATE
    EOS_DEFAULT_VRM="${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm")
endif()

if(EOS_BUILD_WINDOWED)
  add_executable(eos_vrm_viewer main.cpp vrm_scene.cpp)
  eos_target_defaults(eos_vrm_viewer)
  target_link_libraries(eos_vrm_viewer PRIVATE
    eos_lit_cube_content
    eos::assets
    eos::asset_runtime
    eos::log
    eos::platform::sdl3
    eos::sdl3
    eos::sample::common)
  target_compile_definitions(eos_vrm_viewer PRIVATE
    EOS_DEFAULT_VRM="${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm")

  if(EMSCRIPTEN)
    set_target_properties(eos_vrm_viewer PROPERTIES SUFFIX ".html")
    target_link_options(eos_vrm_viewer PRIVATE
      "-sALLOW_MEMORY_GROWTH=1"
      "-sEXIT_RUNTIME=0"
      "-sENVIRONMENT=web"
      "-sASSERTIONS=0"
      "--preload-file=${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm@/assets/Seed-san.vrm"
      "--preload-file=${CMAKE_SOURCE_DIR}/tests/fixtures/VrmDeform.vrm@/assets/VrmDeform.vrm")
  endif()
endif()
