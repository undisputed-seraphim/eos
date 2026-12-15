# Runs the native glTF viewer with a patched material pack: the initial render
# uses the embedded pack, then the reload switches cull from back to front. This
# proves the reload observes changed data rather than only rereading the same
# JSON.
foreach(var EXE IMDIFF GOLDEN OUT MATERIAL)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "run_native_reload_test.cmake: missing ${var}")
  endif()
endforeach()

if(NOT DEFINED WIDTH)
  set(WIDTH 512)
endif()
if(NOT DEFINED HEIGHT)
  set(HEIGHT ${WIDTH})
endif()
if(NOT DEFINED MAX_DELTA)
  set(MAX_DELTA 2)
endif()

file(READ "${MATERIAL}" material_json)
string(REPLACE "\"cull\": \"back\"" "\"cull\": \"front\"" patched_json "${material_json}")
if(patched_json STREQUAL material_json)
  message(FATAL_ERROR "could not patch cull mode in ${MATERIAL}")
endif()

get_filename_component(out_dir "${OUT}" DIRECTORY)
get_filename_component(out_name "${OUT}" NAME_WE)
file(MAKE_DIRECTORY "${out_dir}")
set(patched_material "${out_dir}/${out_name}.material.json")
file(WRITE "${patched_material}" "${patched_json}")

if(DEFINED ICD AND NOT ICD STREQUAL "")
  set(ENV{VK_ICD_FILENAMES} "${ICD}")
  set(ENV{VK_DRIVER_FILES} "${ICD}")
  message(STATUS "using ICD: ${ICD}")
else()
  message(WARNING "no test ICD configured; using the default Vulkan device")
endif()

set(extra_args)
if(DEFINED EXTRA AND NOT EXTRA STREQUAL "")
  separate_arguments(extra_args UNIX_COMMAND "${EXTRA}")
endif()

execute_process(
  COMMAND "${EXE}"
    --output "${OUT}"
    --width "${WIDTH}"
    --height "${HEIGHT}"
    ${extra_args}
    --reload-material-path "${patched_material}"
  RESULT_VARIABLE run_result)
if(NOT run_result EQUAL 0)
  message(FATAL_ERROR "headless reload render failed (${run_result})")
endif()

if(NOT EXISTS "${GOLDEN}")
  message(FATAL_ERROR
    "golden image missing: ${GOLDEN}\n"
    "generate one with the same patched material")
endif()

execute_process(
  COMMAND "${IMDIFF}" "${OUT}" "${GOLDEN}" --rmse 0.002 --max-delta "${MAX_DELTA}"
  RESULT_VARIABLE diff_result)
if(NOT diff_result EQUAL 0)
  message(FATAL_ERROR
    "image comparison failed; actual=${OUT} golden=${GOLDEN}")
endif()
