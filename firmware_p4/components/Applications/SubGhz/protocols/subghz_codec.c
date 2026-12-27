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

#include "subghz_codec.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#include "subghz_protocol_registry.h"
#include "tos_flash_paths.h"
#include "tos_storage_paths.h"

#define KEYSTORE_FILE             "/subghz/keeloq_mfcodes.txt"
#define KEYSTORE_SD               TOS_PATH_CONFIG_DIR KEYSTORE_FILE
#define KEYSTORE_FLASH            FLASH_MOUNT "/config" KEYSTORE_FILE
#define CODEC_YIELD_INTERVAL      4096U
#define MAX_INPUT_PULSES          262144U
#define MAX_OUTPUT_PULSES         262144U
#define KEY_BYTE_BITS             8U
#define HEX_RADIX                 16U
#define OFFLINE_BURST_IDLE_RSSI   -120.0f
#define OFFLINE_BURST_ACTIVE_RSSI 0.0f

#define MAX_TE_US       10000U
#define MAX_GUARD_TIME  1000U
#define FIELD_NAME_SIZE 32U
#define FORMAT_LABEL    "Format only"

struct subghz_decode_job {
  const int32_t *pulses;
  size_t count;
  const char *name;
  const subghz_codec_t *codec;
  subghz_data_t *out_data;
  subghz_fields_t *fields;
  bool found;
  bool too_large;
};

typedef struct {
  const char *fields;
  int32_t *pulses;
  size_t capacity;
  size_t *count;
} subghz_encode_job_t;

typedef struct {
  const char *fields;
  char *out_text;
  size_t capacity;
} subghz_describe_job_t;

static const char *TAG __attribute__((unused)) = "SUBGHZ_CODEC";

static esp_err_t decode_job(void *context);
static esp_err_t encode_job(void *context);
static esp_err_t describe_job(void *context);
static bool accepts_width(const uint8_t *widths, uint32_t bits);

esp_err_t subghz_codec_decode_named(const char *name,
                                    const int32_t *pulses,
                                    size_t count,
                                    subghz_data_t *out_data) {
  if (pulses == NULL || out_data == NULL || count == 0 || count > MAX_INPUT_PULSES)
    return ESP_ERR_INVALID_ARG;
  for (size_t i = 0; i < count; i++)
    if (pulses[i] == 0 || pulses[i] == INT32_MIN)
      return ESP_ERR_INVALID_ARG;
  subghz_decode_job_t job = {.pulses = pulses, .count = count, .name = name, .out_data = out_data};
  return subghz_workspace_run(decode_job, &job);
}

