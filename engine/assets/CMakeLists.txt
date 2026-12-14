add_library(eos_assets STATIC
  src/gltf.cpp
  src/texture.cpp)

eos_target_defaults(eos_assets)
target_include_directories(eos_assets PUBLIC include)
target_link_libraries(eos_assets PUBLIC eos::core eos::world eos::stb eos::cgltf)

add_library(eos::assets ALIAS eos_assets)
