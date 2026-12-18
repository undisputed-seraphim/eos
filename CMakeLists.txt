cmake_minimum_required(VERSION 3.28)

project(eos VERSION 0.1.0 LANGUAGES C CXX)

if(MSVC)
  # eos_target_defaults applies /EHsc or /EHs-c- per directory. CMake's default
  # CXX flags carry /EHsc, so remove it here to avoid /EH overrides (D9025).
  string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
  # CMake's MSVC RelWithDebInfo default is /Ob1 with incremental linking, which
  # leaves pure CPU phases slower than the Emscripten Release build. Keep debug
  # info and the release CRT while enabling full optimisation and dead stripping.
  set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "/Zi /O2 /Ob2 /DNDEBUG /Gy")
  set(CMAKE_C_FLAGS_RELWITHDEBINFO "/Zi /O2 /Ob2 /DNDEBUG /Gy")
  set(CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO "/DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF")
  set(CMAKE_SHARED_LINKER_FLAGS_RELWITHDEBINFO "/DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF")
  set(CMAKE_MODULE_LINKER_FLAGS_RELWITHDEBINFO "/DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# This tree does not use C++ modules. Keeping dependency scanning off also
# avoids Emscripten's emscan-deps path, which does not expand --use-port before
# the first SDL3 port build.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(EOS_BUILD_SAMPLES "Build the sample applications" ON)
option(EOS_BUILD_TOOLS "Build host tools (eos-imgdiff)" ON)
option(EOS_BUILD_TESTS "Register image and gate tests" ON)
option(EOS_BUILD_SLANG_GATE "Run the M0.9 Slang go/no-go gate" ON)
option(EOS_BUILD_WINDOWED "Build the SDL3 windowed samples" ON)
option(EOS_TRACY "Enable optional Tracy profiling zones (native only)" OFF)
option(EOS_WERROR "Treat warnings in eos targets as errors" OFF)
# eos_material compiles Boost.JSON plus no-exceptions termination hooks so engine
# targets can parse material packages with -fno-exceptions. If the host already
# compiles boost/json/src.hpp or links Boost.JSON, turn this off to supply those
# definitions itself; otherwise the symbols collide at link time.
option(EOS_MATERIAL_EMBED_BOOST_JSON
  "Compile Boost.JSON definitions and termination hooks into eos_material" ON)

# Compile-time log floor: 0 trace, 1 debug, 2 info, 3 warn, 4 error. Statements
# below the floor are removed before their arguments are evaluated. Shipping
# wasm builds use 3 to keep std::format instantiations out of the binary.
set(EOS_LOG_COMPILE_LEVEL "0" CACHE STRING
    "Compile-time log level floor (0=trace, 1=debug, 2=info, 3=warn, 4=error)")
if(NOT EOS_LOG_COMPILE_LEVEL MATCHES "^[0-4]$")
  message(FATAL_ERROR
    "EOS_LOG_COMPILE_LEVEL must be 0, 1, 2, 3 or 4 (got '${EOS_LOG_COMPILE_LEVEL}')")
endif()

include(EosToolchain)
include(EosDeps)
include(EosMaterial)

# Private: engine libraries (see engine/CMakeLists.txt) are built without C++
# exceptions. Samples, tools, tests and downstream users keep the default.
function(_eos_no_exceptions target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /EHs-c-)
    target_compile_definitions(${target} PRIVATE
      _HAS_EXCEPTIONS=0 EOS_NO_EXCEPTIONS=1)
  else()
    target_compile_options(${target} PRIVATE -fno-exceptions)
    target_compile_definitions(${target} PRIVATE EOS_NO_EXCEPTIONS=1)
  endif()
endfunction()

function(eos_target_defaults target)
  target_compile_features(${target} PUBLIC cxx_std_23)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE
      -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
    if(EOS_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
  if(EOS_ENGINE_CODE)
    _eos_no_exceptions(${target})
  elseif(MSVC)
    target_compile_options(${target} PRIVATE /EHsc)
  endif()
  set_target_properties(${target} PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES)
endfunction()

add_subdirectory(engine)
add_subdirectory(third_party/stb)
add_subdirectory(third_party/cgltf)
add_subdirectory(samples/common)

if(EOS_BUILD_SAMPLES)
  add_subdirectory(samples/00_triangle)
  add_subdirectory(samples/01_lit_cube)
  add_subdirectory(samples/01_gltf_viewer)
  add_subdirectory(samples/02_vrm_viewer)
  add_subdirectory(samples/bench)
  if(EMSCRIPTEN)
    add_subdirectory(samples/03_bench)
  endif()
endif()

if(EOS_BUILD_TOOLS AND NOT EMSCRIPTEN)
  add_subdirectory(tools/eos-imgdiff)
  if(TARGET eos_bench_scenes)
    add_subdirectory(tools/eos_bench)
  endif()
endif()

if(EOS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(EOS_BUILD_SLANG_GATE)
  add_subdirectory(tests/slang_gate)
endif()
