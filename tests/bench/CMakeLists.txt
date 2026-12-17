if(TARGET eos_bench)
  add_test(NAME bench_scale_smoke_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_bench>
      -DOUT=${CMAKE_BINARY_DIR}/tests/bench_scale_smoke.json
      -DICD=${EOS_TEST_ICD}
      -P "${CMAKE_CURRENT_SOURCE_DIR}/run_bench_test.cmake")
  set_tests_properties(bench_scale_smoke_native PROPERTIES
    LABELS "native"
    TIMEOUT 180
    ENVIRONMENT "EOS_LOG_LEVEL=warn;VK_ICD_FILENAMES=${EOS_TEST_ICD};VK_DRIVER_FILES=${EOS_TEST_ICD}")
endif()
