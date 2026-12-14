add_library(eos_asset_runtime STATIC
  src/asset_resources.cpp
  src/instance.cpp)

eos_target_defaults(eos_asset_runtime)
target_include_directories(eos_asset_runtime PUBLIC include)
target_link_libraries(eos_asset_runtime PUBLIC eos::assets eos::core eos::render eos::world eos::builtin_materials)

add_library(eos::asset_runtime ALIAS eos_asset_runtime)
