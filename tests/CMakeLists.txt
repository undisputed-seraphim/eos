if(EMSCRIPTEN)
  add_subdirectory(unit)
  return()
endif()

add_subdirectory(unit)

# Goldens are per backend. Native defaults to lavapipe; Chrome uses its own
# built-in software fallback in headless CI.
set(EOS_GOLDEN_BACKEND "lavapipe" CACHE STRING
    "Golden backend suffix for native image tests")
set(EOS_TRIANGLE_GOLDEN_WEB
    "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/triangle_chrome_256.png")
set(EOS_TRIANGLE_GOLDEN_NATIVE
    "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/triangle_${EOS_GOLDEN_BACKEND}_256.png")

if(TARGET eos_triangle_headless AND TARGET eos-imgdiff)
  add_test(NAME triangle_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_triangle_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${EOS_TRIANGLE_GOLDEN_NATIVE}
      -DOUT=${CMAKE_BINARY_DIR}/tests/triangle_native.png
      -DICD=${EOS_TEST_ICD}
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")

  set_tests_properties(triangle_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")
endif()

if(TARGET eos_lit_cube_headless AND TARGET eos-imgdiff)
  add_test(NAME lit_cube_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/lit_cube_native.png
      -DICD=${EOS_TEST_ICD}
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")

  set_tests_properties(lit_cube_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME lit_cube_unlit_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_unlit_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/lit_cube_unlit_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--variant 0 --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(lit_cube_unlit_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME lit_cube_override_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_override_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/lit_cube_override_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--gain 2.0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(lit_cube_override_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME lit_cube_tonemap_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_tonemap_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/lit_cube_tonemap_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(lit_cube_tonemap_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME multi_material_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/multi_material_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/multi_material_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--multi-material"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(multi_material_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME multi_definition_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/multi_definition_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/multi_definition_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--multi-definition"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(multi_definition_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME multi_definition_reload_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/multi_definition_reload_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/multi_definition_reload_native.png
      -DMATERIAL=${EOS_BUILTIN_MATERIALS_SHADER_DIR}/lit_pbcel/lit_pbcel.json
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--multi-definition"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_reload_test.cmake")
  set_tests_properties(multi_definition_reload_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME mtoon_cards_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/mtoon_cards_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/mtoon_cards_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      # Mesa 26.2 llvmpipe differs from the Mesa 25 golden host at a few
      # texture-sampling pixels (observed max delta 111, RMSE < 0.0007).
      -DMAX_DELTA=128
      "-DEXTRA=--mtoon-cards --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(mtoon_cards_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME mtoon_normalization_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DOUT=${CMAKE_BINARY_DIR}/tests/mtoon_normalization_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_invariance_test.cmake")
  set_tests_properties(mtoon_normalization_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME mtoon_ambient_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DOUT=${CMAKE_BINARY_DIR}/tests/mtoon_ambient_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_ambient_test.cmake")
  set_tests_properties(mtoon_ambient_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME shadow_scene_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/shadow_scene_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/shadow_scene_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--shadows --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(shadow_scene_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME shadow_low_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/shadow_low_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/shadow_low_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--shadows-low --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(shadow_low_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME outline_world_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_world_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/outline_world_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--outline-world --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(outline_world_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME outline_screen_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_screen_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/outline_screen_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--outline-screen --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(outline_screen_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME outline_screen_512_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_screen_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/outline_screen_512_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--outline-screen --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(outline_screen_512_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME outline_screen_wide_native
    COMMAND eos_lit_cube_headless
      --outline-screen
      --tonemap 0
      --width 512
      --height 288
      --output "${CMAKE_BINARY_DIR}/tests/outline_screen_wide_native.png"
      --measure-outline)
  set_tests_properties(outline_screen_wide_native PROPERTIES
    LABELS "native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info;VK_ICD_FILENAMES=${EOS_TEST_ICD};VK_DRIVER_FILES=${EOS_TEST_ICD}")

  add_test(NAME blend_outline_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/blend_outline_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/blend_outline_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--blend-outline --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(blend_outline_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME outline_lit_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_lit_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/outline_lit_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--outline-lit --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(outline_lit_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME eyebrow_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/eyebrow_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/eyebrow_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--eyebrow --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(eyebrow_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME edges_wide_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/edges_wide_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/edges_wide_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--edges-wide --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(edges_wide_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME eyebrow_deep_occluder_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/eyebrow_deep_occluder_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/eyebrow_deep_occluder_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--eyebrow --eyebrow-deep-occluder --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(eyebrow_deep_occluder_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME deform_scene_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/deform_scene_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/deform_scene_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      # Isolated llvmpipe version differences (observed max delta 3, RMSE
      # 0.000018 vs the Mesa 25 golden host).
      -DMAX_DELTA=8
      "-DEXTRA=--deform --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(deform_scene_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME edges_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/edges_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/edges_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--edges --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(edges_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME bloom_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/bloom_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/bloom_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--bloom --tonemap 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(bloom_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME bloom_differential_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DOUT=${CMAKE_BINARY_DIR}/tests/bloom_differential_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DARGS_A=--bloom --tonemap 0"
      "-DARGS_B=--tonemap 0"
      -DEXPECT=DIFFERENT
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_differential_test.cmake")
  set_tests_properties(bloom_differential_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME bloom_non_square_differential_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DOUT=${CMAKE_BINARY_DIR}/tests/bloom_non_square_differential_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=1024
      -DHEIGHT=640
      "-DARGS_A=--bloom --tonemap 0"
      "-DARGS_B=--tonemap 0"
      -DEXPECT=DIFFERENT
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_differential_test.cmake")
  set_tests_properties(bloom_non_square_differential_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME output_transform_differential_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DOUT=${CMAKE_BINARY_DIR}/tests/output_transform_differential_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DARGS_A=--tonemap 0"
      "-DARGS_B=--tonemap 1"
      -DEXPECT=DIFFERENT
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_differential_test.cmake")
  set_tests_properties(output_transform_differential_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")
endif()

if(TARGET eos_gltf_viewer_headless AND TARGET eos_vrm_viewer_headless AND TARGET eos-imgdiff)
  add_test(NAME gltf_viewer_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_gltf_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/gltf_damaged_helmet_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/gltf_viewer_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      # Mesa 26.2 llvmpipe texture filtering differs slightly from Mesa 25
      # (observed max delta 31, RMSE 0.0002) at isolated pixels.
      -DMAX_DELTA=64
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")

  set_tests_properties(gltf_viewer_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME gltf_reload_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_gltf_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/gltf_damaged_helmet_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/gltf_reload_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      # Same Mesa 26.2 llvmpipe texture-filtering delta as gltf_viewer_native.
      -DMAX_DELTA=64
      -DEXTRA=--reload-material
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")

  set_tests_properties(gltf_reload_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME gltf_reload_changed_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_gltf_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/gltf_reload_front_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/gltf_reload_changed_native.png
      -DMATERIAL=${EOS_BUILTIN_MATERIALS_SHADER_DIR}/lit_pbcel/lit_pbcel.json
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      # Same Mesa 26.2 llvmpipe texture-filtering delta as gltf_viewer_native.
      -DMAX_DELTA=64
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_reload_test.cmake")

  set_tests_properties(gltf_reload_changed_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  # VRM conformance against the pinned three-vrm reference. Per-backend
  # thresholds account for outline/rasterization and PBR-fallback differences.
  add_test(NAME vrm_seed_san_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_vrm_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_${EOS_GOLDEN_BACKEND}_512.png
      -DREFERENCE=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/seed_san_three_vrm_512.png
      -DREFERENCE_RMSE=0.030
      -DREFERENCE_MAX_DELTA=115
      -DREFERENCE_MASK_CLEAR=25,25,29
      -DOUT=${CMAKE_BINARY_DIR}/tests/vrm_seed_san_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm --no-shadow"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(vrm_seed_san_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 180
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME vrm_seed_san_edges_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_vrm_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_edges_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/vrm_seed_san_edges_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm --no-shadow --edges"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(vrm_seed_san_edges_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 180
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME vrm_deform_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_vrm_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_deform_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/vrm_deform_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/fixtures/VrmDeform.vrm --animation-time 0.65 --expect-prepass-draws 0 --expect-forward-draws 2 --expect-shadow-instances 4"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(vrm_deform_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 180
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME vrm_seed_san_3q_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_vrm_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_3q_${EOS_GOLDEN_BACKEND}_512.png
      -DREFERENCE=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/seed_san_three_vrm_3q_512.png
      -DREFERENCE_RMSE=0.032
      -DREFERENCE_MAX_DELTA=110
      -DREFERENCE_MASK_CLEAR=25,25,29
      -DOUT=${CMAKE_BINARY_DIR}/tests/vrm_seed_san_3q_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm --no-shadow --camera-yaw 0.55 --light-yaw -1.1 --light-pitch 0.55"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(vrm_seed_san_3q_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 180
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME vrm_seed_san_spring_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_vrm_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_spring_${EOS_GOLDEN_BACKEND}_512.png
      -DREFERENCE=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/seed_san_three_vrm_spring_512.png
      -DREFERENCE_RMSE=0.032
      -DREFERENCE_MAX_DELTA=140
      -DREFERENCE_MASK_CLEAR=25,25,29
      -DOUT=${CMAKE_BINARY_DIR}/tests/vrm_seed_san_spring_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/Seed-san/vrm/Seed-san.vrm --no-shadow --spring-steps 30"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(vrm_seed_san_spring_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 180
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME gltf_rigged_figure_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_gltf_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/gltf_rigged_figure_${EOS_GOLDEN_BACKEND}_512.png
      -DREFERENCE=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/rigged_figure_three_js_512.png
      -DREFERENCE_RMSE=0.085
      -DREFERENCE_MAX_DELTA=135
      -DREFERENCE_MASK_CLEAR=25,25,28
      -DOUT=${CMAKE_BINARY_DIR}/tests/gltf_rigged_figure_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/RiggedFigure/RiggedFigure.gltf --animation-time 1.0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(gltf_rigged_figure_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME gltf_animated_morph_cube_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_gltf_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/gltf_animated_morph_cube_${EOS_GOLDEN_BACKEND}_512.png
      -DREFERENCE=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/animated_morph_cube_three_js_512.png
      -DREFERENCE_RMSE=0.082
      -DREFERENCE_MAX_DELTA=112
      -DREFERENCE_MASK_CLEAR=25,25,28
      -DOUT=${CMAKE_BINARY_DIR}/tests/gltf_animated_morph_cube_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/AnimatedMorphCube/AnimatedMorphCube.gltf --animation-time 2.2"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(gltf_animated_morph_cube_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME alpha_blend_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_gltf_viewer_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/alpha_blend_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/alpha_blend_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      # Same Mesa 26.2 llvmpipe texture-filtering delta as gltf_viewer_native.
      -DMAX_DELTA=64
      "-DEXTRA=--model ${CMAKE_SOURCE_DIR}/tests/assets/AlphaBlendModeTest/AlphaBlendModeTest.gltf --expect-prepass-draws 0 --expect-prepass-instances 0"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(alpha_blend_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")
endif()

  add_test(NAME multi_material_depth_prepass_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/multi_material_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/multi_material_depth_prepass_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--multi-material --depth-prepass"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(multi_material_depth_prepass_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME eyebrow_depth_prepass_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/eyebrow_${EOS_GOLDEN_BACKEND}_256.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/eyebrow_depth_prepass_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=256
      -DHEIGHT=256
      "-DEXTRA=--eyebrow --tonemap 0 --depth-prepass"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(eyebrow_depth_prepass_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

  add_test(NAME deform_scene_depth_prepass_native
    COMMAND ${CMAKE_COMMAND}
      -DEXE=$<TARGET_FILE:eos_lit_cube_headless>
      -DIMDIFF=$<TARGET_FILE:eos-imgdiff>
      -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/image/golden/deform_scene_${EOS_GOLDEN_BACKEND}_512.png
      -DOUT=${CMAKE_BINARY_DIR}/tests/deform_scene_depth_prepass_native.png
      -DICD=${EOS_TEST_ICD}
      -DWIDTH=512
      -DHEIGHT=512
      -DMAX_DELTA=8
      "-DEXTRA=--deform --tonemap 0 --depth-prepass"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/image/run_native_test.cmake")
  set_tests_properties(deform_scene_depth_prepass_native PROPERTIES
    LABELS "image;native"
    TIMEOUT 120
    ENVIRONMENT "EOS_LOG_LEVEL=info")

# Native-only synthetic scale scene: manager path plus instanced draw stats.
if(TARGET eos_lit_cube_headless AND TARGET eos-imgdiff)
  add_subdirectory(scale_scene)
endif()

# Benchmark smoke test: asserts counters and the timestamp availability path.
if(TARGET eos_bench)
  add_subdirectory(bench)
endif()

# Renderer hardening checks: redundant-state filter, multi-view post cache,
# edge readiness, and sample scene move assignment.
if(TARGET eos_bench_scenes)
  add_subdirectory(render_hardening)
endif()

# Native-only feature-variant integration test: per-draw skinning selection,
# unsupported-material diagnostics and transactional reload rejection.
if(TARGET eos_lit_cube_content)
  add_subdirectory(feature_variants)
endif()

option(EOS_ENABLE_WEB_TESTS "Register the Playwright/Chrome tests against the wasm build" ON)
option(EOS_REQUIRE_WEB_TESTS "Fail instead of skipping when web test prerequisites are missing" OFF)
set(EOS_WASM_BUILD_DIR "${CMAKE_SOURCE_DIR}/build/wasm-debug" CACHE PATH
    "Wasm build directory used by the web golden tests")

if(EOS_ENABLE_WEB_TESTS AND TARGET eos-imgdiff)
  file(GLOB _eos_emsdk_node_bins "$ENV{HOME}/emsdk/node/*/bin")
  if(_eos_emsdk_node_bins)
    list(SORT _eos_emsdk_node_bins COMPARE NATURAL)
    list(GET _eos_emsdk_node_bins -1 _eos_emsdk_node_bin)
  endif()
  find_program(EOS_NODE_EXECUTABLE NAMES node HINTS "${_eos_emsdk_node_bin}")
  if(EOS_REQUIRE_WEB_TESTS AND NOT EOS_NODE_EXECUTABLE)
    message(FATAL_ERROR "EOS_REQUIRE_WEB_TESTS is ON but node was not found")
  endif()
  if(EOS_NODE_EXECUTABLE)
    if(EOS_REQUIRE_WEB_TESTS)
      set(_eos_web_test_env "EOS_REQUIRE_WEB_TESTS=1")
    else()
      set(_eos_web_test_env "EOS_REQUIRE_WEB_TESTS=0")
    endif()
    add_test(NAME triangle_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_triangle.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/00_triangle/eos_triangle.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/00_triangle"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${EOS_TRIANGLE_GOLDEN_WEB}"
        --out "${CMAKE_BINARY_DIR}/tests/triangle_web.png")
    set_tests_properties(triangle_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME lit_cube_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_chrome_256.png"
        --out "${CMAKE_BINARY_DIR}/tests/lit_cube_web.png")
    set_tests_properties(lit_cube_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME lit_cube_unlit_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_unlit_chrome_256.png"
        --variant 0
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/lit_cube_unlit_web.png")
    set_tests_properties(lit_cube_unlit_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME lit_cube_override_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_override_chrome_256.png"
        --gain 2.0
        --out "${CMAKE_BINARY_DIR}/tests/lit_cube_override_web.png")
    set_tests_properties(lit_cube_override_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME lit_cube_tonemap_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/lit_cube_tonemap_chrome_256.png"
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/lit_cube_tonemap_web.png")
    set_tests_properties(lit_cube_tonemap_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME multi_material_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/multi_material_chrome_256.png"
        --multi-material
        --out "${CMAKE_BINARY_DIR}/tests/multi_material_web.png")
    set_tests_properties(multi_material_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME multi_definition_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/multi_definition_chrome_256.png"
        --multi-definition
        --out "${CMAKE_BINARY_DIR}/tests/multi_definition_web.png")
    set_tests_properties(multi_definition_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME mtoon_cards_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/mtoon_cards_chrome_512.png"
        --mtoon
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/mtoon_cards_web.png")
    set_tests_properties(mtoon_cards_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME shadow_scene_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/shadow_scene_chrome_512.png"
        --shadows
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/shadow_scene_web.png")
    set_tests_properties(shadow_scene_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME shadow_low_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/shadow_low_chrome_512.png"
        --shadows-low
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/shadow_low_web.png")
    set_tests_properties(shadow_low_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)


    add_test(NAME outline_world_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_world_chrome_256.png"
        --outline-world
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/outline_world_web.png")
    set_tests_properties(outline_world_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME outline_screen_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_screen_chrome_256.png"
        --outline-screen
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/outline_screen_web.png")
    set_tests_properties(outline_screen_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME outline_lit_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/outline_lit_chrome_256.png"
        --outline-lit
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/outline_lit_web.png")
    set_tests_properties(outline_lit_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME eyebrow_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/eyebrow_chrome_256.png"
        --eyebrow
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/eyebrow_web.png")
    set_tests_properties(eyebrow_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME deform_scene_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/deform_scene_chrome_512.png"
        --deform
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/deform_scene_web.png")
    set_tests_properties(deform_scene_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME edges_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/edges_chrome_256.png"
        --edges
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/edges_web.png")
    set_tests_properties(edges_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME bloom_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_lit_cube.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube/eos_lit_cube.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_lit_cube"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/bloom_chrome_256.png"
        --bloom
        --tonemap 0
        --out "${CMAKE_BINARY_DIR}/tests/bloom_web.png")
    set_tests_properties(bloom_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 180
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME gltf_viewer_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_gltf_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_gltf_viewer/eos_gltf_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_gltf_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/gltf_damaged_helmet_chrome_512.png"
        --out "${CMAKE_BINARY_DIR}/tests/gltf_viewer_web.png")
    set_tests_properties(gltf_viewer_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME alpha_blend_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_gltf_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/01_gltf_viewer/eos_gltf_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/01_gltf_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/alpha_blend_chrome_512.png"
        --alpha
        --out "${CMAKE_BINARY_DIR}/tests/alpha_blend_web.png")
    set_tests_properties(alpha_blend_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME vrm_seed_san_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_vrm_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer/eos_vrm_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_chrome_512.png"
        --model seed
        --no-shadow
        --reference-golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/seed_san_three_vrm_512.png"
        --reference-rmse 0.030
        --reference-max-delta 135
        --reference-mask-clear 25,25,29
        --out "${CMAKE_BINARY_DIR}/tests/vrm_seed_san_web.png")
    set_tests_properties(vrm_seed_san_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME vrm_seed_san_edges_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_vrm_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer/eos_vrm_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_edges_chrome_512.png"
        --model seed
        --no-shadow
        --edges
        --out "${CMAKE_BINARY_DIR}/tests/vrm_seed_san_edges_web.png")
    set_tests_properties(vrm_seed_san_edges_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME vrm_deform_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_vrm_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer/eos_vrm_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_deform_chrome_512.png"
        --model deform
        --animation-time 0.65
        --out "${CMAKE_BINARY_DIR}/tests/vrm_deform_web.png")
    set_tests_properties(vrm_deform_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME vrm_seed_san_3q_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_vrm_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer/eos_vrm_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_3q_chrome_512.png"
        --model seed
        --camera-yaw 0.55
        --light-yaw -1.1
        --light-pitch 0.55
        --no-shadow
        --reference-golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/seed_san_three_vrm_3q_512.png"
        --reference-rmse 0.032
        --reference-max-delta 110
        --reference-mask-clear 25,25,29
        --out "${CMAKE_BINARY_DIR}/tests/vrm_seed_san_3q_web.png")
    set_tests_properties(vrm_seed_san_3q_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME vrm_seed_san_spring_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_vrm_viewer.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer/eos_vrm_viewer.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/02_vrm_viewer"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/vrm_seed_san_spring_chrome_512.png"
        --model seed
        --spring-steps 30
        --no-shadow
        --reference-golden "${CMAKE_CURRENT_SOURCE_DIR}/image/golden/seed_san_three_vrm_spring_512.png"
        --reference-rmse 0.032
        --reference-max-delta 140
        --reference-mask-clear 25,25,29
        --out "${CMAKE_BINARY_DIR}/tests/vrm_seed_san_spring_web.png")
    set_tests_properties(vrm_seed_san_spring_web PROPERTIES
      LABELS "image;web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME slang_gate_web
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_slang_gate.mjs"
        --app "${EOS_WASM_BUILD_DIR}/tests/slang_gate/eos_slang_gate_web.html"
        --root "${EOS_WASM_BUILD_DIR}/tests/slang_gate"
        --imgdiff $<TARGET_FILE:eos-imgdiff>
        --golden-dir "${CMAKE_CURRENT_SOURCE_DIR}/image/golden"
        --out-dir "${CMAKE_BINARY_DIR}/tests/slang_gate"
        --backend chrome)
    set_tests_properties(slang_gate_web PROPERTIES
      LABELS "image;web;slang"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)

    add_test(NAME bench_scale_web_smoke
      COMMAND ${EOS_NODE_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/web/run_bench.mjs"
        --app "${EOS_WASM_BUILD_DIR}/samples/03_bench/eos_bench_web.html"
        --root "${EOS_WASM_BUILD_DIR}/samples/03_bench"
        --scene scale
        --frames 10
        --warmup 1
        --width 64
        --height 64
        --allow-swiftshader
        --require-frame-time
        --machine test --driver test
        --out "${CMAKE_BINARY_DIR}/tests/bench_scale_web_smoke.json")
    set_tests_properties(bench_scale_web_smoke PROPERTIES
      LABELS "web"
      TIMEOUT 240
      ENVIRONMENT "${_eos_web_test_env}"
      SKIP_RETURN_CODE 77)
  endif()
endif()
