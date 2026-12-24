#ifndef HAKIT_DISCOVERY_MACROS_H
#define HAKIT_DISCOVERY_MACROS_H

/*
 * Home Assistant device discovery as one compile-time string literal (rule 6).
 * Preprocessor only: this header is valid C and C++ and declares nothing.
 * (It uses an include guard instead of "#pragma once" so that it can also be checked alone.)
 *
 * The project defines, before including it:
 *   HAKIT_SLUG            "smart-blinds"       topic root, hostname, MQTT client id (rule 3.1)
 *   HAKIT_DEVICE_ID       "smart_blinds"       the slug in snake_case (rule 3.2)
 *   HAKIT_DEVICE_CLASS    'M', 'B' or 'E'      mains, battery, event-driven (rule 1)
 *   HAKIT_FW_VERSION      "2.0.0"
 *   HAKIT_REPO_URL        "https://..."
 *   HAKIT_EXPIRE_AFTER_S  1860                 bare integer; default 900 for M, mandatory for B,
 *                                              optional for E (no exp_aft when undefined)
 *   HAKIT_NO_SERIAL                            optional: no "sn" slot
 *
 * Usage:
 *   HAKIT_DISCOVERY(kPayload,
 *       HA_BEGIN("Smart Blinds", "Maker", "D1 mini", "rev1")
 *       HA_SENSOR(temperature, HA_MEASUREMENT("temperature", "°C", 1))
 *       HA_SWITCH(child_lock, HA_NAME("Child lock") HA_CONFIG)
 *       HA_END);
 *
 * Every component macro and every fragment expands to a string literal that begins with a comma.
 * Keys are identifiers in snake_case and must not be names of macros. Text arguments are put into
 * the JSON as they are: escape a quote or a backslash yourself.
 *
 * HA_BEGIN emits the mandatory diagnostics (rules 8.1-8.3), so the state document of every device
 * must carry their keys:
 *   rssi            dBm, disabled by default. Home Assistant keeps the user's choice: an entity the
 *                   owner enabled stays enabled, but a NEW entity (new unique id) starts disabled,
 *                   so after a migration the owner enables it again if its history matters.
 *   restart_reason  one of HA_RESTART_REASON_OPS
 *   uptime          class M: seconds since boot, shown as the boot time
 *   awake_ms        class B: length of the previous wake-up
 *
 * Object-id override for a migration (rule 12.1): the object id is <device_id>_<key> unless the
 * project defines HA_OID_<key> WITH A LEADING COMMA before the payload is built:
 *   #define HA_OID_water_temperature , "pool_monitor_upper_water_temperature"
 * An override is permanent: Home Assistant applies def_ent_id again whenever a deleted registry
 * entry is restored, so removing the line in a later release renames the entity the next time
 * the device is removed and announced again (docs/EXPERIMENTS.md, e9).
 * This also works for rssi, restart_reason and awake_ms. It deliberately does NOT work for uptime:
 * the entity changed its meaning (seconds -> boot time) and must not continue an old history
 * (docs/EXPERIMENTS.md, e6).
 */

#include "restart_reason.h"

#if !defined(HAKIT_SLUG) || !defined(HAKIT_DEVICE_ID) || !defined(HAKIT_DEVICE_CLASS) || \
    !defined(HAKIT_FW_VERSION) || !defined(HAKIT_REPO_URL)
#error "Define HAKIT_SLUG, HAKIT_DEVICE_ID, HAKIT_DEVICE_CLASS, HAKIT_FW_VERSION and HAKIT_REPO_URL before including hakit/discovery_macros.h"
#endif

#if HAKIT_DEVICE_CLASS != 'M' && HAKIT_DEVICE_CLASS != 'B' && HAKIT_DEVICE_CLASS != 'E'
#error "HAKIT_DEVICE_CLASS must be 'M' (mains), 'B' (battery) or 'E' (event-driven)"
#endif

#if HAKIT_DEVICE_CLASS == 'M' && !defined(HAKIT_EXPIRE_AFTER_S)
#define HAKIT_EXPIRE_AFTER_S 900
#endif

#if HAKIT_DEVICE_CLASS == 'B' && !defined(HAKIT_EXPIRE_AFTER_S)
#error "A class B device must define HAKIT_EXPIRE_AFTER_S: longest publish interval x 2 + 60 s (rule 7.3)"
#endif

/* ---- Helpers ---------------------------------------------------------------------------- */

#define HA_STR_(x) #x
#define HA_STR(x)  HA_STR_(x)

#define HA_SECOND_(a, b, ...) b
#define HA_SECOND(...)        HA_SECOND_(__VA_ARGS__)
#define HA_OID(key)           HA_SECOND(HA_OID_##key, HAKIT_DEVICE_ID "_" #key, ~)

