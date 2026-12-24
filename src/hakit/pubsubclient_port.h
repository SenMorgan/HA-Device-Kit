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
//    not usable. There canPublishNow() answers true ("cannot tell") and canTellWritable() false.
//  - On the host the fake socket is asked.
#if defined(ARDUINO) && !defined(ESP8266)
#define HAKIT_SOCKET_REPORTS_WRITABLE 0
#else
#define HAKIT_SOCKET_REPORTS_WRITABLE 1
#endif
template <class Client, class Sock>
class PubSubClientPort {
public:
    static constexpr bool kBlockingConnect = true;
    static constexpr uint16_t kMqttTimeoutS = 3;        // rule 9.2

    PubSubClientPort(Client& mqtt, Sock& sock) : mqtt_(mqtt), sock_(sock) {}

    void begin(const char* host, uint16_t port) {
        mqtt_.setServer(host, port);
        mqtt_.setSocketTimeout(kMqttTimeoutS);
    }

    // Blocks for the TCP connect and the CONNACK (bounded by the TCP timeout and kMqttTimeoutS).
    void startConnect(const ConnectOptions& options) {
        if (options.willTopic != nullptr) {
            mqtt_.connect(options.clientId, options.user, options.password, options.willTopic, 1, true, options.willPayload);
        } else {
            mqtt_.connect(options.clientId, options.user, options.password);
        }
    }

    PortState state() { return mqtt_.connected() ? PortState::Connected : PortState::Disconnected; }
    void loop() { mqtt_.loop(); }

    // False: the packet was not sent, and the connection has been closed. Both client versions
    // return false after a short socket write while they still count as connected, with part of
    // the packet on the wire; a further packet would then be read by the broker as the rest of it.
    // (They also return false for a packet they refuse before writing: an empty topic, or with
    // 2.8.0 one larger than the buffer. That is a programming error and costs a reconnect too.)
    bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain) {
        return closeUnlessSent(static_cast<bool>(mqtt_.publish(topic, payload, length, retain)));
    }

    bool subscribe(const char* filter) { return closeUnlessSent(static_cast<bool>(mqtt_.subscribe(filter))); }

    bool publishDiscovery(const DiscoverySource& source) { return hakit::publishDiscovery(mqtt_, sock_, source); }

    // True when the socket's send buffer has room for the packet, so a publish returns at once.
    // Where the socket cannot tell (see above) this is always true: check canTellWritable().
    bool canPublishNow(size_t bytes) {
#if HAKIT_SOCKET_REPORTS_WRITABLE
        return static_cast<size_t>(sock_.availableForWrite()) >= bytes;
#else
        (void)bytes;
        return true;
#endif
    }

    // False: canPublishNow() cannot be answered on this platform and always says true.
    static constexpr bool canTellWritable() { return HAKIT_SOCKET_REPORTS_WRITABLE != 0; }

    void abort() { sock_.stop(); }
    void disconnect() { mqtt_.disconnect(); }

private:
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
