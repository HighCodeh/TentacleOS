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

#include "qm_radio_core.h"
#include <math.h>
#include <string.h>
#define QM_PI                3.14159265358979323846f
#define QM_ADSB_RATE         2000000U
#define QM_ADSB_CRC_POLY     0xfff409U
#define QM_CPR_SCALE         131072.0
#define QM_CPR_PI            3.14159265358979323846
#define QM_CPR_EVEN_ZONES    60
#define QM_CPR_ODD_ZONES     59
#define QM_CPR_POLAR_LAT     87.0
#define QM_SDR_DEFAULT_HZ    100100000U
#define QM_SDR_DEFAULT_STEP  100000U
#define QM_SDR_SPECTRUM_RATE 1024000U
#define QM_SDR_ADSB_HZ       1090000000U
static const uint32_t SDR_PRESETS[] = {100100000U, 144390000U, 433920000U, 868100000U, 915000000U};
static const uint32_t SDR_STEPS[] = {10000U, 100000U, 1000000U, 10000000U};
// Nominal R820T2 ladder values, not calibrated antenna gain.
static const int16_t SDR_GAINS[] = {0, 87, 197, 297, 386, 496};
#define QM_ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

void qm_sdr_prepare(qm_sdr_view_t *view) {
  uint32_t frequency = view->frequency_hz, remembered = view->spectrum_frequency_hz;
  uint32_t step = view->tune_step_hz;
  uint8_t mode = view->mode;
  bool manual = view->manual_gain;
  int16_t gain = view->gain_tenth_db;
  memset(view, 0, sizeof(*view));
  view->mode = mode;
  view->frequency_hz = mode ? QM_SDR_ADSB_HZ : frequency ? frequency : QM_SDR_DEFAULT_HZ;
  view->spectrum_frequency_hz = remembered ? remembered : QM_SDR_DEFAULT_HZ;
  view->sample_rate = mode ? QM_ADSB_RATE : QM_SDR_SPECTRUM_RATE;
  view->tune_step_hz = step ? step : QM_SDR_DEFAULT_STEP;
  view->manual_gain = manual;
  view->gain_tenth_db = gain;
  view->peak_dbfs = -120;
}
bool qm_sdr_configure(qm_sdr_view_t *view, qm_sdr_config_action_t action) {
  if (!view || (unsigned)action >= QM_SDR_CONFIG_COUNT)
    return false;
  if (!view->frequency_hz)
    qm_sdr_prepare(view);
  switch (action) {
    case QM_SDR_CONFIG_MODE:
      if (!view->mode)
        view->spectrum_frequency_hz = view->frequency_hz;
      view->mode = !view->mode;
      view->frequency_hz = view->mode ? QM_SDR_ADSB_HZ : view->spectrum_frequency_hz;
      view->sample_rate = view->mode ? QM_ADSB_RATE : QM_SDR_SPECTRUM_RATE;
      break;
    case QM_SDR_CONFIG_PRESET: {
      if (view->mode)
        return false;
      unsigned index = 0;
      while (index < QM_ARRAY_COUNT(SDR_PRESETS) && SDR_PRESETS[index] != view->frequency_hz)
        index++;
      view->frequency_hz = SDR_PRESETS[index < QM_ARRAY_COUNT(SDR_PRESETS)
                                           ? (index + 1U) % QM_ARRAY_COUNT(SDR_PRESETS)
                                           : 0];
      break;
    }
    case QM_SDR_CONFIG_DOWN:
    case QM_SDR_CONFIG_UP:
      if (view->mode)
        return false;
      if (action == QM_SDR_CONFIG_DOWN)
        view->frequency_hz = view->frequency_hz - QM_SDR_MIN_HZ < view->tune_step_hz
                                 ? QM_SDR_MIN_HZ
                                 : view->frequency_hz - view->tune_step_hz;
      else
        view->frequency_hz = QM_SDR_MAX_HZ - view->frequency_hz < view->tune_step_hz
                                 ? QM_SDR_MAX_HZ
                                 : view->frequency_hz + view->tune_step_hz;
      break;
    case QM_SDR_CONFIG_STEP: {
      unsigned index = 0;
      while (index < QM_ARRAY_COUNT(SDR_STEPS) && SDR_STEPS[index] != view->tune_step_hz)
        index++;
      view->tune_step_hz = SDR_STEPS[(index + 1U) % QM_ARRAY_COUNT(SDR_STEPS)];
      break;
    }
    case QM_SDR_CONFIG_GAIN: {
      if (!view->manual_gain) {
        view->manual_gain = true;
        view->gain_tenth_db = SDR_GAINS[0];
      } else {
        unsigned index = 0;
        while (index < QM_ARRAY_COUNT(SDR_GAINS) && SDR_GAINS[index] != view->gain_tenth_db)
          index++;
        view->manual_gain = index + 1U < QM_ARRAY_COUNT(SDR_GAINS);
        view->gain_tenth_db = view->manual_gain ? SDR_GAINS[index + 1U] : 0;
      }
      break;
    }
    default:
      return false;
  }
  return true;
}

