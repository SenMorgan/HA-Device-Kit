#pragma once

// Port adapter for PubSubClient-compatible clients: hmueller01/PubSubClient3 3.3.2 (the default),
// knolleary/PubSubClient 2.8.0, and FakePubSubClient in host tests.
//
//   WiFiClient sock;
//   PubSubClient mqtt(sock);
//   hakit::PubSubClientPort<PubSubClient, WiFiClient> port(mqtt, sock);
//   hakit::MqttLink<decltype(port)> mqttLink(port, config);   // not "link": unistd.h has a function of that name
//   // setup():
//   port.begin(MQTT_HOST, MQTT_PORT);
//   mqtt.setCallback([](char* t, uint8_t* p, unsigned int n) { mqttLink.onMessage(t, p, n); });
//   hakit::esp::setTcpTimeout(sock, 2000);
//
// The callback may do nothing but call onMessage: the client has one buffer for both directions, so a
// publish inside the callback overwrites the topic and payload being read, and goOffline() closes the
// socket under loop(). The payload is NOT terminated: payload[length] is not yours to read or write.
//
// The state document goes through the client's packet buffer: call mqtt.setBufferSize() when
// 7 + topic + document exceeds 256 bytes. Discovery is streamed and needs no buffer.

#include <stddef.h>
#include <stdint.h>

#include "discovery.h"
#include "mqtt_port.h"

namespace hakit {

// Whether the socket class can say how much it takes without blocking.
//  - ESP8266 WiFiClient::availableForWrite() returns the free TCP send buffer: usable.
//  - Arduino-ESP32 2.0.x WiFiClient inherits Print::availableForWrite(), which always returns 0:
//    not usable. There canPublishNow() cannot be answered, and using it (MqttLink::publishIfIdle)
//    is a compile error: a write on that core can block for about 10 s (ten one-second select
//    retries) and a host name lookup for about 14 s, so "publish only if it cannot block" is not
//    available. A project that accepts a blocking publish defines
//    HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE; canPublishNow() then always answers true.
//  - On the host the fake socket is asked.
#if defined(ARDUINO) && !defined(ESP8266)
#define HAKIT_SOCKET_REPORTS_WRITABLE 0
#else
#define HAKIT_SOCKET_REPORTS_WRITABLE 1
#endif

namespace detail {

// True for a client that streams a publish through its buffer (PubSubClient3: only 7 + topic must
// fit), false for one that must hold the whole packet (PubSubClient 2.8.0: 7 + topic + payload).
// Told apart by the publish with a QoS argument, which only PubSubClient3 has. A fake overloads
// clientStreamsPublish in its own namespace.
template <class Client>
constexpr auto hasQosPublish(int) -> decltype(static_cast<Client*>(nullptr)->publish(static_cast<const char*>(nullptr), static_cast<const uint8_t*>(nullptr), size_t(0), uint8_t(0), false), true) {
    return true;
}
template <class Client>
constexpr bool hasQosPublish(long) {
    return false;
}
template <class Client>
bool clientStreamsPublish(const Client&) {
    return hasQosPublish<Client>(0);
}

}  // namespace detail

template <class Client, class Sock>
class PubSubClientPort {
public:
    static constexpr bool kBlockingConnect = true;
    static constexpr uint16_t kMqttTimeoutS = 3;        // rule 9.2

    PubSubClientPort(Client& mqtt, Sock& sock) : mqtt_(mqtt), sock_(sock) {}

    // mqttTimeoutS: how long the client waits for the broker's answer (CONNACK, the rest of a
    // packet). loop() can block that long when a packet arrives in pieces.
    // host must outlive the client: PubSubClient 2.8.0 keeps the pointer (PubSubClient3 copies it).
    void begin(const char* host, uint16_t port, uint16_t mqttTimeoutS = kMqttTimeoutS) {
        mqtt_.setServer(host, port);
        mqtt_.setSocketTimeout(mqttTimeoutS);
    }

    // Blocks for the TCP connect and the CONNACK (bounded by the TCP timeout and kMqttTimeoutS).
    // Without a client id nothing is attempted (state() stays Disconnected) and a will without a
    // payload says "offline": with a null string PubSubClient3 3.3.2 fails every connect and
    // PubSubClient 2.8.0 reads address 0. The CONNECT packet must fit the client's buffer.
    void startConnect(const ConnectOptions& options) {
        if (options.clientId == nullptr) return;
        if (options.willTopic != nullptr) {
            mqtt_.connect(options.clientId, options.user, options.password, options.willTopic, 1, true,
                          options.willPayload == nullptr ? "offline" : options.willPayload);
        } else {
            mqtt_.connect(options.clientId, options.user, options.password);
        }
    }

    PortState state() { return mqtt_.connected() ? PortState::Connected : PortState::Disconnected; }
    void loop() { mqtt_.loop(); }

    // False: the packet was not sent. A packet that cannot fit the client's buffer (see
    // refusedUpFront) is refused before a byte is written: the connection stays. After any other
    // failure the connection has been closed. Both client versions return false after a short
    // socket write while they still count as connected, with part of the packet on the wire; a
    // further packet would then be read by the broker as the rest of it.
    bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain) {
        const bool sent = static_cast<bool>(mqtt_.publish(topic, payload, length, retain));
        if (!sent && refusedUpFront(topic, length)) return false;
        return closeUnlessSent(sent);
    }

    bool subscribe(const char* filter) { return closeUnlessSent(static_cast<bool>(mqtt_.subscribe(filter))); }

    bool publishDiscovery(const DiscoverySource& source) { return hakit::publishDiscovery(mqtt_, sock_, source); }

    // True when the socket's send buffer has room for the packet, so a publish returns at once.
    // On ESP8266 the buffer is 1072 bytes (2 x TCP_MSS in the default lwIP variant; 2920 in the
    // "higher bandwidth" one), so a larger packet is never "idle". Where the socket cannot tell
    // (see above) this does not compile unless HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE is defined.
    bool canPublishNow(size_t bytes) {
#if HAKIT_SOCKET_REPORTS_WRITABLE
        return static_cast<size_t>(sock_.availableForWrite()) >= bytes;
#else
#ifndef HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE
        static_assert(sizeof(Sock) == 0,
                      "publishIfIdle/canPublishNow cannot avoid blocking on this platform: the socket does not report "
                      "its free send buffer. Use publish(), or define HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE to accept that");
#endif
        (void)bytes;
        return true;
#endif
    }

    // False: canPublishNow() cannot be answered on this platform (see above).
    static constexpr bool canTellWritable() { return HAKIT_SOCKET_REPORTS_WRITABLE != 0; }

    void abort() { sock_.stop(); }
    void disconnect() { mqtt_.disconnect(); }

private:
    // The size check both clients make before writing: MQTT_MAX_HEADER_SIZE (5) + 2 + topic, for
    // 2.8.0 plus the payload.
    bool refusedUpFront(const char* topic, size_t length) {
        using detail::clientStreamsPublish;
        return publishPacketSize(topic, clientStreamsPublish(mqtt_) ? 0 : length) > static_cast<size_t>(mqtt_.getBufferSize());
    }

    bool closeUnlessSent(bool sent) {
        if (!sent && mqtt_.connected()) sock_.stop();
        return sent;
    }

    Client& mqtt_;
    Sock& sock_;
};

template <class Client, class Sock>
constexpr bool PubSubClientPort<Client, Sock>::kBlockingConnect;
template <class Client, class Sock>
constexpr uint16_t PubSubClientPort<Client, Sock>::kMqttTimeoutS;

}  // namespace hakit
