// Layer 1: the class M connection manager on the fakes
// (Review Focus 1: rollover; Review Focus 2: a failed announce never reports "online").

#define HAKIT_SLUG          "dev"
#define HAKIT_DEVICE_ID     "dev"
#define HAKIT_DEVICE_CLASS  'M'
#define HAKIT_FW_VERSION    "1.0.0"
#define HAKIT_REPO_URL      "https://example.invalid/dev"

#include <string.h>

#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <unity.h>

#include <hakit/discovery.h>
#include <hakit/discovery_macros.h>
#include <hakit/json_state.h>
#include <hakit/mqtt_link.h>
#include <hakit/mqtt_port.h>
#include <hakit/pubsubclient_port.h>
#include <hakit/testing/fake_broker.h>
#include <hakit/testing/fake_clock.h>
#include <hakit/testing/fake_pubsubclient.h>

HAKIT_DISCOVERY(kPayload,
    HA_BEGIN("Dev", "Maker", "Model", "rev1")
    HA_SWITCH(relay, HA_NAME("Relay"))
    HA_COVER(HA_NAME_NULL)
    HA_END);

using hakit::LinkConfig;
using hakit::LinkEvent;
using hakit::PortState;
using hakit::testing::FakeBroker;
using hakit::testing::FakeClock;
using hakit::testing::FakePubSubClient;
using hakit::testing::FakeSocket;

namespace {

typedef hakit::PubSubClientPort<FakePubSubClient, FakeSocket> Port;
typedef hakit::MqttLink<Port> Link;

// The link keeps a reference to its config: a temporary must not compile.
static_assert(std::is_constructible<Link, Port&, const LinkConfig&>::value, "named config");
static_assert(!std::is_constructible<Link, Port&, LinkConfig>::value, "temporary config");

// publish(topic, char*, length), the habit from PubSubClient, would turn the length into retain = true.
template <class T, class = void> struct CanPublish : std::false_type {};
template <class T>
struct CanPublish<T, decltype(void(std::declval<Link&>().publish("t", std::declval<char*>(), std::declval<T>())))> : std::true_type {};
template <class T, class = void> struct CanPublishIfIdle : std::false_type {};
template <class T>
struct CanPublishIfIdle<T, decltype(void(std::declval<Link&>().publishIfIdle("t", std::declval<char*>(), std::declval<T>())))> : std::true_type {};
static_assert(CanPublish<bool>::value && CanPublish<const bool&>::value, "a bool is the retain flag");
static_assert(!CanPublish<size_t>::value && !CanPublish<int>::value && !CanPublish<unsigned int>::value, "a length is not");
static_assert(CanPublishIfIdle<bool>::value && CanPublishIfIdle<const bool&>::value, "a bool is the retain flag");
static_assert(!CanPublishIfIdle<size_t>::value && !CanPublishIfIdle<int>::value, "a length is not");

uint32_t fixedRandom(uint32_t limit) { return limit > 3200 ? 3200 : 0; }

const char* const kSubscriptions[] = {"dev/+/set", "dev/cover/position/set"};
const char* const kClear[] = {"dev/cover/set"};

struct Seen {
    uint32_t at;
    LinkEvent event;
    std::string topic;
    std::string payload;
};

LinkConfig makeConfig(const hakit::DiscoverySource* source) {
    LinkConfig config;
    config.connect.clientId = "dev";
    config.connect.user = "dev";
    config.connect.password = "***";
    config.connect.willTopic = HA_TOPIC_AVAILABILITY;
    config.connect.willPayload = HA_PAYLOAD_OFFLINE;
    config.subscriptions = kSubscriptions;
    config.subscriptionCount = 2;
    config.clearOnConnect = kClear;
    config.clearCount = 1;
    config.discovery = source;
    config.random = fixedRandom;
    return config;
}

struct Rig {
    FakeClock clock;
    FakeBroker broker;
    FakeSocket sock;
    FakePubSubClient mqtt{broker, clock, sock};
    Port port{mqtt, sock};
    hakit::DiscoverySource source = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kPayload, sizeof kPayload - 1, "0123456789ab");
    LinkConfig config = makeConfig(&source);
    Link link{port, config};
    std::vector<Seen> seen;
    bool networkUp = true;
    bool mayBlock = true;

    Rig() {
        port.begin("broker.invalid", 1883);
        mqtt.setCallback([this](char* topic, uint8_t* payload, size_t length) { link.onMessage(topic, payload, length); });
    }

    LinkEvent step() {
        const LinkEvent event = link.poll(clock.now(), networkUp, mayBlock);
        if (event != LinkEvent::None) {
            Seen s{clock.now(), event, "", ""};
            if (event == LinkEvent::Command) {
                s.topic = link.command().topic;
                s.payload = std::string(link.command().payload, link.command().length);
            }
            seen.push_back(s);
        }
        return event;
    }

    // Polls every 10 ms for ms milliseconds of fake time.
    void run(uint32_t ms) {
        const uint32_t start = clock.now();
        while (clock.now() - start < ms) {
            step();
            clock.advance(10);
        }
    }

    int count(LinkEvent event) const {
        int n = 0;
        for (const Seen& s : seen) n += s.event == event ? 1 : 0;
        return n;
    }

    const Seen* first(LinkEvent event) const {
        for (const Seen& s : seen) {
            if (s.event == event) return &s;
        }
        return nullptr;
    }
};

// A port whose connect does not block (the shape of an asynchronous client).
struct ManualPort {
    static constexpr bool kBlockingConnect = false;
    PortState current = PortState::Disconnected;
    int starts = 0, aborts = 0, disconnects = 0, loops = 0;
    bool writable = true;
    std::vector<std::string> published;
    std::vector<std::string> subscribed;

