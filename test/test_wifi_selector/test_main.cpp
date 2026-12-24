// Layer 1: the choice among up to three configured WiFi networks. Pure: the project calls
// WiFi.begin() when poll() says so and reports whether the link is up.

#include <unity.h>

#include <hakit/wifi_selector.h>

using hakit::WifiNetwork;
using hakit::WifiSelector;
using hakit::WifiSelectorConfig;

namespace {
const WifiNetwork kThree[3] = {{"home", "p1"}, {"backup", "p2"}, {"phone", "p3"}};
}

void setUp() {}
void tearDown() {}

void test_first_poll_starts_the_first_network() {
    WifiSelector w(kThree, 3);
    TEST_ASSERT_EQUAL(-1, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(0, false));
    TEST_ASSERT_EQUAL(0, w.currentIndex());
    TEST_ASSERT_EQUAL_STRING("home", w.current().ssid);
    TEST_ASSERT_EQUAL_STRING("p1", w.current().password);
    TEST_ASSERT_FALSE(w.poll(1, false));          // an attempt is running: nothing to do
    TEST_ASSERT_FALSE(w.poll(19999, false));
}

void test_link_up_ends_the_attempt_and_clears_failures() {
    WifiSelector w(kThree, 3);
    w.poll(0, false);
    TEST_ASSERT_FALSE(w.poll(3000, true));
    TEST_ASSERT_TRUE(w.up());
    TEST_ASSERT_FALSE(w.poll(1000000, true));
    TEST_ASSERT_EQUAL(0, w.failures(0));
}

void test_timeout_moves_to_the_next_network() {
    WifiSelector w(kThree, 3);
    w.poll(0, false);
    TEST_ASSERT_TRUE(w.poll(20000, false));       // 20 s without a link
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    TEST_ASSERT_EQUAL(1, w.failures(0));
    TEST_ASSERT_TRUE(w.poll(40000, false));
    TEST_ASSERT_EQUAL(2, w.currentIndex());
    TEST_ASSERT_FALSE(w.poll(45000, true));
    TEST_ASSERT_TRUE(w.up());
    TEST_ASSERT_EQUAL(0, w.failures(2));
    TEST_ASSERT_EQUAL(1, w.failures(0));          // the others keep their penalty
}

void test_penalised_network_is_skipped_until_the_penalty_ends() {
    WifiSelector w(kThree, 2);                    // two networks, penalty 60 s
    w.poll(0, false);                             // home
    TEST_ASSERT_TRUE(w.poll(20000, false));       // home failed at 20 s -> backup
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(40000, false));       // backup failed at 40 s; home is still penalised (until 80 s):
    TEST_ASSERT_EQUAL(0, w.currentIndex());       // all are penalised -> the one whose penalty ends first
    TEST_ASSERT_EQUAL(1, w.failures(1));
}

void test_preferred_network_wins_when_its_penalty_is_over() {
    WifiSelectorConfig config;
    config.attemptTimeoutMs = 10000;
    config.penaltyMs = 15000;
    WifiSelector w(kThree, 3, config);
    w.poll(0, false);                             // home
    w.poll(10000, false);                         // home fails (penalty until 25 s) -> backup
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(20000, false));       // backup fails -> phone (home still penalised)
    TEST_ASSERT_EQUAL(2, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(30000, false));       // phone fails -> home again: its penalty is over
    TEST_ASSERT_EQUAL(0, w.currentIndex());
}

void test_penalty_doubles_up_to_the_maximum() {
    const WifiNetwork one[1] = {{"home", "p"}};
    WifiSelectorConfig config;
    config.attemptTimeoutMs = 1000;
    config.penaltyMs = 60000;
    config.maxPenaltyMs = 200000;
    WifiSelector w(one, 1, config);
    w.poll(0, false);
    uint32_t now = 0;
    for (int i = 1; i <= 6; ++i) {                // a single network is simply retried
        now += 1000;
        TEST_ASSERT_TRUE(w.poll(now, false));
        TEST_ASSERT_EQUAL(0, w.currentIndex());
        TEST_ASSERT_EQUAL(i, w.failures(0));
    }
    TEST_ASSERT_EQUAL_UINT32(200000, w.penaltyMs(0));   // 60, 120, 200, 200 ...
}

