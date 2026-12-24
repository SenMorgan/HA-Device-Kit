// The shared fakes are test equipment for every project, so they are tested themselves.

#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include <unity.h>

#include <hakit/persist.h>
#include <hakit/testing/fake_broker.h>
#include <hakit/testing/fake_clock.h>
#include <hakit/testing/fake_pubsubclient.h>
#include <hakit/testing/fake_storage.h>
#include <hakit/testing/golden.h>

using hakit::testing::FakeBroker;
using hakit::testing::FakeClock;
using hakit::testing::FakeFlash;
using hakit::testing::FakePubSubClient;
using hakit::testing::FakeRtc;
using hakit::testing::FakeSocket;
using hakit::testing::Message;
using hakit::testing::Will;

namespace {

struct Received {
    std::string topic;
    std::string payload;
};

struct Rig {
    FakeClock clock;
    FakeBroker broker;
    FakeSocket sock;
    FakePubSubClient mqtt{broker, clock, sock};
    std::vector<Received> received;

    Rig() {
        mqtt.setCallback([this](char* topic, uint8_t* payload, size_t length) {
            received.push_back({topic, std::string(reinterpret_cast<const char*>(payload), length)});
        });
    }
};

void setEnv(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value);          // an empty value removes the variable
#else
    if (value[0] == '\0') unsetenv(name); else setenv(name, value, 1);
#endif
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_retained_is_delivered_on_subscribe_with_flag() {
    FakeBroker broker;
    broker.setRetained("d/x/set", "ON");
    const int s = broker.connect("d", nullptr);
    TEST_ASSERT_TRUE(s >= 0);
    TEST_ASSERT_TRUE(broker.subscribe(s, "d/+/set"));
    Message m;
    TEST_ASSERT_TRUE(broker.pollDelivery(s, m));
    TEST_ASSERT_EQUAL_STRING("d/x/set", m.topic.c_str());
    TEST_ASSERT_EQUAL_STRING("ON", m.payload.c_str());
    TEST_ASSERT_TRUE(m.retained);
    TEST_ASSERT_FALSE(broker.pollDelivery(s, m));
}

void test_retained_replay_precedes_later_publishes() {
    FakeBroker broker;
    broker.setRetained("d/x/set", "ON");
    const int s = broker.connect("d", nullptr);
    broker.subscribe(s, "d/+/set");
    TEST_ASSERT_TRUE(broker.publish(s, Message{"d/sync/set", "1", false}));
    Message m;
    TEST_ASSERT_TRUE(broker.pollDelivery(s, m));
    TEST_ASSERT_EQUAL_STRING("d/x/set", m.topic.c_str());
    TEST_ASSERT_TRUE(m.retained);
    TEST_ASSERT_TRUE(broker.pollDelivery(s, m));
    TEST_ASSERT_EQUAL_STRING("d/sync/set", m.topic.c_str());
    TEST_ASSERT_FALSE(m.retained);            // a live publish never carries the flag
    TEST_ASSERT_FALSE(broker.pollDelivery(s, m));
}

void test_empty_retained_payload_deletes() {
    FakeBroker broker;
    broker.setRetained("t", "x");
    TEST_ASSERT_NOT_NULL(broker.retained("t"));
    const int s = broker.connect("d", nullptr);
    TEST_ASSERT_TRUE(broker.publish(s, Message{"t", "", true}));
    TEST_ASSERT_NULL(broker.retained("t"));
    TEST_ASSERT_EQUAL(1, static_cast<int>(broker.count("t")));     // the clearing publish is still logged
    // A later subscriber gets nothing.
    broker.subscribe(s, "t");
    Message m;
    TEST_ASSERT_TRUE(broker.pollDelivery(s, m) == false);
    // A non-retained publish does not touch the retained store.
    broker.setRetained("u", "keep");
    broker.publish(s, Message{"u", "live", false});
    TEST_ASSERT_EQUAL_STRING("keep", broker.retained("u")->c_str());
}

void test_wildcards() {
    using hakit::testing::topicMatches;
    TEST_ASSERT_TRUE(topicMatches("a/+/set", "a/b/set"));
    TEST_ASSERT_FALSE(topicMatches("a/+/set", "a/b/c/set"));
    TEST_ASSERT_FALSE(topicMatches("a/+/set", "a/b"));
    TEST_ASSERT_TRUE(topicMatches("a/#", "a/b/set"));
    TEST_ASSERT_TRUE(topicMatches("a/#", "a/b/c/set"));
    TEST_ASSERT_TRUE(topicMatches("a/#", "a"));                  // '#' also matches the parent level
    TEST_ASSERT_FALSE(topicMatches("a/#", "b/c"));
    TEST_ASSERT_TRUE(topicMatches("+/x", "/x"));                 // MQTT 3.1.1, 4.7.1.3: '+' matches an empty level
    TEST_ASSERT_FALSE(topicMatches("+", "/x"));
    TEST_ASSERT_TRUE(topicMatches("a/b", "a/b"));
    TEST_ASSERT_FALSE(topicMatches("a/b", "a/b/c"));
    TEST_ASSERT_FALSE(topicMatches("a/b/c", "a/b"));
    TEST_ASSERT_TRUE(topicMatches("#", "a/b"));
    TEST_ASSERT_FALSE(topicMatches("#", "$SYS/x"));              // wildcards do not match '$' topics
    TEST_ASSERT_FALSE(topicMatches("+/x", "$SYS/x"));
}

void test_unclean_disconnect_publishes_the_will_clean_does_not() {
    FakeBroker broker;
    const Will will{"d/availability", "offline", true};
    int s = broker.connect("d", &will);
    broker.disconnect(s, true);
    TEST_ASSERT_EQUAL(0, static_cast<int>(broker.count("d/availability")));
    TEST_ASSERT_NULL(broker.retained("d/availability"));

    s = broker.connect("d", &will);
    broker.disconnect(s, false);
    TEST_ASSERT_TRUE(broker.has("d/availability", "offline"));
    TEST_ASSERT_EQUAL_STRING("offline", broker.retained("d/availability")->c_str());
    TEST_ASSERT_TRUE(broker.last("d/availability")->retained);
    // A session without a will dies silently.
    broker.clearLog();
    s = broker.connect("e", nullptr);
    broker.disconnect(s, false);
    TEST_ASSERT_EQUAL(0, static_cast<int>(broker.log.size()));
}

void test_same_client_id_takes_over() {
    FakeClock clock;
    FakeBroker broker;
    FakeSocket sockA, sockB;
    FakePubSubClient a(broker, clock, sockA), b(broker, clock, sockB);
    TEST_ASSERT_TRUE(a.connect("d", nullptr, nullptr, "d/availability", 1, true, "offline"));
    TEST_ASSERT_TRUE(a.connected());
    TEST_ASSERT_TRUE(b.connect("d", nullptr, nullptr, "d/availability", 1, true, "offline"));
    TEST_ASSERT_TRUE(broker.has("d/availability", "offline"));
    TEST_ASSERT_FALSE(a.connected());
    TEST_ASSERT_TRUE(b.connected());
    TEST_ASSERT_FALSE(a.publish("d/state", "x"));
}

void test_broker_down_fails_connect_and_advances_clock() {
    Rig r;
    r.broker.up = false;
    r.mqtt.connectBlocksMs = 2000;
    TEST_ASSERT_FALSE(r.mqtt.connect("d", nullptr, nullptr));
    TEST_ASSERT_EQUAL_UINT32(2000, r.clock.now());
    TEST_ASSERT_FALSE(r.mqtt.connected());
    TEST_ASSERT_NOT_EQUAL(0, r.mqtt.state());
    TEST_ASSERT_EQUAL(1, r.mqtt.connectAttempts);
    r.broker.up = true;
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr));
    TEST_ASSERT_EQUAL(0, r.mqtt.state());
    TEST_ASSERT_EQUAL_UINT32(4000, r.clock.now());
}