    void startConnect(const hakit::ConnectOptions&) { ++starts; current = PortState::Connecting; }
    PortState state() { return current; }
    void loop() { ++loops; }
    bool publish(const char* topic, const uint8_t*, size_t, bool) { published.push_back(topic); return true; }
    bool subscribe(const char* filter) { subscribed.push_back(filter); return true; }
    bool publishDiscovery(const hakit::DiscoverySource& source) { published.push_back(source.topic); return true; }
    void abort() { ++aborts; current = PortState::Disconnected; }
    void disconnect() { ++disconnects; current = PortState::Disconnected; }
    bool canPublishNow(size_t) { return writable; }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_connect_sequence_order() {
    Rig r;
    r.run(100);
    TEST_ASSERT_EQUAL(3, static_cast<int>(r.broker.log.size()));
    TEST_ASSERT_EQUAL_STRING("dev/cover/set", r.broker.log[0].topic.c_str());
    TEST_ASSERT_EQUAL_STRING("", r.broker.log[0].payload.c_str());
    TEST_ASSERT_TRUE(r.broker.log[0].retained);
    TEST_ASSERT_EQUAL_STRING(HA_TOPIC_DISCOVERY, r.broker.log[1].topic.c_str());
    TEST_ASSERT_TRUE(r.broker.log[1].retained);
    TEST_ASSERT_TRUE(r.broker.log[1].payload.find("\"sn\":\"0123456789ab\"") != std::string::npos);
    TEST_ASSERT_EQUAL_STRING("dev/availability", r.broker.log[2].topic.c_str());
    TEST_ASSERT_EQUAL_STRING("online", r.broker.log[2].payload.c_str());
    TEST_ASSERT_TRUE(r.broker.log[2].retained);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.seen.size()));
    TEST_ASSERT_TRUE(r.link.connected());
    // Client id, credentials, will and the port's settings.
    TEST_ASSERT_EQUAL_STRING("dev", r.mqtt.lastClientId.c_str());
    TEST_ASSERT_EQUAL_STRING("dev", r.mqtt.lastUser.c_str());
    TEST_ASSERT_EQUAL_STRING("***", r.mqtt.lastPassword.c_str());
    const int session = r.broker.sessionOf("dev");
    TEST_ASSERT_TRUE(session >= 0);
    TEST_ASSERT_NOT_NULL(r.broker.willOf(session));
    TEST_ASSERT_EQUAL_STRING("dev/availability", r.broker.willOf(session)->topic.c_str());
    TEST_ASSERT_EQUAL_STRING("offline", r.broker.willOf(session)->payload.c_str());
    TEST_ASSERT_TRUE(r.broker.willOf(session)->retain);
    TEST_ASSERT_EQUAL(3, r.mqtt.socketTimeoutS);
    TEST_ASSERT_EQUAL_STRING("broker.invalid", r.mqtt.host.c_str());
    TEST_ASSERT_EQUAL(1883, r.mqtt.port);
    TEST_ASSERT_EQUAL(0, r.broker.violations);
}

void test_stale_retained_command_is_never_delivered() {
    Rig r;
    r.broker.setRetained("dev/cover/set", "OPEN");
    r.run(1000);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
    TEST_ASSERT_NULL(r.broker.retained("dev/cover/set"));
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Connected));
}

// What the link cannot see: a broker whose access rules deny the device the write on its own
// command topic swallows the clearing publish without an error, and the stored OPEN moves the
// blind after every reconnect. The broker login of a device therefore needs write access to
// <slug>/# including its own .../set topics (docs/INTERFACES.md).
void test_clear_denied_by_the_broker_lets_the_stale_command_through() {
    Rig r;
    r.broker.setRetained("dev/cover/set", "OPEN");
    r.broker.denyPublish = [](const std::string& clientId, const hakit::testing::Message& m) {
        return clientId == "dev" && m.topic == "dev/cover/set";
    };
    r.run(1000);
    TEST_ASSERT_TRUE(r.link.connected());
    TEST_ASSERT_EQUAL(1, r.broker.denied);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Command));
    TEST_ASSERT_EQUAL_STRING("OPEN", r.seen.back().payload.c_str());
}

void test_retained_idempotent_command_is_delivered_as_command() {
    Rig r;
    r.broker.setRetained("dev/relay/set", "ON");
    r.run(1000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Command));
    TEST_ASSERT_EQUAL_STRING("dev/relay/set", r.first(LinkEvent::Command)->topic.c_str());
    TEST_ASSERT_EQUAL_STRING("ON", r.first(LinkEvent::Command)->payload.c_str());
    TEST_ASSERT_NOT_NULL(r.broker.retained("dev/relay/set"));
}

void test_states_due_10_s_after_connect() {
    Rig r;
    r.run(9990);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::StatesDue));
    r.run(20);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::StatesDue));
    TEST_ASSERT_EQUAL_UINT32(10000, r.first(LinkEvent::StatesDue)->at);
    r.run(60000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::StatesDue));
}

void test_ha_online_gives_states_due_after_jitter() {
    Rig r;
    r.run(20000);
    r.seen.clear();
    r.broker.publishFrom("homeassistant/status", "online");
    const uint32_t sent = r.clock.now();
    r.run(6000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::StatesDue));
    TEST_ASSERT_UINT32_WITHIN(20, 3200, r.first(LinkEvent::StatesDue)->at - sent);
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.seen.size()));
}

