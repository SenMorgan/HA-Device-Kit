// Layer 2: one wake-up of a class B device, written as the linear function a battery firmware is.
// The discovery gate lives in RTC memory; the sentinel that ends the wait for retained commands is
// project code and shown here only as the pattern.

#define HAKIT_SLUG           "dev"
#define HAKIT_DEVICE_ID      "dev"
#define HAKIT_DEVICE_CLASS   'B'
#define HAKIT_FW_VERSION     "1.0.0"
#define HAKIT_REPO_URL       "https://example.invalid/dev"
#define HAKIT_EXPIRE_AFTER_S 1860

#include <string>
#include <vector>

#include <unity.h>

#include <hakit/discovery.h>
#include <hakit/discovery_macros.h>
#include <hakit/discovery_schedule.h>
#include <hakit/json_state.h>
#include <hakit/persist.h>
#include <hakit/testing/fake_broker.h>
#include <hakit/testing/fake_clock.h>
#include <hakit/testing/fake_pubsubclient.h>
#include <hakit/testing/fake_storage.h>

HAKIT_DISCOVERY(kPayload,
    HA_BEGIN("Dev", "Maker", "Model", "rev1")
    HA_SENSOR(water_temperature, HA_MEASUREMENT("temperature", "°C", 1))
    HA_SWITCH(light, HA_NAME("Light"))
    HA_END);

using hakit::testing::FakeBroker;
using hakit::testing::FakeClock;
using hakit::testing::FakePubSubClient;
using hakit::testing::FakeRtc;
using hakit::testing::FakeSocket;

namespace {

struct RtcState {
    uint32_t discoveryCrc;
    uint32_t secondsSincePublish;
};
const uint32_t kMagic = 0x52544331;
const uint16_t kVersion = 1;

struct World {
    FakeClock clock;
    FakeBroker broker;
    FakeRtc rtc;
    int failDiscoveryAfterBytes = -1;
    std::vector<std::string> commands;             // "topic=payload", in the order received
};

// Returns true when the state document was published.
bool wake(World& w, uint32_t sleptSeconds, const char* serial = "0123456789ab") {
    FakeSocket sock;
    FakePubSubClient mqtt(w.broker, w.clock, sock);
    mqtt.failWriteAfterBytes = w.failDiscoveryAfterBytes;
    bool synced = false;
    mqtt.setCallback([&](char* topic, uint8_t* payload, size_t length) {
        if (std::string(topic) == "dev/sync/set") synced = true;
        w.commands.push_back(std::string(topic) + "=" + std::string(reinterpret_cast<const char*>(payload), length));
    });

    RtcState rtc = {0, 0};
    const bool rtcValid = hakit::loadBlob(w.rtc, kMagic, kVersion, rtc) == hakit::LoadResult::Ok;
    if (rtcValid) rtc.secondsSincePublish += sleptSeconds;

    if (!mqtt.connect(HAKIT_SLUG, "dev", "secret")) return false;         // no will: class B has no availability

    const hakit::DiscoverySource source = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kPayload, sizeof kPayload - 1, serial);
    const uint32_t crc = hakit::discoveryCrc(source);
    if (hakit::discoveryNeeded(rtcValid, rtc.discoveryCrc, crc, rtc.secondsSincePublish)) {
        if (!hakit::publishDiscovery(mqtt, sock, source)) return false;   // the socket is closed; try on the next wake-up
        rtc.discoveryCrc = crc;                                           // only after success
        rtc.secondsSincePublish = 0;
    }

    // Retained commands, then our own sentinel: when it comes back, everything retained has arrived.
    mqtt.subscribe(HA_SUB_COMMANDS);
    mqtt.publish("dev/sync/set", "1");
    for (int i = 0; i < 50 && !synced; ++i) mqtt.loop();

    char buffer[128];
    hakit::JsonState state(buffer, sizeof buffer);
    state.integer("rssi", -70).str("restart_reason", "deep_sleep").uinteger("awake_ms", 800).num("water_temperature", 21.5f, 1);
    const bool published = state.finish() && mqtt.publish(HA_TOPIC_STATE, state.c_str());

    (void)hakit::saveBlob(w.rtc, kMagic, kVersion, rtc);
    mqtt.disconnect();
    return published;
}

int count(const World& w, const char* topic) { return static_cast<int>(w.broker.count(topic)); }

}  // namespace

void setUp() {}
void tearDown() {}

void test_cold_boot_publishes_discovery_then_state() {
    World w;
    TEST_ASSERT_TRUE(wake(w, 0));
    TEST_ASSERT_EQUAL_STRING(HA_TOPIC_DISCOVERY, w.broker.log[0].topic.c_str());
    TEST_ASSERT_TRUE(w.broker.log[0].retained);
    TEST_ASSERT_EQUAL_STRING("dev/state", w.broker.log.back().topic.c_str());
    TEST_ASSERT_FALSE(w.broker.log.back().retained);
    TEST_ASSERT_EQUAL_STRING("{\"rssi\":-70,\"restart_reason\":\"deep_sleep\",\"awake_ms\":800,\"water_temperature\":21.5}",
                             w.broker.log.back().payload.c_str());
    TEST_ASSERT_EQUAL(0, w.broker.violations);
}

