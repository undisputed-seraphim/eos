add_library(eos_sample_common STATIC
  capture.cpp
  headless.cpp)

eos_target_defaults(eos_sample_common)
target_include_directories(eos_sample_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(eos_sample_common PUBLIC eos::gpu eos::render eos::world eos::stb)

add_library(eos::sample::common ALIAS eos_sample_common)