void test_ha_offline_and_other_payloads_are_ignored() {
    Rig r;
    r.run(20000);
    r.seen.clear();
    r.broker.publishFrom("homeassistant/status", "offline");
    r.broker.publishFrom("homeassistant/status", "");
    r.broker.publishFrom("homeassistant/status", "ONLINE");
    r.broker.publishFrom("homeassistant/status", "online ");
    r.broker.publishFrom("homeassistant/status", std::string("online\0x", 8));
    r.run(10000);
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.seen.size()));
}

void test_ha_status_is_not_a_command() {
    Rig r;
    r.run(100);
    r.broker.publishFrom("homeassistant/status", "online");
    r.run(6000);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
}

void test_command_event_carries_topic_and_payload() {
    Rig r;
    r.run(100);
    r.broker.publishFrom("dev/relay/set", "ON");
    r.broker.publishFrom("dev/cover/position/set", "42");
    r.broker.publishFrom("dev/relay/state", "ignored: not subscribed");
    r.run(100);
    TEST_ASSERT_EQUAL(2, r.count(LinkEvent::Command));
    TEST_ASSERT_EQUAL_STRING("dev/relay/set", r.seen[1].topic.c_str());
    TEST_ASSERT_EQUAL_STRING("ON", r.seen[1].payload.c_str());
    TEST_ASSERT_EQUAL_STRING("dev/cover/position/set", r.seen[2].topic.c_str());
    TEST_ASSERT_EQUAL_STRING("42", r.seen[2].payload.c_str());
}

void test_events_come_one_per_poll_in_order() {
    Rig r;
    r.broker.setRetained("dev/relay/set", "ON");
    TEST_ASSERT_EQUAL(LinkEvent::Connected, r.step());            // the whole announce happens in this poll
    TEST_ASSERT_EQUAL(LinkEvent::Command, r.step());
    TEST_ASSERT_EQUAL(LinkEvent::None, r.step());
    // A command and StatesDue pending together: Command first.
    r.clock.advance(10000);
    r.broker.publishFrom("dev/relay/set", "OFF");
    TEST_ASSERT_EQUAL(LinkEvent::Command, r.step());
    TEST_ASSERT_EQUAL(LinkEvent::StatesDue, r.step());
    TEST_ASSERT_EQUAL(LinkEvent::None, r.step());
    // A loss with a command still queued: Disconnected first, then Connected, then the command.
    r.broker.publishFrom("dev/relay/set", "ON");
    r.mqtt.loop();                                                // the command reaches the inbox ...
    r.sock.stop();                                                // ... and the connection dies
    TEST_ASSERT_EQUAL(LinkEvent::Disconnected, r.step());
    r.clock.advance(5000);
    TEST_ASSERT_EQUAL(LinkEvent::Connected, r.step());
    TEST_ASSERT_EQUAL(LinkEvent::Command, r.step());
}

void test_no_connect_while_network_down() {
    Rig r;
    r.networkUp = false;
    r.run(60000);
    TEST_ASSERT_EQUAL(0, r.mqtt.connectAttempts);
    r.networkUp = true;
    r.run(20);
    TEST_ASSERT_EQUAL(1, r.mqtt.connectAttempts);
    TEST_ASSERT_TRUE(r.link.connected());
}

void test_no_connect_while_may_block_is_false() {
    Rig r;
    r.mayBlock = false;
    r.run(60000);
    TEST_ASSERT_EQUAL(0, r.mqtt.connectAttempts);
    r.mayBlock = true;
    r.run(20);
    TEST_ASSERT_EQUAL(1, r.mqtt.connectAttempts);
    // Once connected, events keep coming while mayBlock is false.
    r.mayBlock = false;
    r.broker.publishFrom("dev/relay/set", "ON");
    r.run(100);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Command));
}

void test_backoff_5_10_20_40_60_while_broker_down() {
    Rig r;
    r.broker.up = false;
    r.mqtt.connectBlocksMs = 2000;
    r.run(280000);
    const uint32_t pauses[] = {5000, 10000, 20000, 40000, 60000, 60000};
    TEST_ASSERT_TRUE(r.mqtt.connectTimes.size() >= 7);
    TEST_ASSERT_EQUAL_UINT32(0, r.mqtt.connectTimes[0]);
    for (size_t i = 0; i < 6; ++i) {
        const uint32_t endOfAttempt = r.mqtt.connectTimes[i] + 2000;
        // Counted from the end of the blocking attempt (the link sees the time on its next poll).
        TEST_ASSERT_UINT32_WITHIN(20, pauses[i], r.mqtt.connectTimes[i + 1] - endOfAttempt);
        TEST_ASSERT_TRUE(r.mqtt.connectTimes[i + 1] - endOfAttempt >= pauses[i]);
    }
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.seen.size()));       // never connected: no Disconnected either
}

void test_backoff_resets_after_a_successful_announce() {
    Rig r;
    r.broker.up = false;
    r.run(40000);                                 // attempts at 0, 5, 15, 35 s
    TEST_ASSERT_EQUAL(4, r.mqtt.connectAttempts);
    r.broker.up = true;
    r.run(40000);                                 // the next one at 75 s succeeds
    TEST_ASSERT_TRUE(r.link.connected());
    const int attempts = r.mqtt.connectAttempts;
    r.broker.up = false;
    r.broker.restart(true);
    const uint32_t lostAt = r.clock.now();
    r.run(5500);
    TEST_ASSERT_EQUAL(attempts + 1, r.mqtt.connectAttempts);      // 5 s after the loss, not 60
    TEST_ASSERT_UINT32_WITHIN(30, 5000, r.mqtt.connectTimes.back() - lostAt);
    r.run(9000);
    TEST_ASSERT_EQUAL(attempts + 1, r.mqtt.connectAttempts);      // the loss counted as the first failure,
    r.run(1500);
    TEST_ASSERT_EQUAL(attempts + 2, r.mqtt.connectAttempts);      // so the next pause is 10 s
}

