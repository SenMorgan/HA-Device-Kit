// Layer 2: the example's device logic on the fakes, from boot to command handling.

#include <math.h>

#include <memory>
#include <string>

#include <unity.h>

#include <hakit/pubsubclient_port.h>
#include <hakit/testing/fake_broker.h>
#include <hakit/testing/fake_clock.h>
#include <hakit/testing/fake_pubsubclient.h>
#include <hakit/testing/golden.h>

#include "app.h"

using hakit::testing::FakeBroker;
using hakit::testing::FakeClock;
using hakit::testing::FakePubSubClient;
using hakit::testing::FakeSocket;

namespace {

typedef hakit::PubSubClientPort<FakePubSubClient, FakeSocket> Port;
typedef hakit::MqttLink<Port> Link;

const char* const kSubscriptions[] = {HA_SUB_COMMANDS};

// The world outlives a reset ...
struct World {
    FakeClock clock;
    FakeBroker broker;
};

// ... the device does not: everything in here is RAM.
struct Device {
    World& world;
    FakeSocket sock;
    FakePubSubClient mqtt{world.broker, world.clock, sock};
    Port port{mqtt, sock};
    hakit::DiscoverySource source = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kDiscoveryPayload,
                                                               sizeof kDiscoveryPayload - 1, "0123456789ab");
    hakit::LinkConfig config;
    std::unique_ptr<Link> link;
    std::unique_ptr<App<Link>> app;
    uint32_t bootedAt;

    explicit Device(World& w) : world(w), bootedAt(w.clock.now()) {
        config.connect.clientId = HAKIT_SLUG;
        config.connect.willTopic = HA_TOPIC_AVAILABILITY;
        config.connect.willPayload = HA_PAYLOAD_OFFLINE;
        config.subscriptions = kSubscriptions;
        config.subscriptionCount = 1;
        config.discovery = &source;
        link.reset(new Link(port, config));
        app.reset(new App<Link>(*link, "power_on"));
        mqtt.setCallback([this](char* topic, uint8_t* payload, size_t length) { link->onMessage(topic, payload, length); });
        app->setTemperature(22.0f);
        app->setRssi(-61);
    }

    void run(uint32_t ms) {
        const uint32_t start = world.clock.now();
        while (world.clock.now() - start < ms) {
            app->setUptime((world.clock.now() - bootedAt) / 1000);
            app->loop(world.clock.now(), true);
            world.clock.advance(10);
        }
    }
};

const char* kState = "mains-minimal/state";
const char* kRelayState = "mains-minimal/relay/state";
const char* kRelaySet = "mains-minimal/relay/set";

// The retained payload, or a marker when nothing is retained: an assertion fails, not the test binary.
const char* retainedText(const World& w, const char* topic) {
    const std::string* payload = w.broker.retained(topic);
    return payload == nullptr ? "<not retained>" : payload->c_str();
}

int count(const World& w, const char* topic) { return static_cast<int>(w.broker.count(topic)); }

}  // namespace

void setUp() {}
void tearDown() {}

