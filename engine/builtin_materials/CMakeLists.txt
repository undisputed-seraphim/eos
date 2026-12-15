set(_builtin_material_packs
  lit_pbcel:${CMAKE_SOURCE_DIR}/materials/default.slang
  lit_unlit:${CMAKE_SOURCE_DIR}/materials/unlit.slang
  lit_flat:${CMAKE_SOURCE_DIR}/materials/flat.slang
  lit_mtoon:${CMAKE_SOURCE_DIR}/materials/mtoon.slang
  lit_hair:${CMAKE_SOURCE_DIR}/materials/hair.slang
  lit_eyebrow:${CMAKE_SOURCE_DIR}/materials/eyebrow.slang)

foreach(_entry IN LISTS _builtin_material_packs)
  # Split only at the first colon so Windows drive-letter paths survive.
  string(FIND "${_entry}" ":" _separator)
  if(_separator LESS 0)
    message(FATAL_ERROR "invalid builtin material pack entry: ${_entry}")
  endif()
  string(SUBSTRING "${_entry}" 0 ${_separator} _name)
  math(EXPR _source_start "${_separator} + 1")
  string(SUBSTRING "${_entry}" ${_source_start} -1 _source)
  eos_add_shader_pack(${_name}
    SOURCE "${_source}"
    VARIANTS 1
    INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
  list(APPEND _builtin_include_dirs "${EOS_SHADER_${_name}_OUT_DIR}")
  list(APPEND _builtin_pack_targets eos_shader_pack_${_name})
endforeach()

eos_add_shader_pack(lit_output
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/output.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME output
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_output_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_output)

eos_add_shader_pack(lit_prepass
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/prepass.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME prepass
  PASS_KIND prepass
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_prepass_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_prepass)

eos_add_shader_pack(lit_shadow
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/shadow.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME shadow
  PASS_KIND shadow
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_shadow_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_shadow)

eos_add_shader_pack(lit_edges
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/edges.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME edges
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_edges_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_edges)

eos_add_shader_pack(lit_edge_mask
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/edge_mask.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME edge_mask
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_edge_mask_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_edge_mask)

eos_add_shader_pack(lit_bloom_down
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/bloom_down.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME bloom_down
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_bloom_down_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_bloom_down)

eos_add_shader_pack(lit_bloom_up
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/bloom_up.slang"
  VARIANTS 1
  LEGACY_PASS_SPEC
  PASS_NAME bloom_up
  PASS_KIND custom
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _builtin_include_dirs "${EOS_SHADER_lit_bloom_up_OUT_DIR}")
list(APPEND _builtin_pack_targets eos_shader_pack_lit_bloom_up)

add_library(eos_builtin_materials STATIC
  src/builtin_materials.cpp)

eos_target_defaults(eos_builtin_materials)
target_include_directories(eos_builtin_materials PUBLIC
  include
  ${_builtin_include_dirs})
add_dependencies(eos_builtin_materials ${_builtin_pack_targets})

add_library(eos::builtin_materials ALIAS eos_builtin_materials)
set(EOS_BUILTIN_MATERIALS_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders" CACHE PATH
    "Directory containing generated builtin material pack JSON files")
