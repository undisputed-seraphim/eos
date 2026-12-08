// Boost.JSON definitions for eos_material. Included only when
// EOS_MATERIAL_EMBED_BOOST_JSON is ON; a host that brings its own Boost.JSON
// (or boost/json/src.hpp) turns the option off and supplies both the JSON
// definitions and the termination hooks.
//
// The engine is built without exceptions, so provide the user-defined Boost
// termination hooks instead of linking Boost.Exception.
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
