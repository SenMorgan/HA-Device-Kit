// Layer 1: the time-driven policies (Review Focus 1: every one of them across the millis() rollover).

#include <math.h>

#include <unity.h>

#include <hakit/discovery_schedule.h>
#include <hakit/freshness_latch.h>
#include <hakit/reconnect_policy.h>
#include <hakit/state_filter.h>

using hakit::DiscoverySchedule;
using hakit::FreshnessLatch;
using hakit::ReconnectPolicy;
using hakit::StateFilter;

namespace {
const float kThresholds[3] = {0.2f, 1.0f, StateFilter<3>::kHeartbeatOnly};
}

void setUp() {}
void tearDown() {}

// ---- StateFilter ----------------------------------------------------------------------------

void test_filter_first_call_is_due() {
    StateFilter<3> f(kThresholds);
    const float v[3] = {20.0f, 50.0f, 0.0f};
    TEST_ASSERT_TRUE(f.isDue(v, 0));
    TEST_ASSERT_TRUE(f.isDue(v, 123456));
}

void test_filter_small_change_is_not_due() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    f.markPublished(a, 0);
    TEST_ASSERT_FALSE(f.isDue(a, 1));
    const float b[3] = {20.1f, 50.9f, 0.0f};
    TEST_ASSERT_FALSE(f.isDue(b, 1000));
    const float c[3] = {20.0f, 51.0f, 0.0f};
    TEST_ASSERT_TRUE(f.isDue(c, 1000));           // exactly the threshold
    const float d[3] = {19.7f, 50.0f, 0.0f};
    TEST_ASSERT_TRUE(f.isDue(d, 1000));           // downwards as well
}

void test_filter_change_is_measured_from_last_published() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    const float b[3] = {20.1f, 50.0f, 0.0f};
    const float c[3] = {20.25f, 50.0f, 0.0f};
    f.markPublished(a, 0);
    TEST_ASSERT_FALSE(f.isDue(b, 1000));          // not marked: the reference stays 20.0
    TEST_ASSERT_TRUE(f.isDue(c, 2000));           // a slow drift is caught
}

void test_filter_nan_to_number_and_back_is_due() {
    StateFilter<3> f(kThresholds);
    const float number[3] = {20.0f, 50.0f, 0.0f};
    const float nan0[3] = {NAN, 50.0f, 0.0f};
    const float nan2[3] = {20.0f, 50.0f, NAN};
    f.markPublished(number, 0);
    TEST_ASSERT_TRUE(f.isDue(nan0, 10));
    TEST_ASSERT_TRUE(f.isDue(nan2, 10));          // also for a heartbeat-only value
    f.markPublished(nan0, 10);
    TEST_ASSERT_TRUE(f.isDue(number, 20));
}

void test_filter_nan_staying_nan_is_not_due() {
    StateFilter<3> f(kThresholds);
    const float nan0[3] = {NAN, 50.0f, 0.0f};
    f.markPublished(nan0, 0);
    TEST_ASSERT_FALSE(f.isDue(nan0, 10));
}

void test_filter_heartbeat_only_value_never_triggers() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    const float b[3] = {20.0f, 50.0f, 1e9f};
    f.markPublished(a, 0);
    TEST_ASSERT_FALSE(f.isDue(b, 10));
}

void test_filter_heartbeat_is_due_at_300000_not_299999() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    f.markPublished(a, 1000);
    TEST_ASSERT_FALSE(f.isDue(a, 300999));
    TEST_ASSERT_TRUE(f.isDue(a, 301000));
    StateFilter<3> quick(kThresholds, 60000);
    quick.markPublished(a, 0);
    TEST_ASSERT_FALSE(quick.isDue(a, 59999));
    TEST_ASSERT_TRUE(quick.isDue(a, 60000));
}

void test_filter_not_marked_is_retried() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    const float b[3] = {21.0f, 50.0f, 0.0f};
    f.markPublished(a, 0);
    TEST_ASSERT_TRUE(f.isDue(b, 10));
    TEST_ASSERT_TRUE(f.isDue(b, 20));             // the publish failed: still due
    f.markPublished(b, 20);
    TEST_ASSERT_FALSE(f.isDue(b, 30));
}

