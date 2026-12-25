// Layer 1: the crash-boot counter behind safe mode (rule 9.7). Counter and decision only:
// what safe mode does (WiFi + OTA and nothing else) is project code.

#include <unity.h>

#include <hakit/safe_mode.h>
#include <hakit/testing/fake_storage.h>

using hakit::SafeModeCounter;
using hakit::testing::FakeFlash;
using hakit::testing::FakeRtc;

namespace {
// One boot: construct, begin, optionally run for a while.
bool boot(FakeRtc& rtc, const char* reason, uint32_t runMs = 0, uint8_t* countOut = nullptr) {
    SafeModeCounter counter(rtc);
    const bool safe = counter.begin(reason, 0);
    if (runMs > 0) counter.poll(runMs);
    if (countOut != nullptr) *countOut = counter.crashBoots();
    return safe;
}
}  // namespace

void setUp() {}
void tearDown() {}

void test_cold_boot_is_not_safe_mode() {
    FakeRtc rtc;                                   // garbage, like after power-on
    SafeModeCounter counter(rtc);
    TEST_ASSERT_FALSE(counter.begin("power_on", 0));
    TEST_ASSERT_FALSE(counter.safeMode());
    TEST_ASSERT_EQUAL(0, counter.crashBoots());
}

void test_three_crashes_in_a_row_enter_safe_mode() {
    FakeRtc rtc;
    TEST_ASSERT_FALSE(boot(rtc, "power_on"));
    TEST_ASSERT_FALSE(boot(rtc, "exception"));
    TEST_ASSERT_FALSE(boot(rtc, "watchdog"));
    uint8_t count = 0;
    TEST_ASSERT_TRUE(boot(rtc, "exception", 0, &count));
    TEST_ASSERT_EQUAL(3, count);
    TEST_ASSERT_TRUE(boot(rtc, "watchdog"));       // and it stays there while it keeps crashing
}

void test_stable_run_clears_the_counter() {
    FakeRtc rtc;
    boot(rtc, "power_on");
    boot(rtc, "exception");
    uint8_t count = 0;
    boot(rtc, "exception", 59999, &count);         // not long enough
    TEST_ASSERT_EQUAL(2, count);
    TEST_ASSERT_TRUE(boot(rtc, "exception", 60000, &count));   // third crash: safe mode ...
    TEST_ASSERT_EQUAL(3, count);                               // ... where a long run clears nothing
    TEST_ASSERT_TRUE(boot(rtc, "exception"));

    FakeRtc other;
    boot(other, "exception");
    boot(other, "exception", 60000, &count);       // two crashes, then a stable minute
    TEST_ASSERT_EQUAL(0, count);
    TEST_ASSERT_FALSE(boot(other, "exception", 0, &count));
    TEST_ASSERT_EQUAL(1, count);
}

void test_clean_restart_reasons_reset_the_counter() {
    const char* const clean[] = {"power_on", "external", "software", "deep_sleep"};
    for (const char* reason : clean) {
        FakeRtc rtc;
        boot(rtc, "exception");
        boot(rtc, "exception");
        boot(rtc, "exception");
        uint8_t count = 9;
        TEST_ASSERT_FALSE(boot(rtc, reason, 0, &count));        // e.g. the restart after an OTA update
        TEST_ASSERT_EQUAL(0, count);
    }
    // Unknown and brownout neither count nor clear.
    FakeRtc rtc;
    boot(rtc, "exception");
    boot(rtc, "exception");
    uint8_t count = 0;
    TEST_ASSERT_FALSE(boot(rtc, "brownout", 0, &count));
    TEST_ASSERT_EQUAL(2, count);
    TEST_ASSERT_FALSE(boot(rtc, "unknown", 0, &count));
    TEST_ASSERT_FALSE(boot(rtc, nullptr, 0, &count));
    TEST_ASSERT_EQUAL(2, count);
    TEST_ASSERT_TRUE(boot(rtc, "watchdog"));
}

void test_power_loss_leaves_safe_mode() {
    FakeRtc rtc;
    boot(rtc, "exception");
    boot(rtc, "exception");
    TEST_ASSERT_TRUE(boot(rtc, "exception"));
    rtc.powerLoss();
    TEST_ASSERT_FALSE(boot(rtc, "exception"));     // even with a wrong reason: the counter is gone
}

void test_explicit_clear_and_custom_threshold() {
    FakeRtc rtc;
    {
        SafeModeCounter counter(rtc, 2);
        TEST_ASSERT_FALSE(counter.begin("exception", 0));
    }
    {
        SafeModeCounter counter(rtc, 2);
        TEST_ASSERT_TRUE(counter.begin("exception", 0));
        counter.clear();                           // e.g. the owner pressed a button
        TEST_ASSERT_FALSE(counter.safeMode());
        TEST_ASSERT_EQUAL(0, counter.crashBoots());
    }
    SafeModeCounter counter(rtc, 2);
    TEST_ASSERT_FALSE(counter.begin("exception", 0));
    TEST_ASSERT_EQUAL(1, counter.crashBoots());
}

