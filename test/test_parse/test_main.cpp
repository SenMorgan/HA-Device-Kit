// Layer 1: strict command parsers (Review Focus 3: hostile or odd inbound messages).
// Payloads are byte ranges, never C strings: every helper takes an explicit length.

#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <hakit/parse.h>

namespace {

const uint8_t* bytes(const char* text) { return reinterpret_cast<const uint8_t*>(text); }

bool onOff(const char* text, size_t length, bool& on) { return hakit::parseOnOff(bytes(text), length, on); }
bool onOff(const char* text, bool& on) { return onOff(text, strlen(text), on); }

bool number(const char* text, double& value) { return hakit::parseNumber(bytes(text), strlen(text), value); }

bool intIn(const char* text, long lo, long hi, long& value) {
    return hakit::parseIntInRange(bytes(text), strlen(text), lo, hi, value);
}

const char* const kOptions[] = {"slow", "fast"};
int option(const char* text) { return hakit::parseOption(bytes(text), strlen(text), kOptions, 2); }

}  // namespace

void setUp() {}
void tearDown() {}

// --- payloadEquals ------------------------------------------------------------------------
void test_payload_equals_exact() { TEST_ASSERT_TRUE(hakit::payloadEquals(bytes("OPEN"), 4, "OPEN")); }
void test_payload_equals_rejects_longer() { TEST_ASSERT_FALSE(hakit::payloadEquals(bytes("OPENX"), 5, "OPEN")); }
void test_payload_equals_rejects_shorter() { TEST_ASSERT_FALSE(hakit::payloadEquals(bytes("OPE"), 3, "OPEN")); }
void test_payload_equals_empty_matches_only_empty() {
    TEST_ASSERT_TRUE(hakit::payloadEquals(bytes(""), 0, ""));
    TEST_ASSERT_TRUE(hakit::payloadEquals(nullptr, 0, ""));
    TEST_ASSERT_FALSE(hakit::payloadEquals(bytes(""), 0, "OPEN"));
    TEST_ASSERT_FALSE(hakit::payloadEquals(nullptr, 0, "OPEN"));
}
void test_payload_equals_does_not_stop_at_nul() {
    TEST_ASSERT_FALSE(hakit::payloadEquals(bytes("OPEN\0X"), 6, "OPEN"));
    TEST_ASSERT_FALSE(hakit::payloadEquals(bytes("OP\0N"), 4, "OPEN"));
}

// --- parseOnOff ---------------------------------------------------------------------------
void test_on_off_accepts_ON() {
    bool on = false;
    TEST_ASSERT_TRUE(onOff("ON", on));
    TEST_ASSERT_TRUE(on);
}
void test_on_off_accepts_OFF() {
    bool on = true;
    TEST_ASSERT_TRUE(onOff("OFF", on));
    TEST_ASSERT_FALSE(on);
}
void rejectOnOff(const char* text, size_t length) {
    bool on = true;
    TEST_ASSERT_FALSE_MESSAGE(onOff(text, length, on), text);
    TEST_ASSERT_TRUE_MESSAGE(on, "output must be untouched on failure");
    on = false;
    TEST_ASSERT_FALSE_MESSAGE(onOff(text, length, on), text);
    TEST_ASSERT_FALSE_MESSAGE(on, "output must be untouched on failure");
}
void test_on_off_rejects_lower_case() { rejectOnOff("on", 2); rejectOnOff("off", 3); rejectOnOff("On", 2); }
void test_on_off_rejects_digit() { rejectOnOff("1", 1); rejectOnOff("0", 1); }
void test_on_off_rejects_trailing_space() { rejectOnOff("ON ", 3); rejectOnOff(" ON", 3); }
void test_on_off_rejects_empty() { rejectOnOff("", 0); }
void test_on_off_rejects_longer_word() { rejectOnOff("ONN", 3); rejectOnOff("OFFF", 4); }
void test_on_off_rejects_embedded_nul() { rejectOnOff("O\0N", 3); rejectOnOff("ON\0", 3); }
void test_on_off_rejects_null_payload() {
    bool on = true;
    TEST_ASSERT_FALSE(hakit::parseOnOff(nullptr, 0, on));
    TEST_ASSERT_TRUE(on);
}