void test_loop_delivers_one_message_per_call() {
    Rig r;
    r.broker.setRetained("d/a/set", "1");
    r.broker.setRetained("d/b/set", "2");
    r.mqtt.connect("d", nullptr, nullptr);
    TEST_ASSERT_TRUE(r.mqtt.subscribe("d/+/set"));
    r.broker.publishFrom("d/c/set", "3");
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.received.size()));
    TEST_ASSERT_TRUE(r.mqtt.loop());
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.received.size()));
    r.mqtt.loop();
    r.mqtt.loop();
    r.mqtt.loop();
    TEST_ASSERT_EQUAL(3, static_cast<int>(r.received.size()));
    TEST_ASSERT_EQUAL_STRING("d/c/set", r.received[2].topic.c_str());
    TEST_ASSERT_EQUAL_STRING("3", r.received[2].payload.c_str());
}

// PubSubClient3 3.3.2 sends header and topic at once and flushes the payload through its buffer
// in pieces, so only header + topic must fit. knolleary 2.8.0 builds the whole packet in the buffer.
void test_publish_larger_than_buffer_depends_on_the_client_version() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    const std::string big(300, 'x');
    TEST_ASSERT_TRUE(r.mqtt.publish("d/state", big.c_str()));                 // 3.3.2, the default
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.broker.log.size()));
    TEST_ASSERT_FALSE(r.mqtt.publish(std::string(250, 't').c_str(), "x"));    // 7 + topic does not fit
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.broker.log.size()));

    r.mqtt.wholePacketMustFitBuffer = true;                                   // 2.8.0
    TEST_ASSERT_FALSE(r.mqtt.publish("d/state", big.c_str()));
    // 7 + topic + payload must fit: 7 + 7 + 242 == 256 fits, one more does not.
    TEST_ASSERT_TRUE(r.mqtt.publish("d/state", std::string(242, 'x').c_str()));
    TEST_ASSERT_FALSE(r.mqtt.publish("d/state", std::string(243, 'x').c_str()));
    TEST_ASSERT_TRUE(r.mqtt.setBufferSize(512));
    TEST_ASSERT_TRUE(r.mqtt.publish("d/state", big.c_str()));
    TEST_ASSERT_EQUAL(3, static_cast<int>(r.broker.log.size()));
}

