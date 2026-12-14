# Engine libraries are built without C++ exceptions: engine failures are
# values (see eos/core/error.h). Downstream code, samples, tools and tests are
# free to use exceptions.
set(EOS_ENGINE_CODE ON)

add_subdirectory(core)
add_subdirectory(gpu)
add_subdirectory(builtin_materials)
add_subdirectory(world)
add_subdirectory(render)
add_subdirectory(material)
add_subdirectory(assets)
add_subdirectory(asset_runtime)
add_subdirectory(platform/sdl3)

# App-level log bindings (opt out of EOS_ENGINE_CODE internally).
add_subdirectory(log)
