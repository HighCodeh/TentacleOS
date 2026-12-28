#pragma once
#include "drive.h"
namespace Zero {
bool frame(const uint8_t* p, size_t n, Observation& o);
Match accessPoint(const uint8_t* source, const uint8_t* bssid, const char* name, Match frame);
bool remoteId(const uint8_t* p, size_t n);
bool flockPrefix(const uint8_t* mac);
Match wifi(const uint8_t* mac, const char* name);
} // namespace Zero
