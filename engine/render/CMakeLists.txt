add_library(eos_render STATIC
  src/deform_registry.cpp
  src/draw_submit.cpp
  src/frame_data.cpp
  src/mesh_registry.cpp
  src/frame_graph.cpp
  src/fullscreen_pass.cpp
  src/material_registry.cpp
  src/pipeline_desc.cpp
  src/render_passes.cpp
  src/render_prepare.cpp
  src/renderer.cpp
  src/scene_extractor.cpp
  src/shadow.cpp
  src/texture_registry.cpp)

eos_target_defaults(eos_render)
target_include_directories(eos_render PUBLIC include)
target_link_libraries(eos_render PUBLIC eos::core eos::gpu eos::material eos::world eos::builtin_materials)

add_library(eos::render ALIAS eos_render)