void test_failed_subscribe_aborts_and_retries() {
    Rig r;
    r.mqtt.failSubscribes = 1;
    r.run(4990);
    TEST_ASSERT_EQUAL(1, r.sock.stops);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Connected));
    TEST_ASSERT_FALSE(r.broker.has("dev/availability", "online"));
    TEST_ASSERT_EQUAL(1, r.mqtt.connectAttempts);
    r.run(100);
    TEST_ASSERT_EQUAL(2, r.mqtt.connectAttempts);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Disconnected));
}

void test_failed_discovery_aborts_and_never_publishes_online() {
    Rig r;
    r.mqtt.failWriteAfterBytes = 200;
    r.run(100);
    TEST_ASSERT_FALSE(r.broker.has("dev/availability", "online"));
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Connected));
    TEST_ASSERT_NULL(r.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL(1, r.sock.stops);
    TEST_ASSERT_FALSE(r.link.connected());
    TEST_ASSERT_EQUAL(0, r.broker.violations);
    // The aborted session's will says "offline"; the retry succeeds.
    TEST_ASSERT_EQUAL_STRING("offline", r.broker.retained("dev/availability")->c_str());
    r.mqtt.failWriteAfterBytes = -1;
    r.run(6000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL_STRING("online", r.broker.retained("dev/availability")->c_str());
}

void test_failed_clear_or_online_publish_aborts() {
    Rig r;
    r.mqtt.failPublishes = 1;                     // the clearing publish
    r.run(100);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL(1, r.sock.stops);
    r.run(6000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Connected));
}

void test_lost_connection_emits_disconnected_then_reconnects() {
    Rig r;
    r.run(1000);
    r.mqtt.linkDown = true;
    r.run(100);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Disconnected));
    TEST_ASSERT_FALSE(r.link.connected());
    TEST_ASSERT_FALSE(r.link.publish("dev/relay/state", "ON", true));
    r.mqtt.linkDown = false;
    r.run(6000);
    TEST_ASSERT_EQUAL(2, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Disconnected));
    TEST_ASSERT_EQUAL(LinkEvent::Connected, r.seen[0].event);
    TEST_ASSERT_EQUAL(LinkEvent::Disconnected, r.seen[1].event);
    TEST_ASSERT_EQUAL(LinkEvent::Connected, r.seen[2].event);
}

// A command that arrived just before the connection died must not be carried out minutes later,
// when the link is back: by then it is as stale as a retained one (rule 5.2).
void test_command_received_before_a_disconnect_is_dropped() {
    Rig r;
    r.run(1000);
    r.link.onMessage("dev/cover/set", reinterpret_cast<const uint8_t*>("OPEN"), 4);   // the client callback
    r.mqtt.linkDown = true;                       // ... and the socket dies right behind it
    TEST_ASSERT_EQUAL(LinkEvent::Disconnected, r.step());
    r.mqtt.linkDown = false;
    r.run(20000);
    TEST_ASSERT_EQUAL(2, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
    r.broker.publishFrom("dev/relay/set", "ON");                  // a new command still works
    r.run(100);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Command));
    TEST_ASSERT_EQUAL_STRING("ON", r.seen.back().payload.c_str());
}

void test_command_received_before_go_offline_is_dropped() {
    Rig r;
    r.run(1000);
    r.link.onMessage("dev/cover/set", reinterpret_cast<const uint8_t*>("OPEN"), 4);
    r.link.goOffline();
    r.link.resume();
    r.run(20000);
    TEST_ASSERT_TRUE(r.link.connected());
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
}

void test_half_received_command_does_not_survive_a_disconnect() {
    Rig r;
    r.run(1000);
    r.link.onMessageChunk("dev/cover/set", reinterpret_cast<const uint8_t*>("OP"), 2, 0, 4);
    r.mqtt.linkDown = true;
    r.run(100);
    r.mqtt.linkDown = false;
    r.run(6000);
    TEST_ASSERT_TRUE(r.link.connected());
    r.link.onMessageChunk("dev/cover/set", reinterpret_cast<const uint8_t*>("EN"), 2, 2, 4);   // a stray tail
    r.run(100);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
    r.link.onMessageChunk("dev/cover/set", reinterpret_cast<const uint8_t*>("ST"), 2, 0, 4);
    r.link.onMessageChunk("dev/cover/set", reinterpret_cast<const uint8_t*>("OP"), 2, 2, 4);
    r.run(100);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Command));
    TEST_ASSERT_EQUAL_STRING("STOP", r.seen.back().payload.c_str());
}

void test_broker_restart_republishes_discovery_and_online() {
    Rig r;
    r.run(1000);
    r.broker.clearLog();
    r.broker.restart(false);                      // the retained store is gone
    r.run(7000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Disconnected));
    TEST_ASSERT_EQUAL(2, r.count(LinkEvent::Connected));
    TEST_ASSERT_NOT_NULL(r.broker.retained(HA_TOPIC_DISCOVERY));
    TEST_ASSERT_EQUAL_STRING("online", r.broker.retained("dev/availability")->c_str());
    r.run(10000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::StatesDue));          // only the one after the second discovery:
                                                                   // the first was disarmed by the loss
}