void test_boot_publishes_control_state_then_json_after_10_s() {
    World w;
    Device d(w);
    d.run(9990);
    TEST_ASSERT_NOT_NULL(w.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL_STRING("online", retainedText(w, HA_TOPIC_AVAILABILITY));
    TEST_ASSERT_EQUAL(1, count(w, kRelayState));
    TEST_ASSERT_NOT_NULL(w.broker.last(kRelayState));
    TEST_ASSERT_EQUAL_STRING("OFF", w.broker.last(kRelayState)->payload.c_str());
    TEST_ASSERT_TRUE(w.broker.last(kRelayState)->retained);
    TEST_ASSERT_EQUAL_STRING("OFF", retainedText(w, kRelayState));
    TEST_ASSERT_EQUAL(0, count(w, kState));       // not before Home Assistant has processed the discovery
    d.run(100);
    TEST_ASSERT_EQUAL(1, count(w, kState));
    TEST_ASSERT_EQUAL_STRING("{\"rssi\":-61,\"restart_reason\":\"power_on\",\"uptime\":10,\"temperature\":22.0}",
                             w.broker.last(kState)->payload.c_str());
    TEST_ASSERT_FALSE(w.broker.last(kState)->retained);
    // Order on the wire: discovery, online, control state, ... JSON.
    TEST_ASSERT_EQUAL_STRING(HA_TOPIC_DISCOVERY, w.broker.log[0].topic.c_str());
    TEST_ASSERT_EQUAL_STRING(HA_TOPIC_AVAILABILITY, w.broker.log[1].topic.c_str());
    TEST_ASSERT_EQUAL_STRING(kRelayState, w.broker.log[2].topic.c_str());
    TEST_ASSERT_EQUAL_STRING(kState, w.broker.log[3].topic.c_str());
}

void test_valid_command_changes_relay_and_publishes_state() {
    World w;
    Device d(w);
    d.run(100);
    TEST_ASSERT_FALSE(d.app->relay());
    w.broker.publishFrom(kRelaySet, "ON");
    d.run(50);
    TEST_ASSERT_TRUE(d.app->relay());
    TEST_ASSERT_EQUAL_STRING("ON", retainedText(w, kRelayState));
    w.broker.publishFrom(kRelaySet, "OFF");
    d.run(50);
    TEST_ASSERT_FALSE(d.app->relay());
    TEST_ASSERT_EQUAL_STRING("OFF", retainedText(w, kRelayState));
    TEST_ASSERT_EQUAL(3, count(w, kRelayState));
}

// Review gap: the subscription is a wildcard, so the device also hears topics it does not handle.
void test_command_on_another_topic_is_ignored() {
    World w;
    Device d(w);
    d.run(100);
    const int before = count(w, kRelayState);
    w.broker.publishFrom("mains-minimal/other/set", "ON");
    w.broker.publishFrom("mains-minimal/relay2/set", "ON");
    d.run(100);
    TEST_ASSERT_FALSE(d.app->relay());
    TEST_ASSERT_EQUAL(before, count(w, kRelayState));             // and nothing is reported either
    w.broker.publishFrom(kRelaySet, "ON");
    d.run(50);
    TEST_ASSERT_TRUE(d.app->relay());
}

void test_invalid_command_is_ignored_but_state_is_republished() {
    World w;
    Device d(w);
    d.run(100);
    const char* const bad[] = {"on", "1", "", "ON ", "TOGGLE"};
    int expected = 1;
    for (const char* payload : bad) {
        w.broker.publishFrom(kRelaySet, payload);
        d.run(50);
        TEST_ASSERT_FALSE(d.app->relay());
        TEST_ASSERT_EQUAL(++expected, count(w, kRelayState));
        TEST_ASSERT_EQUAL_STRING("OFF", w.broker.last(kRelayState)->payload.c_str());
    }
    w.broker.publishFrom(kRelaySet, std::string("ON\0", 3));     // a NUL inside the payload
    d.run(50);
    TEST_ASSERT_FALSE(d.app->relay());
}

void test_json_is_published_on_change_and_every_5_min() {
    World w;
    Device d(w);
    d.run(11000);
    TEST_ASSERT_EQUAL(1, count(w, kState));
    d.app->setTemperature(22.1f);                 // below the threshold
    d.run(1000);
    TEST_ASSERT_EQUAL(1, count(w, kState));
    d.app->setTemperature(22.5f);
    const uint32_t changedAt = w.clock.now();
    d.run(1000);
    TEST_ASSERT_EQUAL(2, count(w, kState));
    TEST_ASSERT_TRUE(w.broker.last(kState)->payload.find("\"temperature\":22.5") != std::string::npos);
    d.run(298000);                                // 299 s after the change
    TEST_ASSERT_EQUAL(2, count(w, kState));
    d.run(1010);
    TEST_ASSERT_EQUAL(3, count(w, kState));       // the heartbeat
    (void)changedAt;
    // Home Assistant restarted: everything again, 0-5 s later.
    w.broker.publishFrom("homeassistant/status", "online");
    d.run(5100);
    TEST_ASSERT_EQUAL(4, count(w, kState));
}

void test_failed_json_publish_is_retried() {
    World w;
    Device d(w);
    d.run(9990);
    d.mqtt.failPublishes = 1;
    d.run(20);                                    // StatesDue: the publish fails, the connection is closed
    TEST_ASSERT_EQUAL(0, count(w, kState));
    TEST_ASSERT_EQUAL_STRING("offline", retainedText(w, HA_TOPIC_AVAILABILITY));
    d.run(5100);                                  // the reconnect pause
    TEST_ASSERT_EQUAL(0, count(w, kState));
    TEST_ASSERT_EQUAL_STRING("online", retainedText(w, HA_TOPIC_AVAILABILITY));
    d.run(10100);                                 // discovery again, then the states
    TEST_ASSERT_EQUAL(1, count(w, kState));
    d.run(60000);
    TEST_ASSERT_EQUAL(1, count(w, kState));
    // The same for the retained control state.
    d.mqtt.failPublishes = 1;
    w.broker.publishFrom(kRelaySet, "ON");
    d.run(100);
    TEST_ASSERT_TRUE(d.app->relay());
    TEST_ASSERT_EQUAL_STRING("OFF", retainedText(w, kRelayState));
    d.run(6000);
    TEST_ASSERT_EQUAL_STRING("ON", retainedText(w, kRelayState));
    TEST_ASSERT_EQUAL(0, w.broker.violations);
}

void test_nan_temperature_is_null() {
    World w;
    Device d(w);
    d.app->setTemperature(NAN);
    d.run(10100);
    TEST_ASSERT_EQUAL(1, count(w, kState));
    TEST_ASSERT_TRUE(w.broker.last(kState)->payload.find("\"temperature\":null") != std::string::npos);
    d.app->setTemperature(21.0f);                 // the sensor is back: published at once
    d.run(50);
    TEST_ASSERT_EQUAL(2, count(w, kState));
}

void test_reset_keeps_nothing_in_ram() {
    World w;
    std::unique_ptr<Device> d(new Device(w));
    d->run(100);
    w.broker.publishFrom(kRelaySet, "ON");
    d->run(11000);
    TEST_ASSERT_TRUE(d->app->relay());
    TEST_ASSERT_EQUAL_STRING("ON", retainedText(w, kRelayState));
    w.broker.clearLog();

    const int session = d->mqtt.session();
    d.reset();                                    // the watchdog bites
    w.broker.disconnect(session, false);          // the broker notices: the will
    TEST_ASSERT_EQUAL_STRING("offline", retainedText(w, HA_TOPIC_AVAILABILITY));

    d.reset(new Device(w));
    d->run(10100);
    TEST_ASSERT_FALSE(d->app->relay());           // this example does not persist the relay
    TEST_ASSERT_EQUAL_STRING("online", retainedText(w, HA_TOPIC_AVAILABILITY));
    TEST_ASSERT_EQUAL_STRING("OFF", retainedText(w, kRelayState));
    TEST_ASSERT_EQUAL(1, count(w, HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL(1, count(w, kState));
    TEST_ASSERT_TRUE(w.broker.last(kState)->payload.find("\"uptime\":10,") != std::string::npos);
}

// The contract tests feed this file to Home Assistant, so it must be what the firmware sends.
void test_discovery_matches_golden() {
    TEST_ASSERT_TRUE(hakit::testing::matchesGolden("examples/mains_minimal/contract/discovery.json", kDiscoveryPayload,
                                                   sizeof(kDiscoveryPayload) - 1));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_discovery_matches_golden);
    RUN_TEST(test_boot_publishes_control_state_then_json_after_10_s);
    RUN_TEST(test_valid_command_changes_relay_and_publishes_state);
    RUN_TEST(test_command_on_another_topic_is_ignored);
    RUN_TEST(test_invalid_command_is_ignored_but_state_is_republished);
    RUN_TEST(test_json_is_published_on_change_and_every_5_min);
    RUN_TEST(test_failed_json_publish_is_retried);
    RUN_TEST(test_nan_temperature_is_null);
    RUN_TEST(test_reset_keeps_nothing_in_ram);
    return UNITY_END();
}
