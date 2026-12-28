// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

// Passive advertisement and AP classifiers ported from Quartermaster v1.5.9 (e294de0); adapted for bounded Highboy observations.
#ifndef QM_C5
#include "zero_signatures.h"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <strings.h>
#include <cctype>
#include <cstdio>

namespace Zero {
using T = DetectionType;
constexpr auto weak = Confidence::LOW_CONF, medium = Confidence::MED_CONF,
               strong = Confidence::HIGH_CONF;
struct Vendor {
    uint32_t prefix;
    Match match;
};
#include "zero_tables.inc"

static uint32_t prefix(const uint8_t* m) { return (uint32_t(m[0]) << 16) | (m[1] << 8) | m[2]; }
bool flockPrefix(const uint8_t* m) {
    return std::binary_search(std::begin(flockPrefixes), std::end(flockPrefixes), prefix(m));
}
static bool starts(const char* s, const char* p) { return strncmp(s, p, strlen(p)) == 0; }
static bool namedPrefix(const char* s, const char* p) {
    if (!starts(s, p))
        return false;
    char c = s[strlen(p)];
    return !c || c == ' ' || c == '-' || c == '_';
}
static bool word(const char* s, const char* p) {
    const char* at = s;
    while ((at = strstr(at, p))) {
        if (at == s || !isalnum(static_cast<unsigned char>(at[-1])))
            return true;
        ++at;
    }
    return false;
}
static bool digits(const char* s) { return *s && strspn(s, "0123456789") == strlen(s); }
static bool fsName(const char* s) {
    size_t n = strlen(s);
    return n >= 7 && n <= 15 && starts(s, "FS-") &&
           strspn(s + 3, "abcdefABCDEF0123456789") == n - 3;
}
static bool adultName(const char* s) {
    for (auto x : adultNames)
        if (!strcmp(x, s))
            return true;
    for (auto x : adultPrefixes)
        if (starts(s, x))
            return true;
    return starts(s, "OHD_hw") && s[6] >= '0' && s[6] <= '4' && s[7] == '_';
}
static bool karrName(const char *name) {
    if (strlen(name) != 11 || (strncmp(name, "QT ", 3) && strncmp(name, "DR ", 3))) return false;
    bool digit = false;
    for (unsigned i = 3; i < 11; i++) {
        unsigned char c = name[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) return false;
        digit |= c >= '0' && c <= '9';
    }
    return digit;
}
static bool loveName(const char *name) {
    return starts(name, "LOVE-") && name[5] && strspn(name+5,
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") == strlen(name+5);
}
static void lower(const char* src, char (&out)[65]) {
    size_t n = 0;
    while (n < sizeof(out) - 1 && src[n]) {
        unsigned char c = src[n];
        out[n++] = c >= 32 && c < 127 ? char(tolower(c)) : '?';
    }
    out[n] = 0;
}
static Match named(const char* name, bool ble) {
    char s[65];
    lower(name, s);
    if (!strcmp(s, "flock noir") || namedPrefix(s, "dragon detector"))
        return {};
    if (ble) {
        if (fsName(name) || (strlen(s) == 10 && digits(s)) || !strcmp(s, "fs ext battery") ||
            word(s, "flock") || word(s, "penguin") || word(s, "pigvision"))
            return {T::FLOCK, weak, "Flock/battery name match; arbitrary names are unverified"};
        if (word(s, "bodyworn"))
            return {T::AXON, strong, "BodyWorn body camera name; spoofable"};
        if (word(s, "axon"))
            return {T::AXON, weak, "Axon name match; arbitrary names are unverified"};
        if (strstr(s, "flipper"))
            return {T::HACKER, medium, "Flipper name; names can be changed"};
    }
    if (namedPrefix(s, "biscuit"))
        return {T::HACKER, weak, "Biscuit name; Pro/Ultra model unverified"};
    if (namedPrefix(s, "flipper"))
        return {T::HACKER, weak, "Flipper name only; spoofable"};
    if (strstr(s, "smarttag"))
        return {T::SAMSUNG_TAG, weak, "SmartTag advertised name only"};
    if (strstr(s, "airtag"))
        return {T::AIRTAG, weak, "AirTag advertised name only"};
    if (!ble && starts(s, "pineapple_") && !strstr(s, "pwnagotchi"))
        return {T::HACKER, medium, "WiFi Pineapple network name; spoofable"};
    for (auto p : {"pwnagotchi", "pineapple", "hak5", "nyanbox", "halehound"})
        if (strstr(s, p))
            return {T::HACKER, weak, "advertised device name; spoofable"};
    if (strstr(s, "ray-ban") || strstr(s, "rayban") || strstr(s, "oakley meta") ||
        namedPrefix(s, "spectacles"))
        return {T::META, weak, "advertised glasses name"};
    if (!ble && (starts(s, "ab2-") || starts(s, "ab3-") || starts(s, "ab4-") || starts(s, "axon-")))
        return {T::AXON, strong, "Axon body camera hotspot name; spoofable"};
    for (auto p : {"axon", "ab2", "ab3", "ab4"})
        if (namedPrefix(s, p))
            return {T::AXON, weak, "camera-like advertised name"};
    if (!ble && !strcmp(s, "flock camera"))
        return {T::FLOCK, medium, "Flock camera network name; spoofable"};
    if (namedPrefix(s, "flock"))
        return {T::FLOCK, weak, "advertised Flock name"};
    if (namedPrefix(s, "ring"))
        return {T::RING, weak, "Ring-like name; spoofable"};
    if (namedPrefix(s, "raven"))
        return {T::RAVEN, weak, "Raven name; service not observed"};
    if (!ble) {
        for (auto p : cameraPrefixes)
            if (starts(s, p))
                return {T::CAMERA, weak, "dashcam or camera setup hotspot name; spoofable"};
        if (isP2pCamSsid(name) || (starts(name, "MV") && strlen(name) >= 8 && digits(name + 2)) ||
            strstr(s, "_vantrue_"))
            return {T::CAMERA, weak, "P2P camera hotspot name pattern; spoofable"};
        if (starts(s, "googlehome"))
            return {T::LISTENER, weak, "Google speaker setup hotspot; spoofable"};
    }
    if (namedPrefix(s, "penguin") || namedPrefix(s, "pigvision"))
        return {T::FLOCK, weak, "Flock research name; accessory/camera unverified"};
    if (!ble && starts(s, "pwned"))
        return {T::HACKER, medium, "pwned SSID prefix; hardware unverified"};
    if (starts(s, "pwned") || namedPrefix(s, "deauther"))
        return {T::HACKER, weak, "advertised audit device name; hardware unverified"};
    for (auto p : {"hc-03", "hc-05", "hc-06", "hc-08", "rn42", "bt04-a"})
        if (namedPrefix(s, p))
            return {T::SKIMMER, weak, "generic serial module; skimming not established"};
    return {};
}
static Match addressHint(const uint8_t* mac, Match current) {
    if ((mac[0] & 1) || current.level >= medium)
        return current;
    auto key = prefix(mac);
    if (current.type == T::UNKNOWN) {
        if (key == 0x826bf2) return {T::FLOCK, weak, "Local address research pattern; no camera identity"};
        if (key == 0x02c0ca || key == 0x021337)
            return {T::HACKER, weak, "Local pentest address pattern; easily changed or spoofed"};
    }
    if (mac[0] & 2) return current;
    auto row = std::lower_bound(std::begin(vendors), std::end(vendors), key,
                                [](const Vendor& v, uint32_t k) { return v.prefix < k; });
    if (row != std::end(vendors) && row->prefix == key &&
        (current.type == T::UNKNOWN || row->match.level > current.level))
        return row->match;
    if (current.type == T::UNKNOWN && flockPrefix(mac))
        return {T::FLOCK, weak, "Flock research OUI; shared chip vendor possible"};
    return current;
}
struct Axon {
    bool company = false, service = false, bwc = false, compatible = false, name = false;
    Match apply(Match current, const uint8_t* mac) const {
        if (current.hintOnly) return current;
        auto key = mac && !(mac[0] & 3) ? prefix(mac) : 0;
        Match hit;
        if (company && service)
            hit = {T::AXON, strong,
                   "Axon/TASER CID 034D + assigned service; model/recording unknown"};
        else if (bwc)
            hit = {T::AXON, strong, "BWCDEVICE body-camera payload marker; recording unknown"};
        else if (company)
            hit = {T::AXON, strong, "Axon/TASER manufacturer CID 034D; model/recording unknown"};
        else if (service)
            hit = {T::AXON, strong, "Axon/TASER service FC81/FE6B/FE6C; model/recording unknown"};
        else if (key == 0x0025df)
            hit = {T::AXON, strong, "Axon public/source OUI 00:25:DF; model/recording unknown"};
        else if (key == 0x001d96 || key == 0x0023bd)
            hit = {T::AXON, medium,
                   "WatchGuard / Digital Ally vendor; body-camera model/recording unknown"};
        else if (compatible)
            hit = {T::AXON, weak, "AXEOFF UUID/address match; custom UUID or random address"};
        else if (name)
            hit = {T::AXON, weak, "Axon / AB2 / AB3 / AB4 advertised name match"};
        else if (key == 0x2824ff || key == 0xe40540)
            hit = {T::AXON, weak, "SquachWatch Axon address match; shared radio vendor"};
        if (hit.type == T::UNKNOWN || current.level > hit.level)
            return current;
        if (current.level == hit.level && (current.type == T::FLOCK || current.type == T::ALPR))
            return current;
        return hit;
    }
};
static Match ownName(const uint8_t* mac, const char* name, Match match) {
    char suffix[7];
    snprintf(suffix, sizeof(suffix), "%02X%02X%02X", mac[3], mac[4], mac[5]);
    if (starts(name, "Flock-") && !strcasecmp(name + 6, suffix) && match.level < medium)
        match = {T::FLOCK, medium,
                 "Flock-XXXXXX setup network named after its own address; spoofable"};
    return match;
}
Match wifi(const uint8_t* mac, const char* name) {
    return Axon{}.apply(ownName(mac, name, addressHint(mac, named(name, false))),
                        mac[0] & 3 ? nullptr : mac);
}
Match accessPoint(const uint8_t* source, const uint8_t* bssid, const char* name, Match frame) {
    Match match = ownName(bssid, name, named(name, false));
    if (frame.type != T::UNKNOWN && (frame.level >= medium || match.type == T::UNKNOWN))
        match = frame;
    char low[65];
    lower(name, low);
    Axon axon;
    axon.name = word(low, "axon") || word(low, "bodyworn") || namedPrefix(low, "ab2") ||
                namedPrefix(low, "ab3") || namedPrefix(low, "ab4");
    return axon.apply(addressHint(source, match), source);
}

bool remoteId(const uint8_t* p, size_t n) {
    if (!n)
        return false;
    unsigned count = 1;
    if ((p[0] >> 4) == 15) {
        if (n < 3 || p[1] != 25 || !p[2] || p[2] > 9 || n != size_t(3 + 25 * p[2]))
            return false;
        count = p[2];
        p += 3;
    } else if (n != 25)
        return false;
    uint8_t counts[6]{};
    bool valid = false;
    for (unsigned i = 0; i < count; ++i, p += 25) {
        unsigned k = p[0] >> 4;
        if (k > 5 || ++counts[k] > (k == 0 ? 2 : k == 2 ? 16 : 1))
            return false;
        if (k != 2 || (p[1] & 15) || (p[2] < 16 && 17 + 23 * p[2] >= p[3]))
            valid = true;
    }
    return valid;
}
struct Signals {
    bool fox{}, axon_bwc{}, axon_company{}, axon_service{}, flock_service{}, xuntong{}, lux{},
        meta{}, meta_service{}, snap{}, snap_service{}, raven{}, biscuit{}, lovense{}, realtek{},
        smarttag{}, google{}, chipolo{}, tile{}, findmy{}, findmy_near{}, dult{}, flipper{},
        flipper_company{}, ibeacon{}, ibeacon_extra{}, siri{}, sonos{}, airtag_unpaired{}, serial{},
        vuzix{}, google_service{}, drone_service{}, apple_pairing{}, heycyan{}, uart{}, kiiroo{}, lovespouse{}, lovense_maker{}, svakom{};
    const char *toy = nullptr, *camera = nullptr;
    unsigned raven_services = 0, appearance = 0;
    bool drone = false, otherMaker = false, hasMaker = false;
    Axon axon;
    char name[65]{};
    void manufacturer(const uint8_t* d, size_t n) {
        unsigned id = d[0] | (d[1] << 8);
        hasMaker = true;
        otherMaker |= id != 0x09c8;
        axon_company |= id == 0x034d;
        xuntong |= id == 0x09c8;
        lux |= id == 0x0d53;
        meta |= id == 0x01ab;
        vuzix |= id == 0x060c;
        chipolo |= id == 0x08c3;
        snap |= id == 0x03c2;
        sonos |= id == 0x05a7;
        if (id == 0x0c19) camera = "Arlo company ID; camera activity unknown";
        if (id == 0x0e25) camera = "Hikvision company ID; camera activity unknown";
        if (id == 0x05a1) camera = "Yi company ID; camera activity unknown";
        if (id == 0x02f2) camera = "GoPro company ID; camera activity unknown";
        const uint8_t love[] = {0x6d,0xb6,0x43,0xce,0x97,0xfe,0x42,0x7c};
        lovespouse |= id == 0x00ff && n >= 10 && !memcmp(d + 2, love, 8);
        lovense_maker |= id == 0x026c && n >= 4 && d[2] == 0xff && d[3] == 0x21;
        svakom |= id == 0x0027 && n >= 5 && !memcmp(d + 2, "SVA", 3);
        realtek |= id == 0x005d;
        if (id != 0x004c || n < 4)
            return;
        bool beacon = n >= 25 && d[2] == 2 && d[3] == 0x15;
        ibeacon |= beacon;
        ibeacon_extra |= beacon && n > 25;
        apple_pairing |= n == 29 && d[2] != 7;
        findmy |= d[2] == 0x12 && d[3] == 0x19 && n >= 29;
        findmy_near |= d[2] == 0x12 && d[3] == 2;
        airtag_unpaired |= n >= 7 && d[2] == 7 && d[3] == 0x19 && !d[5] && d[6] == 0x55;
        for (size_t i = 2; i + 2 <= n;) {
            size_t len = d[i + 1];
            if (i + 2 + len > n)
                break;
            if (d[i] == 8 && len == 7) {
                siri |= (d[i + 6] == 0 && d[i + 7] == 7) || (d[i + 6] == 7 && d[i + 7] == 0);
                break;
            }
            i += 2 + len;
        }
    }
    void service(const uint8_t* d, size_t width, const uint8_t* body, size_t n) {
        size_t off = width == 16 ? 12 : 0;
        unsigned id = d[off] | (d[off + 1] << 8);
        bool assigned = width == 2 || ((!d[off + 2] && !d[off + 3]) &&
                                       (width != 16 || !memcmp(d, base_uuidBytes, 12)));
        bool isAxon = id == 0xfc81 || id == 0xfe6b || id == 0xfe6c;
        if (width == 16) {
            fox |= n == 5 && body[0] == 1 && !memcmp(d, foxBytes, 16);
            biscuit |= !memcmp(d, biscuitBytes, 16);
            flock_service |= !memcmp(d, flock_serviceBytes, 16);
            dult |= !memcmp(d, dultBytes, 16);
            lovense |= !memcmp(d, lovense_serviceBytes, 10);
            static const uint8_t sig0[] = {0xd0,0x00,0x2d,0x12,0x1e,0x4b,0x0f,0xa4,0x99,0x4e,0xce,0xb5,0xf0,0xff,0x05,0x79};
            heycyan |= !memcmp(d, sig0, 16);
            static const uint8_t sig1[] = {0x9e,0xca,0xdc,0x24,0x0e,0xe5,0xa9,0xe0,0x93,0xf3,0xa3,0xb5,0x01,0x00,0x40,0x6e};
            uart |= !memcmp(d, sig1, 16);
            static const uint8_t sig2[] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xb0,0x00,0x40,0x51,0x04,0x03,0xbb,0x00,0xf0};
            if (!toy && !memcmp(d, sig2, 16)) toy = "We-Vibe toy service; heard, never contacted";
            static const uint8_t sig3[] = {0xe8,0x80,0x9d,0xc9,0xeb,0x47,0x6e,0x8a,0xc7,0x47,0xe7,0xc5,0x00,0x15,0x36,0x51};
            if (!toy && !memcmp(d, sig3, 16)) toy = "Satisfyer toy service; heard, never contacted";
            static const uint8_t sig4[] = {0x9c,0x4a,0x36,0x3b,0x40,0x6f,0x4b,0xb7,0x8b,0x47,0x0c,0x11,0x00,0x69,0x00,0xf0};
            if (!toy && !memcmp(d, sig4, 16)) toy = "MysteryVibe toy service; heard, never contacted";
            static const uint8_t sig5[] = {0x90,0x70,0x3f,0x13,0x58,0x67,0x20,0x9f,0xdb,0x4b,0x93,0x02,0xa6,0x02,0x04,0xf6};
            if (!toy && !memcmp(d, sig5, 16)) toy = "Kiiroo toy service; heard, never contacted";
            static const uint8_t sig6[] = {0x1b,0xc5,0xd5,0xa5,0x02,0x00,0xce,0xaa,0xe6,0x01,0x00,0x00,0x80,0x05,0xf8,0x88};
            if (!toy && !memcmp(d, sig6, 16)) toy = "Kiiroo toy service; heard, never contacted";
            static const uint8_t sig7[] = {0xa3,0x13,0x0e,0x92,0x94,0xd3,0x7a,0x97,0xa7,0x4b,0x16,0x4c,0x01,0x00,0xd7,0xa0};
            if (!toy && !memcmp(d, sig7, 16)) toy = "Kiiroo toy service; heard, never contacted";

        }
        if (!assigned) {
            axon.compatible |= isAxon;
            return;
        }
        findmy |= id == 0xfd44;
        flipper |= id >= 0x3081 && id <= 0x3083;
        axon_service |= isAxon;
        smarttag |= id == 0xfd5a;
        meta_service |= id == 0xfd5f || id == 0xfeb7 || id == 0xfeb8;
        snap_service |= id == 0xfe45;
        tile |= id == 0xfeed || id == 0xfeec || id == 0xfd84;
        dult |= id == 0xfcb2;
        chipolo |= id == 0xfe33 || id == 0xfe65;
        serial |= id == 0x1101;
        google_service |= id == 0xfeaa;
        drone_service |= id == 0xfffa;
        sonos |= id == 0xfe07;
        uart |= id == 0xfff0; kiiroo |= id == 0x1900;
        if (id >= 0x3100 && id <= 0x3500 && !(id & 255)) {
            raven = true;
            raven_services |= 1u << ((id >> 8) - 0x31);
        }
        google |= id == 0xfeaa && (n == 21 || n == 22 || n == 33 || n == 34) &&
                  (body[0] == 0x40 || body[0] == 0x41);
        drone |= id == 0xfffa && n >= 27 && body[0] == 0x0d && remoteId(body + 2, n - 2);
    }
    bool field(unsigned tag, const uint8_t* d, size_t n) {
        if ((tag == 8 || tag == 9) && n) {
            size_t len = std::min<size_t>(63, n);
            for (size_t i = 0; i < len; ++i)
                name[i] = d[i] >= 32 && d[i] < 127 ? char(d[i]) : '?';
            name[len] = 0;
            char s[65];
            lower(name, s);
            axon.name |= word(s, "axon") || word(s, "bodyworn") || namedPrefix(s, "ab2") ||
                         namedPrefix(s, "ab3") || namedPrefix(s, "ab4");
        }
        if (tag == 0x19 && n == 2)
            appearance = d[0] | d[1] << 8;
        if (tag == 0xff && n >= 2)
            manufacturer(d, n);
        if (tag == 0xff || tag == 0x21 || tag == 6 || tag == 7)
            for (size_t i = 0; i + 9 <= n; ++i)
                axon_bwc |= !memcmp(d + i, "BWCDEVICE", 9) || !memcmp(d + i, "ECIVEDCWB", 9);
        unsigned w = (tag == 2 || tag == 3 || tag == 0x16)   ? 2
                     : (tag == 4 || tag == 5 || tag == 0x20) ? 4
                     : (tag == 6 || tag == 7 || tag == 0x21) ? 16
                                                             : 0;
        if (!w)
            return true;
        bool data = tag >= 0x16;
        if (data ? n < w : n % w != 0)
            return false;
        for (size_t i = 0; i + w <= n; i += w) {
            service(d + i, w, data ? d + w : nullptr, data ? n - w : 0);
            if (data)
                break;
        }
        return true;
    }
    Match decide(Match match, bool numeric, bool fs) const {
        const auto& s = *this;
        char low[65];
        lower(name, low);
        bool battery = (starts(name, "Penguin-") && strlen(name) == 18 && digits(name + 8)) ||
                       !strcmp(low, "fs ext battery");
        if ((numeric || fs) && otherMaker && !xuntong)
            match = {};
#include "zero_ble_rules.inc"
        return match;
    }
};
static Match bluetooth(const Observation& o) {
    if (!o.advSize || o.advSize > sizeof(o.adv))
        return {};
    Signals s;
    for (size_t i = 0; i < o.advSize;) {
        size_t len = o.adv[i++];
        if (!len)
            break;
        if (len > o.advSize - i || !s.field(o.adv[i], o.adv + i + 1, len - 1))
            return {};
        i += len;
    }
    bool numeric = strlen(s.name) == 10 && digits(s.name);
    Match m = s.decide(named(s.name, true), numeric, fsName(s.name));
    if (numeric && !s.hasMaker && !o.publicAddress && (o.mac[0] >> 6) == 3 && m.type == T::FLOCK &&
        m.level == weak)
        m = {T::FLOCK, medium, "Flock battery serial name on a static address; no other maker ID"};
    s.axon.company = s.axon_company;
    s.axon.service = s.axon_service;
    s.axon.bwc = s.axon_bwc;
    const auto* pub = o.publicAddress && !(o.mac[0] & 3) ? o.mac : nullptr;
    m = s.axon.apply(m, pub);
    if (pub)
        m = addressHint(pub, m);
    if (m.hintOnly) m.level=weak;

    return m;
}
} // namespace Zero

Match classify(const Observation& o) {
    if (o.medium == Medium::Ble)
        return Zero::bluetooth(o);
    if (o.frameMatch.type != DetectionType::UNKNOWN || o.medium != Medium::Wifi)
        return o.frameMatch;
    return Zero::wifi(o.mac, o.name);
}
#endif