void test_filter_invalidate_forces() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    f.markPublished(a, 0);
    f.invalidate();
    TEST_ASSERT_TRUE(f.isDue(a, 1));
    f.markPublished(a, 1);
    TEST_ASSERT_FALSE(f.isDue(a, 2));
}

void test_filter_across_rollover() {
    StateFilter<3> f(kThresholds);
    const float a[3] = {20.0f, 50.0f, 0.0f};
    f.markPublished(a, 0xFFFFFF00u);              // 256 ms before the rollover
    TEST_ASSERT_FALSE(f.isDue(a, 0xFFFFFFFFu));
    TEST_ASSERT_FALSE(f.isDue(a, 0));
    TEST_ASSERT_FALSE(f.isDue(a, 300000u - 256u - 1u));
    TEST_ASSERT_TRUE(f.isDue(a, 300000u - 256u));
}

// ---- ReconnectPolicy --------------------------------------------------------------------------

void test_reconnect_first_attempt_is_due_at_once() {
    ReconnectPolicy p;
    TEST_ASSERT_TRUE(p.due(0));
    TEST_ASSERT_TRUE(p.due(0xFFFFFFFFu));
    TEST_ASSERT_EQUAL_UINT32(5000, p.delayMs());
}

void test_reconnect_sequence_5_10_20_40_60_60() {
    ReconnectPolicy p;
    const uint32_t expected[] = {5000, 10000, 20000, 40000, 60000, 60000, 60000};
    uint32_t now = 0;
    for (uint32_t delay : expected) {
        p.failed(now);
        TEST_ASSERT_EQUAL_UINT32(delay, p.delayMs());
        TEST_ASSERT_FALSE(p.due(now + delay - 1));
        TEST_ASSERT_TRUE(p.due(now + delay));
        now += delay;
    }
}

void test_reconnect_success_resets_to_5() {
    ReconnectPolicy p;
    p.failed(0);
    p.failed(5000);
    p.failed(15000);
    TEST_ASSERT_EQUAL_UINT32(20000, p.delayMs());
    p.succeeded();
    TEST_ASSERT_EQUAL_UINT32(5000, p.delayMs());
    TEST_ASSERT_TRUE(p.due(15001));               // nothing is pending after a success
    p.failed(20000);
    TEST_ASSERT_EQUAL_UINT32(5000, p.delayMs());
    TEST_ASSERT_FALSE(p.due(24999));
    TEST_ASSERT_TRUE(p.due(25000));
}

void test_reconnect_delay_counts_from_the_end_of_the_attempt() {
    ReconnectPolicy p;
    TEST_ASSERT_TRUE(p.due(0));                   // the attempt starts at 0 and blocks for 2 s
    p.failed(2000);
    TEST_ASSERT_FALSE(p.due(5000));
    TEST_ASSERT_FALSE(p.due(6999));
    TEST_ASSERT_TRUE(p.due(7000));
}

void test_reconnect_across_rollover() {
    ReconnectPolicy p;
    p.failed(0xFFFFF000u);                        // 4096 ms before the rollover, delay 5000
    TEST_ASSERT_FALSE(p.due(0xFFFFFFFFu));
    TEST_ASSERT_FALSE(p.due(0));
    TEST_ASSERT_FALSE(p.due(903));
    TEST_ASSERT_TRUE(p.due(904));
    ReconnectPolicy custom(1000, 3000);
    custom.failed(0);
    custom.failed(0);
    custom.failed(0);
    TEST_ASSERT_EQUAL_UINT32(3000, custom.delayMs());
}

// ---- DiscoverySchedule ------------------------------------------------------------------------

void test_states_due_10_s_after_discovery_once() {
    DiscoverySchedule s;
    TEST_ASSERT_FALSE(s.statesDue(0));            // nothing armed
    s.onDiscoveryPublished(0);
    TEST_ASSERT_FALSE(s.statesDue(9999));
    TEST_ASSERT_TRUE(s.statesDue(10000));
    TEST_ASSERT_FALSE(s.statesDue(10001));
    TEST_ASSERT_FALSE(s.statesDue(30000));
}

