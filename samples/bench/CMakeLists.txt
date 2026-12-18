add_library(eos_bench_scenes STATIC
  bench_scenes.cpp
  bench_report.cpp)

if(CMAKE_BUILD_TYPE)
  set(_eos_bench_build_type "${CMAKE_BUILD_TYPE}")
elseif(CMAKE_CONFIGURATION_TYPES)
  list(GET CMAKE_CONFIGURATION_TYPES 0 _eos_bench_build_type)
else()
  set(_eos_bench_build_type "")
endif()
string(TOUPPER "${_eos_bench_build_type}" _eos_bench_build_type_upper)
set(_eos_bench_cxx_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${_eos_bench_build_type_upper}}")
string(STRIP "${_eos_bench_cxx_flags}" _eos_bench_cxx_flags)
string(REPLACE "\\" "\\\\" _eos_bench_cxx_flags "${_eos_bench_cxx_flags}")
string(REPLACE "\"" "\\\"" _eos_bench_cxx_flags "${_eos_bench_cxx_flags}")
set(EOS_BENCH_COMPILER "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
set(EOS_BENCH_BUILD_TYPE "${_eos_bench_build_type}")
set(EOS_BENCH_CXX_FLAGS "${_eos_bench_cxx_flags}")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/bench_build_info.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/bench_build_info.h"
  @ONLY)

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
