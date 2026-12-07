find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(EOS_GATE_OUT "${CMAKE_BINARY_DIR}/slang_gate")
set(EOS_GATE_OK "${EOS_GATE_OUT}/gate.ok")
set(EOS_GATE_HEADER "${EOS_GATE_OUT}/slang_gate_generated.h")
set(EOS_GATE_SHADER "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shading.slang")

set(EOS_GATE_COMMAND
  "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/run_gate.py"
  --slangc "${EOS_SLANGC_EXECUTABLE}"
  --tint "${EOS_TINT_EXECUTABLE}"
  --shader "${EOS_GATE_SHADER}"
  --out "${EOS_GATE_OUT}")

add_custom_command(
  OUTPUT "${EOS_GATE_OK}" "${EOS_GATE_HEADER}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${EOS_GATE_OUT}"
  COMMAND ${EOS_GATE_COMMAND}
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/run_gate.py" "${EOS_GATE_SHADER}"
    "${EOS_SLANGC_EXECUTABLE}" "${EOS_TINT_EXECUTABLE}"
  COMMENT "Running the M0.9 Slang go/no-go gate"
  VERBATIM)

add_custom_target(eos_slang_gate_shaders ALL
  DEPENDS "${EOS_GATE_OK}" "${EOS_GATE_HEADER}")

add_library(eos_slang_gate_renderer STATIC gate_renderer.cpp)
eos_target_defaults(eos_slang_gate_renderer)
target_include_directories(eos_slang_gate_renderer PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${EOS_GATE_OUT}")
target_link_libraries(eos_slang_gate_renderer PUBLIC eos::gpu)
add_dependencies(eos_slang_gate_renderer eos_slang_gate_shaders)

if(NOT EMSCRIPTEN)
  add_executable(eos_slang_gate main.cpp)
  eos_target_defaults(eos_slang_gate)
  target_link_libraries(eos_slang_gate PRIVATE
    eos_slang_gate_renderer
    eos::sample::common)
endif()

if(EMSCRIPTEN)
  add_executable(eos_slang_gate_web main_web.cpp)
  eos_target_defaults(eos_slang_gate_web)
  target_link_libraries(eos_slang_gate_web PRIVATE
    eos_slang_gate_renderer
    eos::sample::common)
  set_target_properties(eos_slang_gate_web PROPERTIES SUFFIX ".html")
  target_link_options(eos_slang_gate_web PRIVATE
    "-sALLOW_MEMORY_GROWTH=1"
    "-sEXIT_RUNTIME=0"
    "-sENVIRONMENT=web"
    "-sASSERTIONS=$<IF:$<CONFIG:Debug>,2,0>")
endif()

if(EOS_BUILD_TESTS)
  add_test(NAME slang_gate COMMAND ${EOS_GATE_COMMAND})
  set_tests_properties(slang_gate PROPERTIES LABELS "slang" TIMEOUT 120)

  if(TARGET eos_slang_gate)
    set(_gate_backend "${EOS_GOLDEN_BACKEND}")
    add_test(NAME slang_render_native
      COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:eos_slang_gate>
        -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
        -DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/tests/image/golden
        -DBACKEND=${_gate_backend}
        -DOUT_DIR=${CMAKE_BINARY_DIR}/tests/slang_gate
        -DICD=${EOS_TEST_ICD}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run_native_images.cmake")
    set_tests_properties(slang_render_native PROPERTIES
      LABELS "slang;image;native"
      TIMEOUT 120
      ENVIRONMENT "EOS_LOG_LEVEL=info")
  endif()
endif()
