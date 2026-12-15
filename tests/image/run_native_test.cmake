# Runs the native headless sample under a chosen Vulkan ICD, then compares the
# output against the golden image.
foreach(var EXE IMDIFF GOLDEN OUT)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "run_native_test.cmake: missing ${var}")
  endif()
endforeach()

if(NOT DEFINED WIDTH)
  set(WIDTH 256)
endif()
if(NOT DEFINED MAX_DELTA)
  set(MAX_DELTA 2)
endif()
if(NOT DEFINED HEIGHT)
  set(HEIGHT ${WIDTH})
endif()

if(DEFINED EXTRA AND NOT EXTRA STREQUAL "")
  separate_arguments(EXTRA_ARGS NATIVE_COMMAND "${EXTRA}")
else()
  set(EXTRA_ARGS)
endif()

if(DEFINED ICD AND NOT ICD STREQUAL "")
  set(ENV{VK_ICD_FILENAMES} "${ICD}")
  set(ENV{VK_DRIVER_FILES} "${ICD}")
  message(STATUS "using ICD: ${ICD}")
else()
  message(WARNING "no test ICD configured; using the default Vulkan device")
endif()

get_filename_component(out_dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${out_dir}")

execute_process(
  COMMAND "${EXE}" --output "${OUT}" --width "${WIDTH}" --height "${HEIGHT}" ${EXTRA_ARGS}
  RESULT_VARIABLE run_result)
if(NOT run_result EQUAL 0)
  message(FATAL_ERROR "headless render failed (${run_result})")
endif()

if(NOT EXISTS "${GOLDEN}")
  message(FATAL_ERROR
    "golden image missing: ${GOLDEN}\n"
    "generate one with: ${EXE} --output ${GOLDEN}")
endif()

execute_process(
  COMMAND "${IMDIFF}" "${OUT}" "${GOLDEN}" --rmse 0.002 --max-delta "${MAX_DELTA}"
  RESULT_VARIABLE diff_result)
if(NOT diff_result EQUAL 0)
  message(FATAL_ERROR
    "image comparison failed; actual=${OUT} golden=${GOLDEN}")
endif()

if(DEFINED REFERENCE AND NOT REFERENCE STREQUAL "")
  if(NOT DEFINED REFERENCE_RMSE)
    set(REFERENCE_RMSE 0.015)
  endif()
  if(NOT DEFINED REFERENCE_MAX_DELTA)
    set(REFERENCE_MAX_DELTA 140)
  endif()
  set(reference_args --rmse "${REFERENCE_RMSE}" --max-delta "${REFERENCE_MAX_DELTA}")
  if(DEFINED REFERENCE_MASK_CLEAR AND NOT REFERENCE_MASK_CLEAR STREQUAL "")
    list(APPEND reference_args --mask-clear "${REFERENCE_MASK_CLEAR}")
  endif()
  if(DEFINED REFERENCE_CROP AND NOT REFERENCE_CROP STREQUAL "")
    list(APPEND reference_args --crop "${REFERENCE_CROP}")
  endif()
  execute_process(
    COMMAND "${IMDIFF}" "${OUT}" "${REFERENCE}" ${reference_args}
    RESULT_VARIABLE reference_result)
  if(NOT reference_result EQUAL 0)
    message(FATAL_ERROR
      "reference comparison failed; actual=${OUT} reference=${REFERENCE}")
  endif()
endif()
