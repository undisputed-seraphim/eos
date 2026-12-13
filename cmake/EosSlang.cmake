# Locates Slang from the in-tree prebuilt dependency tree.
#
# EosDeps includes manifest.cmake before this file. Override EOS_SLANG_ROOT only
# for a custom build.
include_guard(GLOBAL)

if(NOT EOS_SLANG_REL)
  message(FATAL_ERROR
    "EosSlang.cmake must be included after the prebuilt manifest.\n"
    "  run: python3 scripts/fetch-deps.py")
endif()

if(NOT EOS_SLANG_ROOT)
  set(EOS_SLANG_ROOT "${EOS_PREBUILT_ROOT}/${EOS_SLANG_REL}")
endif()

# slangc is a host tool: when cross-compiling (e.g. WASM from Windows) WIN32
# describes the target, so use the host system to pick the executable suffix.
if(CMAKE_HOST_WIN32)
  set(_eos_slangc_default "${EOS_SLANG_ROOT}/bin/slangc.exe")
else()
  set(_eos_slangc_default "${EOS_SLANG_ROOT}/bin/slangc")
endif()
set(EOS_SLANGC_EXECUTABLE "${_eos_slangc_default}"
    CACHE FILEPATH "slangc from the prebuilt Slang package")
if(NOT EXISTS "${EOS_SLANGC_EXECUTABLE}")
  message(FATAL_ERROR
    "slangc was not found in the prebuilt Slang package.\n"
    "  expected: ${EOS_SLANGC_EXECUTABLE}\n"
    "  run: python3 scripts/fetch-deps.py")
endif()

if(NOT TARGET eos::slangc)
  add_executable(eos_slangc IMPORTED GLOBAL)
  set_target_properties(eos_slangc PROPERTIES
    IMPORTED_LOCATION "${EOS_SLANGC_EXECUTABLE}")
  add_executable(eos::slangc ALIAS eos_slangc)
endif()

if(NOT EMSCRIPTEN)
  set(EOS_SLANG_INCLUDE_DIR "${EOS_SLANG_ROOT}/include")
  if(WIN32)
    set(EOS_SLANG_LIBRARY "${EOS_SLANG_ROOT}/lib/slang.lib")
  elseif(APPLE)
    set(EOS_SLANG_LIBRARY "${EOS_SLANG_ROOT}/lib/libslang.dylib")
  else()
    set(EOS_SLANG_LIBRARY "${EOS_SLANG_ROOT}/lib/libslang.so")
  endif()
  foreach(path EOS_SLANG_INCLUDE_DIR EOS_SLANG_LIBRARY)
    if(NOT EXISTS "${${path}}")
      message(FATAL_ERROR
        "Slang is incomplete (missing ${path}=${${path}}).\n"
        "  run: python3 scripts/fetch-deps.py")
    endif()
  endforeach()

  if(NOT TARGET eos::slang)
    add_library(eos_slang INTERFACE)
    target_include_directories(eos_slang INTERFACE "${EOS_SLANG_INCLUDE_DIR}")
    target_link_libraries(eos_slang INTERFACE "${EOS_SLANG_LIBRARY}")
    add_library(eos::slang ALIAS eos_slang)
  endif()
endif()