void test_connect_while_connected_returns_true_and_does_nothing() {
    Rig r;
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr, "d/availability", 1, true, "offline"));
    const int session = r.mqtt.session();
    r.broker.clearLog();
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr, "d/availability", 1, true, "offline"));
    TEST_ASSERT_EQUAL(session, r.mqtt.session());
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.broker.log.size()));              // no take-over, no will
}

// Both client versions throw away an incoming packet that does not fit their buffer, without a word.
void test_incoming_message_larger_than_buffer_is_dropped_silently() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    r.mqtt.subscribe("d/+/set");
    // Fixed header 3 bytes (length 128..16383), 2 length bytes, topic 10, payload: 256 - 15 = 241 fits.
    r.broker.publishFrom("d/text/set", std::string(242, 'x'));
    r.broker.publishFrom("d/text/set", std::string(241, 'y'));
    TEST_ASSERT_TRUE(r.mqtt.loop());
    TEST_ASSERT_TRUE(r.mqtt.loop());
    TEST_ASSERT_EQUAL(1, static_cast<int>(r.received.size()));
    TEST_ASSERT_EQUAL(241, static_cast<int>(r.received[0].payload.size()));
    TEST_ASSERT_EQUAL('y', r.received[0].payload[0]);
    TEST_ASSERT_EQUAL(1, r.mqtt.droppedIncoming);
    TEST_ASSERT_TRUE(r.mqtt.connected());
}

