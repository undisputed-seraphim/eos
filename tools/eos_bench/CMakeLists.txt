add_executable(eos_bench main.cpp)
eos_target_defaults(eos_bench)
target_link_libraries(eos_bench PRIVATE
  eos_bench_scenes
  eos::sample::common
  eos::log)
target_compile_definitions(eos_bench PRIVATE
  EOS_DEFAULT_VRM="${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm")