// --- parseNumber --------------------------------------------------------------------------
void test_number_zero() {
    double value = 1;
    TEST_ASSERT_TRUE(number("0", value));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, value);
}
void test_number_negative_fraction() {
    double value = 0;
    TEST_ASSERT_TRUE(number("-12.5", value));
    TEST_ASSERT_EQUAL_DOUBLE(-12.5, value);
}
void test_number_31_chars_is_accepted() {
    double value = 0;
    TEST_ASSERT_TRUE(number("0000000000000000000000000000042", value));   // 31 chars
    TEST_ASSERT_EQUAL_DOUBLE(42.0, value);
}
void rejectNumber(const char* text) {
    double value = 77.0;
    TEST_ASSERT_FALSE_MESSAGE(number(text, value), text);
    TEST_ASSERT_EQUAL_DOUBLE_MESSAGE(77.0, value, "output must be untouched on failure");
}
void test_number_rejects_exponent() { rejectNumber("1e3"); rejectNumber("1E3"); }
void test_number_rejects_trailing_text() { rejectNumber("12abc"); }
void test_number_rejects_leading_space() { rejectNumber(" 12"); rejectNumber("12 "); }
void test_number_rejects_empty() { rejectNumber(""); }
void test_number_rejects_nan() { rejectNumber("nan"); rejectNumber("NaN"); }
void test_number_rejects_inf() { rejectNumber("inf"); rejectNumber("-inf"); rejectNumber("Infinity"); }
void test_number_rejects_32_digits() { rejectNumber("12345678901234567890123456789012"); }
void test_number_rejects_trailing_dot() { rejectNumber("5."); }
void test_number_rejects_leading_dot() { rejectNumber(".5"); }
void test_number_rejects_sign_only_plus_and_hex() {
    rejectNumber("-");
    rejectNumber("+5");
    rejectNumber("--5");
    rejectNumber("0x10");
    rejectNumber("1.2.3");
    rejectNumber("1,5");
}
void test_number_rejects_embedded_nul() {
    double value = 77.0;
    TEST_ASSERT_FALSE(hakit::parseNumber(bytes("12\0" "34"), 5, value));
    TEST_ASSERT_FALSE(hakit::parseNumber(bytes("12\0"), 3, value));
    TEST_ASSERT_EQUAL_DOUBLE(77.0, value);
}
void test_number_rejects_null_payload() {
    double value = 77.0;
    TEST_ASSERT_FALSE(hakit::parseNumber(nullptr, 0, value));
    TEST_ASSERT_FALSE(hakit::parseNumber(nullptr, 3, value));
}
void test_number_reads_only_length_bytes() {
    double value = 0;
    TEST_ASSERT_TRUE(hakit::parseNumber(bytes("129"), 2, value));   // not NUL-terminated at length
    TEST_ASSERT_EQUAL_DOUBLE(12.0, value);
}

