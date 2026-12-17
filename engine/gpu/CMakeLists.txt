add_library(eos_gpu STATIC
  src/capabilities.cpp
  src/context.cpp
  src/surface.cpp
  src/timestamp_queries.cpp)

eos_target_defaults(eos_gpu)
target_include_directories(eos_gpu PUBLIC include)
target_link_libraries(eos_gpu PUBLIC eos::core eos::dawn)

if(WIN32)
  # Dawn's Windows prebuilt supports both D3D12 and Vulkan. Vulkan is the
  # default because it needs no runtime HLSL compiler (DXC) beside the exe.
  # EOS_GPU_BACKEND overrides this at runtime; "default" lets Dawn choose.
  set(EOS_GPU_BACKEND "vulkan" CACHE STRING
      "Default Dawn backend on Windows (vulkan, d3d12, d3d11, default)")
  set(_eos_gpu_backends vulkan d3d12 d3d11 default)
  if(NOT EOS_GPU_BACKEND IN_LIST _eos_gpu_backends)
    message(FATAL_ERROR
      "EOS_GPU_BACKEND must be one of: ${_eos_gpu_backends}")
  endif()
  target_compile_definitions(eos_gpu PRIVATE
    EOS_GPU_BACKEND_DEFAULT="${EOS_GPU_BACKEND}")
endif()

add_library(eos::gpu ALIAS eos_gpu)
