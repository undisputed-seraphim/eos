add_library(eos_cgltf STATIC cgltf.cpp)
target_include_directories(eos_cgltf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(eos_cgltf PRIVATE -w)
add_library(eos::cgltf ALIAS eos_cgltf)
