add_library(eos_gpu STATIC
  src/capabilities.cpp
  src/context.cpp
  src/surface.cpp)

eos_target_defaults(eos_gpu)
target_include_directories(eos_gpu PUBLIC include)
target_link_libraries(eos_gpu PUBLIC eos::core eos::dawn)

add_library(eos::gpu ALIAS eos_gpu)
