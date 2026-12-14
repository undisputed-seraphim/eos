eos_add_shader_pack(feature_variants
  SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/feature_variants.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")

eos_add_shader_pack(alpha_only
  SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/alpha_only.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")

add_executable(eos_feature_variants_test main.cpp)
eos_target_defaults(eos_feature_variants_test)
target_link_libraries(eos_feature_variants_test PRIVATE
  eos_lit_cube_content
  eos::asset_runtime
  eos::assets
  eos::sample::common)
target_include_directories(eos_feature_variants_test PRIVATE
  "${EOS_SHADER_feature_variants_OUT_DIR}"
  "${EOS_SHADER_alpha_only_OUT_DIR}")
add_dependencies(eos_feature_variants_test
  eos_shader_pack_feature_variants
  eos_shader_pack_alpha_only)
target_compile_definitions(eos_feature_variants_test PRIVATE
  EOS_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
  EOS_ASSET_DIR="${CMAKE_SOURCE_DIR}/tests/assets")

add_test(NAME feature_variants_native COMMAND eos_feature_variants_test)
set_tests_properties(feature_variants_native PROPERTIES
  LABELS "native"
  TIMEOUT 120
  ENVIRONMENT "EOS_LOG_LEVEL=info;VK_ICD_FILENAMES=${EOS_TEST_ICD};VK_DRIVER_FILES=${EOS_TEST_ICD}")
