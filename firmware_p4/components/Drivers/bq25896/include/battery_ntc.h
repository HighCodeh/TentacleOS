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

#ifndef BATTERY_NTC_H
#define BATTERY_NTC_H

#include <math.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define BATTERY_NTC_PULLUP_OHMS   4700.0
#define BATTERY_NTC_PARALLEL_OHMS 27000.0
#define BATTERY_NTC_R25_OHMS      10000.0
#define BATTERY_NTC_BETA_K        3380.0
#define BATTERY_NTC_T25_K         298.15
#define BATTERY_NTC_ZERO_C_K      273.15
#define BATTERY_NTC_RATIO_SCALE   100000.0
#define BATTERY_NTC_DECIC_SCALE   10.0

/* R9 + (R17 || R16), schematic 2026-10-19. Board estimate, not cell temperature. */
static inline bool battery_ntc_estimate(uint32_t ts_milli_pct, int16_t *out_decic) {
  if (out_decic == NULL || ts_milli_pct == 0 || ts_milli_pct >= BATTERY_NTC_RATIO_SCALE)
    return false;
  double ratio = ts_milli_pct / BATTERY_NTC_RATIO_SCALE;
  double parallel = BATTERY_NTC_PULLUP_OHMS * ratio / (1.0 - ratio);
  if (parallel >= BATTERY_NTC_PARALLEL_OHMS)
    return false;
  double ntc = parallel * BATTERY_NTC_PARALLEL_OHMS / (BATTERY_NTC_PARALLEL_OHMS - parallel);
  double kelvin =
      1.0 / (1.0 / BATTERY_NTC_T25_K + log(ntc / BATTERY_NTC_R25_OHMS) / BATTERY_NTC_BETA_K);
  double decic = (kelvin - BATTERY_NTC_ZERO_C_K) * BATTERY_NTC_DECIC_SCALE;
  if (!isfinite(decic) || kelvin <= 0 || decic < INT16_MIN || decic > INT16_MAX)
    return false;
  *out_decic = (int16_t)lround(decic);
  return true;
}

#endif
