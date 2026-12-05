cmake_minimum_required(VERSION 3.28)

project(eos VERSION 0.1.0 LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(EOS_BUILD_SAMPLES "Build the sample applications" ON)
option(EOS_BUILD_TOOLS "Build host tools (eos-imgdiff)" ON)
option(EOS_BUILD_TESTS "Register image and gate tests" ON)
option(EOS_BUILD_SLANG_GATE "Run the M0.9 Slang go/no-go gate" ON)
option(EOS_BUILD_WINDOWED "Build the SDL3 windowed samples" ON)
option(EOS_WERROR "Treat warnings in eos targets as errors" OFF)

include(EosToolchain)
include(EosDeps)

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
  if(NOT MSVC)
    target_compile_options(${target} PRIVATE -fno-exceptions)
  endif()
  set_target_properties(${target} PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES)
endfunction()

add_subdirectory(engine/core)
add_subdirectory(engine/gpu)
add_subdirectory(engine/platform/sdl3)
add_subdirectory(third_party/stb)
add_subdirectory(samples/common)

if(EOS_BUILD_SAMPLES)
  add_subdirectory(samples/00_triangle)
endif()

if(EOS_BUILD_TOOLS AND NOT EMSCRIPTEN)
  add_subdirectory(tools/eos-imgdiff)
endif()

if(EOS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(EOS_BUILD_SLANG_GATE)
  add_subdirectory(tests/slang_gate)
endif()
