#pragma once

// Writer for the flat JSON state document of rule 4.2, into a caller-supplied buffer.
//
//   char buffer[160];
//   hakit::JsonState state(buffer, sizeof buffer);
//   state.num("temperature", t, 1).integer("rssi", rssi).str("restart_reason", reason);
//   if (state.finish()) publish(state.c_str(), state.length());
//
// Guarantees:
//  - NaN and infinity are written as null (Home Assistant shows "unknown").
//  - A value that rounds to zero is written without a sign (0.0, never -0.0).
//  - If anything does not fit, the writer fails for good: finish() returns false and the
//    buffer holds the empty string. A truncated document can never be published.
//  - Nothing is ever written outside buffer[0 .. size - 1].
//
// Keys are written as they are: they must be plain identifiers (the <key> of rule 3.3).

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <type_traits>

namespace hakit {

class JsonState {
    template <class T>
    static constexpr bool kTooWide = std::is_floating_point<T>::value || std::is_same<T, long long>::value ||
                                     std::is_same<T, unsigned long long>::value;
    template <class T>
    static constexpr bool kNoUinteger = kTooWide<T>;
    template <class T>
    static constexpr bool kNoInteger = kTooWide<T> || std::is_same<T, unsigned int>::value || std::is_same<T, unsigned long>::value;

public:
    // size counts the terminating NUL. Writes '{'.
    JsonState(char* buffer, size_t size) : buffer_(buffer), size_(buffer == nullptr ? 0 : size) {
        appendChar('{');
    }

    // A number with a fixed count of decimals. NaN or infinity -> null.
    JsonState& num(const char* key, float value, uint8_t decimals) {
        if (!isfinite(value)) return null(key);
        if (!appendKey(key)) return *this;
        const size_t start = length_;
        appendFormat("%.*f", static_cast<int>(decimals), static_cast<double>(value));
        if (failed_) return *this;
        // Only "-", digits and "." are JSON: a locale with a decimal comma must not get through.
        bool zero = true;
        for (size_t i = start; i < length_; ++i) {
            const char c = buffer_[i];
            if (!(c == '-' && i == start) && c != '.' && (c < '0' || c > '9')) {
                fail();
                return *this;
            }
            if (c >= '1' && c <= '9') zero = false;
        }
        if (zero && buffer_[start] == '-') {        // "-0.0" after rounding: write "0.0"
            memmove(buffer_ + start, buffer_ + start + 1, length_ - start);
            --length_;
        }
        return *this;
    }

    JsonState& integer(const char* key, long value) {
        if (appendKey(key)) appendFormat("%ld", value);
        return *this;
    }

    JsonState& uinteger(const char* key, unsigned long value) {
        if (appendKey(key)) appendFormat("%lu", value);
        return *this;
    }

    // long has 32 bits on the boards. Types that would lose their value on the way do not compile:
    // use uinteger() for uint32_t, num() for float and double, a cast for 64 bits.
    template <class T, typename std::enable_if<kNoInteger<T>, int>::type = 0>
    JsonState& integer(const char* key, T value) = delete;
    template <class T, typename std::enable_if<kNoUinteger<T>, int>::type = 0>
    JsonState& uinteger(const char* key, T value) = delete;

    // A string; nullptr -> null. Escapes '"', '\\' and control characters.
    JsonState& str(const char* key, const char* value) {
        if (value == nullptr) return null(key);
        if (!appendKey(key)) return *this;
        appendChar('"');
        for (const char* p = value; *p != '\0' && !failed_; ++p) {
            const unsigned char c = static_cast<unsigned char>(*p);
            if (c == '"' || c == '\\') {
                appendChar('\\');
                appendChar(static_cast<char>(c));
            } else if (c < 0x20) {
                appendFormat("\\u%04x", static_cast<unsigned>(c));
            } else {
                appendChar(static_cast<char>(c));
            }
        }
        appendChar('"');
        return *this;
    }

    JsonState& null(const char* key) {
        if (appendKey(key)) appendText("null");
        return *this;
    }

    // Writes '}'. False if anything did not fit; the buffer then holds "".
    [[nodiscard]] bool finish() {
        if (!finished_) {
            appendChar('}');
            finished_ = !failed_;
        }
        return !failed_;
    }

    // True only for a complete document: finish() was called and everything fitted.
    bool ok() const { return finished_ && !failed_; }

    const char* c_str() const { return size_ == 0 ? "" : buffer_; }
    size_t length() const { return length_; }

private:
    void fail() {
        failed_ = true;
        length_ = 0;
        if (size_ > 0) buffer_[0] = '\0';
    }

    // Room for n more characters and the NUL?
    bool fits(size_t n) const { return !failed_ && size_ > 0 && n < size_ - length_; }

    void appendChar(char c) {
        if (finished_ || !fits(1)) return fail();
        buffer_[length_++] = c;
        buffer_[length_] = '\0';
    }

    void appendText(const char* text) {
        const size_t n = strlen(text);
        if (finished_ || !fits(n)) return fail();
        memcpy(buffer_ + length_, text, n + 1);
        length_ += n;
    }

    template <class... Args>
    void appendFormat(const char* format, Args... args) {
        if (finished_ || !fits(0)) return fail();
        const size_t room = size_ - length_;        // includes the NUL
        const int n = snprintf(buffer_ + length_, room, format, args...);
        if (n < 0 || static_cast<size_t>(n) >= room) return fail();
        length_ += static_cast<size_t>(n);
    }

    // Writes the separator and "key":  Returns false once the writer has failed.
    bool appendKey(const char* key) {
        if (key == nullptr) {
            fail();
            return false;
        }
        if (!first_) appendChar(',');
        first_ = false;
        appendChar('"');
        if (!failed_) appendText(key);
        appendChar('"');
        appendChar(':');
        return !failed_;
    }

    char* buffer_;
    size_t size_;
    size_t length_ = 0;
    bool first_ = true;
    bool failed_ = false;
    bool finished_ = false;
};

}  // namespace hakit