void test_ha_online_arms_with_jitter() {
    DiscoverySchedule s;
    s.onDiscoveryPublished(0);
    TEST_ASSERT_TRUE(s.statesDue(10000));
    s.onHaOnline(50000, 3200);
    TEST_ASSERT_FALSE(s.statesDue(53199));
    TEST_ASSERT_TRUE(s.statesDue(53200));
    TEST_ASSERT_FALSE(s.statesDue(53201));
    s.onHaOnline(60000, 99999);                   // a jitter outside the range is limited to below 5 s
    TEST_ASSERT_FALSE(s.statesDue(64998));
    TEST_ASSERT_TRUE(s.statesDue(64999));
}

void test_ha_online_before_states_delay_does_not_shorten_it() {
    DiscoverySchedule s;
    s.onDiscoveryPublished(0);
    s.onHaOnline(1000, 0);
    TEST_ASSERT_FALSE(s.statesDue(1000));
    TEST_ASSERT_FALSE(s.statesDue(9999));
    TEST_ASSERT_TRUE(s.statesDue(10000));
    // ... and it may lengthen it: Home Assistant came up 8 s after the discovery, jitter 4 s.
    s.onDiscoveryPublished(100000);
    s.onHaOnline(108000, 4000);
    TEST_ASSERT_FALSE(s.statesDue(111999));
    TEST_ASSERT_TRUE(s.statesDue(112000));
}

void test_reset_disarms() {
    DiscoverySchedule s;
    s.onDiscoveryPublished(0);
    s.reset();
    TEST_ASSERT_FALSE(s.statesDue(10000));
    TEST_ASSERT_FALSE(s.statesDue(20000));
}

void test_schedule_across_rollover() {
    DiscoverySchedule s;
    s.onDiscoveryPublished(0xFFFFF000u);          // due 10000 ms later = 5904 after the rollover
    TEST_ASSERT_FALSE(s.statesDue(0xFFFFFFFFu));
    TEST_ASSERT_FALSE(s.statesDue(5903));
    TEST_ASSERT_TRUE(s.statesDue(5904));
    s.onDiscoveryPublished(0xFFFFF000u);
    s.onHaOnline(0xFFFFFF00u, 100);               // must not shorten across the rollover either
    TEST_ASSERT_FALSE(s.statesDue(5903));
    TEST_ASSERT_TRUE(s.statesDue(5904));
}

// ---- discoveryNeeded --------------------------------------------------------------------------

void test_gate() {
    TEST_ASSERT_TRUE (hakit::discoveryNeeded(false, 1, 1, 0));          // RTC invalid: cold boot
    TEST_ASSERT_TRUE (hakit::discoveryNeeded(true, 1, 2, 0));           // payload changed
    TEST_ASSERT_FALSE(hakit::discoveryNeeded(true, 1, 1, 86399));
    TEST_ASSERT_TRUE (hakit::discoveryNeeded(true, 1, 1, 86400));       // once a day
    TEST_ASSERT_FALSE(hakit::discoveryNeeded(true, 7, 7, 100, 3600));
    TEST_ASSERT_TRUE (hakit::discoveryNeeded(true, 7, 7, 3600, 3600));
}

// ---- FreshnessLatch ---------------------------------------------------------------------------

void test_latch_is_stale_before_the_first_mark() {
    FreshnessLatch latch(30000);
    TEST_ASSERT_FALSE(latch.isFresh(0));
    TEST_ASSERT_FALSE(latch.isFresh(0xFFFFFFFFu));
    TEST_ASSERT_EQUAL_UINT32(30000, latch.timeoutMs());
}

void test_latch_is_fresh_until_the_timeout() {
    FreshnessLatch latch(30000);
    latch.mark(1000);
    TEST_ASSERT_TRUE(latch.isFresh(1000));
    TEST_ASSERT_TRUE(latch.isFresh(30999));
    TEST_ASSERT_FALSE(latch.isFresh(31000));
}

