# Dependency discovery. The prebuilt binary tree is produced by
# `scripts/fetch-deps.py`; CMake never downloads anything.
include_guard(GLOBAL)

set(EOS_DEPS_PREFIX "$ENV{HOME}/.local" CACHE PATH
    "Prefix for Boost and SDL3 (not the prebuilt binary tree)")

set(EOS_PREBUILT_ROOT "${CMAKE_SOURCE_DIR}/third_party/prebuilt" CACHE PATH
    "In-tree prebuilt dependencies (Dawn, emdawnwebgpu, Slang)")

if(NOT EOS_PREBUILT_PLATFORM)
  if(CMAKE_HOST_WIN32)
    set(_eos_prebuilt_os windows)
  elseif(CMAKE_HOST_APPLE)
    set(_eos_prebuilt_os darwin)
  else()
    set(_eos_prebuilt_os linux)
  endif()
  if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
    set(_eos_prebuilt_arch aarch64)
  else()
    set(_eos_prebuilt_arch x86_64)
  endif()
  set(EOS_PREBUILT_PLATFORM "${_eos_prebuilt_os}-${_eos_prebuilt_arch}" CACHE STRING
      "Prebuilt platform key (e.g. linux-x86_64, windows-x86_64, ios-aarch64)")
endif()
if(NOT EOS_PREBUILT_MANIFEST)
  set(EOS_PREBUILT_MANIFEST
      "${EOS_PREBUILT_ROOT}/manifest-${EOS_PREBUILT_PLATFORM}.cmake")
endif()

if(NOT EXISTS "${EOS_PREBUILT_MANIFEST}")
  # Transitional fallback for trees produced by the first version of the script.
  if(EXISTS "${EOS_PREBUILT_ROOT}/manifest.cmake")
    set(EOS_PREBUILT_MANIFEST "${EOS_PREBUILT_ROOT}/manifest.cmake")
  else()
    message(FATAL_ERROR
      "The prebuilt dependency tree is missing.\n"
      "  expected: ${EOS_PREBUILT_MANIFEST}\n"
      "  run: python3 scripts/fetch-deps.py --platform ${EOS_PREBUILT_PLATFORM}\n"
      "  (or set EOS_PREBUILT_ROOT to a tree produced by that script)")
  endif()
endif()
include("${EOS_PREBUILT_MANIFEST}")

include(EosDawn)
if(EOS_SLANG_REL)
  include(EosSlang)
else()
  # Target packages without a Slang build (for example iOS) still need the host
  # slangc for material compilation, but nothing in M0 consumes libslang.
  set(EOS_BUILD_SLANG_GATE OFF CACHE BOOL
      "Run the M0.9 Slang go/no-go gate" FORCE)
endif()

add_library(eos_boost INTERFACE)
if(EMSCRIPTEN)
  # Only header-only Boost is used on the web. Point at the host headers
  # explicitly because the toolchain restricts package discovery to the sysroot.
  if(NOT EXISTS "${EOS_DEPS_PREFIX}/include/boost/version.hpp")
    message(FATAL_ERROR
      "Boost headers were not found.\n"
      "  looked under: ${EOS_DEPS_PREFIX}/include\n"
      "  install Boost or set EOS_DEPS_PREFIX.")
  endif()
  target_include_directories(eos_boost SYSTEM INTERFACE
    "${EOS_DEPS_PREFIX}/include")
else()
  find_package(Boost 1.90 CONFIG QUIET HINTS "${EOS_DEPS_PREFIX}/lib/cmake")
  if(NOT Boost_FOUND)
    # Distro header packages often omit the CMake config. Accept a headers-only
    # install when its boost/version.hpp reports 1.90 or newer.
    find_path(EOS_BOOST_INCLUDE_DIR boost/version.hpp
      HINTS "${EOS_DEPS_PREFIX}/include" /usr/include /usr/local/include)
    if(EOS_BOOST_INCLUDE_DIR)
      file(STRINGS "${EOS_BOOST_INCLUDE_DIR}/boost/version.hpp" _eos_boost_version_line
           REGEX "#define BOOST_LIB_VERSION")
      if(_eos_boost_version_line MATCHES "\"([0-9]+)_([0-9]+)\"")
        set(Boost_VERSION "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.0")
        if(NOT Boost_VERSION VERSION_LESS 1.90)
          set(Boost_FOUND TRUE)
        endif()
      endif()
    endif()
  endif()
  if(NOT Boost_FOUND)
    message(FATAL_ERROR
      "Boost >= 1.90 was not found.\n"
      "  looked under: ${EOS_DEPS_PREFIX}/lib/cmake and ${EOS_DEPS_PREFIX}/include\n"
      "  install Boost or set EOS_DEPS_PREFIX.")
  endif()
  if(Boost_VERSION VERSION_LESS 1.90)
    message(FATAL_ERROR "Boost ${Boost_VERSION} is too old; 1.90 or newer is required.")
  endif()
  if(TARGET Boost::headers)
    target_link_libraries(eos_boost INTERFACE Boost::headers)
  else()
    target_include_directories(eos_boost SYSTEM INTERFACE "${EOS_BOOST_INCLUDE_DIR}")
  endif()
