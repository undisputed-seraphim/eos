#include "eos/core/log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace eos::log {
namespace {

std::atomic<Level> gLevel{Level::Info};
std::atomic<Sink> gSink{nullptr};

[[nodiscard]] constexpr char levelChar(Level level) noexcept {
	switch (level) {
	case Level::Trace:
		return 'T';
	case Level::Debug:
		return 'D';
	case Level::Info:
		return 'I';
	case Level::Warn:
		return 'W';
	case Level::Error:
		return 'E';
	case Level::Off:
		return 'O';
	}
	return '?';
}

[[nodiscard]] Level parseLevel(std::string_view text) noexcept {
	if (text == "trace")
		return Level::Trace;
	if (text == "debug")
		return Level::Debug;
	if (text == "info")
		return Level::Info;
	if (text == "warn" || text == "warning")
		return Level::Warn;
	if (text == "error")
		return Level::Error;
	if (text == "off")
		return Level::Off;
	return Level::Info;
}

} // namespace

void Logger::defaultSink(const Record& record) noexcept {
	std::fprintf(
		stderr,
		"[%c] %.*s: %.*s\n",
		levelChar(record.level),
		static_cast<int>(record.logger.size()),
		record.logger.data(),
		static_cast<int>(record.message.size()),
		record.message.data());
}

void setSink(Sink newSink) noexcept { gSink.store(newSink, std::memory_order_release); }

Sink sink() noexcept { return gSink.load(std::memory_order_acquire); }

void setGlobalLevel(Level level) noexcept { gLevel.store(level, std::memory_order_release); }

Level globalLevel() noexcept { return gLevel.load(std::memory_order_acquire); }

bool enabled(Level level) noexcept { return level != Level::Off && level >= globalLevel(); }

void initFromEnvironment() noexcept {
	if (const char* text = std::getenv("EOS_LOG_LEVEL")) {
		setGlobalLevel(parseLevel(text));
	}
}

} // namespace eos::log
