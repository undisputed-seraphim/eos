# Locates Dawn from the in-tree prebuilt dependency tree.
#
# EosDeps includes manifest.cmake before this file, so EOS_DAWN_REL is expected
# to be set (and EOS_EMDAWNWEBGPU_REL for WASM builds). Override EOS_DAWN_ROOT /
# EOS_EMDAWNWEBGPU_ROOT only for a custom build.
include_guard(GLOBAL)

if(NOT EOS_DAWN_REL)
  message(FATAL_ERROR
    "EosDawn.cmake must be included after the prebuilt manifest.\n"
    "  run: python3 scripts/fetch-deps.py")
endif()

if(NOT EOS_DAWN_ROOT)
  set(EOS_DAWN_ROOT "${EOS_PREBUILT_ROOT}/${EOS_DAWN_REL}")
endif()

if(NOT EOS_TINT_EXECUTABLE)
  # Host tool: when cross-compiling (e.g. WASM from Windows) WIN32 describes the
  # target, so use the host system to pick the executable suffix.
  if(CMAKE_HOST_WIN32)
    set(_eos_tint_default "${EOS_DAWN_ROOT}/bin/tint.exe")
  else()
    set(_eos_tint_default "${EOS_DAWN_ROOT}/bin/tint")
  endif()
  set(EOS_TINT_EXECUTABLE "${_eos_tint_default}" CACHE FILEPATH
      "Tint executable from the prebuilt Dawn package")
endif()
if(NOT EXISTS "${EOS_TINT_EXECUTABLE}")
  message(FATAL_ERROR
    "tint was not found.\n"
    "  expected: ${EOS_TINT_EXECUTABLE}\n"
    "  set -DEOS_TINT_EXECUTABLE to a host tint (required for iOS cross builds)\n"
    "  or run: python3 scripts/fetch-deps.py")
endif()

if(EMSCRIPTEN)
  if(NOT EOS_EMDAWNWEBGPU_REL)
    message(FATAL_ERROR
      "The prebuilt manifest has no emdawnwebgpu entry for this platform.\n"
      "  run: python3 scripts/fetch-deps.py")
  endif()

  # Shader packs need the host tint even when the target is WebAssembly.
  if(NOT EOS_TINT_EXECUTABLE)
    set(EOS_TINT_EXECUTABLE "${EOS_DAWN_ROOT}/bin/tint" CACHE FILEPATH
        "Host tint executable used to validate generated WGSL")
  endif()
  if(NOT EXISTS "${EOS_TINT_EXECUTABLE}")
    message(FATAL_ERROR
      "host tint was not found.\n"
      "  expected: ${EOS_TINT_EXECUTABLE}\n"
      "  run: python3 scripts/fetch-deps.py")
  endif()
  if(NOT EOS_EMDAWNWEBGPU_ROOT)
    set(EOS_EMDAWNWEBGPU_ROOT "${EOS_PREBUILT_ROOT}/${EOS_EMDAWNWEBGPU_REL}")
  endif()
  if(NOT EXISTS "${EOS_EMDAWNWEBGPU_ROOT}/emdawnwebgpu.port.py")
    message(FATAL_ERROR
      "emdawnwebgpu was not found in the prebuilt tree.\n"
      "  expected: ${EOS_EMDAWNWEBGPU_ROOT}/emdawnwebgpu.port.py\n"
      "  run: python3 scripts/fetch-deps.py")
  endif()

  add_library(eos_dawn INTERFACE)
  # The port adds these at compile/link time, but Ninja's dependency scanner
  # (emscan-deps) does not expand --use-port, so make the headers explicit too.
  target_include_directories(eos_dawn INTERFACE
    "${EOS_EMDAWNWEBGPU_ROOT}/webgpu_cpp/include"
    "${EOS_EMDAWNWEBGPU_ROOT}/webgpu/include")
  target_compile_options(eos_dawn INTERFACE
    "--use-port=${EOS_EMDAWNWEBGPU_ROOT}/emdawnwebgpu.port.py")
  target_link_options(eos_dawn INTERFACE
    "--use-port=${EOS_EMDAWNWEBGPU_ROOT}/emdawnwebgpu.port.py")
  add_library(eos::dawn ALIAS eos_dawn)
  return()
endif()