void qm_adsb_expire(qm_sdr_view_t *view, uint32_t now_ms) {
  view->now_ms = now_ms;
  for (unsigned i = 0; i < view->aircraft_count; i++) {
    qm_aircraft_t *aircraft = &view->aircraft[i];
    if (aircraft->has_position && now_ms - aircraft->position_ms > QM_ADSB_POSITION_MS)
      aircraft->has_position = false;
    for (unsigned parity = 0; parity < 2; parity++)
      if (view->cpr[i].valid[parity] && now_ms - view->cpr[i].received_ms[parity] > QM_ADSB_PAIR_MS)
        view->cpr[i].valid[parity] = false;
  }
}
void qm_sdr_time(qm_sdr_decoder_t *decoder, qm_sdr_view_t *view, uint32_t now_ms) {
  decoder->external_clock = true;
  decoder->now_ms = now_ms;
  qm_adsb_expire(view, now_ms);
}
static int cpr_mod(int value, int divisor) {
  int remainder = value % divisor;
  return remainder < 0 ? remainder + divisor : remainder;
}
static int cpr_zones(double latitude) {
  double absolute = fabs(latitude);
  if (absolute > QM_CPR_POLAR_LAT)
    return 1;
  if (absolute == QM_CPR_POLAR_LAT)
    return 2;
  if (absolute == 0)
    return QM_CPR_ODD_ZONES;
  double cosine = cos(absolute * QM_CPR_PI / 180.0);
  double angle = acos(1.0 - (1.0 - cos(QM_CPR_PI / 30.0)) / (cosine * cosine));
  return (int)floor(2.0 * QM_CPR_PI / angle);
}
// Airborne global CPR equations: mode-s.org, The 1090 MHz Riddle, airborne position.
// An even/odd pair removes ambiguity without using the receiver's GPS location.
static void cpr_position(qm_aircraft_t *aircraft, const qm_cpr_pair_t *pair, unsigned latest) {
  if (!pair->valid[0] || !pair->valid[1] || pair->gnss[0] != pair->gnss[1])
    return;
  double even = pair->latitude[0] / QM_CPR_SCALE;
  double odd = pair->latitude[1] / QM_CPR_SCALE;
  int latitude_index = (int)floor(QM_CPR_ODD_ZONES * even - QM_CPR_EVEN_ZONES * odd + 0.5);
  double latitude[2] = {
      360.0 / QM_CPR_EVEN_ZONES * (cpr_mod(latitude_index, QM_CPR_EVEN_ZONES) + even),
      360.0 / QM_CPR_ODD_ZONES * (cpr_mod(latitude_index, QM_CPR_ODD_ZONES) + odd)};
  for (unsigned i = 0; i < 2; i++) {
    if (latitude[i] >= 270.0)
      latitude[i] -= 360.0;
    if (fabs(latitude[i]) > 90.0)
      return;
  }
  int zones = cpr_zones(latitude[0]);
  if (zones != cpr_zones(latitude[1]))
    return;
  even = pair->longitude[0] / QM_CPR_SCALE;
  odd = pair->longitude[1] / QM_CPR_SCALE;
  int longitude_index = (int)floor(even * (zones - 1) - odd * zones + 0.5);
  int longitude_zones = zones - (int)latest;
  if (longitude_zones < 1)
    longitude_zones = 1;
  double longitude =
      360.0 / longitude_zones * (cpr_mod(longitude_index, longitude_zones) + (latest ? odd : even));
  if (longitude >= 180.0)
    longitude -= 360.0;
  aircraft->latitude = latitude[latest];
  aircraft->longitude = longitude;
  aircraft->position_ms = pair->received_ms[latest];
  aircraft->has_position = true;
}
static const qm_lora_profile_t PROFILES[] = {
    {"Raw 915 SF7", 915000000, 125, 0x1424, 12, 7, 1, QM_LORA_RAW},
    {"LoRaWAN US ch0 SF7", 902300000, 125, 0x3444, 8, 7, 1, QM_LORA_LORAWAN},
    {"LoRaWAN EU ch0 SF7", 868100000, 125, 0x3444, 8, 7, 1, QM_LORA_LORAWAN},
    {"Mesh US LongFast", 906875000, 250, 0x24b4, 16, 11, 1, QM_LORA_MESHTASTIC},
    {"Mesh EU LongFast", 869525000, 250, 0x24b4, 16, 11, 1, QM_LORA_MESHTASTIC},
};
unsigned qm_lora_profile_count(void) {
  return sizeof(PROFILES) / sizeof(PROFILES[0]);
}
const qm_lora_profile_t *qm_lora_profile(unsigned index) {
  return index < qm_lora_profile_count() ? &PROFILES[index] : NULL;
}
static uint32_t little32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
bool qm_lora_decode(qm_lora_packet_t *packet, unsigned profile) {
  const qm_lora_profile_t *preset = qm_lora_profile(profile);
  if (!packet || !preset || !packet->length || packet->length > QM_LORA_BYTES)
    return false;
  packet->protocol = preset->protocol;
  packet->frequency_hz = preset->frequency_hz;
  packet->header_valid = false;
  packet->source = packet->destination = packet->packet_id = 0;
  const uint8_t *p = packet->bytes;
  unsigned n = packet->length;
  if (preset->protocol == QM_LORA_RAW)
    return true;
  if (preset->protocol == QM_LORA_MESHTASTIC) {
    if (n <= 16)
      return false;
    packet->destination = little32(p);
    packet->source = little32(p + 4);
    packet->packet_id = little32(p + 8);
    if (!packet->source || packet->source == UINT32_MAX)
      return false;
    packet->type = p[12];
    packet->header_valid = true;
    return true;
  }
  packet->type = p[0] >> 5;
  if ((p[0] & 31) != 0)
    return false;
  if (packet->type == 0) {
    if (n != 23)
      return false;
  } else if (packet->type == 1) {
    if (n != 17 && n != 33)
      return false;
  } else if (packet->type >= 2 && packet->type <= 5) {
    if (n < 12 || 8U + (p[5] & 15U) + 4U > n)
      return false;
    packet->source = little32(p + 1);
    packet->packet_id = (uint32_t)p[6] | (uint32_t)p[7] << 8;
  } else
    return false;
  packet->header_valid = true;
  return true;
}
bool qm_lora_accept(qm_lora_view_t *view, const qm_lora_packet_t *packet) {
  qm_lora_packet_t parsed = *packet;
  if (!qm_lora_decode(&parsed, view->profile)) {
    view->malformed++;
    return false;
  }
  memmove(view->recent + 1, view->recent, sizeof(view->recent[0]) * (QM_LORA_HISTORY - 1));
  view->recent[0] = parsed;
  if (view->recent_count < QM_LORA_HISTORY)
    view->recent_count++;
  view->packets++;
  return true;
}
uint32_t qm_adsb_crc(const uint8_t *frame, size_t bytes) {
  uint32_t crc = 0;
  for (size_t i = 0; i < bytes; i++)
    for (int bit = 7; bit >= 0; bit--) {
      uint32_t top = crc & 0x800000U;
      crc = ((crc << 1) | ((frame[i] >> bit) & 1U)) & 0xffffffU;
      if (top)
        crc ^= QM_ADSB_CRC_POLY;
    }
  return crc;
}
bool qm_adsb_frame(qm_sdr_view_t *view, const uint8_t *frame, uint32_t now_ms) {
  if (!view || !frame)
    return false;
  qm_adsb_expire(view, now_ms);
  if ((frame[0] >> 3) != 17)
    return false;
  if (qm_adsb_crc(frame, QM_ADSB_FRAME_BYTES)) {
    view->crc_errors++;
    return false;
  }
  uint32_t icao = (uint32_t)frame[1] << 16 | (uint32_t)frame[2] << 8 | frame[3];
  if (!icao)
    return false;
  unsigned index = QM_AIRCRAFT_COUNT;
  for (unsigned i = 0; i < view->aircraft_count; i++)
    if (view->aircraft[i].icao == icao) {
      index = i;
      break;
    }
  if (index == QM_AIRCRAFT_COUNT) {
    if (view->aircraft_count < QM_AIRCRAFT_COUNT)
      index = view->aircraft_count++;
    else {
      index = 0;
      for (unsigned i = 1; i < QM_AIRCRAFT_COUNT; i++)
        if (now_ms - view->aircraft[i].last_seen_ms > now_ms - view->aircraft[index].last_seen_ms)
          index = i;
    }
    memset(&view->aircraft[index], 0, sizeof(view->aircraft[index]));
    memset(&view->cpr[index], 0, sizeof(view->cpr[index]));
    view->aircraft[index].icao = icao;
  }
  qm_aircraft_t *aircraft = &view->aircraft[index];
  aircraft->last_seen_ms = now_ms;
  aircraft->messages++;
  view->messages++;
  unsigned type = frame[4] >> 3;
  if (type >= 1 && type <= 4) {
    uint64_t data = 0;
    for (unsigned i = 5; i < 11; i++)
      data = (data << 8) | frame[i];
    for (unsigned i = 0; i < 8; i++) {
      unsigned code = (unsigned)((data >> (42 - i * 6)) & 63U);
      aircraft->callsign[i] = code >= 1 && code <= 26    ? (char)('A' + code - 1)
                              : code >= 48 && code <= 57 ? (char)code
                                                         : ' ';
    }
    for (int i = 7; i >= 0 && aircraft->callsign[i] == ' '; i--)
      aircraft->callsign[i] = 0;
  } else if ((type >= 9 && type <= 18) || (type >= 20 && type <= 22)) {
    unsigned alt = (unsigned)frame[5] << 4 | (frame[6] >> 4);
    aircraft->has_altitude = type <= 18 && (alt & 16U) != 0;
    if (aircraft->has_altitude)
      aircraft->altitude_ft = (int32_t)(((alt & 0xfe0U) >> 1) | (alt & 15U)) * 25 - 1000;
    unsigned parity = (frame[6] >> 2) & 1U;
    qm_cpr_pair_t *pair = &view->cpr[index];
    pair->latitude[parity] =
        ((uint32_t)(frame[6] & 3U) << 15) | ((uint32_t)frame[7] << 7) | (frame[8] >> 1);
    pair->longitude[parity] =
        ((uint32_t)(frame[8] & 1U) << 16) | ((uint32_t)frame[9] << 8) | frame[10];
    pair->received_ms[parity] = now_ms;
    pair->valid[parity] = true;
    pair->gnss[parity] = type >= 20;
    cpr_position(aircraft, pair, parity);
  } else if (type >= 5 && type <= 8) {
    // Surface CPR uses different grids and needs a reference; never reuse airborne pairs.
    memset(&view->cpr[index], 0, sizeof(view->cpr[index]));
    aircraft->has_position = aircraft->has_altitude = false;
  }
  return true;
}
void qm_sdr_reset(qm_sdr_decoder_t *decoder, qm_sdr_view_t *view) {
  memset(decoder, 0, sizeof(*decoder));
  memset(view, 0, sizeof(*view));
  view->peak_dbfs = -120;
}
static void spectrum(qm_sdr_decoder_t *decoder, qm_sdr_view_t *view) {
  float *re = decoder->real, *im = decoder->imag, mean_re = 0, mean_im = 0;
  for (unsigned i = 0; i < QM_SDR_FFT; i++) {
    mean_re += re[i];
    mean_im += im[i];
  }
  mean_re /= QM_SDR_FFT;
  mean_im /= QM_SDR_FFT;
  for (unsigned i = 0; i < QM_SDR_FFT; i++) {
    float window = 0.5f - 0.5f * cosf(2 * QM_PI * i / (QM_SDR_FFT - 1));
    re[i] = (re[i] - mean_re) * window;
    im[i] = (im[i] - mean_im) * window;
  }
  for (unsigned i = 1, j = 0; i < QM_SDR_FFT; i++) {
    unsigned bit = QM_SDR_FFT >> 1;
    for (; j & bit; bit >>= 1)
      j ^= bit;
    j ^= bit;
    if (i < j) {
      float temp = re[i];
      re[i] = re[j];
      re[j] = temp;
      temp = im[i];
      im[i] = im[j];
      im[j] = temp;
    }
  }
  for (unsigned width = 2; width <= QM_SDR_FFT; width <<= 1) {
    float angle = -2 * QM_PI / width;
    for (unsigned base = 0; base < QM_SDR_FFT; base += width)
      for (unsigned j = 0; j < width / 2; j++) {
        unsigned a = base + j, b = a + width / 2;
        float c = cosf(angle * j), s = sinf(angle * j);
        float tr = re[b] * c - im[b] * s, ti = re[b] * s + im[b] * c;
        re[b] = re[a] - tr;
        im[b] = im[a] - ti;
        re[a] += tr;
        im[a] += ti;
      }
  }
  memset(view->spectrum, 0, sizeof(view->spectrum));
  view->peak_dbfs = -120;
  for (unsigned i = 0; i < QM_SDR_FFT; i++) {
    float magnitude = sqrtf(re[i] * re[i] + im[i] * im[i]) / (QM_SDR_FFT * 0.5f);
    float db = 20 * log10f(fmaxf(magnitude, 0.000001f));
    unsigned shifted = (i + QM_SDR_FFT / 2) % QM_SDR_FFT;
    unsigned bar = shifted / (QM_SDR_FFT / QM_SDR_BINS);
    int height = (int)(db + 100);
    if (height < 0)
      height = 0;
    if (height > 100)
      height = 100;
    if (height > view->spectrum[bar])
      view->spectrum[bar] = (uint8_t)height;
    if (db > view->peak_dbfs) {
      view->peak_dbfs = db;
      view->peak_offset_hz =
          ((int32_t)shifted - QM_SDR_FFT / 2) * (int32_t)(view->sample_rate / QM_SDR_FFT);
    }
  }
  view->blocks++;
}
static void adsb_samples(qm_sdr_decoder_t *decoder, qm_sdr_view_t *view) {
  float *m = decoder->magnitudes + decoder->magnitude_head;
  if (m[0] < 0.005f || m[0] < m[1] * 2 || m[2] < m[3] * 2 || m[7] < m[8] * 2 || m[9] < m[10] * 2)
    return;
  float pulse = fminf(fminf(m[0], m[2]), fminf(m[7], m[9]));
  float noise = fmaxf(fmaxf(m[1], m[3]), fmaxf(m[8], m[10]));
  if (pulse < 0.005f || pulse < noise * 2)
    return;
  for (unsigned i = 4; i < 16; i++)
    if (i != 7 && i != 9 && m[i] > pulse * 0.6f)
      return;
  uint8_t frame[QM_ADSB_FRAME_BYTES] = {0};
  for (unsigned bit = 0; bit < 112; bit++) {
    float a = m[16 + 2 * bit], b = m[17 + 2 * bit];
    if (fabsf(a - b) < pulse * 0.15f)
      return;
    frame[bit / 8] |= (uint8_t)((a > b ? 1U : 0U) << (7 - bit % 8));
  }
  qm_adsb_frame(view,
                frame,
                decoder->external_clock ? decoder->now_ms
                                        : (uint32_t)(decoder->samples / (QM_ADSB_RATE / 1000)));
}
void qm_sdr_iq(qm_sdr_decoder_t *decoder, qm_sdr_view_t *view, const uint8_t *iq, size_t bytes) {
  if (!decoder || !view || !iq)
    return;
  for (size_t i = 0; i < bytes; i++) {
    if (!decoder->has_iq_pending) {
      decoder->iq_pending = iq[i];
      decoder->has_iq_pending = true;
      continue;
    }
    float re = ((float)decoder->iq_pending - 127.5f) / 128, im = ((float)iq[i] - 127.5f) / 128;
    decoder->has_iq_pending = false;
    decoder->samples++;
    if (view->mode == 1 && view->sample_rate == QM_ADSB_RATE) {
      unsigned head = decoder->magnitude_head;
      decoder->magnitudes[head] = decoder->magnitudes[head + QM_ADSB_WINDOW] = re * re + im * im;
      decoder->magnitude_head = (head + 1) % QM_ADSB_WINDOW;
      if (decoder->magnitude_used < QM_ADSB_WINDOW)
        decoder->magnitude_used++;
      if (decoder->magnitude_used == QM_ADSB_WINDOW)
        adsb_samples(decoder, view);
    } else if (((decoder->samples - 1) & 8191U) < QM_SDR_FFT) {
      unsigned at = decoder->fft_used++;
      decoder->real[at] = re;
      decoder->imag[at] = im;
      if (decoder->fft_used == QM_SDR_FFT) {
        spectrum(decoder, view);
        decoder->fft_used = 0;
      }
    }
  }
}
