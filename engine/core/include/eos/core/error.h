#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <utility>

namespace eos {

// Engine errors are values. Engine code is built without exceptions; only tools
// and tests may throw.
struct Error {
	std::string message;
	std::string code{"eos"};
};

template <class T>
using Result = std::expected<T, Error>;

[[nodiscard]] inline std::unexpected<Error> makeError(std::string message, std::string_view code = "eos") {
	return std::unexpected(Error{std::move(message), std::string(code)});
}

} // namespace eos