void test_go_offline_publishes_offline_and_stays_down() {
    Rig r;
    r.run(1000);
    r.link.goOffline();
    TEST_ASSERT_EQUAL_STRING("offline", r.broker.retained("dev/availability")->c_str());
    TEST_ASSERT_EQUAL_STRING("offline", r.broker.log.back().payload.c_str());
    TEST_ASSERT_FALSE(r.link.connected());
    TEST_ASSERT_FALSE(r.mqtt.connected());
    TEST_ASSERT_EQUAL(0, r.sock.stops);           // a clean disconnect, not an abort
    const int attempts = r.mqtt.connectAttempts;
    r.run(120000);
    TEST_ASSERT_EQUAL(attempts, r.mqtt.connectAttempts);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Disconnected));       // the caller asked for it
    r.link.resume();
    r.run(20);
    TEST_ASSERT_EQUAL(attempts + 1, r.mqtt.connectAttempts);
    TEST_ASSERT_TRUE(r.link.connected());
    TEST_ASSERT_EQUAL_STRING("online", r.broker.retained("dev/availability")->c_str());
}

void test_publish_state_is_not_retained_and_fails_when_disconnected() {
    Rig r;
    char buffer[64];
    hakit::JsonState state(buffer, sizeof buffer);
    state.integer("rssi", -61);
    TEST_ASSERT_TRUE(state.finish());
    TEST_ASSERT_FALSE(r.link.publishState(state));                // not connected yet
    r.run(100);
    TEST_ASSERT_TRUE(r.link.publishState(state));
    TEST_ASSERT_EQUAL_STRING("dev/state", r.broker.log.back().topic.c_str());
    TEST_ASSERT_EQUAL_STRING("{\"rssi\":-61}", r.broker.log.back().payload.c_str());
    TEST_ASSERT_FALSE(r.broker.log.back().retained);
    TEST_ASSERT_NULL(r.broker.retained("dev/state"));

    // A document that did not fit, or that was not finished, is never sent.
    const size_t before = r.broker.log.size();
    char small[8];
    hakit::JsonState overfull(small, sizeof small);
    overfull.integer("temperature", 1);
    TEST_ASSERT_FALSE(overfull.finish());
    TEST_ASSERT_FALSE(r.link.publishState(overfull));
    hakit::JsonState open(buffer, sizeof buffer);
    open.integer("rssi", 1);
    TEST_ASSERT_FALSE(r.link.publishState(open));
    TEST_ASSERT_EQUAL(before, r.broker.log.size());

    // A failed write is reported.
    hakit::JsonState again(buffer, sizeof buffer);
    again.integer("rssi", 2);
    (void)again.finish();
    r.mqtt.failPublishes = 1;
    TEST_ASSERT_FALSE(r.link.publishState(again));
    TEST_ASSERT_EQUAL(1, r.sock.stops);           // part of a packet may be on the wire: the connection is closed
    TEST_ASSERT_FALSE(r.link.publishState(again));
    r.run(6000);                                  // Disconnected, 5 s, Connected
    TEST_ASSERT_TRUE(r.link.publishState(again));
    TEST_ASSERT_EQUAL(0, r.broker.violations);
}

void test_publish_overloads() {
    Rig r;
    r.run(100);
    TEST_ASSERT_TRUE(r.link.publish("dev/relay/state", "ON", true));
    TEST_ASSERT_EQUAL_STRING("ON", r.broker.retained("dev/relay/state")->c_str());
    TEST_ASSERT_TRUE(r.link.publish("dev/button/event", HA_EVENT_PRESS));
    TEST_ASSERT_FALSE(r.broker.log.back().retained);
    const uint8_t raw[2] = {'4', '2'};
    TEST_ASSERT_TRUE(r.link.publish("dev/cover/position", raw, 2, true));
    TEST_ASSERT_EQUAL_STRING("42", r.broker.retained("dev/cover/position")->c_str());
}

void test_publish_if_idle_never_blocks() {                        // an actuator is moving
    Rig r;
    r.run(100);
    const size_t before = r.broker.log.size();
    r.sock.writable = 10;                         // the send buffer is nearly full
    TEST_ASSERT_FALSE(r.link.publishIfIdle("dev/cover/position", "42", true));
    TEST_ASSERT_EQUAL(before, r.broker.log.size());
    TEST_ASSERT_TRUE(r.link.connected());         // nothing was attempted, nothing is broken
    // "dev/cover/position" (18) + "42" (2) + 7 bytes of framing = 27.
    r.sock.writable = 26;
    TEST_ASSERT_FALSE(r.link.publishIfIdle("dev/cover/position", "42", true));
    r.sock.writable = 27;
    TEST_ASSERT_TRUE(r.link.publishIfIdle("dev/cover/position", "42", true));
    TEST_ASSERT_EQUAL_STRING("42", r.broker.retained("dev/cover/position")->c_str());
    char buffer[32];
    hakit::JsonState state(buffer, sizeof buffer);
    state.integer("rssi", -61);
    (void)state.finish();
    r.sock.writable = 0;
    TEST_ASSERT_FALSE(r.link.publishStateIfIdle(state));
    r.sock.writable = 1072;
    TEST_ASSERT_TRUE(r.link.publishStateIfIdle(state));
    r.link.goOffline();
    TEST_ASSERT_FALSE(r.link.publishIfIdle("dev/cover/position", "42", true));
}

void test_port_sets_the_mqtt_timeout() {
    Rig r;
    TEST_ASSERT_EQUAL(3, r.mqtt.socketTimeoutS);  // rule 9.2, set by begin()
    r.port.begin("broker.invalid", 1883, 1);      // a device that must not wait three seconds in loop()
    TEST_ASSERT_EQUAL(1, r.mqtt.socketTimeoutS);
}