void test_latch_mark_renews() {
    FreshnessLatch latch(30000);
    latch.mark(0);
    latch.mark(20000);
    TEST_ASSERT_TRUE(latch.isFresh(49999));
    TEST_ASSERT_FALSE(latch.isFresh(50000));
    latch.mark(60000);                            // a new reading makes it fresh again
    TEST_ASSERT_TRUE(latch.isFresh(60001));
}

void test_latch_stays_stale_after_a_full_wrap() {
    FreshnessLatch latch(30000);
    latch.mark(1000);
    TEST_ASSERT_FALSE(latch.isFresh(40000));      // noticed stale once ...
    // ... 49.7 days later the subtraction alone would say "fresh" again.
    TEST_ASSERT_FALSE(latch.isFresh(1000));
    TEST_ASSERT_FALSE(latch.isFresh(1500));
}

void test_latch_across_rollover() {
    FreshnessLatch latch(30000);
    latch.mark(0xFFFFF000u);
    TEST_ASSERT_TRUE(latch.isFresh(0));
    TEST_ASSERT_TRUE(latch.isFresh(25903));
    TEST_ASSERT_FALSE(latch.isFresh(25904));
}

void test_latch_reset() {
    FreshnessLatch latch(30000);
    latch.mark(0);
    latch.reset();
    TEST_ASSERT_FALSE(latch.isFresh(1));
}

// A threshold of zero (or less) means "publish on any difference", not "publish in every loop".
void test_filter_zero_threshold_means_any_difference() {
    const float thresholds[2] = {0.0f, -1.0f};
    StateFilter<2> f(thresholds);
    const float a[2] = {1.0f, 5.0f};
    f.markPublished(a, 0);
    TEST_ASSERT_FALSE(f.isDue(a, 1000));
    const float b[2] = {1.0f, 5.5f};
    TEST_ASSERT_TRUE(f.isDue(b, 1000));
    const float c[2] = {1.001f, 5.0f};
    TEST_ASSERT_TRUE(f.isDue(c, 1000));
    TEST_ASSERT_TRUE(f.isDue(a, 300000));         // the heartbeat still applies
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_filter_first_call_is_due);
    RUN_TEST(test_filter_small_change_is_not_due);
    RUN_TEST(test_filter_change_is_measured_from_last_published);
    RUN_TEST(test_filter_nan_to_number_and_back_is_due);
    RUN_TEST(test_filter_nan_staying_nan_is_not_due);
    RUN_TEST(test_filter_heartbeat_only_value_never_triggers);
    RUN_TEST(test_filter_heartbeat_is_due_at_300000_not_299999);
    RUN_TEST(test_filter_not_marked_is_retried);
    RUN_TEST(test_filter_invalidate_forces);
    RUN_TEST(test_filter_across_rollover);
    RUN_TEST(test_filter_zero_threshold_means_any_difference);
    RUN_TEST(test_reconnect_first_attempt_is_due_at_once);
    RUN_TEST(test_reconnect_sequence_5_10_20_40_60_60);
    RUN_TEST(test_reconnect_success_resets_to_5);
    RUN_TEST(test_reconnect_delay_counts_from_the_end_of_the_attempt);
    RUN_TEST(test_reconnect_across_rollover);
    RUN_TEST(test_states_due_10_s_after_discovery_once);
    RUN_TEST(test_ha_online_arms_with_jitter);
    RUN_TEST(test_ha_online_before_states_delay_does_not_shorten_it);
    RUN_TEST(test_reset_disarms);
    RUN_TEST(test_schedule_across_rollover);
    RUN_TEST(test_gate);
    RUN_TEST(test_latch_is_stale_before_the_first_mark);
    RUN_TEST(test_latch_is_fresh_until_the_timeout);
    RUN_TEST(test_latch_mark_renews);
    RUN_TEST(test_latch_stays_stale_after_a_full_wrap);
    RUN_TEST(test_latch_across_rollover);
    RUN_TEST(test_latch_reset);
    return UNITY_END();
}
