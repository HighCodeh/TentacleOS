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

#include "qm_core.h"
#include "drive.h"
#include <cstdio>
#include <cstring>

extern "C" bool qm_match_pattern(const char *pattern, const char *value) {
  return patternMatches(pattern, value);
}

extern "C" qm_match_t qm_classify(const qm_observation_t *input, const qm_config_t *config) {
  if (input->source==QM_LORA) {
    qm_match_t result{};
    unsigned type=input->adv[0]>>5;
    if (input->adv_length>=12 && type>=2 && type<=5 && !(input->adv[0]&31) &&
        12U+(input->adv[5]&15U)<=input->adv_length) {
      result.category=18; result.confidence=1;
      snprintf(result.reason,sizeof(result.reason),"LoRaWAN data header; address self-reported, MIC unverified");
    }
    return result;
  }
  Observation observation{};
  observation.medium = input->source == QM_WIFI ? Medium::Wifi : Medium::Ble;
  memcpy(observation.mac, input->mac, sizeof(observation.mac));
  observation.rssi = input->rssi;
  observation.channel = static_cast<uint8_t>(input->channel);
  observation.publicAddress = (input->address_type == 0 || input->address_type == 2);
  memcpy(observation.name, input->name, sizeof(observation.name) - 1);
  observation.advSize = input->adv_length;
  if (observation.advSize > sizeof(observation.adv)) return {};
  memcpy(observation.adv, input->adv, observation.advSize);
  if (input->source == QM_BLE) parseAdvert(observation);
  Match match = classify(observation);
  char mac[18];
  macText(observation.mac, mac);
  for (size_t i = 0; i < QM_PATTERN_COUNT; i++) {
    if (patternMatches(config->patterns[i], observation.name) ||
        patternMatches(config->patterns[i], mac)) {
      match = {DetectionType::MINE, Confidence::HIGH_CONF, "Matches your saved name/address rule", false};
      break;
    }
  }
  qm_match_t result{};
  result.category = static_cast<uint8_t>(match.type);
  result.confidence = static_cast<uint8_t>(match.level);
  snprintf(result.reason, sizeof(result.reason), "%s", match.reason);
  return result;
}

extern "C" const char *qm_category_label(uint8_t category) {
  if (category == 21) return "ADULT DEVICE";
  if (category == QM_CUSTOM_CATEGORY) return "Watchlist match";
  if (category == QM_KARR_CATEGORY) return "KARR alarm";
  return category < 22 ? categoryLabel(static_cast<DetectionType>(category)) : "Unknown";
}
