add_library(eos_render STATIC
  src/frame_graph.cpp)

eos_target_defaults(eos_render)
target_include_directories(eos_render PUBLIC include)
target_link_libraries(eos_render PUBLIC eos::core eos::gpu)

add_library(eos::render ALIAS eos_render)
