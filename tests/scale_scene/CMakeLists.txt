add_executable(eos_scale_scene_test main.cpp)
eos_target_defaults(eos_scale_scene_test)
target_link_libraries(eos_scale_scene_test PRIVATE
  eos_lit_cube_renderer
  eos::sample::common)

add_test(NAME scale_scene_native
  COMMAND ${CMAKE_COMMAND}
    -DEXE=$<TARGET_FILE:eos_scale_scene_test>
    -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
    -DGOLDEN=${CMAKE_SOURCE_DIR}/tests/image/golden/scale_scene_${EOS_GOLDEN_BACKEND}_512.png
    -DOUT=${CMAKE_BINARY_DIR}/tests/scale_scene_native.png
    -DICD=${EOS_TEST_ICD}
    -DWIDTH=512
    -DHEIGHT=512
    -P "${CMAKE_SOURCE_DIR}/tests/image/run_native_test.cmake")

set_tests_properties(scale_scene_native PROPERTIES
  LABELS "image;native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info")
