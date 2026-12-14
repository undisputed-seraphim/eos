if(NOT EMSCRIPTEN)
  add_executable(eos_gltf_viewer_headless headless.cpp gltf_scene.cpp)
  eos_target_defaults(eos_gltf_viewer_headless)
  target_link_libraries(eos_gltf_viewer_headless PRIVATE
    eos_lit_cube_content
    eos::assets
    eos::scene
    eos::sample::common)
  target_compile_definitions(eos_gltf_viewer_headless PRIVATE
    EOS_DEFAULT_MODEL="${CMAKE_SOURCE_DIR}/tests/assets/DamagedHelmet/DamagedHelmet.gltf"
    EOS_MATERIAL_JSON="${CMAKE_BINARY_DIR}/samples/01_lit_cube/shaders/lit_pbcel/lit_pbcel.json")
endif()

if(EOS_BUILD_WINDOWED)
  add_executable(eos_gltf_viewer main.cpp gltf_scene.cpp)
  eos_target_defaults(eos_gltf_viewer)
  target_link_libraries(eos_gltf_viewer PRIVATE
    eos_lit_cube_content
    eos::assets
    eos::scene
    eos::log
    eos::platform::sdl3
    eos::sdl3
    eos::sample::common)
  target_compile_definitions(eos_gltf_viewer PRIVATE
    EOS_DEFAULT_MODEL="${CMAKE_SOURCE_DIR}/tests/assets/DamagedHelmet/DamagedHelmet.gltf"
    EOS_MATERIAL_JSON="${CMAKE_BINARY_DIR}/samples/01_lit_cube/shaders/lit_pbcel/lit_pbcel.json"
    EOS_FLAT_MATERIAL_JSON="${CMAKE_BINARY_DIR}/samples/01_lit_cube/shaders/lit_flat/lit_flat.json")

  if(EMSCRIPTEN)
    set_target_properties(eos_gltf_viewer PROPERTIES SUFFIX ".html")
    target_link_options(eos_gltf_viewer PRIVATE
      "-sALLOW_MEMORY_GROWTH=1"
      "-sEXIT_RUNTIME=0"
      "-sENVIRONMENT=web"
      "-sASSERTIONS=0"
      "--preload-file=${CMAKE_SOURCE_DIR}/tests/assets/DamagedHelmet@/assets/DamagedHelmet"
      "--preload-file=${CMAKE_SOURCE_DIR}/tests/assets/AlphaBlendModeTest@/assets/AlphaBlendModeTest")
  endif()
endif()
