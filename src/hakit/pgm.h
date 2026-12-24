#pragma once

// PROGMEM access for code that also runs on the host.
// On Arduino the core provides the real thing; elsewhere flash and RAM are one address space.

#if defined(ARDUINO)

#include <pgmspace.h>

#else

#include <stdint.h>
#include <string.h>

#ifndef PROGMEM
#define PROGMEM
#endif

#ifndef memcpy_P
#define memcpy_P(dest, src, n) memcpy((dest), (src), (n))
#endif

#ifndef pgm_read_byte
#define pgm_read_byte(addr) (*reinterpret_cast<const uint8_t*>(addr))
#endif

#endif