void test_stable_run_writes_once_and_survives_rollover() {
    FakeRtc rtc;
    boot(rtc, "exception");
    SafeModeCounter counter(rtc);
    (void)counter.begin("exception", 0xFFFFF000u);
    const int writes = rtc.writeCount;
    counter.poll(0xFFFFFFFFu);
    counter.poll(55903);
    TEST_ASSERT_EQUAL(2, counter.crashBoots());
    counter.poll(55904);                           // 60 s after begin
    TEST_ASSERT_EQUAL(0, counter.crashBoots());
    TEST_ASSERT_EQUAL(writes + 1, rtc.writeCount);
    for (uint32_t t = 60000; t < 70000; t += 100) counter.poll(t);
    TEST_ASSERT_EQUAL(writes + 1, rtc.writeCount);
    // Without a crash history nothing is written at all.
    FakeRtc clean;
    SafeModeCounter quiet(clean);
    (void)quiet.begin("power_on", 0);
    const int before = clean.writeCount;
    quiet.poll(100000);
    TEST_ASSERT_EQUAL(before, clean.writeCount);
}

void test_counter_saturates() {
    FakeRtc rtc;
    uint8_t count = 0;
    for (int i = 0; i < 300; ++i) boot(rtc, "exception", 0, &count);
    TEST_ASSERT_EQUAL(255, count);
    TEST_ASSERT_TRUE(boot(rtc, "exception"));
}

// Safe mode must end by itself: a device nobody updates would otherwise stay dark for good.
// The project restarts when safeModeExpired() says so; "software" as the reason resets the count.
void test_safe_mode_expires_and_a_software_restart_leaves_it() {
    FakeRtc rtc;
    boot(rtc, "power_on");
    boot(rtc, "exception");
    boot(rtc, "exception");
    {
        SafeModeCounter counter(rtc);
        TEST_ASSERT_TRUE(counter.begin("exception", 1000));
        TEST_ASSERT_FALSE(counter.safeModeExpired(1000, 600000));
        TEST_ASSERT_FALSE(counter.safeModeExpired(600999, 600000));
        TEST_ASSERT_TRUE(counter.safeModeExpired(601000, 600000));
        TEST_ASSERT_TRUE(counter.safeMode());      // the decision to restart is the project's
        TEST_ASSERT_EQUAL(3, counter.crashBoots());
    }
    uint8_t count = 9;
    TEST_ASSERT_FALSE(boot(rtc, "software", 0, &count));   // ESP.restart()
    TEST_ASSERT_EQUAL(0, count);
    TEST_ASSERT_FALSE(boot(rtc, "exception", 0, &count));  // the bug is still there: three more crashes
    TEST_ASSERT_EQUAL(1, count);
}

void test_safe_mode_expiry_is_false_outside_safe_mode_and_across_rollover() {
    FakeRtc rtc;
    SafeModeCounter normal(rtc);
    (void)normal.begin("power_on", 0);
    TEST_ASSERT_FALSE(normal.safeModeExpired(4000000000u, 1000));
    boot(rtc, "exception");
    boot(rtc, "exception");
    SafeModeCounter counter(rtc);
    TEST_ASSERT_TRUE(counter.begin("exception", 0xFFFFFF00u));
    TEST_ASSERT_FALSE(counter.safeModeExpired(0x00000010u, 600000));     // 272 ms later
    TEST_ASSERT_TRUE(counter.safeModeExpired(0xFFFFFF00u + 600000u, 600000));
}

void test_brownout_and_unknown_neither_count_nor_reset() {
    FakeRtc rtc;
    uint8_t count = 0;
    boot(rtc, "power_on");
    boot(rtc, "exception");
    boot(rtc, "brownout", 0, &count);
    TEST_ASSERT_EQUAL(1, count);
    boot(rtc, "unknown", 0, &count);
    TEST_ASSERT_EQUAL(1, count);
    boot(rtc, nullptr, 0, &count);
    TEST_ASSERT_EQUAL(1, count);
    boot(rtc, "exception", 0, &count);
    TEST_ASSERT_EQUAL(2, count);
}

// Another firmware's blob (a moved RTC layout survives an OTA restart) blocks every store: the
// crash count is lost on each boot. The documented idiom frees the range before begin().
void test_foreign_blob_blocks_the_counter_until_the_storage_is_erased() {
    FakeRtc rtc;
    const uint32_t foreign = 42;
    TEST_ASSERT_TRUE(hakit::saveBlob(rtc, 0x4F4C4421, 1, foreign));
    for (int i = 0; i < 10; ++i) TEST_ASSERT_FALSE(boot(rtc, "exception"));

    uint32_t record = 0;
    TEST_ASSERT_TRUE(hakit::loadBlob(rtc, SafeModeCounter::kMagic, SafeModeCounter::kVersion, record) !=
                     hakit::LoadResult::Ok);
    TEST_ASSERT_TRUE(hakit::eraseStorage(rtc));
    TEST_ASSERT_FALSE(boot(rtc, "exception"));
    TEST_ASSERT_FALSE(boot(rtc, "exception"));
    TEST_ASSERT_TRUE(boot(rtc, "exception"));
    // Its own record is recognised: the idiom does not erase a running count.
    TEST_ASSERT_EQUAL(hakit::LoadResult::Ok,
                      hakit::loadBlob(rtc, SafeModeCounter::kMagic, SafeModeCounter::kVersion, record));
}