void test_lost_link_waits_for_the_timeout_then_switches() {
    WifiSelector w(kThree, 2);
    w.poll(0, false);
    w.poll(2000, true);
    TEST_ASSERT_FALSE(w.poll(100000, false));     // link lost: the SDK reconnects on its own, no begin()
    TEST_ASSERT_FALSE(w.up());
    TEST_ASSERT_EQUAL(0, w.currentIndex());
    TEST_ASSERT_FALSE(w.poll(119999, false));
    TEST_ASSERT_TRUE(w.poll(120000, false));      // 20 s later: give up on it
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    // A short drop does not count.
    WifiSelector v(kThree, 2);
    v.poll(0, false);
    v.poll(2000, true);
    v.poll(100000, false);
    TEST_ASSERT_FALSE(v.poll(105000, true));
    TEST_ASSERT_TRUE(v.up());
    TEST_ASSERT_EQUAL(0, v.failures(0));
    TEST_ASSERT_EQUAL(0, v.currentIndex());
}

void test_empty_entries_are_skipped_and_no_network_means_no_action() {
    const WifiNetwork holes[3] = {{"", "x"}, {nullptr, nullptr}, {"phone", "p3"}};
    WifiSelector w(holes, 3);
    TEST_ASSERT_EQUAL(1, w.count());
    TEST_ASSERT_TRUE(w.poll(0, false));
    TEST_ASSERT_EQUAL_STRING("phone", w.current().ssid);
    TEST_ASSERT_EQUAL(0, w.currentIndex());       // index among the configured ones

    WifiSelector none(nullptr, 0);
    TEST_ASSERT_EQUAL(0, none.count());
    TEST_ASSERT_FALSE(none.poll(0, false));
    TEST_ASSERT_FALSE(none.poll(100000, false));
    TEST_ASSERT_EQUAL(-1, none.currentIndex());
    TEST_ASSERT_NULL(none.current().ssid);

    const WifiNetwork five[5] = {{"a", ""}, {"b", ""}, {"c", ""}, {"d", ""}, {"e", ""}};
    WifiSelector limited(five, 5);
    TEST_ASSERT_EQUAL(3, limited.count());        // at most three
}

void test_selector_across_rollover() {
    WifiSelector w(kThree, 2);
    TEST_ASSERT_TRUE(w.poll(0xFFFFF000u, false));
    TEST_ASSERT_FALSE(w.poll(0xFFFFFFFFu, false));
    TEST_ASSERT_FALSE(w.poll(15903, false));
    TEST_ASSERT_TRUE(w.poll(15904, false));       // 20 s after the start
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(35904, false));       // backup fails; home's penalty (60 s) still runs
    TEST_ASSERT_EQUAL(0, w.currentIndex());
}

void test_restart_begins_again_with_the_preferred_network() {
    WifiSelector w(kThree, 3);
    w.poll(0, false);
    w.poll(20000, false);
    w.poll(21000, true);                          // up on backup
    w.restart();                                  // e.g. after the radio was switched off
    TEST_ASSERT_EQUAL(-1, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(30000, false));
    TEST_ASSERT_EQUAL(1, w.currentIndex());       // home is still penalised (until 80 s)
    w.restart(true);                              // forget the penalties
    TEST_ASSERT_TRUE(w.poll(31000, false));
    TEST_ASSERT_EQUAL(0, w.currentIndex());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_first_poll_starts_the_first_network);
    RUN_TEST(test_link_up_ends_the_attempt_and_clears_failures);
    RUN_TEST(test_timeout_moves_to_the_next_network);
    RUN_TEST(test_penalised_network_is_skipped_until_the_penalty_ends);
    RUN_TEST(test_preferred_network_wins_when_its_penalty_is_over);
    RUN_TEST(test_penalty_doubles_up_to_the_maximum);
    RUN_TEST(test_lost_link_waits_for_the_timeout_then_switches);
    RUN_TEST(test_empty_entries_are_skipped_and_no_network_means_no_action);
    RUN_TEST(test_selector_across_rollover);
    RUN_TEST(test_restart_begins_again_with_the_preferred_network);
    return UNITY_END();
}
