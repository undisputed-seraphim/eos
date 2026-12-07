#pragma once

#include <atomic>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>

// Engine libraries are compiled without exceptions (enforced in CMake); fail
// loudly if a toolchain or flag change silently re-enables them. Consumers of
// the public headers do not define EOS_NO_EXCEPTIONS and may throw freely.
#if defined(EOS_NO_EXCEPTIONS) && (defined(__cpp_exceptions) || defined(_CPPUNWIND))
#error "Engine code must be built without exceptions"
#endif

namespace eos::log {

enum class Level : int {
	Trace = 0,
	Debug = 1,
	Info = 2,
	Warn = 3,
	Error = 4,
	Off = 5,
};

struct Record {
	Level level;
	std::string_view logger;
	std::string_view message;
};

using Sink = void (*)(const Record&) noexcept;

// M0 logging is deliberately tiny: named loggers, a global level and one sink.
// M1 replaces this with the full hierarchical EOS_LOG facade.
void setSink(Sink sink) noexcept;
[[nodiscard]] Sink sink() noexcept;

void setGlobalLevel(Level level) noexcept;
[[nodiscard]] Level globalLevel() noexcept;
[[nodiscard]] bool enabled(Level level) noexcept;

// Reads EOS_LOG_LEVEL (trace|debug|info|warn|error|off).
void initFromEnvironment() noexcept;

class Logger {
public:
	explicit constexpr Logger(std::string_view name) noexcept
		: name_(name) {}

	template <class... Args>
	void log(Level level, std::format_string<Args...> fmt, Args&&... args) const noexcept {
		if (!enabled(level)) {
			return;
		}
		char buffer[1024];
		constexpr std::size_t kCapacity = sizeof(buffer) - 1;
		constexpr std::string_view kEllipsis = "...";
		const auto result = std::format_to_n(buffer, kCapacity, fmt, std::forward<Args>(args)...);
		std::size_t length = static_cast<std::size_t>(result.out - buffer);
		if (static_cast<std::size_t>(result.size) > kCapacity) {
			const std::size_t keep = kCapacity - kEllipsis.size();
			for (std::size_t i = 0; i < kEllipsis.size(); ++i) {
				buffer[keep + i] = kEllipsis[i];
			}
			length = kCapacity;
		}
		buffer[length] = '\0';
		const Record record{level, name_, std::string_view(buffer, length)};
		if (Sink s = sink()) {
			s(record);
		} else {
			defaultSink(record);
		}
	}

	[[nodiscard]] constexpr std::string_view name() const noexcept { return name_; }

private:
	static void defaultSink(const Record& record) noexcept;
	std::string_view name_;
};

[[nodiscard]] constexpr Logger get(std::string_view name) noexcept { return Logger(name); }

} // namespace eos::log

#define EOS_LOG_TRACE(logger_name, ...)                                                                                \
	do {                                                                                                               \
		if (::eos::log::enabled(::eos::log::Level::Trace)) {                                                           \
			::eos::log::get(logger_name).log(::eos::log::Level::Trace, __VA_ARGS__);                                   \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_DEBUG(logger_name, ...)                                                                                \
	do {                                                                                                               \
		if (::eos::log::enabled(::eos::log::Level::Debug)) {                                                           \
			::eos::log::get(logger_name).log(::eos::log::Level::Debug, __VA_ARGS__);                                   \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_INFO(logger_name, ...)                                                                                 \
	do {                                                                                                               \
		if (::eos::log::enabled(::eos::log::Level::Info)) {                                                            \
			::eos::log::get(logger_name).log(::eos::log::Level::Info, __VA_ARGS__);                                    \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_WARN(logger_name, ...)                                                                                 \
	do {                                                                                                               \
		if (::eos::log::enabled(::eos::log::Level::Warn)) {                                                            \
			::eos::log::get(logger_name).log(::eos::log::Level::Warn, __VA_ARGS__);                                    \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_ERROR(logger_name, ...)                                                                                \
	do {                                                                                                               \
		if (::eos::log::enabled(::eos::log::Level::Error)) {                                                           \
			::eos::log::get(logger_name).log(::eos::log::Level::Error, __VA_ARGS__);                                   \
		}                                                                                                              \
	} while (0)
