#pragma once

// Port adapter for PubSubClient-compatible clients: hmueller01/PubSubClient3 3.3.2 (the default),
// knolleary/PubSubClient 2.8.0, and FakePubSubClient in host tests.
//
//   WiFiClient sock;
//   PubSubClient mqtt(sock);
//   hakit::PubSubClientPort<PubSubClient, WiFiClient> port(mqtt, sock);
//   hakit::MqttLink<decltype(port)> link(port, config);
//   // setup():
//   port.begin(MQTT_HOST, MQTT_PORT);
//   mqtt.setCallback([](char* t, uint8_t* p, unsigned int n) { link.onMessage(t, p, n); });
//   hakit::esp::setTcpTimeout(sock, 2000);
//
// The state document goes through the client's packet buffer: call mqtt.setBufferSize() when
// 7 + topic + document exceeds 256 bytes. Discovery is streamed and needs no buffer.

#include <stddef.h>
#include <stdint.h>

#include "discovery.h"
#include "mqtt_port.h"

namespace hakit {

namespace detail {
// Sock::availableForWrite() where the socket class has one (ESP8266 WiFiClient, the fake) ...
template <class Sock>
auto socketCanTake(Sock& sock, size_t bytes, int) -> decltype(sock.availableForWrite(), bool()) {
    return static_cast<size_t>(sock.availableForWrite()) >= bytes;
}
// ... and "cannot tell" where it has none.
template <class Sock>
bool socketCanTake(Sock&, size_t, long) {
    return true;
}
template <class Sock>
auto socketReportsWritable(Sock& sock, int) -> decltype(sock.availableForWrite(), bool()) {
    return true;
}
template <class Sock>
bool socketReportsWritable(Sock&, long) {
    return false;
}
}  // namespace detail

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

    bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain) {
        return static_cast<bool>(mqtt_.publish(topic, payload, length, retain));
    }

    bool subscribe(const char* filter) { return static_cast<bool>(mqtt_.subscribe(filter)); }

    bool publishDiscovery(const DiscoverySource& source) { return hakit::publishDiscovery(mqtt_, sock_, source); }

    // True when the socket's send buffer has room for the packet, so a publish returns at once.
    // On a socket class without availableForWrite() this is always true: see canTellWritable().
    bool canPublishNow(size_t bytes) { return detail::socketCanTake(sock_, bytes, 0); }

    // False: canPublishNow() cannot be answered on this platform and always says true.
    bool canTellWritable() { return detail::socketReportsWritable(sock_, 0); }

    void abort() { sock_.stop(); }
    void disconnect() { mqtt_.disconnect(); }

private:
    Client& mqtt_;
    Sock& sock_;
};

template <class Client, class Sock>
constexpr bool PubSubClientPort<Client, Sock>::kBlockingConnect;
template <class Client, class Sock>
constexpr uint16_t PubSubClientPort<Client, Sock>::kMqttTimeoutS;

}  // namespace hakit
