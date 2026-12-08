set(_eos_material_sources src/package.cpp)
if(EOS_MATERIAL_EMBED_BOOST_JSON)
  list(APPEND _eos_material_sources src/boost_json.cpp)
endif()

add_library(eos_material STATIC ${_eos_material_sources})

eos_target_defaults(eos_material)
target_include_directories(eos_material PUBLIC include)
target_link_libraries(eos_material PUBLIC eos::core eos::gpu eos::boost)

if(EOS_MATERIAL_EMBED_BOOST_JSON)
  target_compile_definitions(eos_material PUBLIC EOS_MATERIAL_EMBED_BOOST_JSON=1)
endif()

add_library(eos::material ALIAS eos_material)
