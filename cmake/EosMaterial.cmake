# Shader-pack generation. Each pack is a .slang file compiled by eos-matc into
# loose WGSL + JSON plus a generated header that embeds the JSON for native and
# wasm builds.
include_guard(GLOBAL)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(EOS_MATC "${CMAKE_SOURCE_DIR}/tools/eos-matc/eos_matc.py")
set(EOS_COMPUTE "${CMAKE_SOURCE_DIR}/tools/eos-matc/eos_compute.py")

# Compiles one Slang compute entry point to WGSL and embeds it in
# <out_dir>/<name>_compute.h with a k<PascalName>ComputeWgsl() accessor.
function(eos_add_compute_shader name)
  cmake_parse_arguments(ARG "" "SOURCE;ENTRY;OUT_DIR" "INCLUDES;DEFINES" ${ARGN})
  if(NOT ARG_SOURCE OR NOT ARG_ENTRY)
    message(FATAL_ERROR "eos_add_compute_shader(${name}): SOURCE and ENTRY are required")
  endif()
  if(NOT ARG_OUT_DIR)
    set(ARG_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}")
  endif()
  if(NOT ARG_INCLUDES)
    set(ARG_INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
  endif()
  set(_include_args)
  set(_include_files)
  foreach(include IN LISTS ARG_INCLUDES)
    list(APPEND _include_args --include "${include}")
    file(GLOB_RECURSE _globbed CONFIGURE_DEPENDS "${include}/*.slang")
    list(APPEND _include_files ${_globbed})
  endforeach()
  set(_define_args)
  foreach(define IN LISTS ARG_DEFINES)
    list(APPEND _define_args --define "${define}")
  endforeach()
  set(_header "${ARG_OUT_DIR}/${name}_compute.h")
  add_custom_command(
    OUTPUT "${_header}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${ARG_OUT_DIR}"
    COMMAND "${Python3_EXECUTABLE}" "${EOS_COMPUTE}"
      --slangc "${EOS_SLANGC_EXECUTABLE}"
      --tint "${EOS_TINT_EXECUTABLE}"
      --source "${ARG_SOURCE}"
      --entry "${ARG_ENTRY}"
      --name "${name}"
      --out "${ARG_OUT_DIR}"
      ${_include_args}
      ${_define_args}
    DEPENDS
      "${ARG_SOURCE}"
      "${EOS_COMPUTE}"
      "${EOS_SLANGC_EXECUTABLE}"
      "${EOS_TINT_EXECUTABLE}"
      ${_include_files}
    COMMENT "Compiling compute shader ${name}"
    VERBATIM)
  add_custom_target(eos_compute_shader_${name} ALL DEPENDS "${_header}")
  set(EOS_COMPUTE_${name}_OUT_DIR "${ARG_OUT_DIR}" PARENT_SCOPE)
endfunction()

function(eos_add_shader_pack name)
  cmake_parse_arguments(ARG "LEGACY_PASS_SPEC" "SOURCE;OUT_DIR;VARIANTS;PASS_NAME;PASS_KIND" "INCLUDES;DEFINES" ${ARGN})

  if(NOT ARG_SOURCE)
    message(FATAL_ERROR "eos_add_shader_pack(${name}): SOURCE is required")
  endif()
  if(NOT ARG_OUT_DIR)
    set(ARG_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}")
  endif()
  if(NOT ARG_VARIANTS)
    set(ARG_VARIANTS 1)
  endif()
  if(NOT ARG_INCLUDES)
    set(ARG_INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
  endif()

  set(_include_args)
  set(_include_files)
  foreach(include IN LISTS ARG_INCLUDES)
    list(APPEND _include_args --include "${include}")
    file(GLOB_RECURSE _globbed CONFIGURE_DEPENDS "${include}/*.slang")
    list(APPEND _include_files ${_globbed})
  endforeach()

  set(_define_args)
  foreach(define IN LISTS ARG_DEFINES)
    list(APPEND _define_args --define "${define}")
  endforeach()

  set(_pass_args)
  if(ARG_PASS_NAME)
    list(APPEND _pass_args --pass-name "${ARG_PASS_NAME}")
  endif()
  if(ARG_PASS_KIND)
    list(APPEND _pass_args --pass-kind "${ARG_PASS_KIND}")
  endif()
  if(ARG_LEGACY_PASS_SPEC)
    list(APPEND _pass_args --legacy-pass-spec)
  endif()

  set(_header "${ARG_OUT_DIR}/${name}_material.h")
  set(_params "${ARG_OUT_DIR}/${name}_params.h")
  set(_json "${ARG_OUT_DIR}/${name}.json")

  add_custom_command(
    OUTPUT "${_header}" "${_params}" "${_json}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${ARG_OUT_DIR}"
    COMMAND "${Python3_EXECUTABLE}" "${EOS_MATC}"
      --slangc "${EOS_SLANGC_EXECUTABLE}"
      --tint "${EOS_TINT_EXECUTABLE}"
      --source "${ARG_SOURCE}"
      --name "${name}"
      --variants "${ARG_VARIANTS}"
      --out "${ARG_OUT_DIR}"
      ${_include_args}
      ${_define_args}
      ${_pass_args}
    DEPENDS
      "${ARG_SOURCE}"
      "${EOS_MATC}"
      "${EOS_SLANGC_EXECUTABLE}"
      "${EOS_TINT_EXECUTABLE}"
      ${_include_files}
    COMMENT "Compiling shader pack ${name}"
    VERBATIM)

  add_custom_target(eos_shader_pack_${name} ALL DEPENDS "${_header}" "${_params}" "${_json}")

  set(EOS_SHADER_${name}_OUT_DIR "${ARG_OUT_DIR}" PARENT_SCOPE)
  set(EOS_SHADER_${name}_HEADER "${_header}" PARENT_SCOPE)
  set(EOS_SHADER_${name}_PARAMS "${_params}" PARENT_SCOPE)
endfunction()
