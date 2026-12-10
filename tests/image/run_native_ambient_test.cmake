# Renders a normalized material with and without ambient and requires a visible
# difference. This catches normalized ambient being scaled away to zero.
foreach(var EXE IMDIFF OUT)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "run_native_ambient_test.cmake: missing ${var}")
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

foreach(ambient 0.0 0.35)
  execute_process(
    COMMAND "${EXE}" --output "${OUT}.${ambient}.png" --width "${WIDTH}" --height "${WIDTH}"
      --mtoon-normalized --tonemap 0 --ambient-fraction "${ambient}"
    RESULT_VARIABLE run_result)
  if(NOT run_result EQUAL 0)
    message(FATAL_ERROR "normalized render failed (${run_result})")
  endif()
endforeach()

execute_process(
  COMMAND "${IMDIFF}" "${OUT}.0.0.png" "${OUT}.0.35.png" --rmse 0.0001 --max-delta 1
  RESULT_VARIABLE diff_result)
if(diff_result EQUAL 0)
  message(FATAL_ERROR "normalized ambient had no visible effect")
endif()