void test_inbox_overflow_does_not_block_the_link() {
    Rig r;
    r.run(100);
    for (int i = 0; i < 10; ++i) r.broker.publishFrom("dev/relay/set", "ON");
    for (int i = 0; i < 10; ++i) r.mqtt.loop();   // ten messages arrive before the loop gets to them
    r.broker.publishFrom("dev/relay/set", std::string(200, 'x'));   // and one that is too long for the inbox
    r.run(1000);
    TEST_ASSERT_EQUAL(4, r.count(LinkEvent::Command));            // the inbox holds four
    TEST_ASSERT_EQUAL_UINT32(7, r.link.droppedCommands());
    TEST_ASSERT_TRUE(r.link.connected());
    r.broker.publishFrom("dev/relay/set", "OFF");
    r.run(100);
    TEST_ASSERT_EQUAL(5, r.count(LinkEvent::Command));
    TEST_ASSERT_EQUAL_STRING("OFF", r.seen.back().payload.c_str());
}

void test_link_survives_rollover() {
    Rig r;
    r.clock.set(0xFFFFF000u);
    r.broker.up = false;
    r.run(1000);                                  // a failed attempt before the rollover
    r.broker.up = true;
    r.run(30000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Connected));
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::StatesDue));
    TEST_ASSERT_UINT32_WITHIN(20, 10000, r.first(LinkEvent::StatesDue)->at - r.first(LinkEvent::Connected)->at);
    TEST_ASSERT_TRUE(r.first(LinkEvent::Connected)->at < 0x10000u);   // connected after the rollover
}

void test_zero_subscriptions_and_zero_clear_topics() {            // a sensor-only device
    Rig r;
    LinkConfig config = makeConfig(&r.source);
    config.subscriptions = nullptr;
    config.subscriptionCount = 0;
    config.clearOnConnect = nullptr;
    config.clearCount = 0;
    Link link(r.port, config);
    r.mqtt.setCallback([&link](char* topic, uint8_t* payload, size_t length) { link.onMessage(topic, payload, length); });
    TEST_ASSERT_EQUAL(LinkEvent::Connected, link.poll(0, true, true));
    TEST_ASSERT_EQUAL(2, static_cast<int>(r.broker.log.size()));  // discovery, online
    TEST_ASSERT_EQUAL_STRING(HA_TOPIC_DISCOVERY, r.broker.log[0].topic.c_str());
    TEST_ASSERT_EQUAL_STRING("online", r.broker.log[1].payload.c_str());
    // It still listens to Home Assistant's status and to nothing else.
    r.broker.publishFrom("dev/relay/set", "ON");
    r.broker.publishFrom("homeassistant/status", "online");
    LinkEvent event = LinkEvent::None;
    for (uint32_t t = 10; t <= 4000 && event == LinkEvent::None; t += 10) event = link.poll(t, true, true);
    TEST_ASSERT_EQUAL(LinkEvent::None, event);    // the 10 s after discovery are not shortened
    for (uint32_t t = 4000; t <= 10000 && event == LinkEvent::None; t += 10) event = link.poll(t, true, true);
    TEST_ASSERT_EQUAL(LinkEvent::StatesDue, event);
}

void test_no_will_and_no_discovery_are_allowed() {
    Rig r;
    LinkConfig config = makeConfig(nullptr);
    config.connect.willTopic = nullptr;
    config.connect.willPayload = nullptr;
    config.connect.user = nullptr;
    config.connect.password = nullptr;
    Link link(r.port, config);
    TEST_ASSERT_EQUAL(LinkEvent::Connected, link.poll(0, true, true));
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.broker.log.size()));  // only the clearing publish
    TEST_ASSERT_NULL(r.broker.willOf(r.broker.sessionOf("dev")));
    link.goOffline();
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.broker.log.size()));
}

void test_non_blocking_port_connects_then_announces() {
    ManualPort port;
    hakit::DiscoverySource source = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kPayload, sizeof kPayload - 1, nullptr);
    LinkConfig config = makeConfig(&source);
    hakit::MqttLink<ManualPort> link(port, config);
    TEST_ASSERT_EQUAL(LinkEvent::None, link.poll(0, true, true));
    TEST_ASSERT_EQUAL(1, port.starts);
    TEST_ASSERT_EQUAL(LinkEvent::None, link.poll(500, true, true));
    TEST_ASSERT_EQUAL(1, port.starts);
    TEST_ASSERT_FALSE(link.connected());
    port.current = PortState::Connected;
    TEST_ASSERT_EQUAL(LinkEvent::None, link.poll(600, true, false));   // announcing would block: wait
    TEST_ASSERT_EQUAL(LinkEvent::None, link.poll(20000, true, false)); // and no timeout while the port is connected
    TEST_ASSERT_EQUAL(0, port.aborts);
    TEST_ASSERT_EQUAL(LinkEvent::Connected, link.poll(20010, true, true));
    TEST_ASSERT_EQUAL(3, static_cast<int>(port.subscribed.size()));
    TEST_ASSERT_EQUAL_STRING("homeassistant/status", port.subscribed[2].c_str());
    TEST_ASSERT_EQUAL(3, static_cast<int>(port.published.size()));     // clear, discovery, online
    port.writable = false;
    TEST_ASSERT_FALSE(link.publishIfIdle("dev/x", "1"));
    TEST_ASSERT_EQUAL(3, static_cast<int>(port.published.size()));
}

