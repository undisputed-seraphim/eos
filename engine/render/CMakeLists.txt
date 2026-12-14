add_library(eos_render STATIC
  src/animation.cpp
  src/entity.cpp
  src/frame_data.cpp
  src/frame_graph.cpp
  src/pipeline_desc.cpp
  src/renderable.cpp
  src/renderer.cpp
  src/scene.cpp
  src/shadow.cpp
  src/skeleton.cpp
  src/texture_registry.cpp
  src/transform.cpp)

eos_target_defaults(eos_render)
target_include_directories(eos_render PUBLIC include)
target_link_libraries(eos_render PUBLIC eos::core eos::gpu eos::material)

add_library(eos::render ALIAS eos_render)
