#pragma once

// The discovery payload as a PROGMEM string with one runtime part (the serial number), and the
// two ways to send it: random-access reading for pull-style clients, streaming for
// PubSubClient-compatible ones.
//
// The payload is never held in RAM and never sent partially: a failed stream closes the socket,
// so the broker throws the half-received packet away and the previous retained config survives.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "crc32.h"
#include "pgm.h"

#ifndef HAKIT_DISCOVERY_MAX_BYTES
#define HAKIT_DISCOVERY_MAX_BYTES 16384
#endif

// Defines the payload and checks its size at build time. Use at namespace scope, end with ';'.
#define HAKIT_DISCOVERY(name, json)                                                                   \
    static const char name[] PROGMEM = json;                                                          \
    static_assert(sizeof(name) > 256, "Discovery payload looks truncated");                           \
    static_assert(sizeof(name) - 1 <= HAKIT_DISCOVERY_MAX_BYTES, "Discovery payload is too large")

namespace hakit {

constexpr size_t kSerialLength = 12;
constexpr size_t kNoSerial = SIZE_MAX;

struct DiscoverySource {
    const char* topic;          // RAM string, e.g. HA_TOPIC_DISCOVERY
    const char* payload;        // PROGMEM
    size_t length;              // without the terminating NUL
    size_t serialOffset;        // offset of the 12-char slot, or kNoSerial
    char serial[kSerialLength + 1];
};

// Finds the "############" slot once. serial12 must have exactly 12 characters; with nullptr or
// another length the slot is left as it is (serialOffset == kNoSerial).
inline DiscoverySource makeDiscoverySource(const char* topic, const char* payload_P, size_t length, const char* serial12) {
    DiscoverySource source;
    source.topic = topic;
    source.payload = payload_P;
    source.length = length;
    source.serialOffset = kNoSerial;
    memset(source.serial, 0, sizeof source.serial);
    if (serial12 == nullptr || strlen(serial12) != kSerialLength) return source;

    size_t run = 0;
    for (size_t i = 0; i < length; ++i) {
        run = pgm_read_byte(payload_P + i) == '#' ? run + 1 : 0;
        if (run == kSerialLength) {
            source.serialOffset = i + 1 - kSerialLength;
            memcpy(source.serial, serial12, kSerialLength);
            break;
        }
    }
    return source;
}

// Random access for pull-style clients. Returns the number of bytes copied (0 at the end).
inline size_t readDiscovery(const DiscoverySource& source, size_t offset, uint8_t* out, size_t maxLen) {
    if (offset >= source.length || maxLen == 0) return 0;
    size_t n = source.length - offset;
    if (n > maxLen) n = maxLen;
    memcpy_P(out, source.payload + offset, n);
    if (source.serialOffset != kNoSerial) {
        for (size_t i = 0; i < kSerialLength; ++i) {
            const size_t position = source.serialOffset + i;
            if (position >= offset && position < offset + n) out[position - offset] = static_cast<uint8_t>(source.serial[i]);
        }
    }
    return n;
}

// CRC-32 of exactly the bytes that are published, plus the topic.
inline uint32_t discoveryCrc(const DiscoverySource& source) {
    uint32_t crc = 0xFFFFFFFF;
    crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(source.topic), strlen(source.topic) + 1);
    uint8_t chunk[64];
    size_t offset = 0;
    size_t n;
    while ((n = readDiscovery(source, offset, chunk, sizeof chunk)) > 0) {
        crc = crc32Update(crc, chunk, n);
        offset += n;
    }
    return crc32Final(crc);
}

// Push-style streaming for PubSubClient-compatible clients, retained, 128-byte chunks.
// On any short write or a failed endPublish: sock.stop() and false. Never mqtt.disconnect():
// a clean DISCONNECT would let the broker keep what it has.
// Client: bool-like beginPublish(const char*, size_t, bool), size_t write(const uint8_t*, size_t),
// bool-like endPublish(). Sock: stop().
template <class Client, class Sock>
bool publishDiscovery(Client& mqtt, Sock& sock, const DiscoverySource& source) {
    bool ok = static_cast<bool>(mqtt.beginPublish(source.topic, source.length, true));
    uint8_t chunk[128];
    size_t offset = 0;
    while (ok && offset < source.length) {
        const size_t n = readDiscovery(source, offset, chunk, sizeof chunk);
        ok = n > 0 && mqtt.write(chunk, n) == n;
        offset += n;
    }
    ok = ok && static_cast<bool>(mqtt.endPublish());
    if (!ok) sock.stop();
    return ok;
}

}  // namespace hakit