/* ---- Topics (string literals) --------------------------------------------------------------- */

#define HA_TOPIC_DISCOVERY           "homeassistant/device/" HAKIT_DEVICE_ID "/config"
#define HA_TOPIC_HA_STATUS           "homeassistant/status"
#define HA_TOPIC_STATE               HAKIT_SLUG "/state"
#define HA_TOPIC_AVAILABILITY        HAKIT_SLUG "/availability"
#define HA_TOPIC_SET(key)            HAKIT_SLUG "/" #key "/set"
#define HA_TOPIC_CONTROL_STATE(key)  HAKIT_SLUG "/" #key "/state"
#define HA_TOPIC_EVENT(key)          HAKIT_SLUG "/" #key "/event"
#define HA_TOPIC_COVER_SET           HAKIT_SLUG "/cover/set"
#define HA_TOPIC_COVER_POSITION_SET  HAKIT_SLUG "/cover/position/set"
#define HA_TOPIC_COVER_POSITION      HAKIT_SLUG "/cover/position"
#define HA_TOPIC_COVER_STATE         HAKIT_SLUG "/cover/state"
#define HA_SUB_COMMANDS              HAKIT_SLUG "/+/set"
#define HA_PAYLOAD_ONLINE            "online"
#define HA_PAYLOAD_OFFLINE           "offline"
#define HA_EVENT_PRESS               "{\"event_type\":\"press\"}"

/* ---- Fragments for "extra" (each begins with a comma) ------------------------------------- */

#define HA_NONE                ""
#define HA_NAME(x)             ",\"name\":\"" x "\""
#define HA_NAME_NULL           ",\"name\":null"
#define HA_DEV_CLA(x)          ",\"dev_cla\":\"" x "\""
#define HA_UNIT(x)             ",\"unit_of_meas\":\"" x "\""
#define HA_STAT_MEASUREMENT    ",\"stat_cla\":\"measurement\""
#define HA_PRECISION(n)        ",\"sug_dsp_prc\":" HA_STR(n)
/* A measured value: device class, unit, state class and display precision together (rule 6.6). */
#define HA_MEASUREMENT(dev_cla, unit, n) HA_DEV_CLA(dev_cla) HA_UNIT(unit) HA_STAT_MEASUREMENT HA_PRECISION(n)
#define HA_ENUM(ops)           ",\"dev_cla\":\"enum\",\"ops\":[" ops "]"
#define HA_DIAGNOSTIC          ",\"ent_cat\":\"diagnostic\""
#define HA_CONFIG              ",\"ent_cat\":\"config\""
#define HA_DISABLED            ",\"en\":false"
#define HA_ICON(x)             ",\"ic\":\"" x "\""
/* For HA_NUMBER ("box" or "slider") and HA_TEXT ("text" or "password"). */
#define HA_MODE(x)             ",\"mode\":\"" x "\""

#ifdef HAKIT_EXPIRE_AFTER_S
#define HA_EXPIRE              ",\"exp_aft\":" HA_STR(HAKIT_EXPIRE_AFTER_S)
#else
#define HA_EXPIRE              ""
#endif

/* Classes B and E are asleep when Home Assistant sends a command: it is retained and the entity
   is optimistic (rule 5.3). */
#if HAKIT_DEVICE_CLASS == 'M'
#define HA_RETAINED_COMMAND_   ""
#else
#define HA_RETAINED_COMMAND_   ",\"ret\":true,\"opt\":true"
#endif

/* ---- Components ----------------------------------------------------------------------------- */

#define HA_CMP_ID_(platform, key, object_id, extra) \
    "\"" #key "\":{\"p\":\"" platform "\",\"uniq_id\":\"" HAKIT_DEVICE_ID "_" #key "\",\"def_ent_id\":\"" platform "." object_id "\"" extra "}"
#define HA_CMP_(platform, key, extra)    HA_CMP_ID_(platform, key, HA_OID(key), extra)
#define HA_VAL_TPL_(key)                 ",\"val_tpl\":\"{{ value_json." #key " }}\""

/* Any component. platform is a string literal, key a bare token. */
#define HA_CMP(platform, key, extra)     "," HA_CMP_(platform, key, extra)

/* A component that existed in an earlier firmware and must disappear from Home Assistant (rule 6.9). */
#define HA_REMOVED(platform, key)        ",\"" #key "\":{\"p\":\"" platform "\"}"

/* A value of the JSON state document. The template is fixed: {{ value_json.<key> }}. */
#define HA_SENSOR(key, extra)            HA_CMP("sensor", key, HA_VAL_TPL_(key) HA_EXPIRE extra)
/* The JSON value is "ON" or "OFF". */
#define HA_BINARY_SENSOR(key, extra)     HA_CMP("binary_sensor", key, HA_VAL_TPL_(key) HA_EXPIRE extra)

