# Renders the same headless scene with two argument sets (renderer toggles)
# and checks that they either differ or match, without a golden image.
foreach(var EXE IMDIFF OUT ARGS_A ARGS_B EXPECT)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "run_native_differential_test.cmake: missing ${var}")
  endif()
endforeach()

if(NOT DEFINED WIDTH)
  set(WIDTH 256)
endif()
if(NOT DEFINED HEIGHT)
  set(HEIGHT ${WIDTH})
endif()

if(DEFINED ICD AND NOT ICD STREQUAL "")
  set(ENV{VK_ICD_FILENAMES} "${ICD}")
  set(ENV{VK_DRIVER_FILES} "${ICD}")
endif()

separate_arguments(args_a UNIX_COMMAND "${ARGS_A}")
separate_arguments(args_b UNIX_COMMAND "${ARGS_B}")
get_filename_component(out_dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${out_dir}")

execute_process(
  COMMAND "${EXE}" --output "${OUT}.a.png" --width "${WIDTH}" --height "${HEIGHT}" ${args_a}
  RESULT_VARIABLE run_a)
if(NOT run_a EQUAL 0)
  message(FATAL_ERROR "differential render a failed (${run_a})")
endif()
execute_process(
  COMMAND "${EXE}" --output "${OUT}.b.png" --width "${WIDTH}" --height "${HEIGHT}" ${args_b}
  RESULT_VARIABLE run_b)
if(NOT run_b EQUAL 0)
  message(FATAL_ERROR "differential render b failed (${run_b})")
endif()

if(EXPECT STREQUAL "DIFFERENT")
  set(diff_args --expect-different)
elseif(EXPECT STREQUAL "SAME")
  set(diff_args --rmse 0.0001 --max-delta 1)
else()
  message(FATAL_ERROR "run_native_differential_test.cmake: EXPECT must be DIFFERENT or SAME")
endif()

execute_process(
  COMMAND "${IMDIFF}" "${OUT}.a.png" "${OUT}.b.png" ${diff_args}
  RESULT_VARIABLE diff_result)
if(NOT diff_result EQUAL 0)
  message(FATAL_ERROR
    "differential check failed (${EXPECT}); a=${OUT}.a.png b=${OUT}.b.png")
endif()
