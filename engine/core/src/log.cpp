#include "eos/core/log.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace eos::log {
namespace {

constexpr const char* kLevelNames[] = {"trace", "debug", "info", "warn", "error", "off"};

[[nodiscard]] const char* levelName(Level level) noexcept {
	const auto index = static_cast<size_t>(level);
	return index < std::size(kLevelNames) ? kLevelNames[index] : "unknown";
}

[[nodiscard]] Level parseLevel(std::string_view text) noexcept {
	for (size_t i = 0; i < std::size(kLevelNames); ++i) {
		if (text == kLevelNames[i])
			return static_cast<Level>(i);
	}
	return Level::Info;
}

std::atomic<Sink> gSink{nullptr};

// The default backend formats once into a stack line and writes it with a
// single stdio call. On the web every stdio write is a JS crossing, so batching
// the prefix, message and newline matters more than the snprintf itself.
class StderrBackend final : public Backend {
public:
	void log(const Record& record) noexcept override {
		char line[1200];
		const int prefix = std::snprintf(
			line,
			sizeof(line),
			"[%s] %.*s: ",
			levelName(record.level),
			static_cast<int>(record.logger.size()),
			record.logger.data());
		if (prefix < 0)
			return;

		std::size_t used = std::min(static_cast<std::size_t>(prefix), sizeof(line) - 1);
		const std::size_t room = sizeof(line) - used - 2; // newline and terminator
		const std::size_t messageBytes = std::min(record.message.size(), room);
		std::memcpy(line + used, record.message.data(), messageBytes);
		used += messageBytes;

#if defined(__EMSCRIPTEN__)
		if (record.level >= Level::Error) {
			// Route errors to console.error so the Playwright harness sees them.
			line[used] = '\0';
			emscripten_log(EM_LOG_CONSOLE | EM_LOG_ERROR, "%s", line);
			return;
		}
#endif

		line[used++] = '\n';
		std::fwrite(line, 1, used, stderr);
	}

	void flush() noexcept override { std::fflush(stderr); }
};

class FunctionBackend final : public Backend {
public:
	void log(const Record& record) noexcept override {
		if (Sink target = gSink.load(std::memory_order_acquire))
			target(record);
	}
};

StderrBackend gDefaultBackend;
FunctionBackend gFunctionBackend;

std::atomic<Backend*> gBackend{&gDefaultBackend};
std::atomic<Level> gGlobalLevel{Level::Info};
std::atomic<uint64_t> gFrame{0};

struct LevelEntry {
	std::string name;
	Level level;
};

std::mutex gLevelMutex;
std::vector<LevelEntry> gLevels;
// Non-zero once any per-logger override exists. The common case has none, so
// enabled() stays lock-free and does not scan the override list.
std::atomic<uint32_t> gLevelOverrideCount{0};

} // namespace

void setBackend(Backend* backend) noexcept {
	gBackend.store(backend != nullptr ? backend : &gDefaultBackend, std::memory_order_release);
}

Backend* backend() noexcept { return gBackend.load(std::memory_order_acquire); }

void setSink(Sink sink) noexcept {
	gSink.store(sink, std::memory_order_release);
	setBackend(sink != nullptr ? &gFunctionBackend : nullptr);
}

Sink sink() noexcept { return gSink.load(std::memory_order_acquire); }

void setLevel(std::string_view logger, Level level) noexcept {
	if (logger.empty()) {
		setGlobalLevel(level);
		return;
	}
	std::lock_guard lock(gLevelMutex);
	for (LevelEntry& entry : gLevels) {
		if (entry.name == logger) {
			entry.level = level;
			return;
		}
	}
	gLevels.push_back({std::string(logger), level});
	gLevelOverrideCount.fetch_add(1, std::memory_order_release);
}

void setGlobalLevel(Level level) noexcept { gGlobalLevel.store(level, std::memory_order_release); }

Level globalLevel() noexcept { return gGlobalLevel.load(std::memory_order_acquire); }

bool enabled(std::string_view logger, Level level) noexcept {
	if (level == Level::Off)
		return false;

	Level effective = gGlobalLevel.load(std::memory_order_acquire);
	if (gLevelOverrideCount.load(std::memory_order_acquire) == 0)
		return level >= effective;

	{
		std::lock_guard lock(gLevelMutex);
		size_t bestLength = 0;
		for (const LevelEntry& entry : gLevels) {
			if (entry.name.size() > logger.size() || entry.name.size() < bestLength)
				continue;
			if (logger.substr(0, entry.name.size()) != entry.name)
				continue;
			if (logger.size() != entry.name.size() && logger[entry.name.size()] != '.')
				continue;
			bestLength = entry.name.size();
			effective = entry.level;
		}
	}
	return level >= effective;
}

void setFrame(uint64_t frame) noexcept { gFrame.store(frame, std::memory_order_release); }

uint64_t frame() noexcept { return gFrame.load(std::memory_order_acquire); }

void initFromEnvironment() noexcept {
	if (const char* text = std::getenv("EOS_LOG_LEVEL"); text != nullptr && *text != '\0')
		setGlobalLevel(parseLevel(text));
}

void flush() noexcept {
	if (Backend* target = backend())
		target->flush();
}

} // namespace eos::log
