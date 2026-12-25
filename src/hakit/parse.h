#pragma once

// Strict parsers for received command payloads (rules 4.4 and 4.8).
//
// A payload is a byte range with an explicit length; it is never treated as a C string.
// Each parser accepts exactly the documented form and rejects everything else as a whole:
// no trimming, no case folding, no clamping. On failure the output argument is untouched.

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace hakit {

// True if the payload is exactly the bytes of literal (a NUL inside the payload never matches).
inline bool payloadEquals(const uint8_t* payload, size_t length, const char* literal) {
    if (literal == nullptr) return false;
    if (strlen(literal) != length) return false;
    if (length == 0) return true;
    return payload != nullptr && memcmp(payload, literal, length) == 0;
}

// Exactly "ON" or "OFF".
inline bool parseOnOff(const uint8_t* payload, size_t length, bool& on) {
    if (payloadEquals(payload, length, "ON")) {
        on = true;
        return true;
    }
    if (payloadEquals(payload, length, "OFF")) {
        on = false;
        return true;
    }
    return false;
}

// Strict decimal: -?[0-9]+(\.[0-9]+)?, 1 to 31 characters, finite. No exponent, no spaces,
// no leading '+', no "nan" or "inf".
inline bool parseNumber(const uint8_t* payload, size_t length, double& value) {
    constexpr size_t kMaxLength = 31;
    if (payload == nullptr || length == 0 || length > kMaxLength) return false;

    size_t i = 0;
    if (payload[i] == '-') ++i;
    const size_t integerStart = i;
    while (i < length && payload[i] >= '0' && payload[i] <= '9') ++i;
    if (i == integerStart) return false;            // no digit before the point
    if (i < length) {
        if (payload[i] != '.') return false;
        ++i;
        const size_t fractionStart = i;
        while (i < length && payload[i] >= '0' && payload[i] <= '9') ++i;
        if (i == fractionStart) return false;       // no digit after the point
        if (i != length) return false;              // anything after the fraction
    }

    char text[kMaxLength + 1];
    memcpy(text, payload, length);
    text[length] = '\0';
    char* end = nullptr;
    const double parsed = strtod(text, &end);
    if (end != text + length) return false;         // a locale with a decimal comma stops at the point
    if (!isfinite(parsed)) return false;
    value = parsed;
    return true;
}

// A whole number inside [lo, hi]. Accepts "50" and "50.0" (Home Assistant sends numbers as
// floats); rejects "50.5" and anything outside the range instead of clamping it (rule 4.8).
inline bool parseIntInRange(const uint8_t* payload, size_t length, long lo, long hi, long& value) {
    double parsed = 0;
    if (!parseNumber(payload, length, parsed)) return false;
    // The syntax is checked. Every digit after the point must be 0: "50.00000000000000000001" is 50.0 as a double.
    size_t point = 0;
    while (point < length && payload[point] != '.') ++point;
    for (size_t i = point + 1; i < length; ++i) {
        if (payload[i] != '0') return false;
    }
    // Converted digit by digit, not from the double: a 64-bit long holds numbers a double rounds, at
    // its limits too. Collected as a negative number, because LONG_MIN has no positive counterpart.
    const bool negative = payload[0] == '-';
    long whole = 0;
    for (size_t i = negative ? 1 : 0; i < point; ++i) {
        const int digit = payload[i] - '0';
        if (whole < LONG_MIN / 10 || whole * 10 < LONG_MIN + digit) return false;     // beyond long
        whole = whole * 10 - digit;
    }
    if (!negative) {
        if (whole < -LONG_MAX) return false;
        whole = -whole;
    }
    if (whole < lo || whole > hi) return false;
    value = whole;
    return true;
}

// Index of the option that equals the payload exactly, or -1.
inline int parseOption(const uint8_t* payload, size_t length, const char* const* options, size_t count) {
    if (options == nullptr) return -1;
    for (size_t i = 0; i < count; ++i) {
        if (payloadEquals(payload, length, options[i])) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace hakit
