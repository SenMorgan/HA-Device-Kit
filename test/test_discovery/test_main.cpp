// Layer 1: the discovery macros, the payload source and the streamed publish
// (Review Focus 2: a write cut in the middle never leaves a partial retained config).

#define HAKIT_SLUG          "smart-blinds"
#define HAKIT_DEVICE_ID     "smart_blinds"
#define HAKIT_DEVICE_CLASS  'M'
#define HAKIT_FW_VERSION    "2.0.0"
#define HAKIT_REPO_URL      "https://github.com/SenMorgan/Smart-Blinds"

#include <string.h>

#include <string>

#include <unity.h>

#include <hakit/config_check.h>
#include <hakit/discovery.h>
#include <hakit/discovery_macros.h>
#include <hakit/testing/fake_broker.h>
#include <hakit/testing/fake_clock.h>
#include <hakit/testing/fake_pubsubclient.h>
#include <hakit/testing/golden.h>

#include "class_b.h"

HAKIT_CHECK_IDS();
HAKIT_DISCOVERY(kM,
    HA_BEGIN("Smart Blinds", "SenMorgan (DIY)", "D1 mini + A4988", "rev1")
    HA_SENSOR(temperature, HA_MEASUREMENT("temperature", "°C", 1))
    HA_SENSOR(driver_status, HA_NAME("Driver status") HA_ENUM(R"("ok","overheated","stalled")") HA_DIAGNOSTIC)
    HA_SWITCH(child_lock, HA_NAME("Child lock") HA_CONFIG)
    HA_COVER(HA_NAME_NULL HA_DEV_CLA("blind"))
    HA_EVENT(button_up, R"("press","long_press")", HA_NAME("Up button") HA_DEV_CLA("button"))
    HA_NUMBER(speed, 1, 10, 1, HA_CONFIG)
    HA_BUTTON(restart, HA_DEV_CLA("restart") HA_CONFIG)
    HA_BINARY_SENSOR(window, HA_DEV_CLA("window"))
    HA_REMOVED("sensor", old_value)
    HA_END);

using hakit::testing::FakeBroker;
using hakit::testing::FakeClock;
using hakit::testing::FakePubSubClient;
using hakit::testing::FakeSocket;

namespace {

const size_t kMLength = sizeof kM - 1;

std::string readAll(const hakit::DiscoverySource& source, size_t step) {
    std::string all;
    uint8_t buffer[64];
    size_t n;
    while ((n = hakit::readDiscovery(source, all.size(), buffer, step)) > 0) all.append(reinterpret_cast<const char*>(buffer), n);
    return all;
}

struct Rig {
    FakeClock clock;
    FakeBroker broker;
    FakeSocket sock;
    FakePubSubClient mqtt{broker, clock, sock};
    hakit::DiscoverySource src = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123456789ab");
    Rig() { mqtt.connect("smart-blinds", nullptr, nullptr); }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_class_m_payload_matches_expected_file() {
    TEST_ASSERT_TRUE(hakit::testing::matchesGolden("test/test_discovery/expected_m.json", kM, kMLength));
}

void test_class_b_payload_matches_expected_file() {
    TEST_ASSERT_TRUE(hakit::testing::matchesGolden("test/test_discovery/expected_b.json", classBPayload(), classBLength()));
}

void test_topic_macros() {
    TEST_ASSERT_EQUAL_STRING("homeassistant/device/smart_blinds/config", HA_TOPIC_DISCOVERY);
    TEST_ASSERT_EQUAL_STRING("homeassistant/status", HA_TOPIC_HA_STATUS);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/state", HA_TOPIC_STATE);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/availability", HA_TOPIC_AVAILABILITY);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/child_lock/set", HA_TOPIC_SET(child_lock));
    TEST_ASSERT_EQUAL_STRING("smart-blinds/child_lock/state", HA_TOPIC_CONTROL_STATE(child_lock));
    TEST_ASSERT_EQUAL_STRING("smart-blinds/button_up/event", HA_TOPIC_EVENT(button_up));
    TEST_ASSERT_EQUAL_STRING("smart-blinds/cover/set", HA_TOPIC_COVER_SET);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/cover/position/set", HA_TOPIC_COVER_POSITION_SET);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/cover/position", HA_TOPIC_COVER_POSITION);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/cover/state", HA_TOPIC_COVER_STATE);
    TEST_ASSERT_EQUAL_STRING("smart-blinds/+/set", HA_SUB_COMMANDS);
    TEST_ASSERT_EQUAL_STRING("online", HA_PAYLOAD_ONLINE);
    TEST_ASSERT_EQUAL_STRING("offline", HA_PAYLOAD_OFFLINE);
    TEST_ASSERT_EQUAL_STRING("{\"event_type\":\"press\"}", HA_EVENT_PRESS);
    TEST_ASSERT_EQUAL_STRING("homeassistant/device/pool_thermometer/config", classBDiscoveryTopic());
    TEST_ASSERT_EQUAL_STRING("pool-thermometer/light/set", classBLightSetTopic());
}

