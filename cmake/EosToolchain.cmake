# M0.1: verify that the toolchain actually has the C++23 features the plan
# relies on. std::flat_map is deliberately not checked: it is absent from
# libstdc++ 14, libc++ 19 and the Emscripten libc++, and eos uses
# boost::container::flat_map instead.
include_guard(GLOBAL)

include(CheckCXXSourceCompiles)

if(NOT "cxx_std_23" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
  message(FATAL_ERROR
    "The compiler does not advertise C++23 support (${CMAKE_CXX_COMPILER_ID} "
    "${CMAKE_CXX_COMPILER_VERSION}).")
endif()

check_cxx_source_compiles([[
#include <expected>
int main() { std::expected<int, int> e = 1; return *e - 1; }
]] EOS_HAS_STD_EXPECTED)

check_cxx_source_compiles([[
#include <print>
int main() { std::print("{}", 1); }
]] EOS_HAS_STD_PRINT)

check_cxx_source_compiles([[
#include <ranges>
#include <vector>
int main() {
  std::vector<int> v{1, 2};
  auto r = v | std::views::transform([](int x) { return x + 1; })
             | std::ranges::to<std::vector>();
  return static_cast<int>(r.size()) - 2;
}
]] EOS_HAS_RANGES_TO)

check_cxx_source_compiles([[
struct S { int v; template <class Self> int get(this Self&& s) { return s.v; } };
int main() { S s{7}; return s.get() - 7; }
]] EOS_HAS_DEDUCING_THIS)

foreach(feature EOS_HAS_STD_EXPECTED EOS_HAS_STD_PRINT EOS_HAS_RANGES_TO EOS_HAS_DEDUCING_THIS)
  if(NOT ${feature})
    message(FATAL_ERROR
      "Toolchain check failed: ${feature}.\n"
      "  compiler: ${CMAKE_CXX_COMPILER} ${CMAKE_CXX_COMPILER_VERSION}")
  endif()
endforeach()
