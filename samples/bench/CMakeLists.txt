add_library(eos_bench_scenes STATIC
  bench_scenes.cpp
  bench_report.cpp)

eos_target_defaults(eos_bench_scenes)
target_include_directories(eos_bench_scenes PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(eos_bench_scenes PUBLIC
  eos_lit_cube_content
  eos::assets
  eos::asset_runtime
  eos::render
  eos::world
  eos::core
  eos::gpu)