// --- parseIntInRange ----------------------------------------------------------------------
void test_int_plain() {
    long value = -1;
    TEST_ASSERT_TRUE(intIn("50", 0, 100, value));
    TEST_ASSERT_EQUAL(50, value);
}
void test_int_with_zero_fraction() {
    long value = -1;
    TEST_ASSERT_TRUE(intIn("50.0", 0, 100, value));
    TEST_ASSERT_EQUAL(50, value);
    TEST_ASSERT_TRUE(intIn("50.000", 0, 100, value));
    TEST_ASSERT_EQUAL(50, value);
}
void test_int_upper_and_lower_bound_are_inside() {
    long value = -1;
    TEST_ASSERT_TRUE(intIn("100", 0, 100, value));
    TEST_ASSERT_EQUAL(100, value);
    TEST_ASSERT_TRUE(intIn("0", 0, 100, value));
    TEST_ASSERT_EQUAL(0, value);
    TEST_ASSERT_TRUE(intIn("-5", -5, 5, value));
    TEST_ASSERT_EQUAL(-5, value);
}
void rejectInt(const char* text, long lo = 0, long hi = 100) {
    long value = 77;
    TEST_ASSERT_FALSE_MESSAGE(intIn(text, lo, hi, value), text);
    TEST_ASSERT_EQUAL_MESSAGE(77, value, "output must be untouched on failure");
}
void test_int_rejects_above_range_instead_of_clamping() { rejectInt("101"); rejectInt("128.0"); }
void test_int_rejects_below_range() { rejectInt("-1"); }
void test_int_rejects_fraction() { rejectInt("50.5"); rejectInt("50.0001"); }
void test_int_rejects_text() { rejectInt("abc"); rejectInt(""); rejectInt("5O"); }
void test_int_rejects_huge_values_without_overflow() {
    rejectInt("9999999999999999999999999999999");          // 31 digits, far beyond long
    rejectInt("-9999999999999999999999999999999");
    rejectInt("99999999999", -2147483647L - 1, 2147483647L);
}
void test_int_128_point_0_is_128_when_the_range_allows_it() {
    long value = -1;
    TEST_ASSERT_TRUE(intIn("128.0", 0, 255, value));
    TEST_ASSERT_EQUAL(128, value);
}
void test_int_rejects_a_fraction_too_small_for_a_double() {
    rejectInt("50.00000000000000000001");                  // rounds to 50.0 as a double
    rejectInt("50.0000000000000000000000000001");
    long value = -1;
    TEST_ASSERT_TRUE(intIn("50.000000000000000000000", 0, 100, value));
    TEST_ASSERT_EQUAL(50, value);
}
void test_int_full_long_range_does_not_overflow() {
    const long lo = LONG_MIN, hi = LONG_MAX;
    rejectInt("9223372036854775808", lo, hi);              // 2^63: beyond a 64-bit long, far beyond a 32-bit one
    rejectInt("-9223372036854775809", lo, hi);
    rejectInt("18446744073709551616", lo, hi);
    // The limits of this host's long, and one beyond them in both directions.
    long value = -1;
    char text[32];
    snprintf(text, sizeof text, "%ld", hi);
    TEST_ASSERT_TRUE(intIn(text, lo, hi, value));
    TEST_ASSERT_TRUE(value == hi);
    ++text[strlen(text) - 1];                              // ...7 -> ...8, for 32 and for 64 bits
    rejectInt(text, lo, hi);
    snprintf(text, sizeof text, "%ld.0", lo);
    TEST_ASSERT_TRUE(intIn(text, lo, hi, value));
    TEST_ASSERT_TRUE(value == lo);
    ++text[strlen(text) - 3];                              // ...8.0 -> ...9.0
    rejectInt(text, lo, hi);
    // Neighbours a double cannot tell apart (64-bit long only).
    snprintf(text, sizeof text, "%ld", hi - 1);
    TEST_ASSERT_TRUE(intIn(text, lo, hi, value));
    TEST_ASSERT_TRUE(value == hi - 1);
    snprintf(text, sizeof text, "%ld", hi);
    rejectInt(text, lo, hi - 1);
    TEST_ASSERT_TRUE(intIn("2147483647", lo, hi, value));
    TEST_ASSERT_EQUAL(2147483647L, value);
    TEST_ASSERT_TRUE(intIn("-2147483648", lo, hi, value));
    TEST_ASSERT_EQUAL(-2147483647L - 1, value);
}
void test_numbers_do_not_depend_on_the_locale() {
    // In a locale with a decimal comma strtod() stops at the point: "22.5" would become 22.
    const char* const candidates[] = {"de_DE.UTF-8", "de_DE", "German_Germany.1252", "German", "fr_FR.UTF-8", "French"};
    const char* chosen = nullptr;
    for (const char* name : candidates) {
        if (setlocale(LC_NUMERIC, name) != nullptr && localeconv()->decimal_point[0] == ',') {
            chosen = name;
            break;
        }
    }
    if (chosen == nullptr) {
        setlocale(LC_NUMERIC, "C");
        TEST_IGNORE_MESSAGE("no locale with a decimal comma on this host");
    }
    double value = 77;
    const bool parsed = hakit::parseNumber(reinterpret_cast<const uint8_t*>("22.5"), 4, value);
    long whole = 77;
    const bool parsedInt = intIn("50.5", 0, 100, whole);
    setlocale(LC_NUMERIC, "C");
    // Either the right value or a refusal; never a silently truncated number.
    TEST_ASSERT_TRUE(!parsed || value == 22.5);
    TEST_ASSERT_TRUE(parsed || value == 77);
    TEST_ASSERT_FALSE(parsedInt);
}

