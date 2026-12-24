// Reference glue for a class M device: WiFi, MQTT, OTA around the App of app.h.
// Everything worth testing is in app.h and in the kit; this file only connects it to the board.

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>

#include <hakit/config_check.h>
#include <hakit/esp/platform.h>
#include <hakit/pubsubclient_port.h>
#include <hakit/wifi_selector.h>

#include "app.h"

#ifndef WIFI_SSID_2                    // an optional second network
#define WIFI_SSID_2 ""
#define WIFI_PASSWORD_2 ""
#endif

#ifndef RELAY_PIN                      // the on-board LED stands in for the relay (active low)
#ifdef LED_BUILTIN
#define RELAY_PIN LED_BUILTIN
#else
#define RELAY_PIN 2
#endif
#endif

HAKIT_REQUIRE_STRING(WIFI_SSID);
HAKIT_REQUIRE_STRING(WIFI_PASSWORD);
HAKIT_REQUIRE_STRING(MQTT_HOST);
HAKIT_REQUIRE_NONZERO(MQTT_PORT);
HAKIT_REQUIRE_STRING(MQTT_PASSWORD);
HAKIT_REQUIRE_STRING(OTA_PASSWORD);

typedef hakit::PubSubClientPort<PubSubClient, WiFiClient> Port;
typedef hakit::MqttLink<Port> Link;

static const hakit::WifiNetwork kNetworks[] = {{WIFI_SSID, WIFI_PASSWORD}, {WIFI_SSID_2, WIFI_PASSWORD_2}};
// The relay is idempotent, so nothing is cleared on connect. A cover subscribes to
// HA_TOPIC_COVER_POSITION_SET as well and lists it and HA_TOPIC_COVER_SET in clearOnConnect.
static const char* const kSubscriptions[] = {HA_SUB_COMMANDS};

static WiFiClient sock;
static PubSubClient mqtt(sock);
static Port port(mqtt, sock);
static hakit::WifiSelector wifi(kNetworks, 2);
static hakit::DiscoverySource discovery;
static hakit::LinkConfig linkConfig;
static Link mqttLink(port, linkConfig);
static App<Link> app(mqttLink);

// ESP8266: makes a panic count as a crash and report "exception" (rule 9.7). Empty on ESP32.
HAKIT_CRASH_MARK_CALLBACK();

static uint32_t randomBelow(uint32_t limit) { return static_cast<uint32_t>(random(static_cast<long>(limit))); }
static float readTemperature() { return NAN; }         // put the real sensor here; NAN is published as null

void setup() {
    pinMode(RELAY_PIN, OUTPUT);
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(HAKIT_SLUG);

    static char serial[13];
    hakit::esp::serialNumber(serial);
    discovery = hakit::makeDiscoverySource(HA_TOPIC_DISCOVERY, kDiscoveryPayload, sizeof kDiscoveryPayload - 1, serial);

    linkConfig.connect.clientId = HAKIT_SLUG;
    linkConfig.connect.user = HAKIT_SLUG;          // rule 10.8: the login is the slug
    linkConfig.connect.password = MQTT_PASSWORD;
    linkConfig.connect.willTopic = HA_TOPIC_AVAILABILITY;
    linkConfig.connect.willPayload = HA_PAYLOAD_OFFLINE;
    linkConfig.subscriptions = kSubscriptions;
    linkConfig.subscriptionCount = 1;
    linkConfig.discovery = &discovery;
    linkConfig.random = randomBelow;

    port.begin(MQTT_HOST, MQTT_PORT);
    hakit::esp::setTcpTimeout(sock, 2000);
    mqtt.setCallback([](char* topic, uint8_t* payload, unsigned int length) { mqttLink.onMessage(topic, payload, length); });
    app.setRestartReason(hakit::esp::restartReason());

    ArduinoOTA.setHostname(HAKIT_SLUG);
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]() { mqttLink.goOffline(); });    // "offline" before the update, rule 7.1
    ArduinoOTA.onError([](ota_error_t) { mqttLink.resume(); });
    ArduinoOTA.begin();
}

void loop() {
    const uint32_t now = millis();
    const bool networkUp = WiFi.status() == WL_CONNECTED;
    if (wifi.poll(now, networkUp)) WiFi.begin(wifi.current().ssid, wifi.current().password);

    app.setTemperature(readTemperature());
    app.setRssi(WiFi.RSSI());
    app.setUptime(hakit::esp::uptimeSeconds());
    app.loop(now, networkUp);
    digitalWrite(RELAY_PIN, app.relay() ? LOW : HIGH);

    ArduinoOTA.handle();               // a device with an actuator calls this only while it is idle (rule 10.5)
}
