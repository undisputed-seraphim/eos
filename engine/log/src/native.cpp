// Native logging backend. This is app-level glue rather than engine code:
// quill reports configuration errors with exceptions, and eos::log::Backend is
// noexcept, so this translation unit catches and degrades instead of aborting.
// It is therefore compiled with exceptions enabled even though everything under
// engine/ is not.

#include "eos/log/native.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "eos/core/log.h"

#if defined(EOS_LOG_HAS_QUILL)
#include <quill/Backend.h>
#include <quill/Frontend.h>
#include <quill/LogFunctions.h>
#include <quill/Logger.h>
#include <quill/sinks/ConsoleSink.h>
#include <quill/sinks/RotatingFileSink.h>
#endif

namespace eos::log {
namespace {

#if defined(EOS_LOG_HAS_QUILL)

[[nodiscard]] quill::LogLevel toQuill(Level level) noexcept {
	switch (level) {
	case Level::Trace:
		return quill::LogLevel::TraceL3;
	case Level::Debug:
		return quill::LogLevel::Debug;
	case Level::Info:
		return quill::LogLevel::Info;
	case Level::Warn:
		return quill::LogLevel::Warning;
	case Level::Error:
		return quill::LogLevel::Error;
	case Level::Off:
		break;
	}
	return quill::LogLevel::None;
}

// Compatibility shim for the one quill entry point the facade needs. Public
// quill log functions capture the caller's source location at the call site;
// the facade has a runtime SourceLocation, which only detail::log accepts.
// Quill 14 moved the location into FormatString and moved the tags after it;
// the pre-14 signature is kept for the older vcpkg build. Keeping the detail
// dependency here makes a quill upgrade a one-function change.
void logWithSourceLocation(
	quill::Logger* logger,
	const char* tags,
	quill::LogLevel level,
	const quill::SourceLocation& location,
	std::string_view message) {
#if defined(QUILL_VERSION) && QUILL_VERSION >= 140000
	const char* format = "{}";
	const quill::detail::FormatString formatString{format, location};
	quill::detail::log(logger, level, formatString, tags, message);
#else
	quill::detail::log(logger, tags, level, "{}", location, message);
#endif
}

// Direct stderr writer used when quill rejects a record (for example a closed
// file sink). Kept allocation-free so it is safe from the noexcept path.
void writeFallback(const Record& record) noexcept {
	constexpr const char* kLevelNames[] = {"trace", "debug", "info", "warn", "error", "off"};
	const auto index = static_cast<std::size_t>(record.level);
	const char* level = index < std::size(kLevelNames) ? kLevelNames[index] : "unknown";
	std::fprintf(
		stderr,
		"[%s] %.*s: %.*s\n",
		level,
		static_cast<int>(record.logger.size()),
		record.logger.data(),
		static_cast<int>(record.message.size()),
		record.message.data());
}

class QuillBackend final : public Backend {
public:
	explicit QuillBackend(const NativeBackendOptions& options)
		: options_(options) {}

	~QuillBackend() override { stop(); }

	bool start() {
		try {
			std::vector<std::shared_ptr<quill::Sink>> sinks;
			if (options_.console) {
				quill::ConsoleSinkConfig config;
				config.set_stream("stderr");
				sinks.push_back(quill::Frontend::create_or_get_sink<quill::ConsoleSink>("eos_console", config));
			}
			if (!options_.file.empty()) {
				quill::RotatingFileSinkConfig config;
				config.set_rotation_max_file_size(std::max<std::size_t>(options_.maxFileBytes, 512));
				config.set_max_backup_files(static_cast<uint32_t>(options_.maxBackupFiles));
				// File sinks take their name from the sink id, which is the path.
				sinks.push_back(quill::Frontend::create_or_get_sink<quill::RotatingFileSink>(options_.file, config));
			}
			if (sinks.empty())
				return false;

			// The facade already filters, so the quill logger accepts every
			// level and the hierarchical logger name travels as a tag. That
			// avoids a per-record logger lookup and its string allocation.
			logger_ = quill::Frontend::create_or_get_logger(
				"eos",
				std::move(sinks),
				quill::PatternFormatterOptions{
					"%(time) [%(thread_id)] %(short_source_location:<24) %(log_level:<5) "
					"%(tags:<24) %(message)",
					"%H:%M:%S.%Qns",
					quill::Timezone::LocalTime});
			if (logger_ == nullptr)
				return false;
			logger_->set_log_level(quill::LogLevel::TraceL3);

			quill::BackendOptions backendOptions;
			backendOptions.thread_name = "eos.log";
			quill::Backend::start(backendOptions);
			started_ = true;
			return true;
		} catch (...) {
			return false;
		}
	}

	void log(const Record& record) noexcept override {
		if (!started_ || logger_ == nullptr || record.level == Level::Off)
			return;

		char tags[96];
		const std::size_t length = std::min(record.logger.size(), sizeof(tags) - 1);
		std::memcpy(tags, record.logger.data(), length);
		tags[length] = '\0';

		const quill::SourceLocation location{
			record.location.file_name(),
			record.location.function_name(),
			static_cast<std::uint_least32_t>(record.location.line())};

		try {
			logWithSourceLocation(logger_, tags, toQuill(record.level), location, record.message);
		} catch (...) {
			writeFallback(record);
		}
	}

	void flush() noexcept override {
		if (logger_ == nullptr || !started_)
			return;
		try {
			logger_->flush_log();
		} catch (...) {
		}
	}

	void stop() noexcept {
		if (!started_)
			return;
		flush();
		started_ = false;
		logger_ = nullptr;
		try {
			quill::Backend::stop();
		} catch (...) {
		}
	}

private:
	NativeBackendOptions options_;
	quill::Logger* logger_ = nullptr;
	bool started_ = false;
};

std::shared_ptr<QuillBackend> gBackend;

#endif

} // namespace

bool installNative(const NativeBackendOptions& options) {
#if defined(EOS_LOG_HAS_QUILL)
	if (gBackend)
		return true;
	try {
		auto backend = std::make_shared<QuillBackend>(options);
		if (!backend->start())
			return false;
		gBackend = std::move(backend);
		setBackend(gBackend);
		return true;
	} catch (...) {
		return false;
	}
#else
	(void)options;
	return false;
#endif
}

void shutdownNative() {
#if defined(EOS_LOG_HAS_QUILL)
	if (!gBackend)
		return;
	gBackend->stop();
	setBackend(nullptr);
	gBackend.reset();
#endif
}

} // namespace eos::log
