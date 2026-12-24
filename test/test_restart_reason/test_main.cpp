// Layer 1: reset codes of both chips -> the enum tokens of rule 8.2.

#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <hakit/restart_reason.h>

void setUp() {}
void tearDown() {}

void test_esp8266_codes() {
    const char* const expected[] = {"power_on", "watchdog", "exception", "watchdog", "software", "deep_sleep", "external", "unknown"};
    for (uint32_t code = 0; code < 8; ++code) TEST_ASSERT_EQUAL_STRING(expected[code], hakit::restartReasonFromEsp8266(code));
    TEST_ASSERT_EQUAL_STRING("unknown", hakit::restartReasonFromEsp8266(0xFFFFFFFFu));
}

void test_esp32_codes() {
    // esp_reset_reason_t: 0 UNKNOWN, 1 POWERON, 2 EXT, 3 SW, 4 PANIC, 5 INT_WDT, 6 TASK_WDT, 7 WDT,
    // 8 DEEPSLEEP, 9 BROWNOUT, 10 SDIO.
    const char* const expected[] = {"unknown", "power_on", "external", "software", "exception", "watchdog",
                                    "watchdog", "watchdog", "deep_sleep", "brownout", "unknown"};
    for (int code = 0; code <= 10; ++code) TEST_ASSERT_EQUAL_STRING(expected[code], hakit::restartReasonFromEsp32(code));
    TEST_ASSERT_EQUAL_STRING("unknown", hakit::restartReasonFromEsp32(-1));
    TEST_ASSERT_EQUAL_STRING("unknown", hakit::restartReasonFromEsp32(99));
}

void test_every_token_is_in_the_ops_macro() {
    const char* ops = HA_RESTART_REASON_OPS;
    for (uint32_t code = 0; code < 9; ++code) {
        char quoted[24];
        snprintf(quoted, sizeof quoted, "\"%s\"", hakit::restartReasonFromEsp8266(code));
        TEST_ASSERT_NOT_NULL(strstr(ops, quoted));
    }
    for (int code = -1; code < 12; ++code) {
        char quoted[24];
        snprintf(quoted, sizeof quoted, "\"%s\"", hakit::restartReasonFromEsp32(code));
        TEST_ASSERT_NOT_NULL(strstr(ops, quoted));
    }
    // ... and the list has nothing that no chip reports: eight options.
    int quotes = 0;
    for (const char* p = ops; *p != '\0'; ++p) quotes += *p == '"' ? 1 : 0;
    TEST_ASSERT_EQUAL(16, quotes);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_esp8266_codes);
    RUN_TEST(test_esp32_codes);
    RUN_TEST(test_every_token_is_in_the_ops_macro);
    return UNITY_END();
}