esp_err_t subghz_protocol_registry_encode_fields(const char *fields,
                                                 int32_t *pulses,
                                                 size_t capacity,
                                                 size_t *out_count) {
  if (fields == NULL || pulses == NULL || out_count == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  *out_count = 0;
  subghz_encode_job_t job = {
      .fields = fields, .pulses = pulses, .capacity = capacity, .count = out_count};
  esp_err_t error = subghz_workspace_run(encode_job, &job);
  if (error != ESP_OK)
    *out_count = 0;
  return error;
}

esp_err_t subghz_protocol_registry_describe(const char *fields, char *out_text, size_t capacity) {
  if (fields == NULL || out_text == NULL || capacity == 0)
    return ESP_ERR_INVALID_ARG;
  out_text[0] = '\0';
  subghz_describe_job_t job = {.fields = fields, .out_text = out_text, .capacity = capacity};
  esp_err_t error = subghz_workspace_run(describe_job, &job);
  if (error != ESP_OK)
    out_text[0] = '\0';
  return error;
}

void subghz_codec_emit(subghz_codec_state_t *state) {
  subghz_decode_job_t *job = state->job;
  if (job == NULL || job->found)
    return;
  subghz_fields_t *fields = job->fields;
  const uint8_t *widths = job->codec->ops->format_bits;
  if (widths != NULL) {
    if (!accepts_width(widths, state->frame.data_count_bit))
      return;
    subghz_data_t *data = job->out_data;
    int size = snprintf(fields->text,
                        sizeof(fields->text),
                        "Protocol: %s\nBit: %u\nCapture: " FORMAT_LABEL "\n",
                        job->codec->protocol.name,
                        (unsigned)state->frame.data_count_bit);
    if (size < 0 || (size_t)size >= sizeof(data->protocol_fields))
      return;
    memset(data, 0, sizeof(*data));
    data->protocol_name = job->codec->protocol.name;
    data->bit_count = state->frame.data_count_bit;
    data->is_format_only = true;
    memcpy(data->protocol_fields, fields->text, (size_t)size + 1);
    job->found = true;
    return;
  }
  fields->cursor = 0;
  fields->text[0] = 0;
  fields->failed = false;
  if (job->codec->ops->save(state, fields) != ESP_OK || fields->failed)
    return;
  const char *body = fields->text;
  if (strncmp(body, "Protocol: ", strlen("Protocol: ")) != 0)
    return;
  if (strlen(body) >= sizeof(job->out_data->protocol_fields)) {
    job->too_large = true;
    return;
  }
  uint32_t bits = 0;
  subghz_fields_rewind(fields);
  if (!subghz_fields_read_uint32(fields, "Bit", &bits, 1) || bits > UINT16_MAX)
    return;
  subghz_text_t *key = subghz_text_alloc();
  subghz_fields_rewind(fields);
  if (!subghz_fields_read_string(fields, "Key", key)) {
    if (job->codec->ops->burst == NULL)
      return;
    memcpy(key->text, "RAW", sizeof("RAW"));
  }
  if (strlen(key->text) >= sizeof(job->out_data->key_text)) {
    job->too_large = true;
    return;
  }
  // Preserve the caller's last reading until the entire frame fits.
  subghz_data_t *data = job->out_data;
  memset(data, 0, sizeof(*data));
  data->protocol_name = job->codec->protocol.name;
  data->bit_count = (uint16_t)bits;
  memcpy(data->protocol_fields, body, strlen(body) + 1);
  memcpy(data->key_text, key->text, strlen(key->text) + 1);
  const char *te = strstr(body, "\nTE: ");
  const char *guard = strstr(body, "\nGuard_time: ");
  if (te != NULL)
    data->te_us = (uint32_t)strtoul(te + strlen("\nTE: "), NULL, 10);
  if (guard != NULL)
    data->guard_time = (uint32_t)strtoul(guard + strlen("\nGuard_time: "), NULL, 10);
  if (bits <= sizeof(uint64_t) * KEY_BYTE_BITS) {
    const char *pos = key->text;
    uint64_t value = 0;
    while (*pos) {
      char *end;
      unsigned long byte = strtoul(pos, &end, HEX_RADIX);
      if (end == pos || byte > UINT8_MAX)
        break;
      value = (value << KEY_BYTE_BITS) | byte;
      pos = end;
      while (*pos == ' ')
        ++pos;
    }
    data->raw_value = (uint32_t)value;
    data->serial = data->raw_value;
  }
  uint32_t serial = 0;
  uint32_t button = 0;
  subghz_fields_rewind(fields);
  if (subghz_fields_read_uint32(fields, "Serial", &serial, 1))
    data->serial = serial;
  subghz_fields_rewind(fields);
  if (subghz_fields_read_uint32(fields, "RIC", &serial, 1))
    data->serial = serial;
  subghz_fields_rewind(fields);
  if (subghz_fields_read_uint32(fields, "Btn", &button, 1) ||
      subghz_fields_read_uint32(fields, "Function", &button, 1))
    data->btn = (uint8_t)button;
  job->found = true;
}

static bool accepts_width(const uint8_t *widths, uint32_t bits) {
  for (; *widths != 0; ++widths)
    if (*widths == bits)
      return true;
  return false;
}

static subghz_keys_t *load_keys(bool required) {
  if (!required)
    return NULL;
  subghz_keys_t *keys = subghz_keys_alloc();
  if (!subghz_keys_load(keys, KEYSTORE_SD))
    subghz_keys_load(keys, KEYSTORE_FLASH);
  return keys;
}

static subghz_codec_state_t *new_decoder(const subghz_codec_t *codec, subghz_keys_t *keys) {
  subghz_codec_state_t *state = subghz_workspace_alloc(codec->ops->decoder_size);
  state->frame.protocol_name = codec->protocol.name;
  if (codec->ops->init_rx != NULL)
    codec->ops->init_rx(state, keys);
  return state;
}

static esp_err_t decode_job(void *context) {
  subghz_decode_job_t *job = context;
  job->fields = subghz_workspace_alloc(sizeof(*job->fields));
  const subghz_codec_t *selected = subghz_codec_find(job->name);
  subghz_keys_t *keys =
      load_keys(selected == NULL || (selected->is_dynamic && selected->ops->format_bits == NULL));
  const size_t mark = subghz_workspace_mark();
  for (size_t index = 0; index < subghz_codec_count(); ++index) {
    const subghz_codec_t *codec = subghz_codec_at(index);
    const subghz_codec_ops_t *ops = codec->ops;
    if (job->name != NULL && selected != codec)
      continue;
    // Only an explicit BinRAW request classifies a burst. Automatic fallback belongs to RAW.
    if (ops->burst != NULL && selected == NULL)
      continue;
    subghz_workspace_rewind(mark);
    job->codec = codec;
    subghz_codec_state_t *state = new_decoder(codec, keys);
    state->job = job;
    if (ops->reset != NULL)
      ops->reset(state);
    if (ops->burst != NULL) {
      ops->burst(state, OFFLINE_BURST_IDLE_RSSI);
      ops->burst(state, OFFLINE_BURST_ACTIVE_RSSI);
    }
    for (size_t i = 0; i < job->count && !job->found; ++i) {
#ifdef ESP_PLATFORM
      if (i != 0 && i % CODEC_YIELD_INTERVAL == 0)
        vTaskDelay(1);
#endif
      int32_t pulse = job->pulses[i];
      ops->feed(state, pulse > 0, (uint32_t)(pulse > 0 ? pulse : -pulse));
    }
    if (ops->burst != NULL)
      ops->burst(state, OFFLINE_BURST_IDLE_RSSI);
    if (job->found)
      return ESP_OK;
  }
  return job->too_large ? ESP_ERR_INVALID_SIZE : ESP_ERR_NOT_FOUND;
}

static bool validate_fields(subghz_fields_t *format) {
  static const struct {
    const char *name;
    uint32_t maximum;
  } numbers[] = {{"Bit", UINT16_MAX},
                 {"Serial", UINT32_MAX},
                 {"Btn", UINT8_MAX},
                 {"TE", MAX_TE_US},
                 {"Guard_time", MAX_GUARD_TIME}};
  for (const char *line = format->text; *line != '\0';) {
    const char *end = strchr(line, '\n');
    const char *colon = strchr(line, ':');
    if (colon != NULL && (end == NULL || colon < end)) {
      size_t length = (size_t)(colon - line);
      bool repeatable = (length == strlen("Bit_RAW") && strncmp(line, "Bit_RAW", length) == 0) ||
                        (length == strlen("Data_RAW") && strncmp(line, "Data_RAW", length) == 0);
      if (!repeatable && end != NULL) {
        for (const char *next = end + 1; *next != '\0';) {
          if (strncmp(line, next, length + 1) == 0)
            return false;
          next = strchr(next, '\n');
          if (next == NULL)
            break;
          ++next;
        }
      }
    }
    if (end == NULL)
      break;
    line = end + 1;
  }
  for (size_t i = 0; i < SUBGHZ_COUNT_OF(numbers); ++i) {
    char field[FIELD_NAME_SIZE];
    snprintf(field, sizeof(field), "\n%s:", numbers[i].name);
    bool present = strstr(format->text, field) != NULL ||
                   (strncmp(format->text, field + 1, strlen(field) - 1) == 0);
    if (!present)
      continue;
    uint32_t value = 0;
    subghz_fields_rewind(format);
    if (!subghz_fields_read_uint32(format, numbers[i].name, &value, 1) ||
        value > numbers[i].maximum)
      return false;
    if (strcmp(numbers[i].name, "TE") == 0 && value == 0)
      return false;
  }
  subghz_fields_rewind(format);
  return true;
}

static esp_err_t
parse_fields(const char *text, subghz_fields_t *fields, const subghz_codec_t **out_codec) {
  size_t length = strlen(text);
  if (length >= sizeof(fields->text))
    return ESP_ERR_INVALID_SIZE;
  memcpy(fields->text, text, length + 1);
  if (!validate_fields(fields))
    return ESP_ERR_INVALID_ARG;
  subghz_text_t *name = subghz_text_alloc();
  if (!subghz_fields_read_string(fields, "Protocol", name))
    return ESP_ERR_INVALID_ARG;
  *out_codec = subghz_codec_find(name->text);
  return *out_codec != NULL ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

static subghz_pulse_t next_pulse(subghz_waveform_t *wave) {
  if (wave->repeat == 0 || !wave->is_running)
    return subghz_pulse_end();
  subghz_pulse_t pulse = wave->upload[wave->front];
  if (++wave->front == wave->size_upload) {
    --wave->repeat;
    wave->front = 0;
  }
  return pulse;
}

static esp_err_t encode_job(void *context) {
  subghz_encode_job_t *job = context;
  subghz_fields_t *fields = subghz_workspace_alloc(sizeof(*fields));
  const subghz_codec_t *codec;
  esp_err_t error = parse_fields(job->fields, fields, &codec);
  if (error != ESP_OK)
    return error;
  const subghz_codec_ops_t *ops = codec->ops;
  if (ops->prepare == NULL && ops->build == NULL)
    return ESP_ERR_NOT_SUPPORTED;
  uint32_t repeat = 1;
  if (!subghz_fields_update_uint32(fields, "Repeat", &repeat, 1))
    return ESP_ERR_INVALID_SIZE;
  subghz_codec_state_t *state = subghz_workspace_alloc(ops->encoder_size);
  state->frame.protocol_name = codec->protocol.name;
  state->tx.size_upload = ops->capacity;
  state->tx.repeat = ops->repeat;
  state->tx.upload = subghz_workspace_alloc(ops->capacity * sizeof(*state->tx.upload));
  if (ops->init_tx != NULL)
    ops->init_tx(state, load_keys(codec->is_dynamic));
  subghz_fields_rewind(fields);
  error = ops->build != NULL
              ? subghz_frame_prepare(state, fields, ops->timing->frame_bits, ops->build)
              : ops->prepare(state, fields);
  if (error != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  size_t count = 0;
  for (size_t i = 0; i < MAX_OUTPUT_PULSES; ++i) {
    subghz_pulse_t item = ops->next != NULL ? ops->next(state) : next_pulse(&state->tx);
    if (item.level == SUBGHZ_PULSE_END) {
      *job->count = count;
      return count != 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
    }
    uint32_t duration = item.duration;
    if (duration == 0)
      return ESP_ERR_INVALID_RESPONSE;
    int32_t pulse = subghz_pulse_high(item) ? (int32_t)duration : -(int32_t)duration;
    if (count && (job->pulses[count - 1] > 0) == (pulse > 0)) {
      int64_t merged = (int64_t)job->pulses[count - 1] + pulse;
      if (merged > INT32_MAX || merged < -INT32_MAX)
        return ESP_ERR_INVALID_SIZE;
      job->pulses[count - 1] = (int32_t)merged;
    } else {
      if (count == job->capacity)
        return ESP_ERR_INVALID_SIZE;
      job->pulses[count++] = pulse;
    }
  }
  return ESP_ERR_INVALID_SIZE;
}

static esp_err_t describe_job(void *context) {
  subghz_describe_job_t *job = context;
  subghz_fields_t *fields = subghz_workspace_alloc(sizeof(*fields));
  const subghz_codec_t *codec;
  esp_err_t error = parse_fields(job->fields, fields, &codec);
  if (error != ESP_OK)
    return error;
  if (codec->ops->format_bits != NULL) {
    uint32_t bits = 0;
    subghz_text_t *mode = subghz_text_alloc();
    subghz_fields_rewind(fields);
    if (!subghz_fields_read_uint32(fields, "Bit", &bits, 1) ||
        !accepts_width(codec->ops->format_bits, bits) || !subghz_fields_rewind(fields) ||
        !subghz_fields_read_string(fields, "Capture", mode) ||
        strcmp(mode->text, FORMAT_LABEL) != 0)
      return ESP_ERR_INVALID_ARG;
    int length = snprintf(job->out_text,
                          job->capacity,
                          "%s %u bit\nRX only (no payload)",
                          codec->protocol.name,
                          (unsigned)bits);
    return length >= 0 && (size_t)length < job->capacity ? ESP_OK : ESP_ERR_INVALID_SIZE;
  }
  subghz_codec_state_t *state = new_decoder(codec, load_keys(codec->is_dynamic));
  subghz_fields_rewind(fields);
  const subghz_codec_ops_t *ops = codec->ops;
  error = ops->load != NULL
              ? ops->load(state, fields)
              : subghz_frame_read_bits(&state->frame, fields, ops->timing->frame_bits);
  if (error != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  subghz_text_t *description = subghz_text_alloc();
  codec->ops->describe(state, description);
  size_t length = strlen(description->text);
  if (length >= job->capacity)
    return ESP_ERR_INVALID_SIZE;
  memcpy(job->out_text, description->text, length + 1);
  return ESP_OK;
}
