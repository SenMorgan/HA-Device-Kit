#pragma once

// A second translation unit with class 'B' identity macros (the class is fixed per translation unit).

#include <stddef.h>

const char* classBPayload();
size_t classBLength();
const char* classBDiscoveryTopic();
const char* classBLightSetTopic();
