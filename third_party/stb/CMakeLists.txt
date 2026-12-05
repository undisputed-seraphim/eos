add_library(eos_stb STATIC stb.cpp)
target_include_directories(eos_stb PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(eos_stb PRIVATE -w)
add_library(eos::stb ALIAS eos_stb)