void test_non_blocking_connect_times_out() {
    ManualPort port;
    LinkConfig config = makeConfig(nullptr);
    config.connectTimeoutMs = 8000;
    hakit::MqttLink<ManualPort> link(port, config);
    (void)link.poll(1000, true, true);
    TEST_ASSERT_EQUAL(1, port.starts);
    (void)link.poll(8999, true, true);
    TEST_ASSERT_EQUAL(0, port.aborts);
    (void)link.poll(9000, true, true);
    TEST_ASSERT_EQUAL(1, port.aborts);
    (void)link.poll(13999, true, true);
    TEST_ASSERT_EQUAL(1, port.starts);            // the pause of 5 s runs
    (void)link.poll(14010, true, true);
    TEST_ASSERT_EQUAL(2, port.starts);
    // A port that reports the failure itself is not waited for.
    port.current = PortState::Disconnected;
    (void)link.poll(14020, true, true);
    TEST_ASSERT_EQUAL(2, port.aborts);            // the socket is closed in any case
    (void)link.poll(24019, true, true);
    TEST_ASSERT_EQUAL(2, port.starts);            // second failure: 10 s
    (void)link.poll(24030, true, true);
    TEST_ASSERT_EQUAL(3, port.starts);
}

// PubSubClient 2.8.0 refuses a packet larger than its buffer before writing a byte. Closing the
// socket for it would loop for ever: connect, publish the same state, close.
void test_oversized_publish_on_2_8_0_keeps_the_connection() {
    Rig r;
    r.mqtt.wholePacketMustFitBuffer = true;       // buffer 256
    r.run(100);
    const std::string big(300, 'x');
    TEST_ASSERT_FALSE(r.link.publish("dev/state", big.c_str()));
    TEST_ASSERT_EQUAL(0, r.sock.stops);
    r.run(100);
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Disconnected));
    TEST_ASSERT_TRUE(r.link.connected());
    // The limit is 7 + topic + payload, to the byte.
    const std::string largest(256 - 7 - strlen("dev/state"), 'y');
    TEST_ASSERT_TRUE(r.link.publish("dev/state", largest.c_str()));
    TEST_ASSERT_FALSE(r.link.publish("dev/state", (largest + "y").c_str()));
    TEST_ASSERT_EQUAL(0, r.sock.stops);
    TEST_ASSERT_TRUE(r.link.publish("dev/state", "1"));
    TEST_ASSERT_TRUE(r.broker.has("dev/state", "1"));
    TEST_ASSERT_EQUAL(0, r.broker.violations);
}

// PubSubClient3 streams the payload: only 7 + topic must fit.
void test_oversized_topic_on_3_3_2_keeps_the_connection() {
    Rig r;
    r.run(100);
    const std::string topic(250, 't');
    TEST_ASSERT_FALSE(r.link.publish(topic.c_str(), "1"));
    TEST_ASSERT_EQUAL(0, r.sock.stops);
    TEST_ASSERT_TRUE(r.link.publish("dev/state", "1"));
}

void test_half_written_publish_still_closes() {
    for (int wholePacket = 0; wholePacket < 2; ++wholePacket) {
        Rig r;
        r.mqtt.wholePacketMustFitBuffer = wholePacket == 1;
        r.run(100);
        // 3.3.2: a payload larger than the buffer is streamed, so bytes may be on the wire.
        const std::string payload(wholePacket == 1 ? 10 : 400, 'x');
        r.mqtt.failPublishes = 1;
        TEST_ASSERT_FALSE(r.link.publish("dev/state", payload.c_str()));
        TEST_ASSERT_EQUAL(1, r.sock.stops);
    }
}

// How the port tells the two real clients apart: PubSubClient3 has a publish with a QoS argument.
struct StreamingClientShape {
    bool publish(const char*, const uint8_t*, size_t, uint8_t, bool) { return true; }
};
struct BufferingClientShape {
    bool publish(const char*, const uint8_t*, unsigned int, bool) { return true; }
    bool publish(const char*, const char*, bool) { return true; }
};

void test_port_recognises_which_client_streams() {
    StreamingClientShape streaming;
    BufferingClientShape buffering;
    TEST_ASSERT_TRUE(hakit::detail::clientStreamsPublish(streaming));
    TEST_ASSERT_FALSE(hakit::detail::clientStreamsPublish(buffering));
}

// The network is gone while MQTT still counts as connected: a command already received must not
// run now, 25 s later.
void test_network_loss_drops_the_connection_and_the_queued_command() {
    Rig r;
    r.run(100);
    r.broker.publishFrom("dev/cover/position/set", "OPEN");
    r.mqtt.loop();                                 // the command reaches the inbox ...
    r.networkUp = false;                           // ... and WiFi is lost before the next poll
    r.clock.advance(25000);
    TEST_ASSERT_EQUAL(LinkEvent::Disconnected, r.step());
    TEST_ASSERT_FALSE(r.link.connected());
    TEST_ASSERT_EQUAL(1, r.sock.stops);
    r.run(30000);
    TEST_ASSERT_EQUAL(1, r.count(LinkEvent::Disconnected));       // reported once
    TEST_ASSERT_EQUAL(1, r.mqtt.connectAttempts);                 // no connect without a network
    r.networkUp = true;
    r.run(20);
    TEST_ASSERT_TRUE(r.link.connected());
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
}

// A brief loss costs one reconnect, after the normal pause.
void test_brief_network_loss_reconnects_after_the_pause() {
    Rig r;
    r.run(100);
    r.networkUp = false;
    TEST_ASSERT_EQUAL(LinkEvent::Disconnected, r.step());
    const uint32_t lost = r.clock.now();
    r.networkUp = true;
    r.run(6000);
    TEST_ASSERT_EQUAL(2, r.mqtt.connectAttempts);
    TEST_ASSERT_UINT32_WITHIN(20, 5000, r.mqtt.connectTimes[1] - lost);
}

