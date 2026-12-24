#pragma once

// Golden-file comparison for the discovery payload (the file the contract tests feed to
// Home Assistant must be exactly what the firmware publishes).
//
// The path is relative to the HAKIT_PROJECT_DIR environment variable, or to the working directory
// when it is not set (pio test runs a native test program in the project root).
// With HAKIT_UPDATE_GOLDEN=1 the file is written instead of compared.
// The file holds the text plus one final line feed; the comparison is byte-exact otherwise.

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

namespace hakit {
namespace testing {

inline bool matchesGolden(const char* relativePath, const char* text, size_t length) {
    std::string path;
    const char* base = getenv("HAKIT_PROJECT_DIR");
    if (base != nullptr && base[0] != '\0') path = std::string(base) + "/";
    path += relativePath;

    const char* update = getenv("HAKIT_UPDATE_GOLDEN");
    if (update != nullptr && strcmp(update, "1") == 0) {
        FILE* out = fopen(path.c_str(), "wb");
        if (out == nullptr) {
            fprintf(stderr, "golden: cannot write %s\n", path.c_str());
            return false;
        }
        const bool ok = fwrite(text, 1, length, out) == length && fputc('\n', out) == '\n';
        return fclose(out) == 0 && ok;
    }

    FILE* in = fopen(path.c_str(), "rb");
    if (in == nullptr) {
        fprintf(stderr, "golden: cannot read %s (run once with HAKIT_UPDATE_GOLDEN=1 to create it)\n", path.c_str());
        return false;
    }
    std::string file;
    char chunk[512];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, in)) > 0) file.append(chunk, n);
    fclose(in);
    if (!file.empty() && file.back() == '\n') file.pop_back();

    if (file.size() == length && memcmp(file.data(), text, length) == 0) return true;

    size_t at = 0;
    while (at < length && at < file.size() && file[at] == text[at]) ++at;
    const size_t from = at < 30 ? 0 : at - 30;
    fprintf(stderr, "golden: %s differs at byte %u (file %u bytes, text %u bytes)\n", path.c_str(),
            static_cast<unsigned>(at), static_cast<unsigned>(file.size()), static_cast<unsigned>(length));
    fprintf(stderr, "  file: ...%.*s\n", static_cast<int>(file.size() - from < 80 ? file.size() - from : 80), file.data() + from);
    fprintf(stderr, "  text: ...%.*s\n", static_cast<int>(length - from < 80 ? length - from : 80), text + from);
    return false;
}

}  // namespace testing
}  // namespace hakit
