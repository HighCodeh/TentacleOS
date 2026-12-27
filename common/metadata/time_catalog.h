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

#ifndef TIME_CATALOG_H
#define TIME_CATALOG_H

#include <stddef.h>
#include <stdint.h>

#define TIME_REGION_COUNT 7U
#define TIME_ZONE_COUNT 40U
#define TIME_ZONE_NAME_MAX 40U
#define TIME_CATALOG_VERSION 1U

typedef struct {
  const char *name;
  const char *server;
} time_region_t;
typedef struct {
  uint8_t region;
  const char *name;
  const char *rule;
} time_zone_t;

static const time_region_t TIME_REGIONS[TIME_REGION_COUNT] = {
  {"Worldwide", "pool.ntp.org"},
  {"South America", "south-america.pool.ntp.org"},
  {"North America", "north-america.pool.ntp.org"},
  {"Europe", "europe.pool.ntp.org"},
  {"Asia", "asia.pool.ntp.org"},
  {"Africa", "africa.pool.ntp.org"},
  {"Oceania", "oceania.pool.ntp.org"},
};

// Future POSIX rules from public-domain IANA tzdb 2026f-rearguard.
// Keep IDs stable; append entries and update clients through the catalog API.
#ifndef TIME_CATALOG_REGIONS_ONLY
static const time_zone_t TIME_ZONES[TIME_ZONE_COUNT] = {
  {0, "Etc/UTC", "UTC0"},
  {1, "America/Sao_Paulo", "LCL3"},
  {1, "America/Manaus", "LCL4"},
  {1, "America/Rio_Branco", "LCL5"},
  {1, "America/Noronha", "LCL2"},
  {1, "America/Argentina/Buenos_Aires", "LCL3"},
  {1, "America/Santiago", "LCL4LCD,M9.1.6/24,M4.1.6/24"},
  {1, "America/Bogota", "LCL5"},
  {2, "America/New_York", "EST5EDT,M3.2.0,M11.1.0"},
  {2, "America/Chicago", "CST6CDT,M3.2.0,M11.1.0"},
  {2, "America/Denver", "MST7MDT,M3.2.0,M11.1.0"},
  {2, "America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"},
  {2, "America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"},
  {2, "Pacific/Honolulu", "HST10"},
  {2, "America/Mexico_City", "CST6"},
  {2, "America/Phoenix", "MST7"},
  {3, "Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
  {3, "Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},
  {3, "Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {3, "Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
  {3, "Europe/Moscow", "MSK-3"},
  {3, "Europe/Istanbul", "LCL-3"},
  {4, "Asia/Dubai", "LCL-4"},
  {4, "Asia/Kolkata", "IST-5:30"},
  {4, "Asia/Kathmandu", "LCL-5:45"},
  {4, "Asia/Bangkok", "LCL-7"},
  {4, "Asia/Shanghai", "CST-8"},
  {4, "Asia/Tokyo", "JST-9"},
  {4, "Asia/Seoul", "KST-9"},
  {4, "Asia/Jakarta", "WIB-7"},
  {5, "Africa/Johannesburg", "SAST-2"},
  {5, "Africa/Lagos", "WAT-1"},
  {5, "Africa/Nairobi", "EAT-3"},
  {6, "Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
  {6, "Australia/Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3"},
  {6, "Australia/Brisbane", "AEST-10"},
  {6, "Australia/Darwin", "ACST-9:30"},
  {6, "Australia/Perth", "AWST-8"},
  {6, "Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
  {6, "Pacific/Chatham", "LCL-12:45LCD,M9.5.0/2:45,M4.1.0/3:45"},
};
#endif

#endif
