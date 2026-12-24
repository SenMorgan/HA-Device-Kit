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
    (void)w.poll(0, false);
    TEST_ASSERT_FALSE(w.poll(3000, true));
    TEST_ASSERT_TRUE(w.up());
    TEST_ASSERT_FALSE(w.poll(1000000, true));
    TEST_ASSERT_EQUAL(0, w.failures(0));
}

void test_timeout_moves_to_the_next_network() {
    WifiSelector w(kThree, 3);
    (void)w.poll(0, false);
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
    (void)w.poll(0, false);                             // home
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
    (void)w.poll(0, false);                             // home
    (void)w.poll(10000, false);                         // home fails (penalty until 25 s) -> backup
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
    (void)w.poll(0, false);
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
    (void)w.poll(0, false);
    (void)w.poll(2000, true);
    TEST_ASSERT_FALSE(w.poll(100000, false));     // link lost: the SDK reconnects on its own, no begin()
    TEST_ASSERT_FALSE(w.up());
    TEST_ASSERT_EQUAL(0, w.currentIndex());
    TEST_ASSERT_FALSE(w.poll(119999, false));
    TEST_ASSERT_TRUE(w.poll(120000, false));      // 20 s later: give up on it
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    // A short drop does not count.
    WifiSelector v(kThree, 2);
    (void)v.poll(0, false);
    (void)v.poll(2000, true);
    (void)v.poll(100000, false);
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
    (void)w.poll(0, false);
    (void)w.poll(20000, false);
    (void)w.poll(21000, true);                          // up on backup
    w.restart();                                  // e.g. after the radio was switched off
    TEST_ASSERT_EQUAL(-1, w.currentIndex());
    TEST_ASSERT_TRUE(w.poll(30000, false));
    TEST_ASSERT_EQUAL(1, w.currentIndex());       // home is still penalised (until 80 s)
    w.restart(true);                              // forget the penalties
    TEST_ASSERT_TRUE(w.poll(31000, false));
    TEST_ASSERT_EQUAL(0, w.currentIndex());
}

// Review gap: a success wipes the failure history of that network (and only of that one).
void test_success_clears_the_failure_count_of_that_network() {
    WifiSelector w(kThree, 2);
    (void)w.poll(0, false);
    (void)w.poll(20000, false);                         // home failed
    (void)w.poll(40000, false);                         // backup failed -> home again
    TEST_ASSERT_EQUAL(1, w.failures(0));
    TEST_ASSERT_EQUAL(60000u, w.penaltyMs(0));
    (void)w.poll(41000, true);                          // home is up
    TEST_ASSERT_EQUAL(0, w.failures(0));
    TEST_ASSERT_EQUAL(0u, w.penaltyMs(0));
    TEST_ASSERT_EQUAL(1, w.failures(1));
}

// The link is up but the broker has not answered for minutes: the project gives the network up.
void test_give_up_penalises_the_current_network_and_starts_the_next() {
    WifiSelector w(kThree, 3);
    (void)w.poll(0, false);
    (void)w.poll(1000, true);
    TEST_ASSERT_TRUE(w.up());
    w.giveUp(300000);
    TEST_ASSERT_FALSE(w.up());
    TEST_ASSERT_EQUAL(1, w.failures(0));
    TEST_ASSERT_TRUE(w.poll(300010, true));       // the old link may still be up: begin() the next anyway
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    TEST_ASSERT_EQUAL_STRING("backup", w.current().ssid);
    TEST_ASSERT_FALSE(w.poll(300020, false));
    (void)w.poll(303000, true);
    TEST_ASSERT_TRUE(w.up());
    TEST_ASSERT_EQUAL(1, w.currentIndex());
}

