add_library(eos_bench_scenes STATIC
  bench_scenes.cpp
  bench_report.cpp)

set(EOS_BENCH_COMPILER "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
if(CMAKE_CONFIGURATION_TYPES)
  set(_eos_bench_configs ${CMAKE_CONFIGURATION_TYPES})
elseif(CMAKE_BUILD_TYPE)
  set(_eos_bench_configs "${CMAKE_BUILD_TYPE}")
else()
  set(_eos_bench_configs "")
endif()
string(REPLACE "\\" "\\\\" EOS_BENCH_COMPILER "${EOS_BENCH_COMPILER}")
foreach(_eos_bench_config IN LISTS _eos_bench_configs)
  set(_type "${_eos_bench_config}")
  string(TOUPPER "${_type}" _upper)
  set(_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${_upper}}")
  set(_linker "${CMAKE_EXE_LINKER_FLAGS} ${CMAKE_EXE_LINKER_FLAGS_${_upper}}")
  string(STRIP "${_flags}" _flags)
  string(STRIP "${_linker}" _linker)
  string(REPLACE "\\" "\\\\" _flags "${_flags}")
  string(REPLACE "\"" "\\\"" _flags "${_flags}")
  string(REPLACE "\\" "\\\\" _linker "${_linker}")
  string(REPLACE "\"" "\\\"" _linker "${_linker}")
  set(EOS_BENCH_BUILD_TYPE "${_type}")
  set(EOS_BENCH_CXX_FLAGS "${_flags}")
  set(EOS_BENCH_LINKER_FLAGS "${_linker}")
  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/bench_build_info.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/bench_build_info_${_type}.h"
    @ONLY)
endforeach()

target_compile_definitions(eos_bench_scenes PRIVATE
  "EOS_BENCH_BUILD_INFO_HEADER=\"bench_build_info_$<CONFIG>.h\"")

eos_target_defaults(eos_bench_scenes)
target_include_directories(eos_bench_scenes PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(eos_bench_scenes PUBLIC
  eos_lit_cube_content
  eos::assets
  eos::asset_runtime
  eos::render
  eos::world
  eos::core
  eos::gpu)
