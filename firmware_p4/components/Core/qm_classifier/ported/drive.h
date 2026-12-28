#pragma once
#include "signatures.h"
#include <stdint.h>

enum class Medium : uint8_t { Wifi, Ble, Disconnect, Monitor, LoRa };
struct Match {
    DetectionType type = DetectionType::UNKNOWN;
    Confidence level = Confidence::LOW_CONF;
    const char* reason = "";
    bool hintOnly = false;
};

struct Observation {
    Match frameMatch{};
    bool wildcardProbe = false, broadcast = false;
    Medium medium = Medium::Wifi;
    uint8_t mac[6]{};
    int8_t rssi = 0;
    uint8_t channel = 0;
    bool publicAddress = true;
    char name[33]{};
    const char* auth = "[ESS]";
    uint8_t adv[64]{};
    uint8_t advSize = 0;
    uint32_t received = 0;
};

bool parseManagement(const uint8_t* data, size_t size, Observation& o);
void parseAdvert(Observation& o);
Match classify(const Observation& o);
bool patternMatches(const char* pattern, const char* text);
void macText(const uint8_t* mac, char (&out)[18]);
const char* categoryKey(DetectionType type);
const char* categoryLabel(DetectionType type);
constexpr uint32_t maskFor(DetectionType type) { return 1UL << static_cast<unsigned>(type); }
constexpr uint32_t defaultAlerts = maskFor(DetectionType::FLOCK) | maskFor(DetectionType::AXON) |
                                   maskFor(DetectionType::META) | maskFor(DetectionType::MINE);