if(EOS_DAWN_HEADERS_REL)
  set(EOS_DAWN_INCLUDE_DIR "${EOS_PREBUILT_ROOT}/${EOS_DAWN_HEADERS_REL}/include")
else()
  set(EOS_DAWN_INCLUDE_DIR "${EOS_DAWN_ROOT}/include")
endif()

if(WIN32)
  set(EOS_DAWN_LIBRARY "${EOS_DAWN_ROOT}/lib/webgpu_dawn.lib")
else()
  set(EOS_DAWN_LIBRARY "${EOS_DAWN_ROOT}/lib/libwebgpu_dawn.a")
endif()

foreach(path EOS_DAWN_INCLUDE_DIR EOS_DAWN_LIBRARY)
  if(NOT EXISTS "${${path}}")
    message(FATAL_ERROR
      "Dawn is incomplete (missing ${path}=${${path}}).\n"
      "  run: python3 scripts/fetch-deps.py")
  endif()
endforeach()

if(MSVC)
  # The prebuilt Dawn package uses the release CRT (/MD,
  # _ITERATOR_DEBUG_LEVEL=0). MSVC Debug objects (/MDd, level 2) cannot link
  # against it, so build RelWithDebInfo until a Debug Dawn package exists.
  get_property(_eos_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(_eos_multi_config)
    set(CMAKE_CONFIGURATION_TYPES "RelWithDebInfo" CACHE STRING
        "Only RelWithDebInfo can link against the prebuilt Dawn package" FORCE)
  elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    message(FATAL_ERROR
      "Debug builds cannot link against the prebuilt Dawn package.\n"
      "  Dawn uses the release CRT (/MD, _ITERATOR_DEBUG_LEVEL=0).\n"
      "  configure with -DCMAKE_BUILD_TYPE=RelWithDebInfo")
  endif()
endif()

if(UNIX AND NOT APPLE)
  find_package(Vulkan QUIET)
  if(NOT Vulkan_FOUND)
    message(FATAL_ERROR
      "Vulkan was not found. Dawn's static library needs the Vulkan loader.\n"
      "  install the Vulkan development package, or point VULKAN_SDK at it.")
  endif()
endif()
find_package(Threads QUIET)
if(NOT Threads_FOUND)
  message(FATAL_ERROR "Threads was not found.")
endif()

# Native tests default to lavapipe, the Mesa software Vulkan driver. A real GPU
# or another ICD can be selected with -DEOS_TEST_ICD=...
# Mesa packages name the manifest lvp_icd.json on some distros and
# lvp_icd.<arch>.json on others.
if(UNIX AND NOT APPLE AND NOT EOS_TEST_ICD)
  file(GLOB _eos_lavapipe_icds "/usr/share/vulkan/icd.d/lvp_icd*.json")
  if(_eos_lavapipe_icds)
    list(SORT _eos_lavapipe_icds)
    list(GET _eos_lavapipe_icds 0 _eos_lavapipe_icd)
    set(EOS_TEST_ICD "${_eos_lavapipe_icd}" CACHE FILEPATH
        "Vulkan ICD for native image tests (lavapipe by default)")
  endif()
endif()

add_library(eos_dawn INTERFACE)
target_include_directories(eos_dawn INTERFACE "${EOS_DAWN_INCLUDE_DIR}")
target_link_libraries(eos_dawn INTERFACE
  "${EOS_DAWN_LIBRARY}"
  Threads::Threads
  ${CMAKE_DL_LIBS})
if(UNIX AND NOT APPLE)
  target_link_libraries(eos_dawn INTERFACE Vulkan::Vulkan rt)
elseif(WIN32)
  # dxguid: WKPDID_D3DDebugObjectName (D3D11/D3D12 debug names).
  # mincore: CompareObjectHandles, used by the D3D shared-fence path.
  target_link_libraries(eos_dawn INTERFACE
    d3d12 dxgi d3dcompiler dxguid mincore)
elseif(APPLE)
  target_link_libraries(eos_dawn INTERFACE
    "-framework Metal"
    "-framework QuartzCore"
    "-framework Foundation"
    "-framework IOSurface")
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_link_libraries(eos_dawn INTERFACE "-framework UIKit")
  endif()
endif()
add_library(eos::dawn ALIAS eos_dawn)