void test_class_b_has_no_availability_and_retained_commands() {
    const std::string b(classBPayload(), classBLength());
    TEST_ASSERT_TRUE(b.find("avty_t") == std::string::npos);
    TEST_ASSERT_TRUE(b.find("\"uptime\"") == std::string::npos);
    TEST_ASSERT_TRUE(b.find("\"light\":{\"p\":\"switch\"") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("/light/state\",\"ret\":true,\"opt\":true") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("\"exp_aft\":1860") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("\"exp_aft\":900") == std::string::npos);
    // Class M: availability, no retained commands.
    const std::string m(kM, kMLength);
    TEST_ASSERT_TRUE(m.find("\"avty_t\":\"smart-blinds/availability\"") != std::string::npos);
    TEST_ASSERT_TRUE(m.find("\"ret\"") == std::string::npos);
    TEST_ASSERT_TRUE(m.find("\"awake_ms\"") == std::string::npos);
}

void test_object_id_override() {
    const std::string b(classBPayload(), classBLength());
    TEST_ASSERT_TRUE(b.find("\"uniq_id\":\"pool_thermometer_water_temperature\",\"def_ent_id\":\"sensor.pool_monitor_upper_water_temperature\"") != std::string::npos);
    // The diagnostics emitted by HA_BEGIN follow HA_OID_<key> as well.
    TEST_ASSERT_TRUE(b.find("\"uniq_id\":\"pool_thermometer_rssi\",\"def_ent_id\":\"sensor.pool_monitor_rssi\"") != std::string::npos);
    // No override: the default object id.
    TEST_ASSERT_TRUE(b.find("\"def_ent_id\":\"switch.pool_thermometer_light\"") != std::string::npos);
}

void test_serial_slot_is_found_and_replaced() {
    auto s = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123456789ab");
    TEST_ASSERT_TRUE(s.serialOffset != hakit::kNoSerial);
    TEST_ASSERT_EQUAL(kMLength, s.length);
    const std::string all = readAll(s, 7);
    TEST_ASSERT_EQUAL(kMLength, all.size());
    TEST_ASSERT_TRUE(all.find("\"sn\":\"0123456789ab\"") != std::string::npos);
    TEST_ASSERT_TRUE(all.find('#') == std::string::npos);
    // Everything outside the slot is untouched.
    std::string original(kM, kMLength);
    original.replace(s.serialOffset, hakit::kSerialLength, "0123456789ab");
    TEST_ASSERT_TRUE(original == all);

    // Without a serial, or with one of the wrong length, the slot stays as it is.
    auto none = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, nullptr);
    TEST_ASSERT_TRUE(none.serialOffset == hakit::kNoSerial);
    TEST_ASSERT_TRUE(readAll(none, 64) == std::string(kM, kMLength));
    auto bad = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123");
    TEST_ASSERT_TRUE(bad.serialOffset == hakit::kNoSerial);
    TEST_ASSERT_TRUE(readAll(bad, 64) == std::string(kM, kMLength));
}

void test_read_at_any_offset_equals_the_whole() {
    const auto s = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123456789ab");
    const std::string whole = readAll(s, 64);
    const size_t sizes[] = {1, 5, 64};
    for (size_t maxLen : sizes) {
        for (size_t offset = 0; offset <= kMLength; ++offset) {
            uint8_t buffer[64];
            memset(buffer, 0xEE, sizeof buffer);
            const size_t n = hakit::readDiscovery(s, offset, buffer, maxLen);
            const size_t expected = kMLength - offset < maxLen ? kMLength - offset : maxLen;
            if (n != expected || memcmp(buffer, whole.data() + offset, n) != 0) {
                TEST_FAIL_MESSAGE("readDiscovery differs from the whole payload");
            }
            if (n < sizeof buffer && buffer[n] != 0xEE) TEST_FAIL_MESSAGE("readDiscovery wrote past its output");
        }
    }
    uint8_t buffer[4];
    TEST_ASSERT_EQUAL(0, hakit::readDiscovery(s, kMLength + 10, buffer, sizeof buffer));
}

void test_crc_changes_with_serial_and_with_topic_and_is_stable() {
    const auto a = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123456789ab");
    const auto same = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123456789ab");
    const auto otherSerial = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength, "0123456789ac");
    const auto otherTopic = hakit::makeDiscoverySource("homeassistant/device/other/config", kM, kMLength, "0123456789ab");
    const auto shorter = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kM, kMLength - 1, "0123456789ab");
    TEST_ASSERT_EQUAL_HEX32(hakit::discoveryCrc(a), hakit::discoveryCrc(same));
    TEST_ASSERT_TRUE(hakit::discoveryCrc(a) != hakit::discoveryCrc(otherSerial));
    TEST_ASSERT_TRUE(hakit::discoveryCrc(a) != hakit::discoveryCrc(otherTopic));
    TEST_ASSERT_TRUE(hakit::discoveryCrc(a) != hakit::discoveryCrc(shorter));
}

