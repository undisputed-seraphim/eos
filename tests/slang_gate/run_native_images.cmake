foreach(var EXE IMDIFF GOLDEN_DIR BACKEND OUT_DIR)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "run_native_images.cmake: missing ${var}")
  endif()
endforeach()

if(DEFINED ICD AND NOT ICD STREQUAL "")
  set(ENV{VK_ICD_FILENAMES} "${ICD}")
  set(ENV{VK_DRIVER_FILES} "${ICD}")
else()
  message(WARNING "no test ICD configured; using the default Vulkan device")
endif()

file(MAKE_DIRECTORY "${OUT_DIR}")

foreach(variant 0 1)
  set(actual "${OUT_DIR}/slang_v${variant}_${BACKEND}_256.png")
  set(golden "${GOLDEN_DIR}/slang_v${variant}_${BACKEND}_256.png")

  execute_process(
    COMMAND "${EXE}" --variant ${variant} --output "${actual}" --width 256 --height 256
    RESULT_VARIABLE run_result)
  if(NOT run_result EQUAL 0)
    message(FATAL_ERROR "slang gate render failed for variant ${variant}")
  endif()

  if(NOT EXISTS "${golden}")
    message(FATAL_ERROR
      "golden image missing: ${golden}\n"
      "generate one with: ${EXE} --variant ${variant} --output ${golden}")
  endif()

  execute_process(
    COMMAND "${IMDIFF}" "${actual}" "${golden}" --rmse 0.002 --max-delta 2
    RESULT_VARIABLE diff_result)
  if(NOT diff_result EQUAL 0)
    message(FATAL_ERROR "slang gate image mismatch for variant ${variant}")
  endif()

  set(overridden "${OUT_DIR}/slang_v${variant}_${BACKEND}_256_override.png")
  execute_process(
    COMMAND "${EXE}" --variant ${variant} --gain 0.5 --output "${overridden}" --width 256 --height 256
    RESULT_VARIABLE override_result)
  if(NOT override_result EQUAL 0)
    message(FATAL_ERROR "slang gate override render failed for variant ${variant}")
  endif()

  execute_process(
    COMMAND "${IMDIFF}" "${overridden}" "${actual}" --expect-different
    RESULT_VARIABLE override_diff)
  if(NOT override_diff EQUAL 0)
    message(FATAL_ERROR "slang gate override had no visible effect for variant ${variant}")
  endif()
endforeach()