endif()

# vcpkg's boost-config appends BOOST_ALL_DYN_LINK to boost/config/user.hpp on
# dynamic-link triples. The engine embeds Boost.JSON itself (to replace its
# exception hooks), so declare the embedded implementation static to avoid
# dllimport references to a Boost.Json DLL that is not linked.
target_compile_definitions(eos_boost INTERFACE
  BOOST_CONTAINER_NO_LIB
  BOOST_JSON_NO_LIB
  BOOST_JSON_STATIC_LINK)
add_library(eos::boost ALIAS eos_boost)

if(EMSCRIPTEN)
  add_library(eos_sdl3 INTERFACE)
  target_compile_options(eos_sdl3 INTERFACE --use-port=sdl3)
  target_link_options(eos_sdl3 INTERFACE --use-port=sdl3)
else()
  find_package(SDL3 CONFIG QUIET HINTS "${EOS_DEPS_PREFIX}/lib/cmake/SDL3")
  if(NOT SDL3_FOUND)
    message(FATAL_ERROR
      "SDL3 was not found.\n"
      "  looked under: ${EOS_DEPS_PREFIX}/lib/cmake/SDL3\n"
      "  install SDL3 or set EOS_DEPS_PREFIX.")
  endif()
  add_library(eos_sdl3 INTERFACE)
  target_link_libraries(eos_sdl3 INTERFACE SDL3::SDL3)
endif()
add_library(eos::sdl3 ALIAS eos_sdl3)

# quill backs the native logger. It is app-level glue, not engine code, and is
# skipped on the web where the minimal stderr backend is cheaper.
option(EOS_ENABLE_QUILL "Use quill for the native log backend" ON)
set(EOS_QUILL_AVAILABLE OFF)
add_library(eos_quill INTERFACE)
if(NOT EMSCRIPTEN AND EOS_ENABLE_QUILL)
  find_package(quill CONFIG QUIET HINTS "${EOS_DEPS_PREFIX}/lib/cmake")
  if(NOT quill_FOUND)
    message(FATAL_ERROR
      "quill was not found.\n"
      "  looked under: ${EOS_DEPS_PREFIX}/lib/cmake\n"
      "  install quill or configure with -DEOS_ENABLE_QUILL=OFF.")
  endif()
  target_link_libraries(eos_quill INTERFACE quill::quill)
  set(EOS_QUILL_AVAILABLE ON)
endif()
add_library(eos::quill ALIAS eos_quill)

add_library(eos_tracy INTERFACE)
add_library(eos::tracy ALIAS eos_tracy)
if(EOS_TRACY AND NOT EMSCRIPTEN)
  find_package(Tracy CONFIG QUIET HINTS "${EOS_DEPS_PREFIX}/lib/cmake")
  if(Tracy_FOUND)
    if(TARGET Tracy::TracyClient)
      target_link_libraries(eos_tracy INTERFACE Tracy::TracyClient)
    elseif(TARGET tracy)
      target_link_libraries(eos_tracy INTERFACE tracy)
    endif()
  else()
    find_path(EOS_TRACY_INCLUDE_DIR Tracy.hpp
      HINTS "${EOS_DEPS_PREFIX}/include" /usr/include /usr/local/include
      PATH_SUFFIXES tracy)
    find_library(EOS_TRACY_LIBRARY NAMES TracyClient tracy
      HINTS "${EOS_DEPS_PREFIX}/lib" /usr/lib /usr/local/lib)
    if(NOT EOS_TRACY_INCLUDE_DIR OR NOT EOS_TRACY_LIBRARY)
      message(FATAL_ERROR
        "EOS_TRACY is ON but Tracy was not found.\n"
        "  install Tracy into ${EOS_DEPS_PREFIX} or configure with -DEOS_TRACY=OFF.")
    endif()
    target_include_directories(eos_tracy SYSTEM INTERFACE "${EOS_TRACY_INCLUDE_DIR}")
    target_link_libraries(eos_tracy INTERFACE "${EOS_TRACY_LIBRARY}")
  endif()
  target_compile_definitions(eos_tracy INTERFACE EOS_TRACY=1)
  target_link_libraries(eos_tracy INTERFACE Threads::Threads)
endif()
