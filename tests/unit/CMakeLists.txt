eos_add_shader_pack(test_variant_axes
  SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/variant_axes.slang"
  LEGACY_PASS_SPEC
  PASS_NAME main
  PASS_KIND forward
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")

eos_add_shader_pack(test_pass_state
  SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/pass_state.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")

add_executable(eos_unit_tests
  main.cpp
  animation_test.cpp
  math_test.cpp
  slot_map_test.cpp
  log_test.cpp
  jobs_test.cpp
  frame_graph_test.cpp
  deform_test.cpp
  draw_list_test.cpp
  timestamp_test.cpp
  material_test.cpp
  assets_test.cpp
  scene_test.cpp
  render_scene_test.cpp
  renderer_state_test.cpp
  pipeline_desc_test.cpp
  pass_state_test.cpp
  shadow_test.cpp
  skeleton_test.cpp
  spring_bone_test.cpp
  variant_test.cpp)

eos_target_defaults(eos_unit_tests)
target_link_libraries(eos_unit_tests PRIVATE
  eos::core
  eos::gpu
  eos::render
  eos::material
  eos::assets
  eos::asset_runtime)
target_include_directories(eos_unit_tests PRIVATE
  "${CMAKE_CURRENT_BINARY_DIR}/shaders/test_variant_axes"
  "${CMAKE_CURRENT_BINARY_DIR}/shaders/test_pass_state")
add_dependencies(eos_unit_tests
  eos_shader_pack_test_variant_axes
  eos_shader_pack_test_pass_state)
target_compile_definitions(eos_unit_tests PRIVATE
  BOOST_TEST_INCLUDED=1
  EOS_ASSET_DIR="${CMAKE_SOURCE_DIR}/tests/assets"
  EOS_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")

if(NOT MSVC)
  # Boost.Test's registration macros use __COUNTER__, which clang reports as a
  # C2y extension under -Wpedantic.
  target_compile_options(eos_unit_tests PRIVATE -Wno-c2y-extensions)
endif()

if(EMSCRIPTEN)
  # The CPU unit suite runs under Node using Emscripten's generated JS wrapper;
  # no hand-written JS test harness is required. NODERAWFS lets asset/fixture
  # tests read the same host paths as the native run, and the CMake Emscripten
  # toolchain supplies Node as CMAKE_CROSSCOMPILING_EMULATOR for CTest.
  set_target_properties(eos_unit_tests PROPERTIES SUFFIX ".js")
  target_link_options(eos_unit_tests PRIVATE
    "-sENVIRONMENT=node"
    "-sNODERAWFS=1"
    "-sALLOW_MEMORY_GROWTH=1"
    "-sEXIT_RUNTIME=1"
    "-sASSERTIONS=$<IF:$<CONFIG:Debug>,2,0>")
  add_test(NAME eos_unit_tests COMMAND eos_unit_tests)
  set_tests_properties(eos_unit_tests PROPERTIES
    LABELS "unit;wasm"
    TIMEOUT 180)
else()
  add_test(NAME eos_unit_tests COMMAND eos_unit_tests)
  set_tests_properties(eos_unit_tests PROPERTIES LABELS "unit")

  add_executable(eos_gpu_unit_tests
    context_main.cpp
    context_test.cpp)

  eos_target_defaults(eos_gpu_unit_tests)
  target_link_libraries(eos_gpu_unit_tests PRIVATE
    eos::gpu
    eos::core)
  target_compile_definitions(eos_gpu_unit_tests PRIVATE
    BOOST_TEST_INCLUDED=1)

  if(NOT MSVC)
    # Boost.Test's registration macros use __COUNTER__, which clang reports as a
    # C2y extension under -Wpedantic.
    target_compile_options(eos_gpu_unit_tests PRIVATE -Wno-c2y-extensions)
  endif()

  add_test(NAME eos_gpu_unit_tests COMMAND eos_gpu_unit_tests)
  set_tests_properties(eos_gpu_unit_tests PROPERTIES LABELS "gpu;native")
endif()
