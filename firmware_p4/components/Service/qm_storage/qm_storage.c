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

#include "qm_storage.h"
#include <errno.h>
#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define QM_MKDIR(path)            _mkdir(path)
#define QM_SYNC(file)             _commit(_fileno(file))
#define QM_TRUNCATE(file, length) _chsize(_fileno(file), length)
#else
#include <unistd.h>
#define QM_MKDIR(path)            mkdir(path, 0700)
#define QM_SYNC(file)             fsync(fileno(file))
#define QM_TRUNCATE(file, length) ftruncate(fileno(file), length)
#endif
#define QM_LINE_BYTES 1536
#define QM_CSV_HEADER                                                                    \
  "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude," \
  "AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\n"

static bool directory(const char *path) {
  if (QM_MKDIR(path) == 0)
    return true;
  struct stat status;
  return errno == EEXIST && stat(path, &status) == 0 && (status.st_mode & S_IFDIR) != 0;
}
static void mac_text(const uint8_t *mac, char *output) {
  snprintf(
      output, 18, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}
static bool json_string(const char *input, char *output, size_t capacity) {
  size_t used = 0;
  for (size_t i = 0; input[i] != 0; i++) {
    unsigned char ch = (unsigned char)input[i];
    if (used + 7 >= capacity)
      return false;
    if (ch == '"' || ch == '\\') {
      output[used++] = '\\';
      output[used++] = ch;
    } else if (ch < 32 || ch == 127) {
      int count = snprintf(output + used, capacity - used, "\\u%04x", ch);
      used += (size_t)count;
    } else
      output[used++] = ch;
  }
  output[used] = 0;
  return true;
}
static const char *auth_label(uint8_t auth) {
  switch (auth) {
    case 0:
      return "[ESS]";
    case 1:
      return "[WEP][ESS]";
    case 2:
      return "[WPA-PSK][ESS]";
    case 3:
      return "[WPA2-PSK][ESS]";
    case 4:
      return "[WPA-PSK][WPA2-PSK][ESS]";
    case 5:
      return "[WPA2-EAP][ESS]";
    case 6:
      return "[WPA3-SAE][ESS]";
    case 7:
      return "[WPA2-PSK][WPA3-SAE][ESS]";
    case 9:
      return "[OWE][ESS]";
    default:
      return "[UNKNOWN][ESS]";
  }
}
bool qm_csv_row(const qm_observation_t *observation,
                const wardrive_fix_t *fix,
                char *output,
                size_t capacity) {
  if (observation->source == QM_LORA)
    return false;
  if (fix == NULL || !fix->valid || !isfinite(fix->latitude) || !isfinite(fix->longitude) ||
      fabs(fix->latitude) > 90 || fabs(fix->longitude) > 180)
    return false;
  char mac[18], name[QM_NAME_BYTES * 2];
  mac_text(observation->mac, mac);
  size_t used = 0;
  for (size_t i = 0; i < QM_NAME_BYTES - 1 && observation->name[i] != 0; i++) {
    char ch = observation->name[i];
    if (ch == '"')
      name[used++] = '"';
    name[used++] = ((unsigned char)ch < 32) ? ' ' : ch;
  }
  name[used] = 0;
  uint32_t day = fix->date / 10000, month = fix->date / 100 % 100, year = 2000 + fix->date % 100;
  uint32_t age = observation->received_ms - fix->received_ms;
  if (age > QM_GPS_MAX_AGE_MS)
    return false;
  uint32_t seconds = (fix->epoch_ms + age) / 1000;
  if (seconds >= 86400) {
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12)
      return false;
    unsigned limit =
        days[month - 1] + (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    seconds -= 86400;
    if (++day > limit) {
      day = 1;
      if (++month > 12) {
        month = 1;
        year++;
      }
    }
  }
  unsigned frequency = observation->source == QM_BLE ? 0
                       : observation->channel == 14  ? 2484
                       : observation->channel < 14   ? 2407 + observation->channel * 5
                                                     : 5000 + observation->channel * 5;
  int count =
      snprintf(output,
               capacity,
               "%s,\"%s\",%s,%04lu-%02lu-%02lu %02lu:%02lu:%02lu,%u,%u,%d,%.7f,%.7f,%.1f,,,,%s\n",
               mac,
               name,
               observation->source == QM_WIFI ? auth_label(observation->auth) : "Misc [LE]",
               (unsigned long)year,
               (unsigned long)month,
               (unsigned long)day,
               (unsigned long)(seconds / 3600),
               (unsigned long)(seconds / 60 % 60),
               (unsigned long)(seconds % 60),
               observation->channel,
               frequency,
               observation->rssi,
               fix->latitude,
               fix->longitude,
               fix->altitude,
               observation->source == QM_WIFI ? "WIFI" : "BLE");
  return count > 0 && (size_t)count < capacity;
}
static bool write_line(qm_storage_t *storage, FILE *file, const char *line) {
  if (storage->failed || file == NULL)
    return false;
  size_t length = strlen(line);
  if (fwrite(line, 1, length, file) != length) {
    storage->failed = true;
    return false;
  }
  return true;
}
bool qm_storage_open(qm_storage_t *storage, const char *root, uint32_t session_id) {
  memset(storage, 0, sizeof(*storage));
  if (!directory(root))
    return false;
  int length = snprintf(
      storage->directory, sizeof(storage->directory), "%s/%08lx", root, (unsigned long)session_id);
  if (length < 0 || (size_t)length >= sizeof(storage->directory))
    return false;
  if (QM_MKDIR(storage->directory) != 0)
    return false;
  char path[QM_PATH_BYTES];
  snprintf(path, sizeof(path), "%s/wigle.csv.part", storage->directory);
  storage->csv = fopen(path, "wb");
  snprintf(path, sizeof(path), "%s/observations.jsonl.part", storage->directory);
  storage->observations = fopen(path, "wb");
  snprintf(path, sizeof(path), "%s/alerts.jsonl.part", storage->directory);
  storage->alerts = fopen(path, "wb");
  snprintf(path, sizeof(path), "%s/radios.jsonl.part", storage->directory);
  storage->radios = fopen(path, "wb");
  if (storage->radios == NULL || storage->csv == NULL || storage->observations == NULL ||
      storage->alerts == NULL) {
    storage->failed = true;
    qm_storage_close(storage);
    return false;
  }
  bool success =
      write_line(storage,
                 storage->csv,
                 "WigleWifi-1.6,appRelease=highboy-preview,model=Highboy,release=ESP-IDF,device="
                 "Quartermaster,display=240x320,board=V2.03,brand=HighCode\n") &&
      write_line(storage, storage->csv, QM_CSV_HEADER) && qm_storage_flush(storage);
  if (!success) {
    storage->failed = true;
    qm_storage_close(storage);
  }
  return success;
}
bool qm_storage_observation(const qm_observation_t *observation,
                            const wardrive_fix_t *fix,
                            void *context) {
  qm_storage_t *storage = context;
  char line[QM_LINE_BYTES], name[QM_NAME_BYTES * 6], mac[18], position[160],
      advertisement[QM_BLE_BYTES * 2 + 1];
  if (!json_string(observation->name, name, sizeof(name)))
    return false;
  mac_text(observation->mac, mac);
  if (observation->adv_length > QM_BLE_BYTES)
    return false;
  for (unsigned i = 0; i < observation->adv_length; i++)
    snprintf(advertisement + i * 2, 3, "%02x", observation->adv[i]);
  advertisement[observation->adv_length * 2] = 0;
  if (fix != NULL)
    snprintf(position,
             sizeof(position),
             "{\"lat\":%.7f,\"lon\":%.7f,\"hdop\":%.2f,\"nmea_date\":%lu,\"utc_ms\":%lu}",
             fix->latitude,
             fix->longitude,
             fix->hdop,
             (unsigned long)fix->date,
             (unsigned long)fix->epoch_ms);
  else
    snprintf(position, sizeof(position), "null");
  int length = snprintf(line,
                        sizeof(line),
                        "{\"v\":1,\"sequence\":%lu,\"received_ms\":%lu,\"source\":\"%s\",\"mac\":"
                        "\"%s\",\"address_type\":%u,\"name\":\"%s\",\"rssi\":%d,\"channel\":%u,"
                        "\"auth\":%u,\"adv_hex\":\"%s\",\"position\":%s}\n",
                        (unsigned long)observation->sequence,
                        (unsigned long)observation->received_ms,
                        observation->source == QM_WIFI   ? "wifi"
                        : observation->source == QM_LORA ? "lora"
                                                         : "ble",
                        mac,
                        observation->address_type,
                        name,
                        observation->rssi,
                        observation->channel,
                        observation->auth,
                        advertisement,
                        position);
  if (length < 0 || (size_t)length >= sizeof(line) ||
      !write_line(storage, storage->observations, line))
    return false;
  if (fix != NULL && observation->source != QM_LORA &&
      (!qm_csv_row(observation, fix, line, sizeof(line)) ||
       !write_line(storage, storage->csv, line)))
    return false;
  storage->written++;
  return true;
}
bool qm_storage_alert(const qm_alert_t *alert, void *context) {
  qm_storage_t *storage = context;
  char line[QM_LINE_BYTES], reason[QM_REASON_BYTES * 6], name[QM_NAME_BYTES * 6], mac[18],
      position[128];
  if (!json_string(alert->match.reason, reason, sizeof(reason)) ||
      !json_string(alert->observation.name, name, sizeof(name)))
    return false;
  mac_text(alert->observation.mac, mac);
  if (alert->located)
    snprintf(position,
             sizeof(position),
             "{\"lat\":%.7f,\"lon\":%.7f,\"hdop\":%.2f}",
             alert->fix.latitude,
             alert->fix.longitude,
             alert->fix.hdop);
  else
    snprintf(position, sizeof(position), "null");
  int length =
      snprintf(line,
               sizeof(line),
               "{\"v\":1,\"id\":%lu,\"category\":%u,\"confidence\":%u,\"reason\":\"%s\",\"name\":"
               "\"%s\",\"mac\":\"%s\",\"received_ms\":%lu,\"located\":%s,\"position\":%s}\n",
               (unsigned long)alert->id,
               alert->match.category,
               alert->match.confidence,
               reason,
               name,
               mac,
               (unsigned long)alert->observation.received_ms,
               alert->located ? "true" : "false",
               position);
  return length > 0 && (size_t)length < sizeof(line) && write_line(storage, storage->alerts, line);
}
bool qm_storage_flush(qm_storage_t *storage) {
  FILE *files[] = {storage->csv, storage->observations, storage->alerts, storage->radios};
  for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
    if (files[i] != NULL && (fflush(files[i]) != 0 || QM_SYNC(files[i]) != 0))
      storage->failed = true;
  return !storage->failed;
}
bool qm_storage_close(qm_storage_t *storage) {
  bool success = qm_storage_flush(storage);
  FILE **files[] = {&storage->csv, &storage->observations, &storage->alerts, &storage->radios};
  const char *names[] = {"wigle.csv", "observations.jsonl", "alerts.jsonl", "radios.jsonl"};
  for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
    if (*files[i] != NULL && fclose(*files[i]) != 0)
      success = false;
    *files[i] = NULL;
  }
  if (success)
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      char from[QM_PATH_BYTES], to[QM_PATH_BYTES];
      snprintf(from, sizeof(from), "%s/%s.part", storage->directory, names[i]);
      snprintf(to, sizeof(to), "%s/%s", storage->directory, names[i]);
      if (rename(from, to) != 0)
        success = false;
    }
  storage->failed = !success;
  return success;
}
bool qm_storage_recover_file(const char *path, const char *destination) {
  struct stat status;
  if (stat(destination, &status) == 0 || errno != ENOENT)
    return false;
  FILE *file = fopen(path, "r+b");
  if (file == NULL)
    return false;
  long complete = 0, offset = 0;
  int value;
  while ((value = fgetc(file)) != EOF) {
    offset++;
    if (value == '\n')
      complete = offset;
  }
  bool success = !ferror(file) && QM_TRUNCATE(file, complete) == 0 && QM_SYNC(file) == 0;
  if (fclose(file) != 0)
    success = false;
  return success && rename(path, destination) == 0;
}
bool qm_storage_finish(qm_storage_t *storage, const qm_snapshot_t *snapshot) {
  char path[QM_PATH_BYTES], destination[QM_PATH_BYTES];
  snprintf(path, sizeof(path), "%s/summary.json.part", storage->directory);
  snprintf(destination, sizeof(destination), "%s/summary.json", storage->directory);
  FILE *file = fopen(path, "wb");
  if (!file)
    storage->failed = true;
  else {
    int count = fprintf(
        file,
        "{\"schema\":1,\"profile\":\"quartermaster-highboy-radio-preview\",\"wire_version\":2,"
        "\"classifier\":\"quartermaster-1.5.9-e294de0\","
        "\"elapsed_s\":%lu,\"observations\":%lu,\"located_rows\":%lu,\"unlocated_observations\":%"
        "lu,"
        "\"wifi_unique\":%lu,\"ble_unique\":%lu,\"alerts\":%lu,\"queue_drops_since_boot\":%lu,"
        "\"invalid_records\":%lu,\"storage_errors\":%lu,\"cache_saturated\":%s,\"gps_baud\":%lu,"
        "\"radio_records\":%lu}\n",
        (unsigned long)snapshot->elapsed_s,
        (unsigned long)snapshot->observations,
        (unsigned long)snapshot->rows_saved,
        (unsigned long)snapshot->unlocated,
        (unsigned long)snapshot->wifi_unique,
        (unsigned long)snapshot->ble_unique,
        (unsigned long)snapshot->alert_count,
        (unsigned long)snapshot->dropped,
        (unsigned long)snapshot->invalid,
        (unsigned long)snapshot->storage_errors,
        snapshot->saturated ? "true" : "false",
        (unsigned long)snapshot->gps_baud,
        (unsigned long)storage->radio_written);
    if (count <= 0 || fflush(file) != 0 || QM_SYNC(file) != 0)
      storage->failed = true;
    if (fclose(file) != 0)
      storage->failed = true;
  }
  bool success = qm_storage_close(storage);
  if (success && rename(path, destination) != 0)
    success = false;
  storage->failed = !success;
  return success;
}
unsigned qm_storage_recover(const char *root) {
  DIR *directory = opendir(root);
  if (!directory)
    return 0;
  const char *names[] = {
      "wigle.csv", "observations.jsonl", "alerts.jsonl", "summary.json", "radios.jsonl"};
  unsigned recovered = 0;
  struct dirent *entry;
  while ((entry = readdir(directory)) != NULL) {
    if (strlen(entry->d_name) != 8 || strspn(entry->d_name, "0123456789abcdef") != 8)
      continue;
    for (unsigned i = 0; i < 5; i++) {
      char source[QM_PATH_BYTES], destination[QM_PATH_BYTES];
      int a = snprintf(source, sizeof(source), "%s/%s/%s.part", root, entry->d_name, names[i]);
      int b = snprintf(
          destination, sizeof(destination), "%s/%s/%s.recovered", root, entry->d_name, names[i]);
      if (a > 0 && (size_t)a < sizeof(source) && b > 0 && (size_t)b < sizeof(destination) &&
          qm_storage_recover_file(source, destination))
        recovered++;
    }
  }
  closedir(directory);
  return recovered;
}
bool qm_storage_config(const char *path, qm_config_t *config) {
  FILE *file = fopen(path, "r");
  if (file == NULL)
    return false;
  char line[128];
  size_t pattern = 0, ignored = 0;
  while (fgets(line, sizeof(line), file) != NULL) {
    line[strcspn(line, "\r\n")] = 0;
    if (strncmp(line, "watch=", 6) == 0 && pattern < QM_PATTERN_COUNT &&
        strlen(line + 6) < QM_NAME_BYTES)
      snprintf(config->patterns[pattern++], QM_NAME_BYTES, "%s", line + 6);
    else if (strncmp(line, "ignore=", 7) == 0 && ignored < QM_PATTERN_COUNT &&
             strlen(line + 7) < QM_NAME_BYTES)
      snprintf(config->ignore[ignored++], QM_NAME_BYTES, "%s", line + 7);
    else if (strncmp(line, "repeat_after_s=", 15) == 0) {
      char *end;
      unsigned long seconds = strtoul(line + 15, &end, 10);
      if (*end == 0 && seconds <= 86400)
        config->repeat_after_s = (uint32_t)seconds;
    } else if (strncmp(line, "gps_baud=", 9) == 0) {
      char *end;
      unsigned long baud = strtoul(line + 9, &end, 10);
      if (*end == 0 && (baud == 4800 || baud == 9600 || baud == 19200 || baud == 38400 ||
                        baud == 57600 || baud == 115200))
        config->gps_baud = (uint32_t)baud;
    } else if (strncmp(line, "alert_mask=", 11) == 0) {
      char *end;
      unsigned long mask = strtoul(line + 11, &end, 0);
      if (*end == 0 && mask < (1UL << QM_CATEGORY_COUNT))
        config->categories = (uint32_t)mask;
    }
  }
  bool success = !ferror(file);
  if (fclose(file) != 0)
    success = false;
  return success;
}

