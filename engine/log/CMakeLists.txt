# App-level logging bindings. quill reports configuration errors with
# exceptions, and eos::log::Backend::log() is noexcept, so this target catches
# and degrades instead of aborting. Opt out of the engine no-exceptions policy.
set(EOS_ENGINE_CODE OFF)

add_library(eos_log STATIC
  src/native.cpp)

eos_target_defaults(eos_log)
target_include_directories(eos_log PUBLIC include)
target_link_libraries(eos_log PUBLIC eos::core)

if(EOS_QUILL_AVAILABLE)
  target_link_libraries(eos_log PRIVATE eos::quill)
  target_compile_definitions(eos_log PRIVATE EOS_LOG_HAS_QUILL=1)
endif()

add_library(eos::log ALIAS eos_log)
