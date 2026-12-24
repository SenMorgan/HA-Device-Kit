// Layer 1: the JSON state writer (Review Focus 5: non-finite numbers, an overfull buffer).

#include <locale.h>
#include <math.h>
#include <string.h>

#include <type_traits>
#include <utility>

#include <unity.h>

#include <hakit/json_state.h>

namespace {
// long has 32 bits on the boards: integer() must not take a value that would change on the way.
template <class T, class = void> struct TakesInteger : std::false_type {};
template <class T>
struct TakesInteger<T, decltype(void(std::declval<hakit::JsonState&>().integer("k", std::declval<T>())))> : std::true_type {};
template <class T, class = void> struct TakesUinteger : std::false_type {};
template <class T>
struct TakesUinteger<T, decltype(void(std::declval<hakit::JsonState&>().uinteger("k", std::declval<T>())))> : std::true_type {};
static_assert(TakesInteger<int>::value && TakesInteger<long>::value && TakesInteger<int8_t>::value &&
              TakesInteger<uint8_t>::value && TakesInteger<uint16_t>::value && TakesInteger<bool>::value, "always fit");
static_assert(!TakesInteger<uint32_t>::value && !TakesInteger<unsigned long>::value && !TakesInteger<long long>::value, "too large");
static_assert(!TakesInteger<float>::value && !TakesInteger<double>::value, "truncated");
static_assert(TakesUinteger<uint32_t>::value && TakesUinteger<unsigned long>::value && TakesUinteger<int>::value, "accepted");
static_assert(!TakesUinteger<unsigned long long>::value && !TakesUinteger<float>::value && !TakesUinteger<double>::value, "not");
}  // namespace

void setUp() {}
void tearDown() {}

void test_document() {
    char b[96];
    hakit::JsonState s(b, sizeof b);
    s.num("temperature", 22.44f, 1).integer("rssi", -61).str("restart_reason", "power_on").uinteger("uptime", 86400);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING(
        "{\"temperature\":22.4,\"rssi\":-61,\"restart_reason\":\"power_on\",\"uptime\":86400}", s.c_str());
    TEST_ASSERT_EQUAL(strlen(b), s.length());
    TEST_ASSERT_EQUAL_PTR(b, s.c_str());
}

void test_nan_inf_and_null_pointer_become_null() {
    char b[64];
    hakit::JsonState s(b, sizeof b);
    s.num("a", NAN, 1).num("b", INFINITY, 1).num("c", -INFINITY, 2).str("d", nullptr);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"a\":null,\"b\":null,\"c\":null,\"d\":null}", s.c_str());
}

void test_explicit_null() {
    char b[32];
    hakit::JsonState s(b, sizeof b);
    s.null("pm25").integer("n", 1);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"pm25\":null,\"n\":1}", s.c_str());
}

void test_number_formats() {
    char b[128];
    hakit::JsonState s(b, sizeof b);
    s.num("zero_decimals", 22.5f, 0)
        .num("three", 1013.25f, 3)
        .num("negative", -0.04f, 1)
        .num("rounds_up", 0.05f, 0)
        .integer("min", -2147483647L)
        .uinteger("max", 4294967295UL);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING(
        "{\"zero_decimals\":22,\"three\":1013.250,\"negative\":0.0,\"rounds_up\":0,"
        "\"min\":-2147483647,\"max\":4294967295}",
        s.c_str());
}

void test_negative_zero_is_written_as_zero() {
    char b[96];
    hakit::JsonState s(b, sizeof b);
    s.num("a", -0.04f, 1).num("b", -0.4f, 0).num("c", -0.0f, 2).num("d", -0.05f, 1).num("e", -1.04f, 1);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"a\":0.0,\"b\":0,\"c\":0.00,\"d\":-0.1,\"e\":-1.0}", s.c_str());
}

void test_numbers_are_json_in_any_locale() {
    const char* const candidates[] = {"de_DE.UTF-8", "de_DE", "German_Germany.1252", "German", "fr_FR.UTF-8", "French"};
    bool found = false;
    for (const char* name : candidates) {
        if (setlocale(LC_NUMERIC, name) != nullptr && localeconv()->decimal_point[0] == ',') {
            found = true;
            break;
        }
    }
    if (!found) {
        setlocale(LC_NUMERIC, "C");
        TEST_IGNORE_MESSAGE("no locale with a decimal comma on this host");
    }
    char b[32];
    hakit::JsonState s(b, sizeof b);
    s.num("t", 22.5f, 1);
    const bool ok = s.finish();
    setlocale(LC_NUMERIC, "C");
    // A decimal comma would be invalid JSON: the writer fails instead of producing it.
    TEST_ASSERT_TRUE(!ok || strcmp(b, "{\"t\":22.5}") == 0);
    TEST_ASSERT_TRUE(ok || b[0] == '\0');
}

void test_overflow_fails_and_stays_failed() {
    char b[16];
    memset(b, 'x', sizeof b);
    hakit::JsonState s(b, sizeof b);
    s.num("temperature", 22.44f, 1).integer("rssi", -61);     // does not fit into 16 bytes
    s.integer("a", 1);                                         // would fit by itself: must not revive the document
    TEST_ASSERT_FALSE(s.finish());
    TEST_ASSERT_FALSE(s.finish());
    TEST_ASSERT_TRUE(s.length() <= 15);
    TEST_ASSERT_EQUAL(strlen(s.c_str()), s.length());          // NUL-terminated inside the buffer
    // Never a truncated document: a failed writer holds the empty string.
    TEST_ASSERT_EQUAL_STRING("", s.c_str());
}

