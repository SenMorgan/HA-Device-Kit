#pragma once

// The device logic of the example, written against the kit only: no Arduino.h, time comes in as
// an argument. main.cpp is thin glue around it and the same class runs in the host tests
// (test/test_scenario_mains). Every class M project copies this shape.

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <hakit/json_state.h>
#include <hakit/mqtt_link.h>
#include <hakit/parse.h>
#include <hakit/state_filter.h>

#include "ha_discovery.h"

template <class Link>
class App {
public:
    explicit App(Link& link, const char* restartReason = "unknown") : link_(link), restartReason_(restartReason) {}

    // Inputs from the hardware glue.
    void setTemperature(float celsius) { temperature_ = celsius; }
    void setRssi(int dbm) { rssi_ = dbm; }
    void setUptime(uint32_t seconds) { uptimeS_ = seconds; }
    void setRestartReason(const char* token) { restartReason_ = token; }

    // Output to the hardware glue.
    bool relay() const { return relay_; }

    void loop(uint32_t now, bool networkUp) {
        switch (link_.poll(now, networkUp, true)) {
            case hakit::LinkEvent::Connected:
                relayStatePending_ = true;         // every retained control state, rule 4.3
                jsonAllowed_ = false;              // the JSON document waits for StatesDue
                break;
            case hakit::LinkEvent::Disconnected:
                jsonAllowed_ = false;
                break;
            case hakit::LinkEvent::Command:
                onCommand(link_.command().topic, link_.command().payload, link_.command().length);
                break;
            case hakit::LinkEvent::StatesDue:
                jsonAllowed_ = true;
                filter_.invalidate();              // unconditionally
                break;
            case hakit::LinkEvent::None:
                break;
        }

        if (!link_.connected()) return;
        if (relayStatePending_ && link_.publish(HA_TOPIC_CONTROL_STATE(relay), relay_ ? "ON" : "OFF", true)) {
            relayStatePending_ = false;
        }
        const float values[2] = {temperature_, static_cast<float>(rssi_)};
        if (jsonAllowed_ && filter_.isDue(values, now) && publishJson()) {
            filter_.markPublished(values, now);    // only after a successful publish, rule 7.6
        }
    }

private:
    void onCommand(const char* topic, const char* payload, size_t length) {
        if (strcmp(topic, HA_TOPIC_SET(relay)) != 0) return;
        bool on = false;
        if (hakit::parseOnOff(reinterpret_cast<const uint8_t*>(payload), length, on)) relay_ = on;
        relayStatePending_ = true;                 // also after a rejected command: HA shows the truth
    }

    bool publishJson() {
        char buffer[128];
        hakit::JsonState state(buffer, sizeof buffer);
        state.integer("rssi", rssi_)
            .str("restart_reason", restartReason_)
            .uinteger("uptime", uptimeS_)
            .num("temperature", temperature_, 1);
        return state.finish() && link_.publishState(state);
    }

    static constexpr float kMinChange[2] = {0.2f, 5.0f};   // °C, dB

    Link& link_;
    const char* restartReason_;
    hakit::StateFilter<2> filter_{kMinChange};
    float temperature_ = NAN;
    int rssi_ = 0;
    uint32_t uptimeS_ = 0;
    bool relay_ = false;
    bool relayStatePending_ = false;
    bool jsonAllowed_ = false;
};

template <class Link>
constexpr float App<Link>::kMinChange[2];
