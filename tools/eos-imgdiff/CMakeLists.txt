add_executable(eos-imgdiff main.cpp)
eos_target_defaults(eos-imgdiff)
target_link_libraries(eos-imgdiff PRIVATE eos::stb)
