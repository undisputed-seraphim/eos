#include <boost/test/unit_test.hpp>

#include <mutex>
#include <source_location>
#include <string>
#include <vector>

#include "eos/core/log.h"

namespace {

struct CaptureBackend final : eos::log::Backend {
	void log(const eos::log::Record& record) noexcept override {
		std::lock_guard lock(mutex);
		records.push_back({std::string(record.logger), std::string(record.message), record.level, record.location});
	}

	struct Entry {
		std::string logger;
		std::string message;
		eos::log::Level level;
		std::source_location location;
	};

	std::mutex mutex;
	std::vector<Entry> records;
};

BOOST_AUTO_TEST_SUITE(log_suite)

BOOST_AUTO_TEST_CASE(capture_and_format) {
	CaptureBackend capture;
	eos::log::setBackend(&capture);
	eos::log::setGlobalLevel(eos::log::Level::Debug);
	eos::log::get("eos.test").log(eos::log::Level::Info, "value {}", 42);
	eos::log::setBackend(nullptr);

	BOOST_REQUIRE_EQUAL(capture.records.size(), 1u);
	BOOST_CHECK_EQUAL(capture.records[0].logger, "eos.test");
	BOOST_CHECK_EQUAL(capture.records[0].message, "value 42");
}

BOOST_AUTO_TEST_CASE(hierarchical_levels) {
	eos::log::setGlobalLevel(eos::log::Level::Info);
	eos::log::setLevel("eos.test.child", eos::log::Level::Warn);

	BOOST_CHECK(!eos::log::enabled("eos.test.child", eos::log::Level::Info));
	BOOST_CHECK(eos::log::enabled("eos.test.child", eos::log::Level::Warn));
	BOOST_CHECK(eos::log::enabled("eos.test.other", eos::log::Level::Info));
	BOOST_CHECK(!eos::log::enabled("eos.test.other", eos::log::Level::Debug));
}

BOOST_AUTO_TEST_CASE(macros_capture_the_call_site) {
	CaptureBackend capture;
	eos::log::setBackend(&capture);
	eos::log::setGlobalLevel(eos::log::Level::Info);

	const auto line = static_cast<uint_least32_t>(__LINE__) + 1;
	EOS_LOG_INFO("eos.test.location", "hello");
	eos::log::setBackend(nullptr);

	BOOST_REQUIRE_EQUAL(capture.records.size(), 1u);
	BOOST_CHECK_EQUAL(capture.records[0].location.line(), line);
	BOOST_CHECK(capture.records[0].location.file_name() != nullptr);
	BOOST_CHECK_EQUAL(capture.records[0].logger, "eos.test.location");
}

BOOST_AUTO_TEST_CASE(long_messages_are_truncated) {
	CaptureBackend capture;
	eos::log::setBackend(&capture);
	eos::log::setGlobalLevel(eos::log::Level::Info);

	const std::string longText(4096, 'x');
	EOS_LOG_INFO("eos.test.long", "{}", longText);
	eos::log::setBackend(nullptr);

	BOOST_REQUIRE_EQUAL(capture.records.size(), 1u);
	BOOST_CHECK_EQUAL(capture.records[0].message.size(), 1023u);
	BOOST_CHECK(capture.records[0].message.ends_with("..."));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
