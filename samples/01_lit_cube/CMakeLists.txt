add_library(eos_lit_cube_content STATIC
  sample_content.cpp)

eos_target_defaults(eos_lit_cube_content)
target_include_directories(eos_lit_cube_content PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(eos_lit_cube_content PUBLIC
  eos::render
  eos::builtin_materials)

if(NOT EMSCRIPTEN)
  add_executable(eos_lit_cube_headless headless.cpp)
  eos_target_defaults(eos_lit_cube_headless)
  target_link_libraries(eos_lit_cube_headless PRIVATE
    eos_lit_cube_content
    eos::sample::common)
endif()

if(EOS_BUILD_WINDOWED)
  add_executable(eos_lit_cube main.cpp)
  eos_target_defaults(eos_lit_cube)
  target_link_libraries(eos_lit_cube PRIVATE
    eos_lit_cube_content
    eos::log
    eos::platform::sdl3
    eos::sdl3
    eos::sample::common)
  target_compile_definitions(eos_lit_cube PRIVATE
    EOS_MATERIAL_JSON="${EOS_BUILTIN_MATERIALS_SHADER_DIR}/lit_pbcel/lit_pbcel.json"
    EOS_UNLIT_MATERIAL_JSON="${EOS_BUILTIN_MATERIALS_SHADER_DIR}/lit_unlit/lit_unlit.json"
    EOS_FLAT_MATERIAL_JSON="${EOS_BUILTIN_MATERIALS_SHADER_DIR}/lit_flat/lit_flat.json")

  if(EMSCRIPTEN)
    set_target_properties(eos_lit_cube PROPERTIES SUFFIX ".html")
    target_link_options(eos_lit_cube PRIVATE
      "-sALLOW_MEMORY_GROWTH=1"
      "-sEXIT_RUNTIME=0"
      "-sENVIRONMENT=web"
      "-sASSERTIONS=0")
  endif()
endif()