// --- parseOption --------------------------------------------------------------------------
void test_option_index() {
    TEST_ASSERT_EQUAL(0, option("slow"));
    TEST_ASSERT_EQUAL(1, option("fast"));
}
void test_option_is_case_sensitive() { TEST_ASSERT_EQUAL(-1, option("Fast")); }
void test_option_rejects_empty() { TEST_ASSERT_EQUAL(-1, option("")); }
void test_option_rejects_prefix_and_longer() {
    TEST_ASSERT_EQUAL(-1, option("fas"));
    TEST_ASSERT_EQUAL(-1, option("faster"));
}
void test_option_rejects_embedded_nul_and_null_arguments() {
    TEST_ASSERT_EQUAL(-1, hakit::parseOption(bytes("fast\0"), 5, kOptions, 2));
    TEST_ASSERT_EQUAL(-1, hakit::parseOption(nullptr, 0, kOptions, 2));
    TEST_ASSERT_EQUAL(-1, hakit::parseOption(bytes("fast"), 4, nullptr, 0));
    TEST_ASSERT_EQUAL(-1, hakit::parseOption(bytes("fast"), 4, kOptions, 0));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_payload_equals_exact);
    RUN_TEST(test_payload_equals_rejects_longer);
    RUN_TEST(test_payload_equals_rejects_shorter);
    RUN_TEST(test_payload_equals_empty_matches_only_empty);
    RUN_TEST(test_payload_equals_does_not_stop_at_nul);
    RUN_TEST(test_on_off_accepts_ON);
    RUN_TEST(test_on_off_accepts_OFF);
    RUN_TEST(test_on_off_rejects_lower_case);
    RUN_TEST(test_on_off_rejects_digit);
    RUN_TEST(test_on_off_rejects_trailing_space);
    RUN_TEST(test_on_off_rejects_empty);
    RUN_TEST(test_on_off_rejects_longer_word);
    RUN_TEST(test_on_off_rejects_embedded_nul);
    RUN_TEST(test_on_off_rejects_null_payload);
    RUN_TEST(test_number_zero);
    RUN_TEST(test_number_negative_fraction);
    RUN_TEST(test_number_31_chars_is_accepted);
    RUN_TEST(test_number_rejects_exponent);
    RUN_TEST(test_number_rejects_trailing_text);
    RUN_TEST(test_number_rejects_leading_space);
    RUN_TEST(test_number_rejects_empty);
    RUN_TEST(test_number_rejects_nan);
    RUN_TEST(test_number_rejects_inf);
    RUN_TEST(test_number_rejects_32_digits);
    RUN_TEST(test_number_rejects_trailing_dot);
    RUN_TEST(test_number_rejects_leading_dot);
    RUN_TEST(test_number_rejects_sign_only_plus_and_hex);
    RUN_TEST(test_number_rejects_embedded_nul);
    RUN_TEST(test_number_rejects_null_payload);
    RUN_TEST(test_number_reads_only_length_bytes);
    RUN_TEST(test_int_plain);
    RUN_TEST(test_int_with_zero_fraction);
    RUN_TEST(test_int_upper_and_lower_bound_are_inside);
    RUN_TEST(test_int_rejects_above_range_instead_of_clamping);
    RUN_TEST(test_int_rejects_below_range);
    RUN_TEST(test_int_rejects_fraction);
    RUN_TEST(test_int_rejects_text);
    RUN_TEST(test_int_rejects_huge_values_without_overflow);
    RUN_TEST(test_int_128_point_0_is_128_when_the_range_allows_it);
    RUN_TEST(test_int_rejects_a_fraction_too_small_for_a_double);
    RUN_TEST(test_int_full_long_range_does_not_overflow);
    RUN_TEST(test_numbers_do_not_depend_on_the_locale);
    RUN_TEST(test_option_index);
    RUN_TEST(test_option_is_case_sensitive);
    RUN_TEST(test_option_rejects_empty);
    RUN_TEST(test_option_rejects_prefix_and_longer);
    RUN_TEST(test_option_rejects_embedded_nul_and_null_arguments);
    return UNITY_END();
}