// A publish or subscribe that fails while the connection stays up has left part of a packet on
// the wire: the next packet would be read by the broker as the rest of it.
void test_packet_after_a_failed_write_is_a_violation_unless_the_socket_was_closed() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    r.mqtt.failPublishes = 1;
    TEST_ASSERT_FALSE(r.mqtt.publish("d/state", "x"));
    TEST_ASSERT_TRUE(r.mqtt.connected());
    r.mqtt.publish("d/state", "y");
    TEST_ASSERT_EQUAL(1, r.broker.violations);
    TEST_ASSERT_FALSE(r.broker.has("d/state", "y"));

    Rig clean;
    clean.mqtt.connect("d", nullptr, nullptr);
    clean.mqtt.failSubscribes = 1;
    TEST_ASSERT_FALSE(clean.mqtt.subscribe("d/+/set"));
    clean.sock.stop();
    TEST_ASSERT_TRUE(clean.mqtt.connect("d", nullptr, nullptr));
    TEST_ASSERT_TRUE(clean.mqtt.publish("d/state", "y"));
    TEST_ASSERT_EQUAL(0, clean.broker.violations);
}

// A broker with access rules accepts a publish it is not going to deliver (QoS 0 has no answer).
void test_broker_can_silently_deny_a_publish() {
    Rig r;
    r.broker.setRetained("d/cover/set", "OPEN");
    r.broker.denyPublish = [](const std::string& clientId, const Message& m) {
        return clientId == "d" && m.topic == "d/cover/set";
    };
    r.mqtt.connect("d", nullptr, nullptr);
    TEST_ASSERT_TRUE(r.mqtt.publish("d/cover/set", "", true));                // looks fine to the device
    TEST_ASSERT_EQUAL_STRING("OPEN", r.broker.retained("d/cover/set")->c_str());
    TEST_ASSERT_EQUAL(1, r.broker.denied);
    TEST_ASSERT_TRUE(r.mqtt.publish("d/state", "x"));
    TEST_ASSERT_TRUE(r.broker.has("d/state", "x"));
}

void test_short_streamed_write_is_reported() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    r.mqtt.failWriteAfterBytes = 100;
    const std::string data(64, 'x');
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data.data());
    TEST_ASSERT_TRUE(r.mqtt.beginPublish("d/config", 500, true));    // streaming is not limited by the buffer
    TEST_ASSERT_EQUAL(64, static_cast<int>(r.mqtt.write(bytes, 64)));
    TEST_ASSERT_EQUAL(36, static_cast<int>(r.mqtt.write(bytes, 64)));
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.mqtt.write(bytes, 64)));
    r.sock.stop();                                                   // what the kit does next
    TEST_ASSERT_FALSE(r.mqtt.connected());
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.broker.log.size()));
    TEST_ASSERT_NULL(r.broker.retained("d/config"));
    TEST_ASSERT_EQUAL(0, r.broker.violations);
}

void test_end_publish_with_wrong_length_counts_a_violation() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    const uint8_t bytes[4] = {'a', 'b', 'c', 'd'};
    TEST_ASSERT_TRUE(r.mqtt.beginPublish("d/config", 10, true));
    r.mqtt.write(bytes, 4);
    r.mqtt.endPublish();
    TEST_ASSERT_EQUAL(1, r.broker.violations);
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.broker.log.size()));
    // The correct length is accepted.
    TEST_ASSERT_TRUE(r.mqtt.beginPublish("d/config", 4, true));
    TEST_ASSERT_EQUAL(4, static_cast<int>(r.mqtt.write(bytes, 4)));
    TEST_ASSERT_TRUE(r.mqtt.endPublish());
    TEST_ASSERT_EQUAL(1, r.broker.violations);
    TEST_ASSERT_EQUAL_STRING("abcd", r.broker.retained("d/config")->c_str());
    // Starting another packet in the middle of a stream is a violation too.
    r.mqtt.beginPublish("d/config", 10, true);
    r.mqtt.publish("d/state", "x");
    TEST_ASSERT_EQUAL(2, r.broker.violations);
}