/* A control with its own retained state topic (rule 4.3). */
#define HA_CONTROL(platform, key, extra) \
    HA_CMP(platform, key, ",\"cmd_t\":\"" HA_TOPIC_SET(key) "\",\"stat_t\":\"" HA_TOPIC_CONTROL_STATE(key) "\"" HA_RETAINED_COMMAND_ extra)
#define HA_SWITCH(key, extra)            HA_CONTROL("switch", key, extra)
#define HA_NUMBER(key, min, max, step, extra) \
    HA_CONTROL("number", key, ",\"min\":" HA_STR(min) ",\"max\":" HA_STR(max) ",\"step\":" HA_STR(step) extra)
#define HA_TEXT(key, extra)              HA_CONTROL("text", key, extra)

/* A button has no state and its command is never retained. */
#define HA_BUTTON(key, extra)            HA_CMP("button", key, ",\"cmd_t\":\"" HA_TOPIC_SET(key) "\"" extra)

/* The one cover of a device, key "cover", with the four topics of rule 4.5. */
#define HA_COVER(extra) \
    HA_CMP("cover", cover, ",\"cmd_t\":\"" HA_TOPIC_COVER_SET "\",\"set_pos_t\":\"" HA_TOPIC_COVER_POSITION_SET \
           "\",\"pos_t\":\"" HA_TOPIC_COVER_POSITION "\",\"stat_t\":\"" HA_TOPIC_COVER_STATE "\"" extra)

/* types: the quoted, comma-separated event types, e.g. "\"press\",\"long_press\"". */
#define HA_EVENT(key, types, extra) \
    HA_CMP("event", key, ",\"stat_t\":\"" HA_TOPIC_EVENT(key) "\",\"evt_typ\":[" types "]" extra)

/* ---- The document ------------------------------------------------------------------------- */

#ifdef HAKIT_NO_SERIAL
#define HA_SERIAL_SLOT_        ""
#else
#define HA_SERIAL_SLOT_        ",\"sn\":\"############\""
#endif

#if HAKIT_DEVICE_CLASS == 'M'
#define HA_AVAILABILITY_       "\"avty_t\":\"" HA_TOPIC_AVAILABILITY "\","
/* Not through HA_OID: see the note about uptime at the top. */
#define HA_CLASS_DIAGNOSTICS_ \
    "," HA_CMP_ID_("sensor", uptime, HAKIT_DEVICE_ID "_uptime", \
        ",\"val_tpl\":\"{{ (now() - timedelta(seconds=value_json.uptime | int)).isoformat() }}\"" \
        HA_EXPIRE HA_DEV_CLA("uptime") HA_DIAGNOSTIC)
#elif HAKIT_DEVICE_CLASS == 'B'
#define HA_AVAILABILITY_       ""
#define HA_CLASS_DIAGNOSTICS_ \
    HA_SENSOR(awake_ms, HA_NAME("Awake time") HA_MEASUREMENT("duration", "ms", 0) HA_DIAGNOSTIC)
#else
#define HA_AVAILABILITY_       ""
#define HA_CLASS_DIAGNOSTICS_  ""
#endif

/* Opens the document. name, mf, mdl, hw are string literals. */
#define HA_BEGIN(name, mf, mdl, hw) \
    "{\"dev\":{\"ids\":\"" HAKIT_DEVICE_ID "\",\"name\":\"" name "\",\"mf\":\"" mf "\",\"mdl\":\"" mdl "\",\"hw\":\"" hw \
    "\",\"sw\":\"" HAKIT_FW_VERSION "\"" HA_SERIAL_SLOT_ "}," \
    "\"o\":{\"name\":\"" HAKIT_SLUG "\",\"sw\":\"" HAKIT_FW_VERSION "\",\"url\":\"" HAKIT_REPO_URL "\"}," \
    HA_AVAILABILITY_ "\"stat_t\":\"" HA_TOPIC_STATE "\",\"cmps\":{" \
    HA_CMP_("sensor", rssi, HA_VAL_TPL_(rssi) HA_EXPIRE HA_MEASUREMENT("signal_strength", "dBm", 0) HA_DIAGNOSTIC HA_DISABLED) \
    HA_SENSOR(restart_reason, HA_NAME("Restart reason") HA_ENUM(HA_RESTART_REASON_OPS) HA_DIAGNOSTIC) \
    HA_CLASS_DIAGNOSTICS_

#define HA_END "}}"

#endif /* HAKIT_DISCOVERY_MACROS_H */
