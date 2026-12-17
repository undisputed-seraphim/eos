add_executable(eos_render_hardening_test
  main.cpp
  "${CMAKE_SOURCE_DIR}/samples/01_gltf_viewer/gltf_scene.cpp"
  "${CMAKE_SOURCE_DIR}/samples/02_vrm_viewer/vrm_scene.cpp")
eos_target_defaults(eos_render_hardening_test)
target_include_directories(eos_render_hardening_test PRIVATE
  "${CMAKE_SOURCE_DIR}/samples/01_gltf_viewer"
  "${CMAKE_SOURCE_DIR}/samples/02_vrm_viewer"
  "${CMAKE_SOURCE_DIR}/samples/common"
  "${CMAKE_SOURCE_DIR}/samples/01_lit_cube")
target_link_libraries(eos_render_hardening_test PRIVATE
  eos_bench_scenes
  eos::assets
  eos::asset_runtime
  eos::sample::common)
target_compile_definitions(eos_render_hardening_test PRIVATE
  EOS_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
  EOS_ASSET_DIR="${CMAKE_SOURCE_DIR}/tests/assets")

add_test(NAME render_hardening_native COMMAND eos_render_hardening_test)
set_tests_properties(render_hardening_native PROPERTIES
  LABELS "native"
  TIMEOUT 180
  ENVIRONMENT "EOS_LOG_LEVEL=info;VK_ICD_FILENAMES=${EOS_TEST_ICD};VK_DRIVER_FILES=${EOS_TEST_ICD}")
