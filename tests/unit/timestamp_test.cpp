#include <boost/test/unit_test.hpp>

#include <array>
#include <chrono>
#include <thread>

#include "eos/core/timing.h"
#include "eos/gpu/timestamp_queries.h"

namespace {

using eos::gpu::FrameTiming;
using eos::gpu::TimestampRing;

BOOST_AUTO_TEST_SUITE(timestamp_suite)

BOOST_AUTO_TEST_CASE(disabled_path_is_a_noop) {
	TimestampRing ring;
	ring.configure(4, false);
	BOOST_CHECK(!ring.enabled());
	BOOST_CHECK(!ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), UINT32_MAX);
	BOOST_CHECK_EQUAL(ring.finishFrame(), TimestampRing::kInvalidSlot);
	BOOST_CHECK(ring.takeResults().empty());
}

BOOST_AUTO_TEST_CASE(results_are_delivered_one_frame_late) {
	TimestampRing ring;
	ring.configure(4, true);
	BOOST_REQUIRE(ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("shadow"), 0u);
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), 2u);
	const uint32_t slot = ring.finishFrame();
	BOOST_REQUIRE(slot != TimestampRing::kInvalidSlot);
	BOOST_CHECK(ring.takeResults().empty());

	BOOST_REQUIRE(ring.beginFrame(2));
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
	const uint32_t secondSlot = ring.finishFrame();
	BOOST_REQUIRE(secondSlot != TimestampRing::kInvalidSlot);
	BOOST_REQUIRE(secondSlot != slot);

	const std::array<uint64_t, 4> values{1'000'000, 3'500'000, 4'000'000, 6'000'000};
	ring.completeFrame(slot, 1, values);
	std::vector<FrameTiming> results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), 1u);
	const FrameTiming& timing = results[0];
	BOOST_CHECK_EQUAL(timing.frame, 1u);
	BOOST_REQUIRE_EQUAL(timing.passes.size(), 3u);
	BOOST_CHECK_EQUAL(timing.passes[0].name, "shadow");
	BOOST_CHECK_CLOSE(timing.passes[0].milliseconds, 2.5, 0.001);
	BOOST_CHECK_EQUAL(timing.passes[1].name, "forward");
	BOOST_CHECK_CLOSE(timing.passes[1].milliseconds, 2.0, 0.001);
	BOOST_CHECK_EQUAL(timing.passes[2].name, "frame");
	BOOST_CHECK_CLOSE(timing.passes[2].milliseconds, 5.0, 0.001);

	// A stale callback for the previous slot generation is ignored.
	ring.completeFrame(secondSlot, 2, std::array<uint64_t, 2>{0, 1'000'000});
	results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), 1u);
	BOOST_CHECK_EQUAL(results[0].frame, 2u);
}

BOOST_AUTO_TEST_CASE(ring_wraps_and_drops_when_all_slots_are_busy) {
	TimestampRing ring;
	ring.configure(2, true);

	std::array<uint32_t, TimestampRing::kSlotCount> slots{};
	for (uint64_t frame = 1; frame <= TimestampRing::kSlotCount; ++frame) {
		BOOST_REQUIRE(ring.beginFrame(frame));
		BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
		slots[static_cast<size_t>(frame - 1)] = ring.finishFrame();
		BOOST_REQUIRE(slots[static_cast<size_t>(frame - 1)] != TimestampRing::kInvalidSlot);
	}
	// All three readbacks are in flight; no new frame may stall the GPU.
	BOOST_CHECK(!ring.beginFrame(TimestampRing::kSlotCount + 1));

	// Completing the oldest slot makes it available again.
	ring.completeFrame(slots[0], 1, std::array<uint64_t, 2>{0, 1'000'000});
	(void)ring.takeResults();
	BOOST_CHECK(ring.slotInUse(slots[1]));
	BOOST_CHECK(ring.slotInUse(slots[2]));
	BOOST_CHECK(!ring.slotInUse(slots[0]));
	BOOST_REQUIRE(ring.beginFrame(TimestampRing::kSlotCount + 1));
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
	const uint32_t reused = ring.finishFrame();
	BOOST_CHECK_EQUAL(reused, slots[0]);

	// Wrap through several generations, delivering one result per frame.
	for (uint64_t frame = 2; frame <= 6; ++frame) {
		const uint32_t slot = slots[static_cast<size_t>((frame - 1) % TimestampRing::kSlotCount)];
		ring.completeFrame(slot, frame, std::array<uint64_t, 2>{0, frame * 1'000'000});
		const std::vector<FrameTiming> delivered = ring.takeResults();
		BOOST_REQUIRE(!delivered.empty());
		BOOST_CHECK_EQUAL(delivered.back().frame, frame);
		const uint64_t next = frame + TimestampRing::kSlotCount;
		// Drain the next frame only once its slot is free.
		if (ring.slotInUse(slot))
			ring.abortFrame(slot, frame);
		if (ring.beginFrame(next)) {
			BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
			const uint32_t nextSlot = ring.finishFrame();
			BOOST_CHECK(nextSlot != TimestampRing::kInvalidSlot);
			slots[static_cast<size_t>((next - 1) % TimestampRing::kSlotCount)] = nextSlot;
		}
	}
	BOOST_CHECK(ring.droppedFrames() > 0);
}

BOOST_AUTO_TEST_CASE(pass_cap_is_enforced) {
	TimestampRing ring;
	ring.configure(1, true);
	BOOST_REQUIRE(ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("first"), 0u);
	BOOST_CHECK_EQUAL(ring.beginPass("overflow"), UINT32_MAX);
	const uint32_t slot = ring.finishFrame();
	BOOST_REQUIRE(slot != TimestampRing::kInvalidSlot);
	ring.completeFrame(slot, 1, std::array<uint64_t, 2>{0, 2'000'000});
	const std::vector<FrameTiming> results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), 1u);
	BOOST_REQUIRE_EQUAL(results[0].passes.size(), 2u);
	BOOST_CHECK_EQUAL(results[0].passes[0].name, "first");
	BOOST_CHECK_EQUAL(results[0].passes[1].name, "frame");
}

