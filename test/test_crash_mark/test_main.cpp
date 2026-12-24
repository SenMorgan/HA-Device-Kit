// Layer 1: the crash mark that makes a panic visible on ESP8266, where the reset reason of a
// panic, abort, failed assert or failed new is "software" (rule 9.7).

#include <string.h>

#include <unity.h>

#include <hakit/crash_mark.h>
#include <hakit/rtc_layout.h>
#include <hakit/safe_mode.h>
#include <hakit/testing/fake_storage.h>

using hakit::consumeCrashMark;
using hakit::markCrash;
using hakit::testing::FakeRtc;

void setUp() {}
void tearDown() {}

void test_only_the_hidden_crashes_are_marked() {
    // 253: stack smashing, 254: panic / abort / assert / new (core_esp8266_postmortem.cpp).
    // 0..6 are the SDK's own codes: 2 and 3 reach the next boot by themselves, the others are no crash.
    for (uint32_t reason = 0; reason < 256; ++reason) {
        FakeRtc rtc;
        const bool hidden = reason == 253 || reason == 254;
        TEST_ASSERT_EQUAL(hidden, markCrash(rtc, reason));
        TEST_ASSERT_EQUAL(hidden ? 1 : 0, rtc.writeCount);
        TEST_ASSERT_EQUAL_STRING(hidden ? "exception" : "software", consumeCrashMark(rtc, "software"));
    }
}

void test_the_mark_is_consumed_once() {
    FakeRtc rtc;
    (void)markCrash(rtc, 254);
    TEST_ASSERT_EQUAL_STRING("exception", consumeCrashMark(rtc, "software"));
    TEST_ASSERT_EQUAL_STRING("software", consumeCrashMark(rtc, "software"));   // ESP.restart(), OTA
}

void test_only_a_software_reason_is_replaced_and_any_boot_consumes() {
    const char* const others[] = {"power_on", "external", "watchdog", "exception", "deep_sleep", "unknown"};
    for (const char* reason : others) {
        FakeRtc rtc;
        (void)markCrash(rtc, 254);
        TEST_ASSERT_EQUAL_STRING(reason, consumeCrashMark(rtc, reason));
        TEST_ASSERT_EQUAL_STRING("software", consumeCrashMark(rtc, "software"));
    }
}

void test_garbage_after_power_on_is_no_crash_and_nothing_is_written() {
    FakeRtc rtc;
    for (int i = 0; i < 1000; ++i) {
        TEST_ASSERT_EQUAL_STRING("software", consumeCrashMark(rtc, "software"));
        rtc.powerLoss();
    }
    TEST_ASSERT_EQUAL(0, rtc.writeCount);
}

void test_half_a_mark_is_no_mark() {
    FakeRtc rtc;
    (void)markCrash(rtc, 254);
    rtc.raw()[4] ^= 0x01;                      // the check word
    TEST_ASSERT_EQUAL_STRING("software", consumeCrashMark(rtc, "software"));
}

void test_a_check_word_without_the_magic_is_no_mark() {
    FakeRtc rtc;
    (void)markCrash(rtc, 254);
    rtc.raw()[0] ^= 0x01;                      // the magic
    TEST_ASSERT_EQUAL_STRING("software", consumeCrashMark(rtc, "software"));
}

void test_a_project_range_stays_clear_of_eboot_and_the_mark() {
    using hakit::esp::isProjectRtcRange;
    HAKIT_RTC_RANGE_CHECK(32, 20);
    HAKIT_RTC_RANGE_CHECK(hakit::esp::kRtcFirstFreeBlock, 376);
    TEST_ASSERT_TRUE(isProjectRtcRange(32, 376));          // blocks 32..125: everything there is
    TEST_ASSERT_TRUE(isProjectRtcRange(125, 4));
    TEST_ASSERT_FALSE(isProjectRtcRange(32, 380));         // reaches block 126
    TEST_ASSERT_FALSE(isProjectRtcRange(32, 384));
    TEST_ASSERT_FALSE(isProjectRtcRange(126, 8));
    TEST_ASSERT_FALSE(isProjectRtcRange(127, 4));
    TEST_ASSERT_FALSE(isProjectRtcRange(31, 8));           // eboot
    TEST_ASSERT_FALSE(isProjectRtcRange(0xFFFFFFFFu, 8));  // no overflow
    TEST_ASSERT_FALSE(isProjectRtcRange(32, static_cast<size_t>(-4)));
    static_assert(hakit::esp::kRtcCrashMarkBlock + hakit::kCrashMarkBytes / 4 == hakit::esp::kRtcBlocks, "the mark fits");
}

void test_a_storage_that_is_too_small_is_refused() {
    FakeRtc rtc(hakit::kCrashMarkBytes - 4);
    TEST_ASSERT_FALSE(markCrash(rtc, 254));
    TEST_ASSERT_EQUAL_STRING("software", consumeCrashMark(rtc, "software"));
}

void test_a_panic_loop_reaches_safe_mode() {
    FakeRtc counterRtc;
    FakeRtc markRtc;
    bool safe = false;
    for (int boot = 0; boot < 3; ++boot) {
        (void)markCrash(markRtc, 254);               // panic in setup(); the SDK then reports "software"
        hakit::SafeModeCounter counter(counterRtc);
        safe = counter.begin(consumeCrashMark(markRtc, "software"), 0);
    }
    TEST_ASSERT_TRUE(safe);
    hakit::SafeModeCounter counter(counterRtc);
    TEST_ASSERT_FALSE(counter.begin(consumeCrashMark(markRtc, "software"), 0));   // deliberate restart
    TEST_ASSERT_EQUAL(0, counter.crashBoots());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_only_the_hidden_crashes_are_marked);
    RUN_TEST(test_the_mark_is_consumed_once);
    RUN_TEST(test_only_a_software_reason_is_replaced_and_any_boot_consumes);
    RUN_TEST(test_garbage_after_power_on_is_no_crash_and_nothing_is_written);
    RUN_TEST(test_half_a_mark_is_no_mark);
    RUN_TEST(test_a_check_word_without_the_magic_is_no_mark);
    RUN_TEST(test_a_project_range_stays_clear_of_eboot_and_the_mark);
    RUN_TEST(test_a_storage_that_is_too_small_is_refused);
    RUN_TEST(test_a_panic_loop_reaches_safe_mode);
    return UNITY_END();
}
