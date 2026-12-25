# Interfaces of ha-device-kit 1.0.0

The complete public interface, signatures only. A project that adopts the kit reads this file,
`docs/RULES.md` and `docs/MIGRATION-CHECKLIST.md`; the headers carry the full comments.

Everything named here is frozen for the major version (`CLAUDE.md`, "Versioning"). Names in a
`detail` namespace, names ending in `_` and private members are not part of it.

Pin, in three places of a project, always the same tag:

| Where | What |
|---|---|
| `platformio.ini` | `lib_deps = https://github.com/SenMorgan/ha-device-kit.git#v1.0.0` |
| `.github/workflows/ci.yml` | `uses: SenMorgan/ha-device-kit/.github/workflows/device-ci.yml@v1.0.0` |
| local contract image | `docker build -t hakit-contract:1.0.0 "https://github.com/SenMorgan/ha-device-kit.git#v1.0.0:contract"` |

Minimum Home Assistant: 2026.12.2. Tested: 2026.12.2 and 2026.12.3.

## 1. What every project must know

1. **Blocking budget of `MqttLink::poll`.** `poll(now, networkUp, false)` starts no connect and no
   announce, but it still calls the client's `loop()`, which can block for up to the MQTT timeout
   (3 s) when a packet arrives in pieces. A connect on ESP8266 with a host name can take up to
   about 7 s (name lookup, 2 s TCP timeout, 3 s for the CONNACK); with an IP address about 5 s.
   An announce (subscriptions, discovery, `online`) writes several packets, each bounded by the
   2 s TCP timeout.
2. **`publishIfIdle` exists on ESP8266 only**, and only for packets of up to 1072 bytes (the TCP
   send buffer of the default lwIP variant). On ESP32 with core 2.x it is a compile error unless
   the project defines `HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE`; a socket write there can block for
   about 10 s and a name lookup for about 14 s.
3. **A failed `publish` or `subscribe` closes the connection.** The client libraries leave half a
   packet on the wire; the port closes the socket, the will says `offline`, `MqttLink` reports
   `Disconnected` and connects again after the reconnect pause. A packet that cannot fit the
   client buffer (PubSubClient 2.8.0: 7 + topic + payload; PubSubClient3: 7 + topic) is refused
   before anything is written: `publish` returns false and the connection stays. That message is
   never sent: size the buffer (`setBufferSize`). PubSubClient3 3.3.2 has one upstream bug here
   (code-read, not run): if `endPublish()` meets a dead connection, the bytes still buffered are
   not discarded and can prefix the first streamed publish on the next connection; it heals after
   one more reconnect.