void test_restart_drops_sessions_and_optionally_retained() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr, "d/availability", 1, true, "offline");
    r.mqtt.publish("d/relay/state", "ON", true);
    r.broker.clearLog();
    r.broker.restart(true);
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.broker.log.size()));     // no wills
    TEST_ASSERT_NOT_NULL(r.broker.retained("d/relay/state"));
    TEST_ASSERT_FALSE(r.mqtt.publish("d/state", "x"));
    r.mqtt.loop();
    TEST_ASSERT_FALSE(r.mqtt.connected());
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr));
    r.broker.restart(false);
    TEST_ASSERT_NULL(r.broker.retained("d/relay/state"));
}

void test_link_down_fails_io_and_drops_on_loop() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    r.mqtt.linkDown = true;
    TEST_ASSERT_FALSE(r.mqtt.publish("d/state", "x"));
    TEST_ASSERT_FALSE(r.mqtt.subscribe("d/+/set"));
    TEST_ASSERT_FALSE(r.mqtt.loop());
    TEST_ASSERT_FALSE(r.mqtt.connected());
    TEST_ASSERT_FALSE(r.mqtt.connect("d", nullptr, nullptr));
    r.mqtt.linkDown = false;
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr));
}

void test_fault_counters_and_write_blocking() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    r.mqtt.failPublishes = 1;
    TEST_ASSERT_FALSE(r.mqtt.publish("d/state", "x"));
    r.sock.stop();
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr));
    r.mqtt.failSubscribes = 1;
    TEST_ASSERT_FALSE(r.mqtt.subscribe("d/+/set"));
    r.sock.stop();
    TEST_ASSERT_TRUE(r.mqtt.connect("d", nullptr, nullptr));
    TEST_ASSERT_TRUE(r.mqtt.publish("d/state", "x"));
    TEST_ASSERT_TRUE(r.mqtt.subscribe("d/+/set"));
    r.mqtt.writeBlocksMs = 700;
    const uint32_t before = r.clock.now();
    r.mqtt.publish("d/state", "x");
    TEST_ASSERT_EQUAL_UINT32(700, r.clock.now() - before);
    TEST_ASSERT_EQUAL(1072, static_cast<int>(r.sock.availableForWrite()));   // TCP_MSS 536 x 2
    r.sock.writable = 0;
    TEST_ASSERT_EQUAL(0, static_cast<int>(r.sock.availableForWrite()));
}

void test_flash_starts_erased_and_counts_writes() {
    FakeFlash flash;
    TEST_ASSERT_EQUAL(2, flash.slots());
    TEST_ASSERT_EQUAL(4096, static_cast<int>(flash.capacity()));
    uint8_t buffer[8];
    TEST_ASSERT_TRUE(flash.read(1, buffer, sizeof buffer));
    for (uint8_t b : buffer) TEST_ASSERT_EQUAL_HEX8(0xFF, b);
    const uint8_t data[3] = {1, 2, 3};
    TEST_ASSERT_TRUE(flash.write(1, data, sizeof data));
    TEST_ASSERT_EQUAL(1, flash.writeCount);
    TEST_ASSERT_TRUE(flash.read(1, buffer, sizeof buffer));
    TEST_ASSERT_EQUAL_HEX8(3, buffer[2]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, buffer[3]);                 // a write replaces the whole slot
    TEST_ASSERT_EQUAL_HEX8(0xFF, flash.raw(0)[0]);
    // Out of range.
    TEST_ASSERT_FALSE(flash.read(2, buffer, 1));
    TEST_ASSERT_FALSE(flash.write(2, data, 1));
    TEST_ASSERT_FALSE(flash.read(0, buffer, 4097));
    // A refused write does not touch the slot and is not counted.
    flash.failWrites = true;
    TEST_ASSERT_FALSE(flash.write(1, data, 1));
    TEST_ASSERT_EQUAL(1, flash.writeCount);
    TEST_ASSERT_EQUAL_HEX8(2, flash.raw(1)[1]);
    flash.failWrites = false;
    flash.corrupt(1, 0);
    TEST_ASSERT_NOT_EQUAL(1, flash.raw(1)[0]);
    flash.erase(1);
    TEST_ASSERT_EQUAL_HEX8(0xFF, flash.raw(1)[0]);
}

