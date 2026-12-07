add_executable(eos_unit_tests
  main.cpp
  math_test.cpp
  handle_test.cpp
  log_test.cpp
  jobs_test.cpp
  gpu_cache_test.cpp
  frame_graph_test.cpp
  material_test.cpp
  assets_test.cpp
  scene_test.cpp)

target_compile_features(eos_unit_tests PRIVATE cxx_std_23)
target_link_libraries(eos_unit_tests PRIVATE
  eos::core
  eos::gpu
  eos::render
  eos::material
  eos::assets)
target_compile_definitions(eos_unit_tests PRIVATE
  EOS_ASSET_DIR="${CMAKE_SOURCE_DIR}/tests/assets")

if(MSVC)
  target_compile_options(eos_unit_tests PRIVATE /W4)
else()
  # Boost.Test's registration macros use __COUNTER__, which clang reports as a
  # C2y extension under -Wpedantic.
  target_compile_options(eos_unit_tests PRIVATE
    -Wall -Wextra -Wpedantic -Wshadow -Wno-c2y-extensions)
  if(EOS_WERROR)
    target_compile_options(eos_unit_tests PRIVATE -Werror)
  endif()
endif()

add_test(NAME eos_unit_tests COMMAND eos_unit_tests)
set_tests_properties(eos_unit_tests PROPERTIES LABELS "unit")