void test_overflow_in_the_middle_of_a_value_fails() {
    char b[12];                                                // {"k":"abcd"} needs 13 with the NUL
    hakit::JsonState s(b, sizeof b);
    s.str("k", "abcd");
    TEST_ASSERT_FALSE(s.finish());
    TEST_ASSERT_EQUAL_STRING("", s.c_str());
}

void test_no_room_for_the_closing_brace_fails() {
    char b[8];                                                 // {"a":1} needs 8 with the NUL -> fits
    hakit::JsonState fits(b, sizeof b);
    fits.integer("a", 1);
    TEST_ASSERT_TRUE(fits.finish());
    char c[7];                                                 // one byte less: the brace does not fit
    hakit::JsonState tight(c, sizeof c);
    tight.integer("a", 1);
    TEST_ASSERT_FALSE(tight.finish());
    TEST_ASSERT_EQUAL_STRING("", tight.c_str());
}

void test_exact_fit_succeeds() {
    const char* expected = "{\"temperature\":22.4,\"rssi\":-61}";
    char b[32];
    TEST_ASSERT_EQUAL(sizeof b, strlen(expected) + 1);         // exactly the document and its NUL
    hakit::JsonState s(b, sizeof b);
    s.num("temperature", 22.44f, 1).integer("rssi", -61);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING(expected, s.c_str());
}

void test_string_is_escaped() {
    char b[32];
    hakit::JsonState s(b, sizeof b);
    s.str("k", "a\"b\\c");
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"k\":\"a\\\"b\\\\c\"}", s.c_str());
}

void test_control_characters_are_escaped() {
    char b[48];
    hakit::JsonState s(b, sizeof b);
    s.str("k", "a\nb\tc\x01");
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"k\":\"a\\u000ab\\u0009c\\u0001\"}", s.c_str());
}

void test_utf8_passes_through() {
    char b[32];
    hakit::JsonState s(b, sizeof b);
    s.str("k", "\xC2\xB0" "C");                               // degree sign, UTF-8
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"k\":\"\xC2\xB0" "C\"}", s.c_str());
}

void test_empty_document_is_valid() {
    char b[3];
    hakit::JsonState s(b, sizeof b);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{}", s.c_str());
    TEST_ASSERT_EQUAL(2, s.length());
}

void test_finish_twice_does_not_append_twice() {
    char b[16];
    hakit::JsonState s(b, sizeof b);
    s.integer("a", 1);
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_TRUE(s.finish());
    TEST_ASSERT_EQUAL_STRING("{\"a\":1}", s.c_str());
}

void test_writing_after_finish_fails_the_document() {
    char b[32];
    hakit::JsonState s(b, sizeof b);
    s.integer("a", 1);
    TEST_ASSERT_TRUE(s.finish());
    s.integer("b", 2);                                         // would produce {"a":1},"b":2
    TEST_ASSERT_FALSE(s.finish());
    TEST_ASSERT_EQUAL_STRING("", s.c_str());
}

void test_buffer_too_small_for_anything() {
    char b[2];
    hakit::JsonState s(b, sizeof b);
    TEST_ASSERT_FALSE(s.finish());
    TEST_ASSERT_EQUAL_STRING("", s.c_str());

    hakit::JsonState none(nullptr, 0);
    none.integer("a", 1);
    TEST_ASSERT_FALSE(none.finish());
    TEST_ASSERT_EQUAL_STRING("", none.c_str());
    TEST_ASSERT_EQUAL(0, none.length());
}

void test_nothing_is_written_past_the_buffer() {
    char b[24];
    memset(b, 'x', sizeof b);
    hakit::JsonState s(b, 16);                                 // the writer owns the first 16 bytes only
    s.str("key", "a long value that cannot fit").num("n", 1.0f, 6);
    TEST_ASSERT_FALSE(s.finish());
    for (size_t i = 16; i < sizeof b; ++i) TEST_ASSERT_EQUAL_CHAR('x', b[i]);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_document);
    RUN_TEST(test_nan_inf_and_null_pointer_become_null);
    RUN_TEST(test_explicit_null);
    RUN_TEST(test_number_formats);
    RUN_TEST(test_overflow_fails_and_stays_failed);
    RUN_TEST(test_overflow_in_the_middle_of_a_value_fails);
    RUN_TEST(test_no_room_for_the_closing_brace_fails);
    RUN_TEST(test_exact_fit_succeeds);
    RUN_TEST(test_string_is_escaped);
    RUN_TEST(test_control_characters_are_escaped);
    RUN_TEST(test_utf8_passes_through);
    RUN_TEST(test_empty_document_is_valid);
    RUN_TEST(test_finish_twice_does_not_append_twice);
    RUN_TEST(test_writing_after_finish_fails_the_document);
    RUN_TEST(test_negative_zero_is_written_as_zero);
    RUN_TEST(test_numbers_are_json_in_any_locale);
    RUN_TEST(test_buffer_too_small_for_anything);
    RUN_TEST(test_nothing_is_written_past_the_buffer);
    return UNITY_END();
}