// A cover has two non-idempotent topics, and "<slug>/+/set" matches only the first: both are
// subscribed and both are listed in clearOnConnect.
void test_stale_retained_cover_position_is_cleared_and_never_delivered() {
    static const char* const kCoverClear[] = {"dev/cover/set", "dev/cover/position/set"};
    Rig r;
    r.config.clearOnConnect = kCoverClear;
    r.config.clearCount = 2;
    r.broker.setRetained("dev/cover/position/set", "0");
    r.run(1000);
    TEST_ASSERT_TRUE(r.link.connected());
    TEST_ASSERT_EQUAL(0, r.count(LinkEvent::Command));
    TEST_ASSERT_NULL(r.broker.retained("dev/cover/position/set"));
}

// examples/mains_minimal fills the config in setup(), after the global link was constructed.
void test_state_is_published_when_the_config_is_filled_after_construction() {
    Rig r;
    LinkConfig config;
    Link link(r.port, config);
    config = makeConfig(nullptr);
    TEST_ASSERT_EQUAL(LinkEvent::Connected, link.poll(0, true, true));
    char buffer[32];
    hakit::JsonState state(buffer, sizeof buffer);
    state.integer("rssi", -61);
    TEST_ASSERT_TRUE(state.finish());
    TEST_ASSERT_TRUE(link.publishState(state));
    TEST_ASSERT_EQUAL_STRING("dev/state", r.broker.log.back().topic.c_str());
    TEST_ASSERT_TRUE(link.publishStateIfIdle(state));
    TEST_ASSERT_EQUAL_STRING("dev/state", r.broker.log.back().topic.c_str());
}

// The real clients cannot connect with a null will message or a null client id (3.3.2 fails every
// attempt, 2.8.0 reads address 0): the port repairs the first and refuses the second.
void test_will_without_a_payload_becomes_offline() {
    Rig r;
    r.config.connect.willPayload = nullptr;
    TEST_ASSERT_EQUAL(LinkEvent::Connected, r.step());
    TEST_ASSERT_NOT_NULL(r.broker.willOf(r.mqtt.session()));
    TEST_ASSERT_EQUAL_STRING("offline", r.broker.willOf(r.mqtt.session())->payload.c_str());
}

void test_missing_client_id_never_reaches_the_client() {
    Rig r;
    r.config.connect.clientId = nullptr;
    r.run(20000);
    TEST_ASSERT_EQUAL(0, r.mqtt.connectAttempts);
    TEST_ASSERT_FALSE(r.link.connected());
    r.config.connect.clientId = "dev";                 // filled in later: the next attempt connects
    r.run(60000);
    TEST_ASSERT_TRUE(r.link.connected());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_will_without_a_payload_becomes_offline);
    RUN_TEST(test_missing_client_id_never_reaches_the_client);
    RUN_TEST(test_connect_sequence_order);
    RUN_TEST(test_stale_retained_command_is_never_delivered);
    RUN_TEST(test_clear_denied_by_the_broker_lets_the_stale_command_through);
    RUN_TEST(test_retained_idempotent_command_is_delivered_as_command);
    RUN_TEST(test_states_due_10_s_after_connect);
    RUN_TEST(test_ha_online_gives_states_due_after_jitter);
    RUN_TEST(test_ha_offline_and_other_payloads_are_ignored);
    RUN_TEST(test_ha_status_is_not_a_command);
    RUN_TEST(test_command_event_carries_topic_and_payload);
    RUN_TEST(test_events_come_one_per_poll_in_order);
    RUN_TEST(test_no_connect_while_network_down);
    RUN_TEST(test_no_connect_while_may_block_is_false);
    RUN_TEST(test_backoff_5_10_20_40_60_while_broker_down);
    RUN_TEST(test_backoff_resets_after_a_successful_announce);
    RUN_TEST(test_failed_subscribe_aborts_and_retries);
    RUN_TEST(test_failed_discovery_aborts_and_never_publishes_online);
    RUN_TEST(test_failed_clear_or_online_publish_aborts);
    RUN_TEST(test_lost_connection_emits_disconnected_then_reconnects);
    RUN_TEST(test_command_received_before_a_disconnect_is_dropped);
    RUN_TEST(test_command_received_before_go_offline_is_dropped);
    RUN_TEST(test_half_received_command_does_not_survive_a_disconnect);
    RUN_TEST(test_broker_restart_republishes_discovery_and_online);
    RUN_TEST(test_go_offline_publishes_offline_and_stays_down);
    RUN_TEST(test_publish_state_is_not_retained_and_fails_when_disconnected);
    RUN_TEST(test_publish_overloads);
    RUN_TEST(test_publish_if_idle_never_blocks);
    RUN_TEST(test_port_sets_the_mqtt_timeout);
    RUN_TEST(test_inbox_overflow_does_not_block_the_link);
    RUN_TEST(test_link_survives_rollover);
    RUN_TEST(test_zero_subscriptions_and_zero_clear_topics);
    RUN_TEST(test_no_will_and_no_discovery_are_allowed);
    RUN_TEST(test_non_blocking_port_connects_then_announces);
    RUN_TEST(test_non_blocking_connect_times_out);
    RUN_TEST(test_oversized_publish_on_2_8_0_keeps_the_connection);
    RUN_TEST(test_oversized_topic_on_3_3_2_keeps_the_connection);
    RUN_TEST(test_half_written_publish_still_closes);
    RUN_TEST(test_port_recognises_which_client_streams);
    RUN_TEST(test_network_loss_drops_the_connection_and_the_queued_command);
    RUN_TEST(test_brief_network_loss_reconnects_after_the_pause);
    RUN_TEST(test_stale_retained_cover_position_is_cleared_and_never_delivered);
    RUN_TEST(test_state_is_published_when_the_config_is_filled_after_construction);
    return UNITY_END();
}
