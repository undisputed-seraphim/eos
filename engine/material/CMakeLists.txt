add_library(eos_material STATIC
  src/package.cpp
  src/boost_json.cpp)

eos_target_defaults(eos_material)
target_include_directories(eos_material PUBLIC include)
target_link_libraries(eos_material PUBLIC eos::core eos::gpu eos::boost)

add_library(eos::material ALIAS eos_material)
