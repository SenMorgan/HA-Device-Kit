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

namespace hakit {
namespace detail {

// A coarse JSON check that runs in the compiler: quotes and brackets are balanced, and outside
// strings there is nothing but punctuation, numbers and true/false/null. It catches what the
// macros can get wrong: a number argument written in parentheses or as an unexpanded macro name,
// and a quote that was not escaped in a text argument. It does not replace the contract tests.
constexpr bool discoveryIsWellFormed(const char* text, size_t length) {
    if (length < 2 || text[0] != '{' || text[length - 1] != '}') return false;
    char open[16] = {};
    size_t depth = 0;
    bool inString = false;
    for (size_t i = 0; i < length; ++i) {
        const char c = text[i];
        if (inString) {
            if (c == '\\') {
                if (++i >= length) return false;
            } else if (c == '"') {
                inString = false;
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            continue;
        }
        if (c == '"') {
            inString = true;
        } else if (c == '{' || c == '[') {
            if (depth == sizeof open) return false;
            open[depth++] = c;
        } else if (c == '}' || c == ']') {
            if (depth == 0 || open[depth - 1] != (c == '}' ? '{' : '[')) return false;
            --depth;
            if (depth == 0 && i != length - 1) return false;
        } else {
            bool allowed = false;
            for (const char* p = ",:-+.0123456789eEtrufalsn"; *p != '\0'; ++p) allowed = allowed || *p == c;
            if (!allowed) return false;
        }
    }
    return !inString && depth == 0;
}

}  // namespace detail
}  // namespace hakit

// Defines the payload and checks its size and its JSON shape at build time. Use at namespace
// scope, end with ';'.
// The array is "static": include the header that holds it in ONE translation unit only (the one
// that builds the DiscoverySource). Every further translation unit that includes it gets its own
// copy of the payload in flash.
#define HAKIT_DISCOVERY(name, json)                                                                   \
    static const char name[] PROGMEM = json;                                                          \
    static_assert(sizeof(name) > 256, "Discovery payload looks truncated");                           \
    static_assert(sizeof(name) - 1 <= HAKIT_DISCOVERY_MAX_BYTES, "Discovery payload is too large");   \
    static_assert(hakit::detail::discoveryIsWellFormed(json, sizeof(json) - 1),                       \
                  "Discovery payload is not well-formed JSON: check number arguments (no parentheses, " \
                  "no undefined macro names) and escape quotes inside text arguments")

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