// Safe mode that can never be entered must be visible, also on a boot without a crash.
void test_storage_ok_tells_whether_the_count_can_be_kept() {
    FakeRtc good;                                  // garbage, like after power-on
    SafeModeCounter counter(good);
    TEST_ASSERT_FALSE(counter.storageOk());        // not known before begin()
    TEST_ASSERT_FALSE(counter.begin("power_on", 0));
    TEST_ASSERT_TRUE(counter.storageOk());

    FakeRtc none(0);                               // an RtcStorage with an invalid range
    SafeModeCounter blind(none);
    TEST_ASSERT_FALSE(blind.begin("power_on", 0));
    TEST_ASSERT_FALSE(blind.storageOk());

    FakeRtc small(SafeModeCounter::kStorageBytes - 4);
    SafeModeCounter tooSmall(small);
    TEST_ASSERT_FALSE(tooSmall.begin("exception", 0));
    TEST_ASSERT_FALSE(tooSmall.storageOk());

    FakeFlash notReady(0);                         // a FlashStorage before begin(): no slots
    SafeModeCounter unready(notReady);
    TEST_ASSERT_FALSE(unready.begin("power_on", 0));
    TEST_ASSERT_FALSE(unready.storageOk());

    FakeRtc foreign;
    const uint32_t other = 42;
    TEST_ASSERT_TRUE(hakit::saveBlob(foreign, 0x4F4C4421, 1, other));
    SafeModeCounter blocked(foreign);
    TEST_ASSERT_FALSE(blocked.begin("power_on", 0));
    TEST_ASSERT_FALSE(blocked.storageOk());
}

void test_storage_ok_reports_a_failed_write() {
    FakeFlash flash;
    flash.failWrites = true;
    SafeModeCounter counter(flash);
    TEST_ASSERT_FALSE(counter.begin("exception", 0));
    TEST_ASSERT_FALSE(counter.storageOk());
    // Also on a boot that has no crash to count: the answer must not wait for the first crash.
    SafeModeCounter quiet(flash);
    TEST_ASSERT_FALSE(quiet.begin("power_on", 0));
    TEST_ASSERT_FALSE(quiet.storageOk());
    flash.failWrites = false;
    TEST_ASSERT_FALSE(quiet.begin("power_on", 0));
    TEST_ASSERT_TRUE(quiet.storageOk());
    TEST_ASSERT_EQUAL(0, quiet.crashBoots());
}

// The record is created once; a valid one is proof enough on the following boots (flash wear).
void test_a_boot_without_a_crash_writes_only_the_first_record() {
    FakeFlash flash;
    for (int i = 0; i < 5; ++i) {
        SafeModeCounter counter(flash);
        TEST_ASSERT_FALSE(counter.begin("power_on", 0));
        TEST_ASSERT_TRUE(counter.storageOk());
        TEST_ASSERT_EQUAL(1, flash.writeCount);
    }
}

// A write that claims success and stores nothing.
void test_storage_ok_does_not_trust_a_write_that_kept_nothing() {
    struct Forgetful : FakeRtc {
        bool write(uint8_t, const uint8_t*, size_t) override { return true; }
    } rtc;
    SafeModeCounter counter(rtc);
    TEST_ASSERT_FALSE(counter.begin("power_on", 0));
    TEST_ASSERT_FALSE(counter.storageOk());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_storage_ok_tells_whether_the_count_can_be_kept);
    RUN_TEST(test_storage_ok_reports_a_failed_write);
    RUN_TEST(test_a_boot_without_a_crash_writes_only_the_first_record);
    RUN_TEST(test_storage_ok_does_not_trust_a_write_that_kept_nothing);
    RUN_TEST(test_cold_boot_is_not_safe_mode);
    RUN_TEST(test_three_crashes_in_a_row_enter_safe_mode);
    RUN_TEST(test_stable_run_clears_the_counter);
    RUN_TEST(test_clean_restart_reasons_reset_the_counter);
    RUN_TEST(test_power_loss_leaves_safe_mode);
    RUN_TEST(test_explicit_clear_and_custom_threshold);
    RUN_TEST(test_stable_run_writes_once_and_survives_rollover);
    RUN_TEST(test_counter_saturates);
    RUN_TEST(test_safe_mode_expires_and_a_software_restart_leaves_it);
    RUN_TEST(test_safe_mode_expiry_is_false_outside_safe_mode_and_across_rollover);
    RUN_TEST(test_brownout_and_unknown_neither_count_nor_reset);
    RUN_TEST(test_foreign_blob_blocks_the_counter_until_the_storage_is_erased);
    return UNITY_END();
}
