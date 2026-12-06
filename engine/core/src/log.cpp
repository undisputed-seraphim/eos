#include "eos/core/log.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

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

class StderrBackend final : public Backend {
public:
	void log(const Record& record) noexcept override {
		std::lock_guard lock(mutex_);
		std::fprintf(
			stderr,
			"[%s] %.*s: %.*s\n",
			levelName(record.level),
			static_cast<int>(record.logger.size()),
			record.logger.data(),
			static_cast<int>(record.message.size()),
			record.message.data());
	}

	void flush() noexcept override {
		std::lock_guard lock(mutex_);
		std::fflush(stderr);
	}

private:
	std::mutex mutex_;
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
}

void setGlobalLevel(Level level) noexcept { gGlobalLevel.store(level, std::memory_order_release); }

Level globalLevel() noexcept { return gGlobalLevel.load(std::memory_order_acquire); }

bool enabled(std::string_view logger, Level level) noexcept {
	if (level == Level::Off)
		return false;

	Level effective = gGlobalLevel.load(std::memory_order_acquire);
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