void test_torn_write_leaves_a_partial_slot() {
    FakeFlash flash;
    uint8_t first[32], second[32], out[32];
    memset(first, 0x11, sizeof first);
    memset(second, 0x22, sizeof second);
    flash.write(0, first, sizeof first);
    flash.tearNextWriteAfter = 10;
    TEST_ASSERT_FALSE(flash.write(0, second, sizeof second));
    flash.read(0, out, sizeof out);
    for (int i = 0; i < 10; ++i) TEST_ASSERT_EQUAL_HEX8(0x22, out[i]);
    for (int i = 10; i < 32; ++i) TEST_ASSERT_EQUAL_HEX8(0xFF, out[i]);
    TEST_ASSERT_EQUAL(2, flash.writeCount);
    TEST_ASSERT_TRUE(flash.write(0, second, sizeof second));          // the tear happens once
    flash.read(0, out, sizeof out);
    TEST_ASSERT_EQUAL_HEX8(0x22, out[31]);
}

void test_rtc_power_loss_scrambles() {
    FakeRtc rtc;
    TEST_ASSERT_EQUAL(1, rtc.slots());
    TEST_ASSERT_EQUAL(384, static_cast<int>(rtc.capacity()));
    uint8_t data[16], out[16];
    memset(data, 0x5A, sizeof data);
    TEST_ASSERT_TRUE(rtc.write(0, data, sizeof data));
    TEST_ASSERT_EQUAL(1, rtc.writeCount);
    TEST_ASSERT_TRUE(rtc.read(0, out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY(data, out, sizeof data);
    rtc.powerLoss();
    rtc.read(0, out, sizeof out);
    TEST_ASSERT_TRUE(memcmp(data, out, sizeof data) != 0);
    uint8_t again[16];
    rtc.powerLoss();
    rtc.read(0, again, sizeof again);
    TEST_ASSERT_TRUE(memcmp(again, out, sizeof out) != 0);            // every power loss gives other garbage
    FakeRtc other;
    other.powerLoss();
    other.read(0, again, sizeof again);
    TEST_ASSERT_EQUAL_MEMORY(out, again, sizeof out);                 // but the sequence is deterministic
    TEST_ASSERT_FALSE(rtc.read(1, out, 1));
    TEST_ASSERT_FALSE(rtc.write(0, data, 385));
}

void test_golden_round_trip() {
    const char* path = "test/test_fakes/golden_selftest.json";     // a tracked file: the folder always exists
    const char text[] = "{\"a\":\"\xC2\xB0\x43\"}";
    setEnv("HAKIT_UPDATE_GOLDEN", "1");
    TEST_ASSERT_TRUE(hakit::testing::matchesGolden(path, text, sizeof text - 1));
    setEnv("HAKIT_UPDATE_GOLDEN", "");
    TEST_ASSERT_TRUE(hakit::testing::matchesGolden(path, text, sizeof text - 1));
    char changed[sizeof text];
    memcpy(changed, text, sizeof text);
    changed[2] = 'b';
    TEST_ASSERT_FALSE(hakit::testing::matchesGolden(path, changed, sizeof text - 1));
    TEST_ASSERT_FALSE(hakit::testing::matchesGolden(path, text, sizeof text - 2));      // shorter
    TEST_ASSERT_FALSE(hakit::testing::matchesGolden("test/test_fakes/no_such_file.json", text, sizeof text - 1));
}

// PubSubClient3 3.3.2 checks every string of the CONNECT packet: null, or no room left in the buffer,
// stops the socket and fails the attempt.
void test_connect_refuses_what_the_real_client_cannot_send() {
    Rig r;
    TEST_ASSERT_FALSE(r.mqtt.connect(nullptr, nullptr, nullptr));
    TEST_ASSERT_FALSE(r.mqtt.connect("d", nullptr, nullptr, "d/availability", 1, true, nullptr));
    TEST_ASSERT_FALSE(r.mqtt.connected());
    // 15 bytes of header, then 2 + length per string: "d" and "u" take 6, 233 remain of 256.
    TEST_ASSERT_FALSE(r.mqtt.connect("d", "u", std::string(234, 'p').c_str()));
    TEST_ASSERT_TRUE(r.mqtt.connect("d", "u", std::string(233, 'p').c_str()));
}

// In the real buffer the byte behind the payload is whatever was there before.
void test_payload_is_not_terminated() {
    Rig r;
    int behind = -1;
    r.mqtt.setCallback([&behind](char*, uint8_t* payload, size_t length) { behind = payload[length]; });
    r.mqtt.connect("d", nullptr, nullptr);
    r.mqtt.subscribe("d/x/set");
    r.broker.publishFrom("d/x/set", "ON");
    r.mqtt.loop();
    TEST_ASSERT_TRUE(behind > 0);
}

void test_streamed_publish_needs_a_topic_that_fits() {
    Rig r;
    r.mqtt.connect("d", nullptr, nullptr);
    TEST_ASSERT_FALSE(r.mqtt.beginPublish("", 1, false));
    TEST_ASSERT_FALSE(r.mqtt.beginPublish(nullptr, 1, false));
    TEST_ASSERT_FALSE(r.mqtt.beginPublish(std::string(250, 't').c_str(), 1, false));
    TEST_ASSERT_TRUE(r.mqtt.beginPublish(std::string(249, 't').c_str(), 1, false));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_connect_refuses_what_the_real_client_cannot_send);
    RUN_TEST(test_payload_is_not_terminated);
    RUN_TEST(test_streamed_publish_needs_a_topic_that_fits);
    RUN_TEST(test_retained_is_delivered_on_subscribe_with_flag);
    RUN_TEST(test_retained_replay_precedes_later_publishes);
    RUN_TEST(test_empty_retained_payload_deletes);
    RUN_TEST(test_wildcards);
    RUN_TEST(test_unclean_disconnect_publishes_the_will_clean_does_not);
    RUN_TEST(test_same_client_id_takes_over);
    RUN_TEST(test_broker_down_fails_connect_and_advances_clock);
    RUN_TEST(test_loop_delivers_one_message_per_call);
    RUN_TEST(test_publish_larger_than_buffer_depends_on_the_client_version);
    RUN_TEST(test_connect_while_connected_returns_true_and_does_nothing);
    RUN_TEST(test_incoming_message_larger_than_buffer_is_dropped_silently);
    RUN_TEST(test_packet_after_a_failed_write_is_a_violation_unless_the_socket_was_closed);
    RUN_TEST(test_broker_can_silently_deny_a_publish);
    RUN_TEST(test_short_streamed_write_is_reported);
    RUN_TEST(test_end_publish_with_wrong_length_counts_a_violation);
    RUN_TEST(test_restart_drops_sessions_and_optionally_retained);
    RUN_TEST(test_link_down_fails_io_and_drops_on_loop);
    RUN_TEST(test_fault_counters_and_write_blocking);
    RUN_TEST(test_flash_starts_erased_and_counts_writes);
    RUN_TEST(test_torn_write_leaves_a_partial_slot);
    RUN_TEST(test_rtc_power_loss_scrambles);
    RUN_TEST(test_golden_round_trip);
    return UNITY_END();
}
