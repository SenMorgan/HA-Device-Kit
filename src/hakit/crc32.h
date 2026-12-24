#pragma once

// CRC-32 (IEEE 802.3, the one of zlib and Ethernet), usable in pieces.
//
//   uint32_t crc = 0xFFFFFFFF;
//   crc = hakit::crc32Update(crc, a, lenA);
//   crc = hakit::crc32Update(crc, b, lenB);
//   uint32_t result = hakit::crc32Final(crc);

#include <stddef.h>
#include <stdint.h>

namespace hakit {

// Feeds len bytes into a running CRC. Start with 0xFFFFFFFF.
inline uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
    // Half-byte table: 64 bytes instead of 1 KB, two lookups per byte.
    static const uint32_t kTable[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
    };
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        crc = kTable[crc & 0x0F] ^ (crc >> 4);
        crc = kTable[crc & 0x0F] ^ (crc >> 4);
    }
    return crc;
}

inline uint32_t crc32Final(uint32_t crc) { return crc ^ 0xFFFFFFFF; }

inline uint32_t crc32(const uint8_t* data, size_t len) {
    return crc32Final(crc32Update(0xFFFFFFFF, data, len));
}

}  // namespace hakit
