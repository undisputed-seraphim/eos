#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <source_location>
#include <string_view>
#include <thread>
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
	Level level = Level::Info;
	std::string_view logger;
	std::string_view message;
	uint64_t frame = 0;
	std::thread::id thread;
	std::source_location location{};
};

// A backend receives already-formatted records. Implementations must be safe
// for concurrent calls when used from worker threads.
class Backend {
public:
	virtual ~Backend() = default;
	virtual void log(const Record& record) noexcept = 0;
	virtual void flush() noexcept {}
};

// Compatibility with the tiny M0 facade. A null sink restores the default
// stderr backend.
using Sink = void (*)(const Record&) noexcept;

// The raw-pointer overload installs a non-owning backend (tests, static
// backends). The shared_ptr overload transfers ownership, so a concurrent
// log() call keeps the backend alive until it returns.
void setBackend(Backend* backend) noexcept;
void setBackend(std::shared_ptr<Backend> backend) noexcept;
void setBackend(std::nullptr_t) noexcept;
[[nodiscard]] Backend* backend() noexcept;
void setSink(Sink sink) noexcept;
[[nodiscard]] Sink sink() noexcept;

// Longest-prefix logger levels. setLevel("eos.render", Warn) also applies to
// eos.render.shadow unless a more specific level is set.
void setLevel(std::string_view logger, Level level) noexcept;
void setGlobalLevel(Level level) noexcept;
[[nodiscard]] Level globalLevel() noexcept;
[[nodiscard]] bool enabled(std::string_view logger, Level level) noexcept;

void setFrame(uint64_t frame) noexcept;
[[nodiscard]] uint64_t frame() noexcept;

// Reads EOS_LOG_LEVEL (trace|debug|info|warn|error|off).
void initFromEnvironment() noexcept;
void flush() noexcept;

class Logger {
public:
	explicit constexpr Logger(std::string_view name) noexcept
		: name_(name) {}

	// Convenience for direct calls; the location points at this header. The
	// EOS_LOG_* macros capture the caller's location instead.
	template <class... Args>
	void log(Level level, std::format_string<Args...> fmt, Args&&... args) const noexcept {
		log(level, std::source_location::current(), fmt, std::forward<Args>(args)...);
	}

	template <class... Args>
	void
	log(Level level, std::source_location location, std::format_string<Args...> fmt, Args&&... args) const noexcept {
		if (!enabled(name_, level))
			return;
		logUnchecked(level, location, fmt, std::forward<Args>(args)...);
	}

	// Formats and dispatches without consulting the level configuration. The
	// EOS_LOG_* macros check enabled() first so arguments are not evaluated for
	// disabled statements; this avoids a second lookup on the hot path.
	template <class... Args>
	void logUnchecked(Level level, std::source_location location, std::format_string<Args...> fmt, Args&&... args)
		const noexcept {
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

		const Record record{
			level,
			name_,
			std::string_view(buffer, length),
			frame(),
			std::this_thread::get_id(),
			location,
		};
		if (Backend* target = backend())
			target->log(record);
	}

	[[nodiscard]] constexpr std::string_view name() const noexcept { return name_; }

private:
	std::string_view name_;
};

[[nodiscard]] constexpr Logger get(std::string_view name) noexcept { return Logger(name); }

} // namespace eos::log

#ifndef EOS_LOG_COMPILE_LEVEL
#define EOS_LOG_COMPILE_LEVEL 0
#endif

#define EOS_LOG_TRACE(logger_name, ...)                                                                                \
	do {                                                                                                               \
		if constexpr (EOS_LOG_COMPILE_LEVEL <= 0) {                                                                    \
			if (::eos::log::enabled(logger_name, ::eos::log::Level::Trace))                                            \
				::eos::log::get(logger_name)                                                                           \
					.logUnchecked(::eos::log::Level::Trace, std::source_location::current(), __VA_ARGS__);             \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_DEBUG(logger_name, ...)                                                                                \
	do {                                                                                                               \
		if constexpr (EOS_LOG_COMPILE_LEVEL <= 1) {                                                                    \
			if (::eos::log::enabled(logger_name, ::eos::log::Level::Debug))                                            \
				::eos::log::get(logger_name)                                                                           \
					.logUnchecked(::eos::log::Level::Debug, std::source_location::current(), __VA_ARGS__);             \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_INFO(logger_name, ...)                                                                                 \
	do {                                                                                                               \
		if constexpr (EOS_LOG_COMPILE_LEVEL <= 2) {                                                                    \
			if (::eos::log::enabled(logger_name, ::eos::log::Level::Info))                                             \
				::eos::log::get(logger_name)                                                                           \
					.logUnchecked(::eos::log::Level::Info, std::source_location::current(), __VA_ARGS__);              \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_WARN(logger_name, ...)                                                                                 \
	do {                                                                                                               \
		if constexpr (EOS_LOG_COMPILE_LEVEL <= 3) {                                                                    \
			if (::eos::log::enabled(logger_name, ::eos::log::Level::Warn))                                             \
				::eos::log::get(logger_name)                                                                           \
					.logUnchecked(::eos::log::Level::Warn, std::source_location::current(), __VA_ARGS__);              \
		}                                                                                                              \
	} while (0)
#define EOS_LOG_ERROR(logger_name, ...)                                                                                \
	do {                                                                                                               \
		if constexpr (EOS_LOG_COMPILE_LEVEL <= 4) {                                                                    \
			if (::eos::log::enabled(logger_name, ::eos::log::Level::Error))                                            \
				::eos::log::get(logger_name)                                                                           \
					.logUnchecked(::eos::log::Level::Error, std::source_location::current(), __VA_ARGS__);             \
		}                                                                                                              \
	} while (0)
