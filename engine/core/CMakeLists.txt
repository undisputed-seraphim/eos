add_library(eos_core STATIC
  src/jobs.cpp
  src/log.cpp)

eos_target_defaults(eos_core)
target_include_directories(eos_core PUBLIC include)
target_link_libraries(eos_core PUBLIC eos::boost)

add_library(eos::core ALIAS eos_core)
