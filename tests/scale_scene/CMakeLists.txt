add_executable(eos_scale_scene_test main.cpp)
eos_target_defaults(eos_scale_scene_test)
target_link_libraries(eos_scale_scene_test PRIVATE
  eos_lit_cube_content
  eos::sample::common)

# Stats-only: the scene asserts instancing and culling. The outside image is
# written for debugging but is not compared to a golden.
add_test(NAME scale_scene_native
  COMMAND eos_scale_scene_test
    --output "${CMAKE_BINARY_DIR}/tests/scale_scene_native.png"
    --width 512
    --height 512)

set_tests_properties(scale_scene_native PROPERTIES
  LABELS "native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info;VK_ICD_FILENAMES=${EOS_TEST_ICD};VK_DRIVER_FILES=${EOS_TEST_ICD}")

# Camera inside the grid: compare the culled render against its golden and
# require more than half of the items to be culled.
add_test(NAME scale_scene_inside_native
  COMMAND ${CMAKE_COMMAND}
    -DEXE=$<TARGET_FILE:eos_scale_scene_test>
    -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
    -DGOLDEN=${CMAKE_SOURCE_DIR}/tests/image/golden/scale_scene_inside_${EOS_GOLDEN_BACKEND}_512.png
    -DOUT=${CMAKE_BINARY_DIR}/tests/scale_scene_inside_native.png
    -DICD=${EOS_TEST_ICD}
    -DWIDTH=512
    -DHEIGHT=512
    "-DEXTRA=--camera-inside"
    -P "${CMAKE_SOURCE_DIR}/tests/image/run_native_test.cmake")

set_tests_properties(scale_scene_inside_native PROPERTIES
  LABELS "image;native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info")
add_test(NAME scale_scene_depth_prepass_native
  COMMAND ${CMAKE_COMMAND}
    -DEXE=$<TARGET_FILE:eos_scale_scene_test>
    -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
    -DGOLDEN=${CMAKE_SOURCE_DIR}/tests/image/golden/scale_scene_inside_${EOS_GOLDEN_BACKEND}_512.png
    -DOUT=${CMAKE_BINARY_DIR}/tests/scale_scene_depth_prepass_native.png
    -DICD=${EOS_TEST_ICD}
    -DWIDTH=512
    -DHEIGHT=512
    "-DEXTRA=--camera-inside --depth-prepass"
    -P "${CMAKE_SOURCE_DIR}/tests/image/run_native_test.cmake")

set_tests_properties(scale_scene_depth_prepass_native PROPERTIES
  LABELS "image;native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info")
add_test(NAME scale_scene_inside_nocull_native
  COMMAND ${CMAKE_COMMAND}
    -DEXE=$<TARGET_FILE:eos_scale_scene_test>
    -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
    -DGOLDEN=${CMAKE_SOURCE_DIR}/tests/image/golden/scale_scene_inside_${EOS_GOLDEN_BACKEND}_512.png
    -DOUT=${CMAKE_BINARY_DIR}/tests/scale_scene_inside_nocull_native.png
    -DICD=${EOS_TEST_ICD}
    -DWIDTH=512
    -DHEIGHT=512
    "-DEXTRA=--camera-inside --debug-disable-culling"
    -P "${CMAKE_SOURCE_DIR}/tests/image/run_native_test.cmake")

set_tests_properties(scale_scene_inside_nocull_native PROPERTIES
  LABELS "image;native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info")
