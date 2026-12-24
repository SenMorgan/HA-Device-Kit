#pragma once

// The MQTT port: what the kit needs from an MQTT client. MqttLink and the project logic talk to
// a port, so the same code runs on PubSubClient, on an asynchronous client and on the test fakes.
//
// A port is any class with these members (checked at compile time where MqttLink is instantiated):
//
//   static constexpr bool kBlockingConnect;      // true: startConnect() returns after the attempt
//   void startConnect(const hakit::ConnectOptions& options);
//   hakit::PortState state();
//   void loop();                                 // lets the client run; received messages go to
//                                                // MqttLink::onMessage / onMessageChunk
//   bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain);   // QoS 0
//   bool subscribe(const char* filter);
//   bool publishDiscovery(const hakit::DiscoverySource& source);   // retained, never partial
//   bool canPublishNow(size_t bytes);            // true: a packet of this size is taken without waiting
//   void abort();                                // close the socket without MQTT DISCONNECT (the will fires)
//   void disconnect();                           // clean DISCONNECT (no will)
//
// What "true" from publish means depends on the client (rule 7.6):
//  - PubSubClient: the packet was written to the TCP stack.
//  - a queueing client (espMqttClient, AsyncMqttClient): the packet was accepted by the outbox.
//    It can still be lost if the connection dies before it is sent, so such a port should report
//    a loss through state() and the project republishes on LinkEvent::Connected / StatesDue.

#include <stddef.h>
#include <stdint.h>

#include "discovery.h"

namespace hakit {

struct ConnectOptions {
    const char* clientId = nullptr;      // HAKIT_SLUG; mandatory: without it no connection is attempted
    const char* user = nullptr;          // nullptr = anonymous; by rule 10.8 the device's own login, equal to the slug
    const char* password = nullptr;
    const char* willTopic = nullptr;     // nullptr = no will (classes B, E)
    const char* willPayload = nullptr;   // published retained with QoS 1; nullptr = "offline"
};

enum class PortState : uint8_t { Disconnected, Connecting, Connected };

// Size of an MQTT 3.1.1 PUBLISH packet with QoS 0, with room for a 4-byte remaining length.
inline size_t publishPacketSize(const char* topic, size_t payloadLength) {
    size_t topicLength = 0;
    while (topic != nullptr && topic[topicLength] != '\0') ++topicLength;
    return 7 + topicLength + payloadLength;
}

}  // namespace hakit
