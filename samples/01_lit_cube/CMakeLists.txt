eos_add_shader_pack(lit_default
  SOURCE "${CMAKE_SOURCE_DIR}/materials/default.slang"
  VARIANTS 2
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_output
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/output.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_prepass
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/prepass.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")

add_library(eos_lit_cube_renderer STATIC
  material_renderer.cpp)

eos_target_defaults(eos_lit_cube_renderer)
target_include_directories(eos_lit_cube_renderer PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${EOS_SHADER_lit_default_OUT_DIR}"
  "${EOS_SHADER_lit_output_OUT_DIR}"
  "${EOS_SHADER_lit_prepass_OUT_DIR}")
target_link_libraries(eos_lit_cube_renderer PUBLIC
  eos::gpu
  eos::render
  eos::material
  eos::sample::common)
add_dependencies(eos_lit_cube_renderer
  eos_shader_pack_lit_default
  eos_shader_pack_lit_output
  eos_shader_pack_lit_prepass)

if(NOT EMSCRIPTEN)
  add_executable(eos_lit_cube_headless headless.cpp)
  eos_target_defaults(eos_lit_cube_headless)
  target_link_libraries(eos_lit_cube_headless PRIVATE
    eos_lit_cube_renderer
    eos::sample::common)
endif()

if(EOS_BUILD_WINDOWED)
  add_executable(eos_lit_cube main.cpp)
  eos_target_defaults(eos_lit_cube)
  target_link_libraries(eos_lit_cube PRIVATE
    eos_lit_cube_renderer
    eos::log
    eos::platform::sdl3
    eos::sdl3
    eos::sample::common)
  target_compile_definitions(eos_lit_cube PRIVATE
    EOS_MATERIAL_JSON="${EOS_SHADER_lit_default_OUT_DIR}/lit_default.json")

  if(EMSCRIPTEN)
    set_target_properties(eos_lit_cube PROPERTIES SUFFIX ".html")
    target_link_options(eos_lit_cube PRIVATE
      "-sALLOW_MEMORY_GROWTH=1"
      "-sEXIT_RUNTIME=0"
      "-sENVIRONMENT=web"
      "-sASSERTIONS=0")
  endif()
endif()