bool qm_storage_radio(qm_storage_t *storage,
                      const qm_radio_event_t *event,
                      const wardrive_fix_t *fix) {
  char line[1536], position[128];
  if (fix && fix->valid)
    snprintf(
        position, sizeof(position), "{\"lat\":%.7f,\"lon\":%.7f}", fix->latitude, fix->longitude);
  else
    snprintf(position, sizeof(position), "null");
  int length;
  if (event->kind == 1 && event->lora.length <= QM_LORA_BYTES) {
    const qm_lora_packet_t *p = &event->lora;
    char hex[QM_LORA_BYTES * 2 + 1];
    for (unsigned i = 0; i < p->length; i++)
      snprintf(hex + 2 * i, 3, "%02x", p->bytes[i]);
    hex[2 * p->length] = 0;
    length =
        snprintf(line,
                 sizeof(line),
                 "{\"v\":1,\"kind\":\"lora\",\"received_ms\":%lu,\"frequency_hz\":%lu,\"rssi\":%d,"
                 "\"snr\":%d,\"protocol\":%u,\"header_valid\":%s,\"authenticated\":false,\"source_"
                 "id\":%lu,\"payload_hex\":\"%s\",\"receiver\":%s}\n",
                 (unsigned long)event->received_ms,
                 (unsigned long)p->frequency_hz,
                 p->rssi,
                 p->snr,
                 p->protocol,
                 p->header_valid ? "true" : "false",
                 (unsigned long)p->source,
                 hex,
                 position);
  } else if (event->kind == 2) {
    const qm_aircraft_t *a = &event->aircraft;
    char aircraft_position[160];
    if (a->has_position && event->received_ms - a->position_ms <= QM_ADSB_POSITION_MS)
      snprintf(aircraft_position,
               sizeof(aircraft_position),
               "{\"lat\":%.7f,\"lon\":%.7f,\"age_ms\":%lu,\"source\":\"airborne_cpr\"}",
               a->latitude,
               a->longitude,
               (unsigned long)(event->received_ms - a->position_ms));
    else
      snprintf(aircraft_position, sizeof(aircraft_position), "null");
    length = snprintf(line,
                      sizeof(line),
                      "{\"v\":1,\"kind\":\"adsb\",\"received_ms\":%lu,\"icao\":\"%06lX\","
                      "\"callsign\":\"%.8s\",\"messages\":%lu,\"has_altitude\":%s,\"altitude_ft\":%"
                      "ld,\"crc_valid\":true,\"aircraft_position\":%s,\"receiver\":%s}\n",
                      (unsigned long)event->received_ms,
                      (unsigned long)a->icao,
                      a->callsign,
                      (unsigned long)a->messages,
                      a->has_altitude ? "true" : "false",
                      (long)a->altitude_ft,
                      aircraft_position,
                      position);
  } else
    return false;
  bool success =
      length > 0 && (size_t)length < sizeof(line) && write_line(storage, storage->radios, line);
  if (success)
    storage->radio_written++;
  return success;
}
