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

#ifndef QM_C5
#include "zero_signatures.h"
#include <algorithm>
#include <cstring>
namespace Zero {
namespace {
constexpr auto weak = Confidence::LOW_CONF, medium = Confidence::MED_CONF,
               strong = Confidence::HIGH_CONF;
using T = DetectionType;
unsigned le16(const uint8_t* p) { return p[0] | p[1] << 8; }
bool validSecurity(const uint8_t* p, size_t n, bool rsn) {
    if (n < 8 || le16(p) != 1)
        return false;
    size_t i = 6;
    for (unsigned j = 0; j < 2; ++j) {
        if (n - i < 2)
            return false;
        unsigned count = le16(p + i);
        i += 2;
        if (!count || count > (n - i) / 4)
            return false;
        i += 4 * count;
    }
    if (i == n)
        return true;
    if (n - i < 2)
        return false;
    i += 2;
    if (i == n)
        return true;
    if (!rsn || n - i < 2)
        return false;
    unsigned count = le16(p + i);
    i += 2;
    if (count > (n - i) / 16)
        return false;
    i += 16 * count;
    return i == n || n - i == 4;
}
bool nanDrone(const uint8_t* p, size_t n) {
    if (n < 30 || memcmp(p + 24, "\x04\x09\x50\x6f\x9a\x13", 6))
        return false;
    bool found = false;
    for (size_t i = 30; i < n;) {
        if (n - i < 3)
            return false;
        unsigned kind = p[i], len = le16(p + i + 1);
        i += 3;
        if (len > n - i)
            return false;
        const auto* d = p + i;
        if (kind == 3 && len >= 11 && !memcmp(d, "\x88\x69\x19\x9d\x92\x09", 6) && d[8] == 0x10) {
            if (d[9] != len - 10 || d[9] < 4 || !remoteId(d + 11, len - 11))
                return false;
            found = true;
        }
        i += len;
    }
    return found;
}
bool wildcard(const uint8_t* p, size_t n) {
    for (size_t i = 0; i + 2 <= n;) {
        size_t len = p[i + 1];
        if (len > n - i - 2)
            break;
        if (p[i] == 0)
            return len == 0;
        i += 2 + len;
    }
    return false;
}
// Compare Zero's normalized IE sequence without constructing a fingerprint string in the radio
// callback.
bool probeSignature(const uint8_t* p, size_t n) {
    const uint8_t expected[] = {2, 12, 127, 221, 45, 191, 221};
    unsigned fields = 0, skipped = 0, suffix = 0;
    bool prefix = true, exact = true, found = false;
    for (size_t i = 0; i + 2 <= n;) {
        const unsigned tag = p[i], len = p[i + 1];
        if (len > n - i - 2) {
            bool phantom = len > 200;
            if (tag == 64 && len == 128)
                for (size_t j = i + 2; j < i + 34 && j + 9 <= n; ++j)
                    phantom |= !memcmp(p + j, "\xdd\x07\x50\x6f\x9a", 5);
            if (skipped < 16 && phantom) {
                ++skipped;
                i += 2;
                continue;
            }
            size_t j = i + 1;
            for (; j < i + 64 && j + 2 <= n; ++j)
                if (p[j + 1] <= 200 && p[j + 1] <= n - j - 2)
                    break;
            if (j >= i + 64 || j + 2 > n)
                return false;
            i = j;
            continue;
        }
        auto* d = p + i + 2;
        i += len + 2;
        if (tag == 0)
            continue;
        bool lite = tag == 221 && len == 7 && !memcmp(d, "\x50\x6f\x9a\x16\x03\x01\x03", 7);
        bool wmm = tag == 221 && len == 7 && !memcmp(d, "\x00\x50\xf2\x08\x00\x00\x00", 7);
        if (fields < 3)
            prefix &= tag == expected[fields];
        bool token =
            fields < 7 && tag == expected[fields] && (fields != 3 || lite) && (fields != 6 || wmm);
        exact &= token;
        if (!found && lite) {
            found = true;
            suffix = 1;
        } else if (found) {
            bool next =
                (suffix == 1 && tag == 45) || (suffix == 2 && tag == 191) || (suffix == 3 && wmm);
            suffix = next ? suffix + 1 : 5;
        }
        ++fields;
    }
    return (prefix && exact && fields == 7) || (!prefix && suffix == 4);
}
bool peer(const uint8_t* p, size_t n) {
    auto end = p + n;
    auto find = [&](const uint8_t* s, const char* key) {
        return std::search(s, end, key, key + strlen(key));
    };
    if (find(p, "\"pwnd_tot\"") == end)
        return false;
    for (auto at = find(p, "\"name\""); at != end; at = find(at, "\"name\"")) {
        at += 6;
        while (at != end && (*at == ' ' || *at == '\t'))
            ++at;
        if (at == end || *at++ != ':')
            continue;
        while (at != end && (*at == ' ' || *at == '\t'))
            ++at;
        if (at == end || *at++ != '"')
            continue;
        auto first = at;
        while (at != end && *at != '"') {
            if (*at < 32 || *at > 126 || *at == '\\')
                return false;
            ++at;
        }
        return at != end && first != at;
    }
    return false;
}
} // namespace
bool frame(const uint8_t* p, size_t n, Observation& o) {
    if (n < 24 || n > 1024 || (p[0] & 15))
        return false;
    bool ap = p[0] == 0x80 || p[0] == 0x50, probe = p[0] == 0x40;
    const uint8_t* source = p + 10;
    bool drone = false;
    if (ap || probe) {
        size_t at = ap ? 36 : 24;
        if (at > n)
            return false;
        if (probe && flockPrefix(source) && wildcard(p + 24, n - 24)) {
            bool fingerprint =
                probeSignature(p + 24, n - 24) || (n > 28 && probeSignature(p + 24, n - 28));
            o.wildcardProbe = true;
            o.medium = Medium::Monitor;
            memcpy(o.mac, source, 6);
            o.frameMatch = {T::FLOCK, fingerprint ? medium : weak,
                            fingerprint
                                ? "Flock prefix + wildcard probe IE fingerprint; spoofable"
                                : "Wildcard probe from a Flock prefix; IE fingerprint not matched"};
            return true;
        }
        for (; at < n;) {
            if (n - at < 2 || p[at + 1] > n - at - 2)
                return false;
            int ie = p[at], len = p[at + 1];
            const uint8_t* d = p + at + 2;
            if (!ie && len > 32)
                return false;
            if ((ie == 48 && !validSecurity(d, len, true)) ||
                (ie == 221 && len >= 4 && !memcmp(d, "\x00\x50\xf2\x01", 4) &&
                 !validSecurity(d + 4, len - 4, false)))
                return false;
            if (ap && ie == 221 && len >= 8 &&
                (!memcmp(d, "\xfa\x0b\xbc\x0d", 4) || !memcmp(d, "\x90\x3a\xe6\x0d", 4)))
                drone |= remoteId(d + 5, len - 5);
            at += 2 + len;
        }
        if (ap && peer(p + 36, n - 36)) {
            o.frameMatch = {T::HACKER,
                            strong,
                            "Pwnagotchi peer name + counter fields; spoofable"};
        } else if (!memcmp(source, "\x00\x13\x37", 3)) {
            o.frameMatch = {T::HACKER, weak, "Marauder OUI heuristic; Pager model unverified"};
        }
    } else if (p[0] == 0xd0 && !(p[1] & 0x40)) {
        drone = nanDrone(p, n);
    } else
        return false;
    if (drone)
        o.frameMatch = {T::DRONE, strong,
                        "decoded Remote ID broadcast; position and identity self-reported"};
    if (!ap) {
        o.medium = Medium::Monitor;
        memcpy(o.mac, source, 6);
        if (o.frameMatch.type == T::UNKNOWN)
            o.frameMatch = wifi(source, "");
    }
    return ap || o.frameMatch.type != T::UNKNOWN;
}
} // namespace Zero
#endif