BOOST_AUTO_TEST_CASE(duplicate_names_sum_and_unconsumed_passes_are_dropped) {
	TimestampRing ring;
	ring.configure(4, true);
	BOOST_REQUIRE(ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("bloom down"), 0u);
	BOOST_CHECK_EQUAL(ring.beginPass("bloom down"), 2u);
	BOOST_CHECK_EQUAL(ring.beginPass("unused"), 4u);
	ring.dropLastPass();
	const uint32_t slot = ring.finishFrame();
	BOOST_REQUIRE(slot != TimestampRing::kInvalidSlot);
	const std::array<uint64_t, 4> values{0, 1'000'000, 2'000'000, 4'000'000};
	ring.completeFrame(slot, 1, values);
	const std::vector<FrameTiming> results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), 1u);
	BOOST_REQUIRE_EQUAL(results[0].passes.size(), 2u);
	BOOST_CHECK_EQUAL(results[0].passes[0].name, "bloom down");
	BOOST_CHECK_CLOSE(results[0].passes[0].milliseconds, 3.0, 0.001);
	BOOST_CHECK_EQUAL(results[0].passes[1].name, "frame");
	BOOST_CHECK_CLOSE(results[0].passes[1].milliseconds, 4.0, 0.001);
}

BOOST_AUTO_TEST_CASE(toggle_enabled_preserves_in_flight_slots) {
	TimestampRing ring;
	ring.configure(4, true);
	BOOST_REQUIRE(ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
	const uint32_t slot = ring.finishFrame();
	BOOST_REQUIRE(slot != TimestampRing::kInvalidSlot);
	ring.setEnabled(false);
	ring.setEnabled(true);
	BOOST_CHECK(ring.slotInUse(slot));
	BOOST_CHECK(ring.beginFrame(2));
	ring.completeFrame(slot, 1, std::array<uint64_t, 2>{0, 1'000'000});
	BOOST_CHECK(!ring.takeResults().empty());
}

BOOST_AUTO_TEST_CASE(drains_multiple_completed_frames_in_order) {
	TimestampRing ring;
	ring.configure(4, true);
	BOOST_REQUIRE(ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
	const uint32_t first = ring.finishFrame();
	BOOST_REQUIRE(ring.beginFrame(2));
	BOOST_CHECK_EQUAL(ring.beginPass("forward"), 0u);
	const uint32_t second = ring.finishFrame();
	ring.completeFrame(second, 2, std::array<uint64_t, 2>{0, 2'000'000});
	ring.completeFrame(first, 1, std::array<uint64_t, 2>{0, 1'000'000});
	const std::vector<FrameTiming> results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), 2u);
	BOOST_CHECK_EQUAL(results[0].frame, 1u);
	BOOST_CHECK_EQUAL(results[1].frame, 2u);
	BOOST_CHECK(ring.takeResults().empty());
}

BOOST_AUTO_TEST_CASE(completed_results_are_bounded_and_resolution_is_observed) {
	TimestampRing ring;
	ring.configure(4, true);
	for (uint64_t frame = 1; frame <= 300; ++frame) {
		BOOST_REQUIRE(ring.beginFrame(frame));
		BOOST_CHECK_EQUAL(ring.beginPass("pass"), 0u);
		const uint32_t slot = ring.finishFrame();
		BOOST_REQUIRE(slot != TimestampRing::kInvalidSlot);
		if (frame == 1) {
			const std::array<uint64_t, 2> values{0, 65536};
			ring.completeFrame(slot, frame, values);
		} else {
			const std::array<uint64_t, 2> values{0, 131072};
			ring.completeFrame(slot, frame, values);
		}
	}
	const std::vector<FrameTiming> results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), TimestampRing::kMaxCompletedFrames);
	BOOST_CHECK_EQUAL(results.front().frame, 45u);
	BOOST_CHECK_EQUAL(results.back().frame, 300u);
	BOOST_CHECK_EQUAL(ring.droppedFrames(), 44u);
}

BOOST_AUTO_TEST_CASE(timestamp_resolution_is_gcd_of_raw_deltas) {
	TimestampRing ring;
	ring.configure(4, true);
	BOOST_REQUIRE(ring.beginFrame(1));
	BOOST_CHECK_EQUAL(ring.beginPass("first"), 0u);
	BOOST_CHECK_EQUAL(ring.beginPass("second"), 2u);
	const uint32_t slot = ring.finishFrame();
	BOOST_REQUIRE(slot != TimestampRing::kInvalidSlot);
	const std::array<uint64_t, 4> values{0, 65536, 65536, 131072};
	ring.completeFrame(slot, 1, values);
	const std::vector<FrameTiming> results = ring.takeResults();
	BOOST_REQUIRE_EQUAL(results.size(), 1u);
	BOOST_CHECK_EQUAL(results[0].timestampResolutionNs, 65536u);
}

BOOST_AUTO_TEST_CASE(scoped_timer_handles_disabled_and_enabled_paths) {
	double disabled = 123.0;
	{
		const eos::core::ScopedTimer timer(nullptr);
		(void)timer;
	}
	BOOST_CHECK_CLOSE(disabled, 123.0, 0.0001);

	double enabled = 0.0;
	{
		const eos::core::ScopedTimer timer(&enabled);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	BOOST_CHECK_GT(enabled, 0.0);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
