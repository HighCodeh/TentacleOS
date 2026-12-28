#include "drive.h"
#ifndef QM_C5
#include "zero_signatures.h"
#endif
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cctype>

using Type = DetectionType;
using Level = Confidence;

static uint16_t little16(const uint8_t* p) { return p[0] | uint16_t(p[1]) << 8; }

void macText(const uint8_t* m, char (&out)[18]) {
    snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static void readName(char (&name)[33], const uint8_t* data, size_t size) {
    size = std::min(size, sizeof(name) - 1);
    size_t write = 0;
    for (size_t i = 0; i < size;) {
        uint8_t c = data[i++];
        if (c < 128) {
            name[write++] = c < 32 || c == 127 ? ' ' : char(c);
            continue;
        }
        unsigned count = c >= 0xc2 && c <= 0xdf   ? 1
                         : c >= 0xe0 && c <= 0xef ? 2
                         : c >= 0xf0 && c <= 0xf4 ? 3
                                                  : 0;
        bool valid = count && count <= size - i;
        for (unsigned j = 0; valid && j < count; ++j)
            valid = (data[i + j] & 0xc0) == 0x80;
        if (valid)
            valid = !(c == 0xe0 && data[i] < 0xa0) && !(c == 0xed && data[i] >= 0xa0) &&
                    !(c == 0xf0 && data[i] < 0x90) && !(c == 0xf4 && data[i] >= 0x90);
        if (!valid) {
            name[write++] = '?';
            continue;
        }
        name[write++] = char(c);
        memcpy(name + write, data + i, count);
        write += count;
        i += count;
    }
    name[write] = 0;
}

static const char* rsnAuth(const uint8_t* p, size_t n) {
    if (n < 8 || little16(p) != 1)
        return "[RSN][ESS]";
    const size_t akm = 8 + 4U * little16(p + 6);
    if (akm + 2 > n || little16(p + akm) > (n - akm - 2) / 4)
        return "[RSN][ESS]";
    bool sae = false, psk = false, eap = false, owe = false;
    for (unsigned i = 0; i < little16(p + akm); ++i) {
        const uint8_t* suite = p + akm + 2 + i * 4;
        if (memcmp(suite, "\x00\x0f\xac", 3))
            continue;
        switch (suite[3]) {
        case 8:
        case 9:
            sae = true;
            break;
        case 2:
        case 4:
        case 6:
            psk = true;
            break;
        case 1:
        case 3:
        case 5:
            eap = true;
            break;
        case 18:
            owe = true;
            break;
        }
    }
    if (sae && psk)
        return "[WPA2-PSK][WPA3-SAE][ESS]";
    if (sae)
        return "[WPA3-SAE][ESS]";
    if (psk)
        return "[WPA2-PSK][ESS]";
    if (eap)
        return "[WPA2-EAP][ESS]";
    if (owe)
        return "[OWE][ESS]";
    return "[RSN][ESS]";
}

bool parseManagement(const uint8_t* p, size_t n, Observation& o) {
    if (n < 24 || (p[0] & 0x0f))
        return false;
    const auto subtype = p[0] >> 4;
    if (subtype == 10 || subtype == 12) {
        if (n < 26)
            return false;
        o.medium = Medium::Disconnect;
#ifdef QM_C5
        memcpy(o.mac, p + 16, 6);
#else
        memcpy(o.mac, p + 10, 6);
        o.broadcast = !memcmp(p + 4, "\xff\xff\xff\xff\xff\xff", 6);
#endif
        return true;
    }
#ifndef QM_C5
    // Large AP beacons can still supply survey rows. Zero caps monitor inspection at 1024 bytes.
    if (n <= 1024 || (subtype != 8 && subtype != 5)) {
        if (!Zero::frame(p, n, o))
            return false;
    }
    if (o.medium == Medium::Monitor)
        return true;
#endif
    if ((subtype != 8 && subtype != 5) || n < 36)
        return false;
    memcpy(o.mac, p + 16, 6);
    if (o.mac[0] & 1)
        return false;
    o.auth = (p[34] & 0x10) ? "[PRIVACY][ESS]" : "[ESS]";
    bool rsn = false, named = false;
    for (size_t i = 36; i < n;) {
        if (n - i < 2 || size_t(p[i + 1]) > n - i - 2)
            return false;
        uint8_t tag = p[i], len = p[i + 1];
        const uint8_t* v = p + i + 2;
        if (tag == 0 && !named) {
            if (len > 32)
                return false;
            if (len && v[0])
                readName(o.name, v, len);
            named = true;
        }
        if (tag == 48) {
            o.auth = rsnAuth(v, len);
            rsn = true;
        }
        if (tag == 221 && len >= 4 && !rsn && memcmp(v, "\x00\x50\xf2\x01", 4) == 0)
            o.auth = "[WPA][ESS]";
        i += 2 + len;
    }
#ifndef QM_C5
    if (n <= 1024)
        o.frameMatch = Zero::accessPoint(p + 10, o.mac, o.name, o.frameMatch);
    if (!named && o.frameMatch.type != Type::UNKNOWN) {
        o.medium = Medium::Monitor;
        memcpy(o.mac, p + 10, 6);
        return true;
    }
#endif
    return named;
}

void parseAdvert(Observation& o) {
    for (size_t at = 0; at < o.advSize;) {
        uint8_t len = o.adv[at++];
        if (!len || len > o.advSize - at)
            break;
        uint8_t tag = o.adv[at];
        if (tag == 9 || (tag == 8 && !o.name[0]))
            readName(o.name, o.adv + at + 1, len - 1);
        at += len;
    }
}

#ifdef QM_C5
Match classify(const Observation& o) {
    Match best;
    auto add = [&](Type t, Level level, const char* reason) {
        if (t != Type::UNKNOWN && (best.type == Type::UNKNOWN || level > best.level))
            best = {t, level, reason};
    };
    if (o.medium == Medium::Disconnect)
        return best;
    if (o.medium == Medium::Ble) {
        const auto* p = o.adv;
        if (isFmdnPayload(p, o.advSize))
            add(Type::GOOGLE_TAG, Level::HIGH_CONF, "Find Hub service frame");
        if (isAxonBwcPayload(p, o.advSize))
            add(Type::AXON, Level::HIGH_CONF, "body camera advertisement");
        for (size_t at = 0; at < o.advSize;) {
            uint8_t len = p[at++];
            if (!len || len > o.advSize - at)
                break;
            auto tag = p[at];
            const auto* data = p + at + 1;
            const size_t size = len - 1;
            if (tag == 0xff && size >= 2) {
                auto id = little16(data);
                if (id == 0x004c && size >= 6 && data[2] == 0x12 &&
                    (data[3] == 0x02 || data[3] == 0x19) && size >= size_t(4 + data[3]))
                    add(Type::AIRTAG, Level::MED_CONF, "Find My advertisement");
                if (isIBeacon(data, size))
                    add(Type::IBEACON, Level::HIGH_CONF, "iBeacon frame");
                if (isHomePodSiri(data, size))
                    add(Type::LISTENER, Level::HIGH_CONF, "HomePod frame");
                if (id != 0x004c)
                    add(lookupMfgId(id), Level::LOW_CONF, "manufacturer only");
            }
            if (tag == 2 || tag == 3 || tag == 0x16) {
                for (size_t i = 0; i + 2 <= size; i += 2) {
                    uint16_t uuid = little16(data + i);
                    if (uuid == 0xfffa) {
                        if (tag == 0x16 && size >= 29 && data[2] == 0x0d)
                            add(Type::DRONE, Level::MED_CONF, "Remote ID service frame");
                    } else if (uuid != 0xfeaa) {
                        add(lookupUuid(uuid), uuid == 0x1101 ? Level::LOW_CONF : Level::MED_CONF,
                            "advertised service");
                    }
                    if (tag == 0x16)
                        break;
                }
            }
            at += len;
        }
    }
    if (o.publicAddress && !(o.mac[0] & 3)) {
        Level confidence = Level::LOW_CONF;
        auto vendor = lookupOui(o.mac, &confidence);
        add(vendor, std::min(confidence, Level::MED_CONF), "public vendor prefix");
    }
    add(o.medium == Medium::Wifi ? lookupSsid(o.name) : lookupBtName(o.name), Level::LOW_CONF,
        "broadcast name only");
    return best;
}

#endif

bool patternMatches(const char* p, const char* value) {
    if (!p || !*p || !value)
        return false;
    bool wildcard = strpbrk(p, "*?") != nullptr;
    const char *star = nullptr, *retry = nullptr;
    while (*value) {
        if (!*p && !wildcard)
            return true;
        if (*p == '*') {
            star = p++;
            retry = value;
            continue;
        }
        if (*p == '?' || (*p && tolower((unsigned char)*p) == tolower((unsigned char)*value))) {
            ++p;
            ++value;
            continue;
        }
        if (!star)
            return false;
        p = star + 1;
        value = ++retry;
    }
    while (*p == '*')
        ++p;
    return !*p;
}

const char* categoryKey(Type t) {
    static const char* const keys[] = {
        "unknown", "flock",  "axon",        "glasses",    "skimmer",  "raven", "airtag", "drone",
        "alpr",    "camera", "samsung_tag", "google_tag", "tile",     "ring",  "deauth", "eviltwin",
        "ibeacon", "hacker", "lorawan",     "mine",       "listener", "adult"};
    return keys[static_cast<unsigned>(t)];
}
const char* categoryLabel(Type t) {
    static const char* const labels[] = {
        "Unknown",          "Flock camera",   "Axon body camera", "Camera glasses",
        "Possible skimmer", "Raven sensor",   "Find My tracker",  "Drone",
        "ALPR camera",      "Camera",         "Samsung tag",      "Google tag",
        "Tile tracker",     "Ring camera",    "Disconnect flood", "Possible evil twin",
        "Proximity beacon", "Audit hardware", "LoRaWAN network",  "My alert",
        "Smart speaker",    "18+ device"};
    return labels[static_cast<unsigned>(t)];
}
