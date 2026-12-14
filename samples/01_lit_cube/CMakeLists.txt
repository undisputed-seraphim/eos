eos_add_shader_pack(lit_pbcel
  SOURCE "${CMAKE_SOURCE_DIR}/materials/default.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_unlit
  SOURCE "${CMAKE_SOURCE_DIR}/materials/unlit.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_output
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/output.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME output
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_prepass
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/prepass.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME prepass
  PASS_KIND prepass
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_shadow
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/shadow.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME shadow
  PASS_KIND shadow
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_flat
  SOURCE "${CMAKE_SOURCE_DIR}/materials/flat.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_mtoon
  SOURCE "${CMAKE_SOURCE_DIR}/materials/mtoon.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_edges
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/edges.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME edges
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_edge_mask
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/edge_mask.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME edge_mask
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_hair
  SOURCE "${CMAKE_SOURCE_DIR}/materials/hair.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
eos_add_shader_pack(lit_eyebrow
  SOURCE "${CMAKE_SOURCE_DIR}/materials/eyebrow.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")

add_library(eos_lit_cube_content STATIC
  sample_content.cpp)

eos_target_defaults(eos_lit_cube_content)
target_include_directories(eos_lit_cube_content PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${EOS_SHADER_lit_pbcel_OUT_DIR}"
  "${EOS_SHADER_lit_unlit_OUT_DIR}"
  "${EOS_SHADER_lit_output_OUT_DIR}"
  "${EOS_SHADER_lit_prepass_OUT_DIR}"
  "${EOS_SHADER_lit_shadow_OUT_DIR}"
  "${EOS_SHADER_lit_flat_OUT_DIR}"
  "${EOS_SHADER_lit_mtoon_OUT_DIR}"
  "${EOS_SHADER_lit_edges_OUT_DIR}"
  "${EOS_SHADER_lit_edge_mask_OUT_DIR}"
  "${EOS_SHADER_lit_hair_OUT_DIR}"
  "${EOS_SHADER_lit_eyebrow_OUT_DIR}")
target_link_libraries(eos_lit_cube_content PUBLIC
  eos::render)
add_dependencies(eos_lit_cube_content
  eos_shader_pack_lit_pbcel
  eos_shader_pack_lit_unlit
  eos_shader_pack_lit_output
  eos_shader_pack_lit_prepass
  eos_shader_pack_lit_shadow
  eos_shader_pack_lit_flat
  eos_shader_pack_lit_mtoon
  eos_shader_pack_lit_edges
  eos_shader_pack_lit_edge_mask
  eos_shader_pack_lit_hair
  eos_shader_pack_lit_eyebrow)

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
    EOS_MATERIAL_JSON="${EOS_SHADER_lit_pbcel_OUT_DIR}/lit_pbcel.json"
    EOS_UNLIT_MATERIAL_JSON="${EOS_SHADER_lit_unlit_OUT_DIR}/lit_unlit.json"
    EOS_FLAT_MATERIAL_JSON="${EOS_SHADER_lit_flat_OUT_DIR}/lit_flat.json")

  if(EMSCRIPTEN)
    set_target_properties(eos_lit_cube PROPERTIES SUFFIX ".html")
    target_link_options(eos_lit_cube PRIVATE
      "-sALLOW_MEMORY_GROWTH=1"
      "-sEXIT_RUNTIME=0"
      "-sENVIRONMENT=web"
      "-sASSERTIONS=0")
  endif()
endif()