void test_next_wake_skips_discovery() {
    World w;
    wake(w, 0);
    for (int i = 0; i < 10; ++i) TEST_ASSERT_TRUE(wake(w, 900));
    TEST_ASSERT_EQUAL(1, count(w, HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL(11, count(w, "dev/state"));
}

void test_changed_payload_republishes() {
    World w;
    wake(w, 0);
    wake(w, 900, "ffffffffffff");                  // another serial: the CRC differs
    TEST_ASSERT_EQUAL(2, count(w, HA_TOPIC_DISCOVERY));
    wake(w, 900, "ffffffffffff");
    TEST_ASSERT_EQUAL(2, count(w, HA_TOPIC_DISCOVERY));
}

void test_daily_refresh() {
    World w;
    wake(w, 0);
    for (int i = 0; i < 95; ++i) wake(w, 900);     // 85500 s
    TEST_ASSERT_EQUAL(1, count(w, HA_TOPIC_DISCOVERY));
    wake(w, 900);                                  // 86400 s
    TEST_ASSERT_EQUAL(2, count(w, HA_TOPIC_DISCOVERY));
    wake(w, 900);
    TEST_ASSERT_EQUAL(2, count(w, HA_TOPIC_DISCOVERY));
}

void test_failed_discovery_is_retried_next_wake() {
    World w;
    w.failDiscoveryAfterBytes = 200;
    TEST_ASSERT_FALSE(wake(w, 0));
    TEST_ASSERT_NULL(w.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL(0, count(w, "dev/state"));   // no state for a device Home Assistant does not know
    TEST_ASSERT_EQUAL(0, w.broker.violations);
    w.failDiscoveryAfterBytes = -1;
    TEST_ASSERT_TRUE(wake(w, 900));
    TEST_ASSERT_NOT_NULL(w.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL(1, count(w, "dev/state"));
    // The same when it is a refresh that fails: the CRC is not stored, so the next wake-up retries.
    wake(w, 900, "ffffffffffff");
    w.broker.clearLog();
    w.failDiscoveryAfterBytes = 200;
    TEST_ASSERT_FALSE(wake(w, 900, "aaaaaaaaaaaa"));
    w.failDiscoveryAfterBytes = -1;
    TEST_ASSERT_TRUE(wake(w, 900, "aaaaaaaaaaaa"));
    TEST_ASSERT_EQUAL(1, count(w, HA_TOPIC_DISCOVERY));
}

void test_power_loss_republishes() {
    World w;
    wake(w, 0);
    wake(w, 900);
    w.rtc.powerLoss();                             // the battery was changed
    wake(w, 900);
    TEST_ASSERT_EQUAL(2, count(w, HA_TOPIC_DISCOVERY));
}

void test_retained_command_arrives_before_the_sentinel_echo() {
    World w;
    w.broker.setRetained("dev/light/set", "ON");
    wake(w, 0);
    TEST_ASSERT_EQUAL(2, static_cast<int>(w.commands.size()));
    TEST_ASSERT_EQUAL_STRING("dev/light/set=ON", w.commands[0].c_str());
    TEST_ASSERT_EQUAL_STRING("dev/sync/set=1", w.commands[1].c_str());
    TEST_ASSERT_NOT_NULL(w.broker.retained("dev/light/set"));        // idempotent: it stays retained
    TEST_ASSERT_NULL(w.broker.retained("dev/sync/set"));             // the sentinel is not retained
}

void test_clean_disconnect_publishes_no_will_and_no_availability() {
    World w;
    wake(w, 0);
    wake(w, 900);
    TEST_ASSERT_EQUAL(0, count(w, "dev/availability"));
    TEST_ASSERT_NULL(w.broker.retained("dev/availability"));
    TEST_ASSERT_EQUAL(-1, w.broker.sessionOf("dev"));                // nothing stays connected
    TEST_ASSERT_TRUE(std::string(kPayload).find("avty_t") == std::string::npos);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_cold_boot_publishes_discovery_then_state);
    RUN_TEST(test_next_wake_skips_discovery);
    RUN_TEST(test_changed_payload_republishes);
    RUN_TEST(test_daily_refresh);
    RUN_TEST(test_failed_discovery_is_retried_next_wake);
    RUN_TEST(test_power_loss_republishes);
    RUN_TEST(test_retained_command_arrives_before_the_sentinel_echo);
    RUN_TEST(test_clean_disconnect_publishes_no_will_and_no_availability);
    return UNITY_END();
}
