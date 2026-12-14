add_library(eos_world STATIC
  src/animation.cpp
  src/renderable.cpp
  src/pose.cpp
  src/skeleton.cpp
  src/spring_bone.cpp
  src/transform.cpp)

eos_target_defaults(eos_world)
target_include_directories(eos_world PUBLIC include)
target_link_libraries(eos_world PUBLIC eos::core)

add_library(eos::world ALIAS eos_world)
