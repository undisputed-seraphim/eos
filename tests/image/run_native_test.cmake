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
  COMMAND "${IMDIFF}" "${OUT}" "${GOLDEN}" --rmse 0.002 --max-delta 2
  RESULT_VARIABLE diff_result)
if(NOT diff_result EQUAL 0)
  message(FATAL_ERROR
    "image comparison failed; actual=${OUT} golden=${GOLDEN}")
endif()
