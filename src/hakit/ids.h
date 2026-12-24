#pragma once

// Compile-time checks of the identifiers of rules 3.1 and 3.2.

#include <stddef.h>

namespace hakit {

constexpr size_t kMaxSlugLength = 40;

// [a-z0-9]+(-[a-z0-9]+)*, 1..40 characters: lower case, digits, single hyphens inside.
constexpr bool isSlug(const char* s) {
    if (s == nullptr || s[0] == '\0') return false;
    bool previousWasHyphen = true;                  // a hyphen may not come first
    size_t length = 0;
    for (; s[length] != '\0'; ++length) {
        if (length >= kMaxSlugLength) return false;
        const char c = s[length];
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (c == '-') {
            if (previousWasHyphen) return false;    // leading or doubled
            previousWasHyphen = true;
        } else if (alnum) {
            previousWasHyphen = false;
        } else {
            return false;
        }
    }
    return !previousWasHyphen;                      // a hyphen may not come last
}

// True if id is slug with every '-' replaced by '_'.
constexpr bool isDeviceIdOf(const char* id, const char* slug) {
    if (id == nullptr || slug == nullptr) return false;
    size_t i = 0;
    for (; slug[i] != '\0'; ++i) {
        const char expected = slug[i] == '-' ? '_' : slug[i];
        if (id[i] != expected) return false;        // also catches an id that ends early
    }
    return id[i] == '\0';
}

constexpr bool notEmpty(const char* s) { return s != nullptr && s[0] != '\0'; }

}  // namespace hakit
