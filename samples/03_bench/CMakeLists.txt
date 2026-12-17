if(EMSCRIPTEN)
  add_executable(eos_bench_web main.cpp)
  eos_target_defaults(eos_bench_web)
  target_link_libraries(eos_bench_web PRIVATE
    eos_bench_scenes
    eos::log)
  set_target_properties(eos_bench_web PROPERTIES SUFFIX ".html")
  target_link_options(eos_bench_web PRIVATE
    "-sALLOW_MEMORY_GROWTH=1"
    "-sEXIT_RUNTIME=0"
    "-sENVIRONMENT=web"
    "-sASSERTIONS=0"
    "--preload-file=${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm@/assets/Seed-san.vrm")
endif()
