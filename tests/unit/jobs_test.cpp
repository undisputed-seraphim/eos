#include <boost/test/unit_test.hpp>

#include <atomic>
#include <thread>

#include "eos/core/jobs.h"

namespace {

BOOST_AUTO_TEST_SUITE(jobs_suite)

BOOST_AUTO_TEST_CASE(parallel_sum) {
	eos::jobs::System system(2);
	std::atomic<int> sum{0};
	system.parallelFor(1000, 10, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
			sum.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
	});
	BOOST_CHECK_EQUAL(sum.load(), 499500);
}

BOOST_AUTO_TEST_CASE(concurrent_parallel_for) {
	eos::jobs::System system(4);
	std::atomic<int> first{0};
	std::atomic<int> second{0};
	std::thread firstThread([&] {
		system.parallelFor(1000, 10, [&](size_t begin, size_t end) {
			for (size_t i = begin; i < end; ++i)
				first.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
		});
	});
	std::thread secondThread([&] {
		system.parallelFor(1000, 10, [&](size_t begin, size_t end) {
			for (size_t i = begin; i < end; ++i)
				second.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
		});
	});
	firstThread.join();
	secondThread.join();
	BOOST_CHECK_EQUAL(first.load(), 499500);
	BOOST_CHECK_EQUAL(second.load(), 499500);
}

BOOST_AUTO_TEST_CASE(nested_parallel_for) {
	eos::jobs::System system(2);
	std::atomic<int> total{0};
	system.parallelFor(100, 1, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			system.parallelFor(10, 1, [&](size_t nestedBegin, size_t nestedEnd) {
				total.fetch_add(static_cast<int>(nestedEnd - nestedBegin), std::memory_order_relaxed);
			});
		}
	});
	BOOST_CHECK_EQUAL(total.load(), 1000);
}

BOOST_AUTO_TEST_CASE(single_thread_fallback) {
	eos::jobs::System system(0);
	std::atomic<int> sum{0};
	system.parallelFor(100, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
			sum.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
	});
	BOOST_CHECK_EQUAL(sum.load(), 4950);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
