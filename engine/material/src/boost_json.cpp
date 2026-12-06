// Single translation unit that provides Boost.JSON's definitions. The engine
// is built without exceptions, so provide the user-defined Boost termination
// hooks instead of linking Boost.Exception.
#include <cstdio>
#include <cstdlib>
#include <exception>

#include <boost/throw_exception.hpp>

#include <boost/json/src.hpp>

namespace boost {

void throw_exception(std::exception const& error) {
	std::fprintf(stderr, "fatal: boost exception: %s\n", error.what());
	std::abort();
}

void throw_exception(std::exception const& error, boost::source_location const&) {
	std::fprintf(stderr, "fatal: boost exception: %s\n", error.what());
	std::abort();
}

} // namespace boost
