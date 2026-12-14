add_library(eos_scene STATIC
  src/gltf_scene.cpp
  src/spring_bone.cpp)

eos_target_defaults(eos_scene)
target_include_directories(eos_scene PUBLIC include)
target_link_libraries(eos_scene PUBLIC eos::assets eos::core eos::render)

add_library(eos::scene ALIAS eos_scene)
