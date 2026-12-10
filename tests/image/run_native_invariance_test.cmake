# Renders the same scene under two different light intensities and checks that
# the normalized material output is identical.
foreach(var EXE IMDIFF OUT)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "run_native_invariance_test.cmake: missing ${var}")
  endif()
endforeach()

if(NOT DEFINED WIDTH)
  set(WIDTH 256)
endif()

if(DEFINED ICD AND NOT ICD STREQUAL "")
  set(ENV{VK_ICD_FILENAMES} "${ICD}")
  set(ENV{VK_DRIVER_FILES} "${ICD}")
endif()

get_filename_component(out_dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${out_dir}")

foreach(illuminance 100000 100)
  execute_process(
    COMMAND "${EXE}" --output "${OUT}.${illuminance}.png" --width "${WIDTH}" --height "${WIDTH}"
      --mtoon-normalized --tonemap 0 --illuminance "${illuminance}"
    RESULT_VARIABLE run_result)
  if(NOT run_result EQUAL 0)
    message(FATAL_ERROR "normalized render failed (${run_result})")
  endif()
endforeach()

execute_process(
  COMMAND "${IMDIFF}" "${OUT}.100000.png" "${OUT}.100.png" --rmse 0.0001 --max-delta 1
  RESULT_VARIABLE diff_result)
if(NOT diff_result EQUAL 0)
  message(FATAL_ERROR "normalized output changed with light intensity")
endif()
