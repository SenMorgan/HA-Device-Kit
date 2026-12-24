// Layer 1: ids, build-time setting checks, CRC-32, version and the PROGMEM shim.

#include <stdio.h>
#include <string.h>

#include <unity.h>

#define HAKIT_SLUG "air-quality-station"
#define HAKIT_DEVICE_ID "air_quality_station"
#define WIFI_SSID "***"
#define MQTT_PORT 1883

#include <hakit.h>

// --- ids: checked by the compiler -------------------------------------------------------
static_assert(hakit::isSlug("air-quality-station"));
static_assert(hakit::isSlug("a"));
static_assert(hakit::isSlug("esp32-c3"));
static_assert(hakit::isSlug("a123456789012345678901234567890123456789"));    // 40 chars
static_assert(!hakit::isSlug("a1234567890123456789012345678901234567890"));  // 41 chars
static_assert(!hakit::isSlug("Air-Quality"));
static_assert(!hakit::isSlug("a--b"));
static_assert(!hakit::isSlug("-a"));
static_assert(!hakit::isSlug("a-"));
static_assert(!hakit::isSlug(""));
static_assert(!hakit::isSlug("a_b"));
static_assert(!hakit::isSlug("a/b"));
static_assert(!hakit::isSlug("a b"));
static_assert(!hakit::isSlug(nullptr));

static_assert(hakit::isDeviceIdOf("air_quality_station", "air-quality-station"));
static_assert(hakit::isDeviceIdOf("station", "station"));
static_assert(!hakit::isDeviceIdOf("air_quality", "air-quality-station"));
static_assert(!hakit::isDeviceIdOf("air_quality_station_2", "air-quality-station"));
static_assert(!hakit::isDeviceIdOf("air-quality-station", "air-quality-station"));
static_assert(!hakit::isDeviceIdOf("air_quality_statioN", "air-quality-station"));
static_assert(!hakit::isDeviceIdOf(nullptr, "a"));
static_assert(!hakit::isDeviceIdOf("a", nullptr));

static_assert(hakit::notEmpty("x") && !hakit::notEmpty(""));
static_assert(!hakit::notEmpty(nullptr));

// --- config_check: the passing side; the failing side is a compile error by design ------
HAKIT_CHECK_IDS();
HAKIT_REQUIRE_STRING(WIFI_SSID);
HAKIT_REQUIRE_NONZERO(MQTT_PORT);

// --- version -------------------------------------------------------------------------------
static_assert(HAKIT_VERSION_MAJOR == 1 && HAKIT_VERSION_MINOR == 0 && HAKIT_VERSION_PATCH == 0);

void setUp() {}
void tearDown() {}

void test_version_string_matches_the_numbers() {
    char expected[16];
    snprintf(expected, sizeof expected, "%d.%d.%d", HAKIT_VERSION_MAJOR, HAKIT_VERSION_MINOR,
             HAKIT_VERSION_PATCH);
    TEST_ASSERT_EQUAL_STRING(expected, HAKIT_VERSION);
}

void test_crc32_known_vector() {
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926, hakit::crc32((const uint8_t*)"123456789", 9));
}

void test_crc32_incremental() {
    uint32_t crc = 0xFFFFFFFF;
    crc = hakit::crc32Update(crc, (const uint8_t*)"1234", 4);
    crc = hakit::crc32Update(crc, (const uint8_t*)"56789", 5);
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926, hakit::crc32Final(crc));
}

void test_crc32_of_nothing_is_zero() {
    TEST_ASSERT_EQUAL_HEX32(0x00000000, hakit::crc32(nullptr, 0));
}

void test_crc32_byte_by_byte_equals_one_call() {
    uint8_t data[256];
    for (size_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)i;
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < sizeof data; ++i) crc = hakit::crc32Update(crc, &data[i], 1);
    TEST_ASSERT_EQUAL_HEX32(hakit::crc32(data, sizeof data), hakit::crc32Final(crc));
    TEST_ASSERT_EQUAL_HEX32(0x29058C73, hakit::crc32(data, sizeof data));   // zlib.crc32(bytes(range(256)))
}

void test_crc32_detects_a_single_changed_bit() {
    uint8_t a[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t b[4] = {0xFF, 0xFF, 0xFF, 0xFE};
    TEST_ASSERT_NOT_EQUAL(hakit::crc32(a, 4), hakit::crc32(b, 4));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFF, hakit::crc32(a, 4));    // erased flash word: a known value
}

void test_pgm_shim_reads_like_memory() {
    static const char text[] PROGMEM = "progmem";
    char copy[sizeof text];
    memcpy_P(copy, text, sizeof text);
    TEST_ASSERT_EQUAL_STRING("progmem", copy);
    TEST_ASSERT_EQUAL_UINT8('p', pgm_read_byte(text));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_version_string_matches_the_numbers);
    RUN_TEST(test_crc32_known_vector);
    RUN_TEST(test_crc32_incremental);
    RUN_TEST(test_crc32_of_nothing_is_zero);
    RUN_TEST(test_crc32_byte_by_byte_equals_one_call);
    RUN_TEST(test_crc32_detects_a_single_changed_bit);
    RUN_TEST(test_pgm_shim_reads_like_memory);
    return UNITY_END();
}
