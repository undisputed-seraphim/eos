set(_eos_predeform_include_dirs)
foreach(_combo IN ITEMS "0:0:0" "1:1:0" "2:0:1" "3:1:1")
  string(REPLACE ":" ";" _parts "${_combo}")
  list(GET _parts 0 _key)
  list(GET _parts 1 _skin)
  list(GET _parts 2 _morph)
  eos_add_compute_shader(predeform_${_key}
    SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/predeform.slang"
    ENTRY csDeform
    DEFINES "EOS_SKINNING=${_skin}" "EOS_MORPH=${_morph}"
    INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
  list(APPEND _eos_predeform_include_dirs "${EOS_COMPUTE_predeform_${_key}_OUT_DIR}")
endforeach()
eos_add_compute_shader(predeform_bounds
  SOURCE "${CMAKE_SOURCE_DIR}/shaders/eos/predeform.slang"
  ENTRY csBounds
  DEFINES "EOS_SKINNING=0" "EOS_MORPH=0"
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
list(APPEND _eos_predeform_include_dirs "${EOS_COMPUTE_predeform_bounds_OUT_DIR}")

add_library(eos_render STATIC
  src/deform_registry.cpp
  src/draw_list.cpp
  src/draw_submit.cpp
  src/mesh_registry.cpp
  src/frame_graph.cpp
  src/fullscreen_pass.cpp
  src/material_registry.cpp
  src/pipeline_desc.cpp
  src/post_stack.cpp
  src/render_frame.cpp
  src/renderer_deform.cpp
  src/sparse_morph.cpp
  src/render_passes.cpp
  src/render_prepare.cpp
  src/renderer.cpp
  src/renderer_pipelines.cpp
  src/renderer_reload.cpp
  src/scene_extractor.cpp
  src/shadow_system.cpp
  src/texture_registry.cpp
  src/view_data.cpp)

eos_target_defaults(eos_render)
target_include_directories(eos_render PUBLIC include)
target_include_directories(eos_render PRIVATE ${_eos_predeform_include_dirs})
add_dependencies(eos_render eos_compute_shader_predeform_0 eos_compute_shader_predeform_1 eos_compute_shader_predeform_2 eos_compute_shader_predeform_3 eos_compute_shader_predeform_bounds)
target_link_libraries(eos_render PUBLIC eos::core eos::gpu eos::material eos::world eos::builtin_materials)

add_library(eos::render ALIAS eos_render)