4. **A received command never survives a disconnect.** The inbox is emptied when the connection is
   lost, in `goOffline()` and before every announce. `poll` with `networkUp == false` drops a
   connection that still counts as open, so a short WiFi loss costs one reconnect. **A command can
   still arrive late:** an outage beyond the access point leaves the network "up", and TCP can
   then deliver a command up to about the keep-alive time (15 s by default, about 30 s with
   PubSubClient's ping timeout) after it was sent. A project that drives a motor or anything else
   where timing matters must treat commands as possibly late.
5. **Every non-idempotent command topic belongs in `LinkConfig::clearOnConnect`** (rule 5.2):
   the `<slug>/<key>/set` topics, and for a cover both `<slug>/cover/set` and
   `<slug>/cover/position/set`. The second is one level deeper, so `<slug>/+/set` matches neither
   as a list entry nor as a subscription; a retained position that is not listed moves the blind on
   every reconnect. The clearing publish can be refused by the broker's ACL without any error: the device's
   login needs write access to `<slug>/#`, including its own `/set` topics.
6. **Broker login.** Each device has its own login, the user name equals the slug (rule 10.8).
7. **One `Storage` holds one blob (one magic).** A second kind of data needs its own storage
   (another flash region, another RTC range). `SafeModeCounter` is a second kind. `saveBlob`
   returns false rather than overwrite an intact blob of another magic. After a layout change (a
   new magic, a moved RTC range; RTC memory survives an OTA restart) the project calls
   `eraseStorage` for storage it owns, section 3.11.
8. **Zero a struct before filling it** (`memset(&s, 0, sizeof s)`) and before `saveBlob`: padding
   bytes are part of the stored image and of the "unchanged, do not write" comparison.
9. **`defaultFlashRegion()`'s second slot is the old EEPROM sector.** A project whose old firmware
   kept data there uses `belowEepromFlashRegion()` (only without a filesystem) and reads the old
   data once with the EEPROM library, never committing.
10. **Battery devices:** call `sock.setNoDelay(true)` so that the last small packet leaves before
    the radio is switched off.
11. **The discovery header belongs in ONE translation unit.** `HAKIT_DISCOVERY` defines a `static`
    array; every further file that includes it adds a copy of the payload to the flash image.
12. **`HA_OID_<key>` overrides are permanent** (docs/EXPERIMENTS.md, e9), and `uptime` never takes
    one.
13. **First state after a first-ever discovery** needs a pause on a real broker, see
    docs/EXPERIMENTS.md, b4. Class M has it (10 s). Class B: see rule 6.10.
14. **Do not name a global `link`** (`unistd.h` declares a function of that name).
15. **ESP8266: add `HAKIT_CRASH_MARK_CALLBACK();` to the `src/` file that contains `setup()`**
    (section 3.14). Without it a panic, `abort`, failed assert or failed `new` restarts as
    `software`, which resets the crash count. In `lib/` it is silently left out of the firmware.
    Even with it, safe mode does not catch a panic in a global constructor or in `setup()` before
    `SafeModeCounter::begin()`, nor crashes that come later than `stableAfterMs` (default 60 s)
    after the boot: the count is cleared by then and never accumulates.
16. **One task, from `loop()` or `setup()`.** `poll`, `publish*`, `onMessage*` and `goOffline` must not be
    called from a `Ticker`, an `os_timer`, an asynchronous web handler or an interrupt. On ESP8266
    a socket write that has to wait yields, and a yield outside the main loop is a panic; on ESP32
    it is a data race. Set a flag there and act on it in `loop()`.
17. **The client callback only calls `onMessage`.** PubSubClient has one buffer for both directions:
    a publish inside the callback overwrites the topic and payload being read, and `goOffline()`
    closes the socket under `loop()`. The payload is not terminated: `strcmp` on it, or writing
    `payload[length] = 0`, works by luck or runs past the buffer. `command()` is a terminated copy.
18. **What a pointer points to must outlive the link:** the arrays, strings and the
    `DiscoverySource` in `LinkConfig`, and the host name given to `PubSubClientPort::begin`
    (PubSubClient 2.8.0 keeps the pointer, PubSubClient3 copies the text). No `String::c_str()` of
    a temporary, no local buffer.
19. **These objects are global or static, never local.** `MqttLink` with the default inbox takes about
    1.3 KB and one `Message` about 240 bytes; the ESP8266 has 4 KB of stack in all.
20. **`poll(now, networkUp, mayBlock)`** takes two `bool` next to each other: swapped arguments
    compile. The network comes first.
21. **Return values are `[[nodiscard]]`** where ignoring them loses something: a command, a failed
    store, an unsent message. Write `(void)` in front where nothing can be done about it.
22. **The CONNECT packet must fit the client buffer** (256 bytes by default): 15 bytes, plus 2 and the
    length for each of client id, will topic, `offline`, user and password. With a 40-character
    slug that leaves about 90 characters for the password; otherwise call `setBufferSize`.
23. **Native tests** run with the project root as the working directory; a native environment
    needs `-DUNITY_INCLUDE_DOUBLE` for assertions on `double`.

## 2. Settings and files of a project

### 2.1 Setting names (build flags, from `platformio_override.ini`)

`WIFI_SSID`, `WIFI_PASSWORD`, optional `WIFI_SSID_2`, `WIFI_PASSWORD_2` (a third pair, `_3`,
follows the same pattern); `MQTT_HOST`, `MQTT_PORT`, `MQTT_PASSWORD`; `OTA_PASSWORD` (generated by the
template from `ota_password`, never written as a flag by hand). There is no `MQTT_USER`: the
login is `HAKIT_SLUG`. Hostname and MQTT client id are `HAKIT_SLUG` as well. Optional:
`HAKIT_SLUG` and `HAKIT_DEVICE_ID` for a second instance, `HA_OID_<key>` for a customised
entity id. Mandatory settings are checked with `HAKIT_REQUIRE_STRING` / `HAKIT_REQUIRE_NONZERO`.

### 2.2 `platformio.ini` and the override file (templates/)

```ini
; platformio.ini (tracked)
[platformio]
extra_configs = platformio_override.ini

[firmware]
build_flags = -std=gnu++17 -Wall -Wextra ${override.build_flags} '-DOTA_PASSWORD="${override.ota_password}"'

[env:d1_mini_ota]
upload_protocol = espota
upload_port = ${override.ota_host}
upload_flags = --port=8266 --host_port=41000 --auth=${override.ota_password}     ; ESP32: --port=3232
```

```ini
; platformio_override.ini (git-ignored; the .example file is tracked with *** values)
[override]
ota_password = ***
ota_host = my-device.local
build_flags =
    '-DWIFI_SSID="***"'
    ...
```

- The override file only *adds* flags: the tracked flags cannot be lost by a mistake in it.
- One value, `ota_password`, feeds the firmware define and `--auth`.
- Without the override file the build stops with `No section: 'override'`; CI copies the example.
- Values must not contain `'`, `"`, `$`, `%` or a space at either end.
- `python tools/check_template.py --show` proves all of this with `pio project config`.
- `.gitignore` (templates/gitignore): `platformio_override.ini`, `.pio/`, `.vscode/` (PlatformIO
  writes the build flags, with the credentials, into `.vscode/c_cpp_properties.json`).

### 2.3 Files after the migration

`platformio.ini`, `platformio_override.ini.example`, `.gitignore`, `lib/defs/def.h` (identity
macros), `lib/defs/migration_ids.h` (the `HA_OID_` overrides, kept for good),
`lib/ha_discovery/ha_discovery.h` (`HAKIT_DISCOVERY(kDiscoveryPayload, …)`),
`test/test_discovery/test_main.cpp` (golden assertion that writes `contract/discovery.json`),
`contract/discovery.json`, `contract/expected.yaml`, `contract/test_contract.py`,
`contract/pytest.ini`, optional `contract/lint_waivers.yaml`, `.github/workflows/ci.yml`.

### 2.4 Commands

```powershell
pio test -e native                                             # layers 1 and 2
$env:HAKIT_UPDATE_GOLDEN=1; pio test -e native -f test_discovery; Remove-Item Env:HAKIT_UPDATE_GOLDEN
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:1.0.0 python -m hakit_contract.lint contract
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:1.0.0 pytest contract -q      # layer 3
python <kit>/tools/check_secrets.py .
python <kit>/tools/check_version.py --tag v2.0.0 --define HAKIT_FW_VERSION --file lib/defs/def.h
```

### 2.5 Fixed values

Class M: `exp_aft` 900 s; heartbeat 300 000 ms; states 10 000 ms after discovery; jitter below
5 000 ms after Home Assistant's `online`; reconnect pause 5, 10, 20, 40, 60 s; TCP timeout 2 s;
MQTT timeout 3 s. Class B: `HAKIT_EXPIRE_AFTER_S` mandatory (rule 7.3); discovery refresh
86 400 s. Serial slot: 12 characters. Discovery payload: more than 256 and at most 16 384 bytes
(`HAKIT_DISCOVERY_MAX_BYTES`). OTA: device port 8266 (ESP8266) or 3232 (ESP32), host port 41000.
Safe mode: 3 crash boots, stable after 60 s. WiFi: attempt 20 s, penalty 60 s doubling to 600 s,
return to the preferred network offered after 6 h.

## 3. Firmware headers

`#include <hakit.h>` includes every pure header. Not included by it:
`<hakit/discovery_macros.h>` (needs the identity macros first), `<hakit/esp/platform.h>` (board
headers), `<hakit/testing/*.h>` (host only). Namespace `hakit` unless stated.

### 3.1 `version.h`

`HAKIT_VERSION "1.0.0"`, `HAKIT_VERSION_MAJOR`, `HAKIT_VERSION_MINOR`, `HAKIT_VERSION_PATCH`.

### 3.2 `ids.h`, `config_check.h`, `crc32.h`, `pgm.h`

```cpp
constexpr size_t kMaxSlugLength = 40;
constexpr bool isSlug(const char* s);
constexpr bool isDeviceIdOf(const char* id, const char* slug);
constexpr bool notEmpty(const char* s);

HAKIT_CHECK_IDS();                    // static_asserts on HAKIT_SLUG and HAKIT_DEVICE_ID
HAKIT_REQUIRE_STRING(NAME);           // a string-literal setting is not empty (also -DNAME=)
HAKIT_REQUIRE_NONZERO(NAME);          // a numeric setting is set and not 0

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len);   // start with 0xFFFFFFFF
uint32_t crc32Final(uint32_t crc);
uint32_t crc32(const uint8_t* data, size_t len);
```

`pgm.h` gives `PROGMEM`, `memcpy_P` and `pgm_read_byte` on the host.

### 3.3 `discovery_macros.h` (valid C and C++, preprocessor only)

The project defines first: `HAKIT_SLUG`, `HAKIT_DEVICE_ID`, `HAKIT_DEVICE_CLASS` (`'M'`, `'B'`
or `'E'`), `HAKIT_FW_VERSION`, `HAKIT_REPO_URL`; optional `HAKIT_EXPIRE_AFTER_S` (bare integer;
default 900 for M, mandatory for B, optional for E), `HAKIT_NO_SERIAL`.

Topics and payloads (string literals):

| Macro | Value |
|---|---|
| `HA_TOPIC_DISCOVERY` | `homeassistant/device/<device_id>/config` |
| `HA_TOPIC_HA_STATUS` | `homeassistant/status` |
| `HA_TOPIC_STATE` | `<slug>/state` |
| `HA_TOPIC_AVAILABILITY` | `<slug>/availability` |
| `HA_TOPIC_SET(key)` | `<slug>/<key>/set` |
| `HA_TOPIC_CONTROL_STATE(key)` | `<slug>/<key>/state` |
| `HA_TOPIC_EVENT(key)` | `<slug>/<key>/event` |
| `HA_TOPIC_COVER_SET`, `HA_TOPIC_COVER_POSITION_SET`, `HA_TOPIC_COVER_POSITION`, `HA_TOPIC_COVER_STATE` | `<slug>/cover/set`, `/cover/position/set`, `/cover/position`, `/cover/state` |
| `HA_SUB_COMMANDS` | `<slug>/+/set` (does not match `cover/position/set`) |
| `HA_PAYLOAD_ONLINE`, `HA_PAYLOAD_OFFLINE` | `online`, `offline` |
| `HA_EVENT_PRESS` | `{"event_type":"press"}` |

The document:

```c
HA_BEGIN(name, mf, mdl, hw)                 /* opens it; emits rssi, restart_reason and uptime (M) or awake_ms (B) */
HA_END
HA_SENSOR(key, extra)                       /* value_json.<key>, exp_aft */
HA_BINARY_SENSOR(key, extra)                /* value_json.<key> must be "ON"/"OFF", exp_aft */
HA_SWITCH(key, extra)                       /* <slug>/<key>/set and <slug>/<key>/state */
HA_NUMBER(key, min, max, step, extra)       /* bare numbers, no parentheses */
HA_TEXT(key, extra)
HA_BUTTON(key, extra)                       /* <slug>/<key>/set, payload "PRESS" */
HA_COVER(extra)                             /* key "cover", the four cover topics */
HA_EVENT(key, types, extra)                 /* types: "\"press\",\"hold\"" */
HA_CONTROL(platform, key, extra)            /* any platform with cmd_t and stat_t */
HA_CMP(platform, key, extra)                /* any platform, nothing added */
HA_REMOVED(platform, key)                   /* tombstone of a removed component (rule 6.9) */
```

Fragments for `extra` (each begins with a comma; `HA_NONE` for none): `HA_NAME(x)`,
`HA_NAME_NULL`, `HA_DEV_CLA(x)`, `HA_UNIT(x)`, `HA_STAT_MEASUREMENT`, `HA_PRECISION(n)`,
`HA_MEASUREMENT(dev_cla, unit, n)`, `HA_ENUM(ops)`, `HA_DIAGNOSTIC`, `HA_CONFIG`, `HA_DISABLED`,
`HA_ICON(x)`, `HA_MODE(x)`, `HA_EXPIRE`. Helpers: `HA_STR(x)`, `HA_OID(key)`.

Classes B and E: every control is announced retained and optimistic (rule 5.3).

Object-id override: `#define HA_OID_<key> , "<object id>"` (with the leading comma) before the
payload is built. Works for every key including `rssi`, `restart_reason`, `awake_ms`; ignored
for `uptime`.

State document keys the device must send: `rssi`, `restart_reason` (a token of
`HA_RESTART_REASON_OPS`), `uptime` in seconds (M) or `awake_ms` (B), plus one key per sensor
and binary sensor.

### 3.4 `discovery.h`

```cpp
#define HAKIT_DISCOVERY_MAX_BYTES 16384
HAKIT_DISCOVERY(name, json);          // static const char name[] PROGMEM; three static_asserts:
                                      // longer than 256, not above the maximum, well-formed JSON shape

constexpr size_t kSerialLength = 12;
constexpr size_t kNoSerial = SIZE_MAX;
struct DiscoverySource { const char* topic; const char* payload; size_t length; size_t serialOffset; char serial[13]; };

DiscoverySource makeDiscoverySource(const char* topic, const char* payload_P, size_t length, const char* serial12);
size_t   readDiscovery(const DiscoverySource& source, size_t offset, uint8_t* out, size_t maxLen);
uint32_t discoveryCrc(const DiscoverySource& source);
template <class Client, class Sock>
bool publishDiscovery(Client& mqtt, Sock& sock, const DiscoverySource& source);   // retained; on failure sock.stop()
```

The shape check is stricter than JSON: it rejects whitespace between tokens and nesting above
16. The macros emit neither; a hand-written payload must be compact.

`length` is `sizeof(name) - 1`. A serial that is `nullptr` or not 12 characters leaves the slot
as it is.

### 3.5 `json_state.h`, `parse.h`

```cpp
class JsonState {
    JsonState(char* buffer, size_t size);
    JsonState& num(const char* key, float value, uint8_t decimals);    // NaN or infinite -> null
    JsonState& integer(const char* key, long value);              // uint32_t, float, 64 bits: do not compile
    JsonState& uinteger(const char* key, unsigned long value);    // float, 64 bits: do not compile
    JsonState& str(const char* key, const char* value);                // nullptr -> null; escapes
    JsonState& null(const char* key);
    bool finish();                     // false: it did not fit
    bool ok() const;                   // finished and complete
    const char* c_str() const;
    size_t length() const;
};

bool payloadEquals(const uint8_t* payload, size_t length, const char* literal);
bool parseOnOff(const uint8_t* payload, size_t length, bool& on);                  // exactly "ON" / "OFF"
bool parseNumber(const uint8_t* payload, size_t length, double& value);            // independent of the C locale
bool parseIntInRange(const uint8_t* payload, size_t length, long lo, long hi, long& value);
int  parseOption(const uint8_t* payload, size_t length, const char* const* options, size_t count);   // index or -1
```

### 3.6 `state_filter.h`, `freshness_latch.h`

```cpp
template <size_t N> class StateFilter {
    static constexpr float kHeartbeatOnly;                 // this value never triggers by change
    explicit StateFilter(const float (&minChange)[N], uint32_t heartbeatMs = 300000);
    bool isDue(const float (&values)[N], uint32_t now) const;
    void markPublished(const float (&values)[N], uint32_t now);
    void invalidate();                                     // the next isDue() is true
};
```

`minChange[i] <= 0` means "any difference". A change between a number and NaN is always due.

```cpp
class FreshnessLatch {
    explicit FreshnessLatch(uint32_t timeoutMs);
    void mark(uint32_t now);
    bool isFresh(uint32_t now);
    void reset();
};
```

### 3.7 `reconnect_policy.h`, `discovery_schedule.h`, `inbox.h`

```cpp
class ReconnectPolicy {
    explicit ReconnectPolicy(uint32_t minMs = 5000, uint32_t maxMs = 60000);
    bool due(uint32_t now) const;
    void failed(uint32_t now);
    void succeeded();
    uint32_t delayMs() const;
};

class DiscoverySchedule {
    static constexpr uint32_t kStatesDelayMs = 10000;
    static constexpr uint32_t kHaOnlineJitterMs = 5000;
    void onDiscoveryPublished(uint32_t now);
    void onHaOnline(uint32_t now, uint32_t jitterMs);
    bool statesDue(uint32_t now);          // true once
    void reset();
};
bool discoveryNeeded(bool rtcValid, uint32_t storedCrc, uint32_t currentCrc,
                     uint32_t secondsSincePublish, uint32_t refreshSeconds = 86400);   // classes B, E

template <size_t Capacity = 4, size_t MaxTopic = 96, size_t MaxPayload = 128> class Inbox {
    struct Message { char topic[MaxTopic + 1]; char payload[MaxPayload + 1]; size_t length; };
    bool push(const char* topic, const uint8_t* payload, size_t length);
    bool pushChunk(const char* topic, const uint8_t* payload, size_t length, size_t index, size_t total);
    bool pop(Message& out);
    void clear();
    void resetPartial();
    size_t size() const;
    uint32_t dropped() const;
};
```

### 3.8 `mqtt_port.h`: the port concept

```cpp
struct ConnectOptions { const char* clientId; const char* user; const char* password;
                        const char* willTopic; const char* willPayload; };    // all default nullptr
enum class PortState : uint8_t { Disconnected, Connecting, Connected };
// clientId is mandatory; a willTopic without willPayload announces "offline"
size_t publishPacketSize(const char* topic, size_t payloadLength);            // 7 + topic + payload
```

A port is any class with these ten members (checked where `MqttLink` is instantiated):

```cpp
static constexpr bool kBlockingConnect;
void startConnect(const hakit::ConnectOptions& options);
hakit::PortState state();
void loop();
bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain);   // QoS 0
bool subscribe(const char* filter);
bool publishDiscovery(const hakit::DiscoverySource& source);                           // retained, never partial
bool canPublishNow(size_t bytes);
void abort();                 // close without DISCONNECT: the will fires
void disconnect();            // clean DISCONNECT: no will
```

A port for a queueing client (espMqttClient, AsyncMqttClient) is project code. Its `publish`
returns "accepted by the outbox", so it must report a lost connection through `state()`; its
callbacks run on another task on ESP32 and must be marshalled to the task that calls `poll`.

### 3.9 `pubsubclient_port.h`

```cpp
template <class Client, class Sock> class PubSubClientPort {      // PubSubClient3 3.3.2, PubSubClient 2.8.0
    static constexpr bool kBlockingConnect = true;
    static constexpr uint16_t kMqttTimeoutS = 3;
    PubSubClientPort(Client& mqtt, Sock& sock);
    void begin(const char* host, uint16_t port, uint16_t mqttTimeoutS = kMqttTimeoutS);
    static constexpr bool canTellWritable();                       // true on ESP8266 and on the host
    // plus the ten port members
};
```

`HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE`: see section 1, item 2. The project still calls
`mqtt.setCallback(...)`, `mqtt.setBufferSize(...)` when 7 + topic + state document exceeds 256
bytes, and `hakit::esp::setTcpTimeout(sock, 2000)`.

### 3.10 `mqtt_link.h` (class M)

```cpp
struct LinkConfig {
    ConnectOptions connect;                         // willTopic = HA_TOPIC_AVAILABILITY, willPayload = "offline"
    const char* const* subscriptions = nullptr;  uint8_t subscriptionCount = 0;
    const char* const* clearOnConnect = nullptr; uint8_t clearCount = 0;
    const DiscoverySource* discovery = nullptr;
    uint32_t (*random)(uint32_t limit) = nullptr;   // [0, limit)
    uint32_t connectTimeoutMs = 10000;              // non-blocking ports
};
enum class LinkEvent : uint8_t { None, Connected, Disconnected, Command, StatesDue };

template <class Port, class InboxT = Inbox<>> class MqttLink {
    MqttLink(Port& port, const LinkConfig& config);                 // both must outlive the link
    MqttLink(Port& port, const LinkConfig&& config) = delete;       // a temporary config does not compile
    void onMessage(const char* topic, const uint8_t* payload, size_t length);
    void onMessageChunk(const char* topic, const uint8_t* payload, size_t length, size_t index, size_t total);
    LinkEvent poll(uint32_t now, bool networkUp, bool mayBlock);    // one event per call
    const typename InboxT::Message& command() const;                // valid after Command until the next poll
    bool connected() const;
    bool publish(const char* topic, const char* payload, bool retain = false);
    bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain);
    // publish and publishIfIdle (topic, text, length) do not compile: the length would mean "retain"
    bool publishState(const JsonState& state);                      // to <clientId>/state, not retained
    bool publishIfIdle(const char* topic, const char* payload, bool retain = false);
    bool publishIfIdle(const char* topic, const uint8_t* payload, size_t length, bool retain);
    bool publishStateIfIdle(const JsonState& state);
    void goOffline();                                               // "offline" + clean disconnect; no event
    void resume();
    uint32_t droppedCommands() const;
};
```

Announce order after every connect: will; empty retained message to every `clearOnConnect`
topic; subscriptions, then `homeassistant/status`; discovery; `online`; event `Connected`.
On `Connected` the project publishes every retained `<key>/state`; on `StatesDue` the state
document, unconditionally; on `Command` it parses `command()`.

### 3.11 `persist.h`

```cpp
class Storage {
    virtual uint8_t slots() const = 0;              // 1 or 2
    virtual size_t capacity() const = 0;            // bytes per slot
    virtual bool read(uint8_t slot, uint8_t* out, size_t length) = 0;
    virtual bool write(uint8_t slot, const uint8_t* data, size_t length) = 0;
};
class BufferStorage : public Storage { BufferStorage(uint8_t* buffer, size_t size); };
enum class LoadResult : uint8_t { Ok, Empty, Corrupt, VersionMismatch };
template <class T> LoadResult loadBlob(Storage& storage, uint32_t magic, uint16_t version, T& out);
template <class T> bool saveBlob(Storage& storage, uint32_t magic, uint16_t version, const T& value);
bool eraseStorage(Storage& storage);                // invalidates all slots; false: a write failed
```

`T` is trivially copyable; a slot needs `sizeof(T) + 16` bytes. `T` has at most
`HAKIT_MAX_BLOB_BYTES` (default 1024; a larger type does not compile), because both functions hold a
copy on the stack: `sizeof(T) + 16` bytes, and 256 more while they look at another blob. The ESP8266
has 4 KB of stack. A project raises the limit as a build flag, for all files alike. `saveBlob` writes nothing when
the stored bytes are identical, and returns false when a write failed or a slot holds an intact
blob of another magic.

`eraseStorage` is the only way past that refusal; the kit never calls it. Call it for storage the
project owns, once:

- flash: in the firmware that changes the layout, when `saveBlob` returns false and `loadBlob`
  does not return `Ok`;
- RTC memory (no wear): at boot, whenever `loadBlob` with the current magic and version does not
  return `Ok`;
- `SafeModeCounter`: a foreign blob disables safe mode, `storageOk()` is then false. Before
  `begin()`: `uint32_t record; if (loadBlob(rtc, SafeModeCounter::kMagic,
  SafeModeCounter::kVersion, record) != LoadResult::Ok) (void)eraseStorage(rtc);`

A damaged header that carries the right magic, another version and a length above 240 bytes (and
not that of `T`) loads as `VersionMismatch`, not `Corrupt`: a longer blob of another version is
not CRC-checked. Harmless, the next save works.

### 3.12 `safe_mode.h`

```cpp
class SafeModeCounter {
    static constexpr uint32_t kMagic = 0x534D4331;  static constexpr uint16_t kVersion = 1;
    static constexpr size_t kStorageBytes = 20;
    explicit SafeModeCounter(Storage& storage, uint8_t threshold = 3, uint32_t stableAfterMs = 60000);
    bool begin(const char* restartReason, uint32_t now);    // true: enter safe mode
    void poll(uint32_t now);
    void clear();
    bool safeModeExpired(uint32_t now, uint32_t afterMs) const;
    bool storageOk() const;                                 // after begin(): the count is really kept
    bool safeMode() const;
    uint8_t crashBoots() const;
};
```

`storageOk()` false means that safe mode will never be entered: the storage is too small, not ready
or holds a blob of another magic, or the last write failed. True is proven: `begin()` found an
earlier record, or wrote one (also for a count of 0) and read it back. Check it after `begin()` and report it.
`examples/mains_minimal/main.cpp` shows the whole pattern.

`watchdog` and `exception` count (ESP8266: a panic only with the crash mark, section 3.14); `power_on`, `external`, `software`, `deep_sleep` reset;
`brownout`, `unknown` and `nullptr` do neither. Pattern in safe mode:
`if (safeMode.safeModeExpired(millis(), 10 * 60000UL)) ESP.restart();` (the `software` restart
resets the count). What safe mode does (WiFi and OTA only) is project code.

### 3.13 `wifi_selector.h`

```cpp
struct WifiNetwork { const char* ssid; const char* password; };
struct WifiSelectorConfig { uint32_t attemptTimeoutMs = 20000; uint32_t penaltyMs = 60000;
                            uint32_t maxPenaltyMs = 600000; uint32_t retryPreferredAfterMs = 21600000; };
class WifiSelector {
    static constexpr uint8_t kMaxNetworks = 3;
    WifiSelector(const WifiNetwork* networks, uint8_t count, const WifiSelectorConfig& config = WifiSelectorConfig());
    bool poll(uint32_t now, bool linkUp);            // true: call WiFi.begin(current().ssid, current().password)
    const WifiNetwork& current() const;
    int8_t currentIndex() const;
    bool up() const;
    uint8_t count() const;
    uint8_t failures(uint8_t index) const;
    uint32_t penaltyMs(uint8_t index) const;
    void giveUp(uint32_t now);                       // link up but useless: penalise, the next poll starts another
    bool shouldRetryPreferred(uint32_t now) const;
    void retryPreferred(uint32_t now);               // then WiFi.begin(current()); only when dropping the link is harmless
    void restart(bool forgetPenalties = false);
};
```

The selector never touches the radio and never leaves a working link by itself.

### 3.14 `restart_reason.h`, `esp/platform.h`

```cpp
#define HA_RESTART_REASON_OPS   // "power_on","external","software","watchdog","exception","deep_sleep","brownout","unknown"
const char* restartReasonFromEsp8266(uint32_t rstInfoReason);
const char* restartReasonFromEsp32(int espResetReason);

namespace hakit::esp {                               // ESP8266 and ESP32
const char* restartReason();
HAKIT_CRASH_MARK_CALLBACK();                         // file scope, the src/ file with setup(); empty on ESP32
uint32_t uptimeSeconds();                            // no rollover after 49.7 days
void serialNumber(char out[13]);                     // 12 hex digits of the MAC address
template <class Sock> void setTcpTimeout(Sock& sock, uint16_t ms);

// ESP8266 only
// kRtc* and isProjectRtcRange: rtc_layout.h, pure, included by hakit.h
constexpr uint32_t kRtcFirstFreeBlock = 32;  constexpr uint32_t kRtcBlocks = 128;
constexpr uint32_t kRtcCrashMarkBlock = 126;         // blocks 126..127, the crash mark
constexpr bool isProjectRtcRange(uint32_t offsetBlocks, size_t bytes);   // blocks 32..125; else RtcStorage has capacity 0
HAKIT_RTC_RANGE_CHECK(offsetBlocks, bytes);          // file scope (rtc_layout.h): such a range stops the build instead
void markCrashFromCallback(const struct rst_info* info);   // for a project's own custom_crash_callback
class RtcStorage : public Storage { RtcStorage(uint32_t offsetBlocks, size_t bytes); };
constexpr size_t kFlashSectorBytes = 4096;
uint32_t flashSectorOf(const uint32_t* linkerSymbol);
uint32_t eepromSector();
struct FlashRegion { uint32_t firstSector; uint8_t sectorCount; bool allowFilesystemSpace; };
FlashRegion defaultFlashRegion();                    // the EEPROM sector and the one below it
FlashRegion belowEepromFlashRegion();                // the two sectors below it; no filesystem
class FlashStorage : public Storage { FlashStorage(); explicit FlashStorage(const FlashRegion&);
                                      bool begin(); };   // false, or not called: loads Empty, saves nothing
}
```

On ESP32, flash settings are project code (NVS); `BufferStorage` over an `RTC_NOINIT_ATTR`
array gives reset-surviving memory.

**Crash mark** (`crash_mark.h`, included by `hakit.h`):

```cpp
constexpr uint32_t kCrashMarkMagic = 0x484B4331;  constexpr size_t kCrashMarkBytes = 8;
bool markCrash(Storage& storage, uint32_t reason);                          // writes for 253 and 254 only
const char* consumeCrashMark(Storage& storage, const char* restartReason);  // once per boot
```

ESP8266 (core 3.1.2): the SDK records every restart through `system_restart_local()` as
`software`, except after a software watchdog or a hardware exception (code-read from the SDK's
disassembly, not run). Panic, `abort`, assert, failed `new` and stack smashing take that way. With
`HAKIT_CRASH_MARK_CALLBACK()` the crash handler writes the mark, and `restartReason()` of the next
boot says `exception` and removes it. `ESP.restart()` and an OTA restart leave no mark. A project
with its own `custom_crash_callback` calls `markCrashFromCallback(info)` inside it; defining both
in `src/` is a build error. ESP32 (core 2.0.17) reports `exception` after a panic by itself.

The macro (or the project's own callback) belongs in the `src/` file that contains `setup()`.
PlatformIO archives `lib/` libraries and the core's weak `custom_crash_callback` already satisfies
the reference, so a `lib/` file that holds only the macro is never linked, without any message.
Check the built firmware:

```
~/.platformio/packages/toolchain-xtensa/bin/xtensa-lx106-elf-nm .pio/build/<env>/firmware.elf | grep " custom_crash_callback$"
```

`T` (strong): the mark is written. `W` (the core's empty one): it is not.

**Not covered, even with the macro:**

- a panic in a global constructor, or in `setup()` before `SafeModeCounter::begin()`: nothing
  counts it and the device loops;
- a crash later than `stableAfterMs` after the boot: `poll` has cleared the count, so such crashes
  never accumulate.

A mark is removed only by the next call of `restartReason()`. One left by firmware that has the
macro and never calls it stays in RTC memory until a power cut, and can make a later `software`
restart count as one crash.

### 3.15 `testing/*.h` (host tests, namespace `hakit::testing`)

```cpp
struct FakeClock { uint32_t ms; void advance(uint32_t deltaMs); void set(uint32_t value); };

struct Message { std::string topic; std::string payload; bool retained; };
struct Will    { std::string topic; std::string payload; bool retain; };
bool topicMatches(const std::string& filter, const std::string& topic);
class FakeBroker {
    bool up; std::vector<Message> log; int violations; int denied;
    std::function<bool(const std::string& clientId, const Message&)> denyPublish;   // true: swallowed like an ACL
    void setRetained(const std::string& topic, const std::string& payload);
    const std::string* retained(const std::string& topic) const;
    void publishFrom(const std::string& topic, const std::string& payload, bool retain = false);   // Home Assistant's side
    void restart(bool keepRetained);
    size_t count(const std::string& topic) const;
    const Message* last(const std::string& topic) const;
    bool has(const std::string& topic, const std::string& payload) const;
    void clearLog();
    int sessionOf(const std::string& clientId) const;
    const Will* willOf(int session) const;
    void disconnect(int session, bool clean);        // false: power loss, the will is published
    // connect, alive, subscribe, publish, pollDelivery: used by client fakes
};

struct FakeSocket { int stops; size_t writable = 1072; void stop(); size_t availableForWrite(); };
class FakePubSubClient {                              // the PubSubClient API the kit uses
    FakePubSubClient(FakeBroker& broker, FakeClock& clock, FakeSocket& socket);
    int failWriteAfterBytes = -1; int failPublishes = 0; int failSubscribes = 0; bool linkDown = false;
    size_t bufferSize = 256; bool wholePacketMustFitBuffer = false;    // true = PubSubClient 2.8.0
    int droppedIncoming; int connectAttempts; std::string host, lastClientId, lastUser, lastPassword;
    int session() const;
};

class FakeFlash : public Storage { explicit FakeFlash(uint8_t slots = 2, size_t capacity = 4096);
    int writeCount; int tearNextWriteAfter = -1; bool failWrites = false;
    void corrupt(uint8_t slot, size_t offset); void erase(uint8_t slot); };
class FakeRtc : public Storage { explicit FakeRtc(size_t capacity = 384); int writeCount; void powerLoss(); };

bool matchesGolden(const char* relativePath, const char* text, size_t length);
```

`bool clientStreamsPublish(const FakePubSubClient&)` tells `PubSubClientPort` which client the
fake is being (`wholePacketMustFitBuffer`).

`matchesGolden`: byte comparison with a file that ends in one line feed; `HAKIT_UPDATE_GOLDEN=1`
rewrites it; `HAKIT_PROJECT_DIR` is the base of relative paths. What the fakes do not model is
listed in docs/EXPERIMENTS.md. `FakePubSubClient` refuses a CONNECT with a null client id or will
message, or one that does not fit `bufferSize`; the byte behind a received payload is not 0.

## 4. Contract harness (`hakit_contract`, Python)

### 4.1 A contract folder

`discovery.json` (one line, written by the native golden test, serial slot `############`),
`expected.yaml`, optional `lint_waivers.yaml`. One `test_contract.py` and one `pytest.ini` in
`contract/` cover `contract/` itself and every direct subfolder that holds an `expected.yaml`
(variants of one firmware). Do not put a second `test_contract.py` into a subfolder.

```python
# contract/test_contract.py
from hakit_contract.standard_tests import *  # noqa: F403
```

### 4.2 `expected.yaml`, schema 1

```yaml
kit_contract: 1
device_class: M                    # M | B | E
slug: my-device
device_id: my_device
expire_after: 900                  # device default in seconds; may be omitted on class E
device: {name: ..., manufacturer: ..., model: ...}      # only the listed fields are compared
migrated_object_ids: {key: old_object_id}               # must equal the HA_OID_ overrides
removed: [key, ...]                                     # must equal the HA_REMOVED tombstones
entities:                          # ALL sensors and binary sensors; a missing or extra one fails
  sensor.my_device_temperature:
    key: temperature
    device_class: temperature      # compared only when listed; null = must be absent
    unit: "°C"
    state_class: measurement
    category: null                 # null | diagnostic | config
    enabled: true                  # false: disabled by default and without a state
    friendly_name: My Device Temperature
    expire_after: none             # optional: seconds or none, overrides the device default
state_samples:                     # complete state documents
  - payload: '{"temperature":22.4,...}'
    topic: my-device/state         # optional, this is the default
    expect: {sensor.my_device_temperature: "22.4"}
controls:
  switch.my_device_relay:
    key: relay
    category: config
    friendly_name: My Device Relay
    states:   [{payload: "ON", expect: "on", topic: my-device/relay/state}]          # topic optional
    commands: [{service: switch.turn_on, data: {}, expect_payload: "ON", expect_topic: my-device/relay/set}]   # expect_topic optional
events:
  event.my_device_button:
    key: button
    samples: [{payload: '{"event_type":"press"}', expect_event_type: press, topic: my-device/button/event}]   # topic optional
```

### 4.3 `lint_waivers.yaml`

```yaml
waivers:
  - rule: "8.1"                    # rule number of docs/RULES.md
    contains: rssi                 # optional: text the finding must contain
    reason: The panel is wired.    # mandatory
```

Every waiver must match at least one finding, otherwise the lint fails. Findings of the kinds
`contract` (expected.yaml disagrees with the payload) and `waiver` cannot be waived. Rule 8.1
(`rssi`, `restart_reason`) is raised for every class; a class E or non-ESP device waives it.

### 4.4 Commands and Python names

```
python -m hakit_contract.lint <folder>...                       exit 0 clean, 1 findings, 2 unreadable
python -m hakit_contract.replay <folder> --host mosquitto [--port 1883] [--settle 2.0] [--remove]
python -m hakit_contract.replay --messages <file.yaml> --host mosquitto      # an old firmware's messages
```

`replay` refuses every host except `mosquitto`, `localhost` and `127.0.0.1`.

```python
# hakit_contract.contract
SCHEMA_VERSION = 1; SERIAL_SLOT = "############"; TEST_SERIAL
class ContractError(Exception)
class DeviceContract:   # load(folder); folder, payload, raw_payload, expected, waivers; device_class, slug, device_id,
                        # discovery_topic, state_topic, availability_topic, default_expire_after, removed, components;
                        # all_expected(), entity_id_of(key), expire_after_of(key), samples()
def find_contract_folders(start) -> list[Path]
# hakit_contract.lint
def findings(contract) -> list[str];  def lint(contract) -> list[str]
```

Fixtures of the pytest plugin (loaded automatically):

```python
contract    -> DeviceContract                 # of the folder under test
ha_device   -> HaDevice                       # for that contract, not yet announced
ha_device_factory(topic, payload, discover=True, contract=None) -> HaDevice

class HaDevice:
    contract; device_identifier
    async discover(payload=None, replay=False)
    async publish(topic, payload, retain=False);  publish_nowait(topic, payload, retain=False)
    async advance(seconds);  async remove()
    async call(service, entity_id, **data)
    published(topic) -> [(payload, qos, retain)]
    state(entity_id) -> str | None;  attributes(entity_id) -> dict
    registry_entry(entity_id);  device_entry();  entity_ids() -> set[str];  unique_id(entity_id) -> str
```

Standard tests: `test_lint_clean`, `test_entities_created_exactly`, `test_entity_metadata`,
`test_state_samples`, `test_null_gives_unknown`, `test_availability`, `test_expiry`,
`test_discovery_change_then_state`, `test_same_payload_is_ignored`, `test_controls`,
`test_events`, `test_remove_device`. A project adds its own tests in further files of
`contract/` with the same fixtures.

## 5. CI, tools, testbed

Reusable workflow `.github/workflows/device-ci.yml`, inputs:

| Input | Default | Meaning |
|---|---|---|
| `firmware_envs` | `""` | PlatformIO environments to compile, separated by spaces |
| `contract_only` | `false` | no PlatformIO job at all (a project that is not a PlatformIO project) |
| `contract_dirs` | `contract` | every folder with an `expected.yaml`, separated by spaces; each is linted |
| `contract_tests` | `contract` | the folder pytest runs |
| `pre_build` | `""` | shell command before PlatformIO, after the override example was copied |
| `kit_ref` | `v1.0.0` | kit tag for the harness and tools; equal to the tag after `@` |
| `ha_versions` | `["2026.12.2","2026.12.3"]` | JSON list |
| `version_file`, `version_define` | `lib/defs/def.h`, `HAKIT_FW_VERSION` | checked against the tag on a release |

Jobs: compile + `pio test -e native` (PlatformIO 6.2.0); lint + contract tests per Home
Assistant version; `check_secrets.py`; on a tag `check_version.py`.

Tools: `tools/check_secrets.py [root]` (tracked files only; never prints a value),
(a value meant to be public is waived in the tracked file `.check-secrets-allow`, one line
`file SETTING digest  # reason`, where the tool prints the digest; MQTT, OTA and WIFI settings cannot be waived),
`tools/flash_image.py -e ENV --ip IP [--sha256 HEX] [--dry-run] IMAGE` (uploads a prebuilt image, for
example a rollback; never prints the OTA password),
`tools/check_version.py --tag vX.Y.Z (--kit | --define NAME --file PATH) [--root DIR]`,
`tools/check_template.py [--pio PATH] [--show]`.

Testbed: `testbed/README.md`. `testbed/prepare_copy.py <configuration folder> testbed/ha-config`.