void test_give_up_with_one_network_starts_it_again() {
    WifiSelector w(kThree, 1);
    (void)w.poll(0, false);
    (void)w.poll(1000, true);
    w.giveUp(5000);
    TEST_ASSERT_TRUE(w.poll(5010, true));
    TEST_ASSERT_EQUAL(0, w.currentIndex());
    w.giveUp(6000);                               // during an attempt: counted as its failure
    TEST_ASSERT_EQUAL(2, w.failures(0));
    WifiSelector idle(kThree, 2);
    idle.giveUp(0);                               // before anything was started: nothing to give up
    TEST_ASSERT_EQUAL(0, idle.failures(0));
    TEST_ASSERT_TRUE(idle.poll(10, false));
    TEST_ASSERT_EQUAL(0, idle.currentIndex());
}

// On a fallback network the selector says when it is time to try the preferred one again, but
// it never drops the link itself: the project does that when nothing is moving.
void test_retry_preferred_is_offered_after_six_hours_on_a_fallback() {
    const uint32_t sixHours = 6u * 3600u * 1000u;
    WifiSelector w(kThree, 2);
    (void)w.poll(0, false);
    (void)w.poll(20000, false);                         // home failed -> backup
    (void)w.poll(21000, true);
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    TEST_ASSERT_FALSE(w.shouldRetryPreferred(21000 + sixHours - 1));
    TEST_ASSERT_TRUE(w.shouldRetryPreferred(21000 + sixHours));
    TEST_ASSERT_FALSE(w.poll(21000 + sixHours, true));            // nothing happens by itself
    TEST_ASSERT_TRUE(w.up());
    TEST_ASSERT_EQUAL(1, w.currentIndex());

    w.retryPreferred(21000 + sixHours);           // the project: now it is safe; then WiFi.begin(current())
    TEST_ASSERT_EQUAL(0, w.currentIndex());
    TEST_ASSERT_FALSE(w.up());
    TEST_ASSERT_FALSE(w.shouldRetryPreferred(21000 + sixHours + 1));
    // The preferred network is still away: after the attempt timeout the fallback is started again.
    TEST_ASSERT_FALSE(w.poll(21000 + sixHours + 19999, false));
    TEST_ASSERT_TRUE(w.poll(21000 + sixHours + 20000, false));
    TEST_ASSERT_EQUAL(1, w.currentIndex());
    (void)w.poll(21000 + sixHours + 23000, true);
    TEST_ASSERT_FALSE(w.shouldRetryPreferred(21000 + sixHours + 24000));      // the six hours start again
    TEST_ASSERT_TRUE(w.shouldRetryPreferred(21000 + 2 * sixHours + 23000));
}

void test_retry_preferred_is_never_offered_on_the_preferred_network_or_when_disabled() {
    WifiSelector w(kThree, 2);
    (void)w.poll(0, false);
    (void)w.poll(1000, true);
    TEST_ASSERT_FALSE(w.shouldRetryPreferred(4000000000u));
    w.retryPreferred(4000000000u);                // nothing to do
    TEST_ASSERT_TRUE(w.up());

    WifiSelectorConfig config;
    config.retryPreferredAfterMs = 0;
    WifiSelector off(kThree, 2, config);
    (void)off.poll(0, false);
    (void)off.poll(20000, false);
    (void)off.poll(21000, true);
    TEST_ASSERT_FALSE(off.shouldRetryPreferred(4000000000u));

    config.retryPreferredAfterMs = 1000;
    WifiSelector latched(kThree, 2, config);
    (void)latched.poll(0, false);
    (void)latched.poll(20000, false);
    (void)latched.poll(21000, true);
    (void)latched.poll(23000, true);                    // due: remembered from here on
    TEST_ASSERT_TRUE(latched.shouldRetryPreferred(21500u));       // ... even across a clock rollover
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_success_clears_the_failure_count_of_that_network);
    RUN_TEST(test_give_up_penalises_the_current_network_and_starts_the_next);
    RUN_TEST(test_give_up_with_one_network_starts_it_again);
    RUN_TEST(test_retry_preferred_is_offered_after_six_hours_on_a_fallback);
    RUN_TEST(test_retry_preferred_is_never_offered_on_the_preferred_network_or_when_disabled);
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
