add_executable(eos_scale_scene_test main.cpp)
eos_target_defaults(eos_scale_scene_test)
target_link_libraries(eos_scale_scene_test PRIVATE
  eos_lit_cube_content
  eos::sample::common)

# Stats-only: the scene asserts instancing and bounding of CPU preparation.
# The rendered image is written for debugging but is not compared to a golden.
add_test(NAME scale_scene_native
  COMMAND eos_scale_scene_test
    --output "${CMAKE_BINARY_DIR}/tests/scale_scene_native.png"
    --width 512
    --height 512)

set_tests_properties(scale_scene_native PROPERTIES
  LABELS "native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info;VK_ICD_FILENAMES=${EOS_TEST_ICD};VK_DRIVER_FILES=${EOS_TEST_ICD}")