void test_streaming_publishes_once_retained() {
    Rig r;
    TEST_ASSERT_TRUE(hakit::publishDiscovery(r.mqtt, r.sock, r.src));
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.broker.log.size()));
    TEST_ASSERT_TRUE(r.broker.log[0].retained);
    TEST_ASSERT_NOT_NULL(r.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_TRUE(*r.broker.retained(HA_TOPIC_DISCOVERY) == readAll(r.src, 64));
    TEST_ASSERT_EQUAL(0, r.broker.violations);
    TEST_ASSERT_EQUAL(0, r.sock.stops);
    TEST_ASSERT_TRUE(r.mqtt.connected());
}

void test_short_write_stops_the_socket_and_stores_nothing() {
    Rig r;
    r.mqtt.failWriteAfterBytes = 300;
    TEST_ASSERT_FALSE(hakit::publishDiscovery(r.mqtt, r.sock, r.src));
    TEST_ASSERT_EQUAL(1, r.sock.stops);
    TEST_ASSERT_NULL(r.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL(0, r.broker.violations);
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.broker.log.size()));
}

void test_dead_link_returns_false_and_stops_the_socket_once() {
    Rig r;
    r.mqtt.linkDown = true;
    TEST_ASSERT_FALSE(hakit::publishDiscovery(r.mqtt, r.sock, r.src));
    TEST_ASSERT_EQUAL(1, r.sock.stops);
    TEST_ASSERT_NULL(r.broker.retained(HA_TOPIC_DISCOVERY));
}

void test_previous_retained_config_survives_a_failed_update() {
    Rig r;
    r.broker.setRetained(HA_TOPIC_DISCOVERY, "{\"old\":true}");
    const int cuts[] = {0, 1, 127, 128, 129, 1000};
    for (int cut : cuts) {
        if (!r.mqtt.connected()) r.mqtt.connect("smart-blinds", nullptr, nullptr);
        r.mqtt.failWriteAfterBytes = cut;
        TEST_ASSERT_FALSE(hakit::publishDiscovery(r.mqtt, r.sock, r.src));
        TEST_ASSERT_EQUAL_STRING("{\"old\":true}", r.broker.retained(HA_TOPIC_DISCOVERY)->c_str());
    }
    TEST_ASSERT_EQUAL(0, r.broker.violations);
    // A cut exactly at the end is not a failure: every byte was accepted.
    r.mqtt.connect("smart-blinds", nullptr, nullptr);
    r.mqtt.failWriteAfterBytes = static_cast<int>(kMLength);
    TEST_ASSERT_TRUE(hakit::publishDiscovery(r.mqtt, r.sock, r.src));
}

// The build-time shape check of HAKIT_DISCOVERY (the payloads above passed it, or this file
// would not compile).
#define WELL_FORMED(text) hakit::detail::discoveryIsWellFormed(text, sizeof(text) - 1)
static_assert(WELL_FORMED("{\"a\":[1,-2.5e3,true,false,null],\"b\":{\"c\":\"x \\\" y\"}}"), "valid JSON is accepted");
static_assert(!WELL_FORMED("{\"min\":(1)}"), "a number in parentheses");
static_assert(!WELL_FORMED("{\"min\":MIN_SPEED}"), "an unexpanded macro name");
static_assert(!WELL_FORMED("{\"name\":\"5\" pipe\"}"), "an unescaped quote");
static_assert(!WELL_FORMED("{\"a\":[1}"), "brackets that do not match");
static_assert(!WELL_FORMED("{\"a\":1}}"), "one brace too many");
static_assert(!WELL_FORMED("{\"a\":1},{\"b\":2}"), "two documents");
static_assert(!WELL_FORMED("{\"a\":\"x"), "an open string");
static_assert(!WELL_FORMED("[1]"), "not an object");
static_assert(!WELL_FORMED(""), "empty");

void test_shape_check_also_works_at_run_time() {
    TEST_ASSERT_TRUE(hakit::detail::discoveryIsWellFormed(kM, sizeof kM - 1));
    const char tab[] = "{\"a\":\"x\ty\"}";       // a control character inside a string
    TEST_ASSERT_FALSE(hakit::detail::discoveryIsWellFormed(tab, sizeof tab - 1));
    const char nested[] = "{\"a\":[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]}";             // deeper than the check follows
    TEST_ASSERT_FALSE(hakit::detail::discoveryIsWellFormed(nested, sizeof nested - 1));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_shape_check_also_works_at_run_time);
    RUN_TEST(test_class_m_payload_matches_expected_file);
    RUN_TEST(test_class_b_payload_matches_expected_file);
    RUN_TEST(test_topic_macros);
    RUN_TEST(test_class_b_has_no_availability_and_retained_commands);
    RUN_TEST(test_object_id_override);
    RUN_TEST(test_serial_slot_is_found_and_replaced);
    RUN_TEST(test_read_at_any_offset_equals_the_whole);
    RUN_TEST(test_crc_changes_with_serial_and_with_topic_and_is_stable);
    RUN_TEST(test_streaming_publishes_once_retained);
    RUN_TEST(test_short_write_stops_the_socket_and_stores_nothing);
    RUN_TEST(test_dead_link_returns_false_and_stops_the_socket_once);
    RUN_TEST(test_previous_retained_config_survives_a_failed_update);
    return UNITY_END();
}
