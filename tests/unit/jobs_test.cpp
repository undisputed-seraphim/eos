#include <boost/test/unit_test.hpp>

#include <atomic>

#if !defined(__EMSCRIPTEN__)
#include <thread>
#endif

#include "eos/core/jobs.h"

namespace {

#ifndef __EMSCRIPTEN__
constexpr uint32_t kWorkerThreads = 2;
#else
// M2 web builds use the single-thread fallback until COOP/COEP worker support
// is opted in.
constexpr uint32_t kWorkerThreads = 0;
#endif

BOOST_AUTO_TEST_SUITE(jobs_suite)

BOOST_AUTO_TEST_CASE(parallel_sum) {
	eos::jobs::System system(kWorkerThreads);
	std::atomic<int> sum{0};
	system.parallelFor(1000, 10, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
			sum.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
	});
	BOOST_CHECK_EQUAL(sum.load(), 499500);
}

BOOST_AUTO_TEST_CASE(concurrent_parallel_for) {
#if defined(__EMSCRIPTEN__)
	BOOST_TEST_MESSAGE("skipping explicit thread test on single-thread wasm fallback");
	return;
#else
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
#endif
}

BOOST_AUTO_TEST_CASE(nested_parallel_for) {
	eos::jobs::System system(kWorkerThreads);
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
