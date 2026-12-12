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

#include "host_link_lora.h"
#include "host_link_lora_lab.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "host_link.h"
#include "led_control.h"
#include "lora_session.h"
#include "meshcore.h"
#include "meshtastic_regions.h"
#include "meshtastic_presets.h"
#include "meshtastic_roles.h"
#include "meshtastic_channels.h"
#include "mt_mod_position.h"
#include "mt_mod_traceroute.h"
#include "lora_notify_ui.h"
#include "ui_manager.h"
#include "spi_protocol.h"
#include "sx1262.h"
#include "tos_config.h"
#include "tos_storage_paths.h"

static const char *TAG = "HOST_LORA";

#define LORA_MT_NAME_MAX          32U
#define LORA_MT_HEADER_BYTES      3U
#define LORA_MT_ROW_BYTES         2U
#define LORA_MT_MAX_OPTIONS       255
#define LORA_MT_ROLE_KIND         2U
#define LORA_POSITION_BYTES       13U
#define LORA_TRACE_BYTES          40U
#define LORA_TRACE_HEADER_BYTES   8U
#define LORA_TRACE_VERSION        1U
#define LORA_POSITION_SCALE       10
#define LORA_LATITUDE_E7_LIMIT    900000000
#define LORA_LONGITUDE_E7_LIMIT   1800000000
#define LORA_CHANNEL_HEADER_BYTES 9U
#define LORA_CHANNEL_NAME_MAX     31U
#define LORA_CHANNEL_RENAME       1U

#define LORA_CFG_GET_LEN       12
#define LORA_CFG_SET_LEN       11
#define LORA_NAME_MAX          24
#define LORA_TEXT_MAX          159U
#define LORA_NODE_PAGE_MAX     16U
#define LORA_NODE_HEADER       13U
#define LORA_STATUS_BYTES      14U
#define LORA_TELEMETRY_BYTES   10U
#define LORA_TELEMETRY_RUNNING 1U
#define LORA_TELEMETRY_RSSI    2U
#define LORA_TELEMETRY_STATS   4U
#define LORA_MESH_CONFIG_BYTES 11U
#define LORA_SNR_SCALE         100.0f
#define LORA_DEFAULT_CR        5
#define LORA_RX_TYPE_MSG       0
#define LORA_RX_BATCH          8
#define LORA_RX_FRAME_MAX \
  (1 + 4 + 2 + 1 + 1 + sizeof(((lora_msg_t *)0)->who) + sizeof(((lora_msg_t *)0)->text))
#define LORA_POLL_MS       500
#define LORA_RX_TASK_STACK 4096

static atomic_bool s_chat_active = false;
static TaskHandle_t s_rx_task = NULL;
static atomic_bool s_worker_active;
static atomic_bool s_owns_radio;
static char s_radio_owner;
static char s_trace_owner;
static lora_proto_t s_owned_proto = LORA_PROTO_MESHCORE;
static uint32_t s_seq = 0;

static void put_u32(uint8_t *b, uint32_t v) {
  b[0] = (uint8_t)(v & 0xFF);
  b[1] = (uint8_t)((v >> 8) & 0xFF);
  b[2] = (uint8_t)((v >> 16) & 0xFF);
  b[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint32_t name_hash(const char *s) {
  uint32_t h = 5381;
  for (; *s != '\0'; s++)
    h = ((h << 5) + h) + (uint8_t)(*s);
  return h;
}

static uint32_t local_node_id(void) {
  uint8_t pk[32] = {0};
  meshcore_get_pub_key(pk);
  return (uint32_t)pk[0] | ((uint32_t)pk[1] << 8) | ((uint32_t)pk[2] << 16) |
         ((uint32_t)pk[3] << 24);
}

static void lookup_node_signal(const char *who, int16_t *rssi, int8_t *snr) {
  *rssi = 0;
  *snr = 0;
  uint16_t n = lora_session_node_count();
  for (uint16_t i = 0; i < n; i++) {
    lora_node_t node;
    if (lora_session_node_get(i, &node) && strncmp(node.name, who, sizeof(node.name)) == 0) {
      *rssi = node.rssi;
      *snr = (int8_t)node.snr;
      return;
    }
  }
}

static void emit_rx(uint32_t generation, const lora_msg_t *m) {
  uint8_t frame[LORA_RX_FRAME_MAX];
  uint16_t pos = 0;
  size_t nl = strnlen(m->who, sizeof(m->who));
  size_t tl = strnlen(m->text, sizeof(m->text));

  int16_t rssi = 0;
  int8_t snr = 0;
  lookup_node_signal(m->who, &rssi, &snr);

  frame[pos++] = LORA_RX_TYPE_MSG;
  put_u32(frame + pos, name_hash(m->who));
  pos += 4;
  frame[pos++] = (uint8_t)((uint16_t)rssi & 0xFF);
  frame[pos++] = (uint8_t)(((uint16_t)rssi >> 8) & 0xFF);
  frame[pos++] = (uint8_t)snr;
  frame[pos++] = (uint8_t)nl;
  memcpy(frame + pos, m->who, nl);
  pos = (uint16_t)(pos + nl);
  memcpy(frame + pos, m->text, tl);
  pos = (uint16_t)(pos + tl);

  host_link_emit_stream_generation(
      generation, SPI_CMD_CAT(SPI_ID_LORACHAT_RX), SPI_CMD_OP(SPI_ID_LORACHAT_RX), frame, pos);
}

static void lora_rx_task(void *arg) {
  const uint32_t generation = (uint32_t)(uintptr_t)arg;
  lora_msg_t batch[LORA_RX_BATCH];

  while (s_chat_active) {
    uint16_t n = lora_session_msg_since(&s_seq, batch, LORA_RX_BATCH);
    for (uint16_t i = 0; i < n; i++)
      if (!batch[i].outgoing)
        emit_rx(generation, &batch[i]);
    if (n < LORA_RX_BATCH)
      vTaskDelay(pdMS_TO_TICKS(LORA_POLL_MS));
  }

  while (atomic_load(&s_owns_radio)) {
    if (lora_session_stop_owned(s_owned_proto, &s_radio_owner) == ESP_OK)
      atomic_store(&s_owns_radio, false);
    else
      vTaskDelay(pdMS_TO_TICKS(LORA_POLL_MS));
  }
  s_rx_task = NULL;
  atomic_store(&s_worker_active, false);
  vTaskDelete(NULL);
}

static uint8_t handle_cfg_get(uint8_t *out, uint16_t out_cap, uint16_t *out_len) {
  if (out_cap < LORA_CFG_GET_LEN)
    return SPI_STATUS_ERROR;
  put_u32(out, g_config_lora.frequency);
  out[4] = (uint8_t)g_config_lora.spreading_factor;
  put_u32(out + 5, (uint32_t)g_config_lora.bandwidth);
  out[9] = (uint8_t)(int8_t)g_config_lora.tx_power;
  out[10] = g_config_lora.sync_word;
  out[11] = g_config_lora.enabled ? 1 : 0;
  *out_len = LORA_CFG_GET_LEN;
  return SPI_STATUS_OK;
}

static uint8_t handle_cfg_set(const uint8_t *payload, uint16_t plen) {
  if (payload == NULL || plen < LORA_CFG_SET_LEN)
    return SPI_STATUS_INVALID_ARG;

  uint32_t freq = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                  ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
  uint8_t sf = payload[4];
  uint32_t bw = (uint32_t)payload[5] | ((uint32_t)payload[6] << 8) | ((uint32_t)payload[7] << 16) |
                ((uint32_t)payload[8] << 24);
  int8_t txp = (int8_t)payload[9];
  bool enabled = payload[10] != 0;

  g_config_lora.frequency = freq;
  g_config_lora.spreading_factor = sf;
  g_config_lora.bandwidth = (long)bw;
  g_config_lora.tx_power = txp;
  g_config_lora.enabled = enabled;
  tos_config_save(TOS_PATH_CONFIG_LORA, "lora");

  if (lora_session_active() == LORA_PROTO_MESHCORE) {
    esp_err_t err = meshcore_set_radio_params(freq, bw, sf, LORA_DEFAULT_CR, txp);
    if (err != ESP_OK)
      ESP_LOGW(TAG, "live retune failed: %s", esp_err_to_name(err));
  }
  return SPI_STATUS_OK;
}

static uint8_t handle_chat_start(
    const uint8_t *payload, uint16_t plen, uint8_t *out, uint16_t out_cap, uint16_t *out_len) {
  if (atomic_load(&s_worker_active) || atomic_load(&s_owns_radio))
    return SPI_STATUS_BUSY;
  if (out_cap < sizeof(uint32_t) || plen >= LORA_NAME_MAX ||
      (plen != 0 && (payload == NULL || memchr(payload, 0, plen) != NULL)))
    return SPI_STATUS_INVALID_ARG;
  char name[LORA_NAME_MAX];
  uint16_t n = plen < sizeof(name) - 1 ? plen : (uint16_t)(sizeof(name) - 1);
  if (payload != NULL && n > 0)
    memcpy(name, payload, n);
  else
    n = 0;
  name[n] = '\0';

  bool owns_radio = false;
  esp_err_t err = lora_session_start_owned(s_owned_proto, &s_radio_owner, &owns_radio);
  atomic_store(&s_owns_radio, owns_radio);
  if (err == ESP_ERR_INVALID_STATE)
    return SPI_STATUS_BUSY;
  if (err != ESP_OK)
    return SPI_STATUS_ERROR;

  if (name[0] != '\0' && s_owned_proto == LORA_PROTO_MESHCORE)
    meshcore_set_node_name(name);

  s_seq = 0;
  s_chat_active = true;
  atomic_store(&s_worker_active, true);
  if (s_rx_task == NULL && xTaskCreatePinnedToCore(lora_rx_task,
                                                   "lora_hl_rx",
                                                   LORA_RX_TASK_STACK,
                                                   (void *)(uintptr_t)host_link_output_generation(),
                                                   SYS_PRIO_BACKGROUND,
                                                   &s_rx_task,
                                                   SYS_CORE_RADIO) != pdPASS) {
    s_chat_active = false;
    atomic_store(&s_worker_active, false);
    host_lora_stop();
    return SPI_STATUS_ERROR;
  }

  if (out_cap >= 4) {
    put_u32(out, local_node_id());
    *out_len = 4;
  }
  return SPI_STATUS_OK;
}

static uint8_t handle_chat_send(const uint8_t *payload, uint16_t plen) {
  if (payload == NULL || plen == 0 || plen > LORA_TEXT_MAX || memchr(payload, 0, plen) != NULL)
    return SPI_STATUS_INVALID_ARG;
  if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio))
    return SPI_STATUS_BUSY;
  char text[192];
  uint16_t n = plen < sizeof(text) - 1 ? plen : (uint16_t)(sizeof(text) - 1);
  memcpy(text, payload, n);
  text[n] = '\0';
  esp_err_t err = lora_session_send_text(text);
  return (err == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
}

void host_lora_stop(void) {
  (void)mt_mod_traceroute_cancel_owned(&s_trace_owner);
  s_chat_active = false;
  if (!atomic_load(&s_worker_active) && atomic_load(&s_owns_radio) &&
      lora_session_stop_owned(s_owned_proto, &s_radio_owner) == ESP_OK)
    atomic_store(&s_owns_radio, false);
}

bool host_lora_is_active(void) {
  return atomic_load(&s_worker_active) || atomic_load(&s_owns_radio);
}

static uint8_t handle_nodes(
    const uint8_t *payload, uint16_t plen, uint8_t *out, uint16_t capacity, uint16_t *out_len) {
  if (payload == NULL || plen != 2 || capacity < 3)
    return SPI_STATUS_INVALID_ARG;
  uint16_t index = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
  uint16_t count = 0;
  if (lora_session_nodes_snapshot(0, NULL, &count) != ESP_OK)
    return SPI_STATUS_ERROR;
  out[0] = (uint8_t)count;
  out[1] = (uint8_t)(count >> 8);
  out[2] = 0;
  size_t offset = 3;
  for (uint16_t i = index; i < count && out[2] < LORA_NODE_PAGE_MAX; ++i) {
    lora_node_t node;
    if (lora_session_nodes_snapshot(i, &node, NULL) != ESP_OK)
      return SPI_STATUS_ERROR;
    size_t name_len = strnlen(node.name, sizeof(node.name));
    if (node.identity_len > sizeof(node.identity))
      return SPI_STATUS_ERROR;
    if (offset + LORA_NODE_HEADER + name_len + node.identity_len > capacity)
      break;
    out[offset] = (uint8_t)i;
    out[offset + 1] = (uint8_t)(i >> 8);
    out[offset + 2] = (uint8_t)name_len;
    out[offset + 3] = node.identity_len;
    out[offset + 4] = (node.has_rf ? 1 : 0) | (node.has_seen ? 2 : 0);
    memcpy(out + offset + 5, &node.rssi, sizeof(node.rssi));
    int16_t snr = (int16_t)(node.snr * LORA_SNR_SCALE);
    memcpy(out + offset + 7, &snr, sizeof(snr));
    put_u32(out + offset + 9, node.seen_age_s);
    memcpy(out + offset + LORA_NODE_HEADER, node.name, name_len);
    memcpy(out + offset + LORA_NODE_HEADER + name_len, node.identity, node.identity_len);
    offset += LORA_NODE_HEADER + name_len + node.identity_len;
    ++out[2];
  }
  *out_len = (uint16_t)offset;
  return SPI_STATUS_OK;
}

static uint8_t handle_mesh_config(uint16_t command,
                                  const uint8_t *payload,
                                  uint16_t plen,
                                  uint8_t *out,
                                  uint16_t capacity,
                                  uint16_t *out_len) {
  meshcore_radio_prefs_t prefs;
  if (command == SPI_ID_LORACFG_MESHCORE_GET) {
    if (plen != 0 || capacity < LORA_MESH_CONFIG_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (meshcore_load_radio_prefs(&prefs) != ESP_OK)
      return SPI_STATUS_ERROR;
    put_u32(out, prefs.freq_hz);
    put_u32(out + 4, prefs.bw_hz);
    out[8] = prefs.sf;
    out[9] = prefs.cr;
    out[10] = (uint8_t)prefs.tx_power_dbm;
    *out_len = LORA_MESH_CONFIG_BYTES;
    return SPI_STATUS_OK;
  }
  if (payload == NULL || plen != LORA_MESH_CONFIG_BYTES)
    return SPI_STATUS_INVALID_ARG;
  memcpy(&prefs.freq_hz, payload, sizeof(uint32_t));
  memcpy(&prefs.bw_hz, payload + 4, sizeof(uint32_t));
  prefs.sf = payload[8];
  prefs.cr = payload[9];
  prefs.tx_power_dbm = (int8_t)payload[10];
  esp_err_t error = meshcore_save_radio_prefs(&prefs);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "MeshCore preferences rejected: %s", esp_err_to_name(error));
    led_signal_warning();
    return SPI_STATUS_ERROR;
  }
  ESP_LOGI(TAG, "MeshCore preferences saved for next session");
  led_signal_info();
  return SPI_STATUS_OK;
}

static uint8_t handle_mt_config(uint16_t command,
                                const uint8_t *payload,
                                uint16_t length,
                                uint8_t *out,
                                uint16_t capacity,
                                uint16_t *out_length) {
  bool is_save = command == SPI_ID_LORACFG_MESHTASTIC_SET;
  if (payload == NULL || length != (is_save ? 2 : 1) || payload[0] > LORA_MT_ROLE_KIND)
    return SPI_STATUS_INVALID_ARG;
  if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio) ||
      s_owned_proto != LORA_PROTO_MESHTASTIC || lora_session_active() != LORA_PROTO_MESHTASTIC)
    return SPI_STATUS_BUSY;
  bool is_role = payload[0] == LORA_MT_ROLE_KIND;
  bool is_preset = payload[0] == 1;
  if (is_save) {
    esp_err_t error = is_role     ? mt_role_save((mt_role_t)payload[1])
                      : is_preset ? mt_preset_save((mt_preset_t)payload[1])
                                  : mt_region_save((mt_region_t)payload[1]);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Meshtastic preference save failed: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG : SPI_STATUS_ERROR;
    }
    ESP_LOGI(TAG, "Meshtastic preference saved");
    led_signal_info();
    return SPI_STATUS_OK;
  }
  int count = is_role ? MT_ROLE_COUNT : is_preset ? mt_preset_count() : mt_region_count();
  int selected = is_role     ? (int)mt_role_current()
                 : is_preset ? (int)mt_preset_current()
                             : (int)mt_region_current();
  if (capacity < LORA_MT_HEADER_BYTES || count < 1 || count > LORA_MT_MAX_OPTIONS || selected < 0 ||
      selected >= count)
    return SPI_STATUS_ERROR;
  size_t offset = LORA_MT_HEADER_BYTES;
  for (int index = 0; index < count; ++index) {
    const mt_preset_info_t *preset = is_preset ? mt_preset_info((mt_preset_t)index) : NULL;
    const mt_region_info_t *region =
        (is_preset || is_role) ? NULL : mt_region_info((mt_region_t)index);
    const char *name = is_role          ? mt_role_name((mt_role_t)index)
                       : preset != NULL ? preset->name
                       : region != NULL ? region->name
                                        : NULL;
    if (name == NULL)
      return SPI_STATUS_ERROR;
    size_t name_length = strnlen(name, LORA_MT_NAME_MAX + 1);
    if (name_length == 0 || name_length > LORA_MT_NAME_MAX ||
        offset + LORA_MT_ROW_BYTES + name_length > capacity)
      return SPI_STATUS_ERROR;
    out[offset++] = (uint8_t)index;
    out[offset++] = (uint8_t)name_length;
    memcpy(out + offset, name, name_length);
    offset += name_length;
  }
  out[0] = payload[0];
  out[1] = (uint8_t)selected;
  out[2] = (uint8_t)count;
  *out_length = (uint16_t)offset;
  return SPI_STATUS_OK;
}

static uint8_t handle_channel(uint16_t command,
                              const uint8_t *payload,
                              uint16_t length,
                              uint8_t *out,
                              uint16_t capacity,
                              uint16_t *out_length) {
  bool is_meshcore =
      command == SPI_ID_LORACFG_MC_CHANNEL_GET || command == SPI_ID_LORACFG_MC_CHANNEL_SET;
  bool is_save = command == SPI_ID_LORACFG_CHANNEL_SET || command == SPI_ID_LORACFG_MC_CHANNEL_SET;
  lora_proto_t protocol = is_meshcore ? LORA_PROTO_MESHCORE : LORA_PROTO_MESHTASTIC;
  if (payload == NULL || length == 0 || payload[0] >= MT_MAX_CHANNELS)
    return SPI_STATUS_INVALID_ARG;
  if ((!is_save && length != 1) || (is_save && (length < 2 || payload[1] > LORA_CHANNEL_RENAME)))
    return SPI_STATUS_INVALID_ARG;
  if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio) || s_owned_proto != protocol ||
      lora_session_active() != protocol)
    return SPI_STATUS_BUSY;
  if (is_save) {
    esp_err_t error;
    if (payload[1] == LORA_CHANNEL_RENAME) {
      size_t name_length = length - 2;
      if (name_length == 0 || name_length > LORA_CHANNEL_NAME_MAX ||
          memchr(payload + 2, 0, name_length) != NULL)
        return SPI_STATUS_INVALID_ARG;
      char name[LORA_CHANNEL_NAME_MAX + 1];
      memcpy(name, payload + 2, name_length);
      name[name_length] = '\0';
      error = is_meshcore ? meshcore_channel_rename(payload[0], name)
                          : mt_channel_rename(payload[0], name);
    } else {
      if (length != 2)
        return SPI_STATUS_INVALID_ARG;
      error = is_meshcore ? meshcore_channel_save(payload[0], NULL, NULL)
                          : mt_channel_disable(payload[0]);
    }
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Channel save failed: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    ESP_LOGI(TAG, "Channel saved");
    led_signal_info();
    return SPI_STATUS_OK;
  }
  mt_channel_t channel = {0};
  if (is_meshcore) {
    meshcore_channel_t snapshot;
    if (meshcore_channel_snapshot(payload[0], &snapshot) != ESP_OK)
      return SPI_STATUS_ERROR;
    channel.is_used = snapshot.is_used;
    channel.hash = snapshot.hash;
    memcpy(channel.name, snapshot.name, sizeof(channel.name));
  } else if (mt_channel_snapshot(payload[0], &channel) != ESP_OK) {
    return SPI_STATUS_ERROR;
  }
  size_t name_length = strnlen(channel.name, sizeof(channel.name));
  if (name_length > LORA_CHANNEL_NAME_MAX || capacity < LORA_CHANNEL_HEADER_BYTES + name_length)
    return SPI_STATUS_ERROR;
  out[0] = payload[0];
  out[1] = channel.is_used;
  out[2] = (uint8_t)channel.role;
  out[3] = channel.hash;
  put_u32(out + 4, channel.id);
  out[8] = (uint8_t)name_length;
  memcpy(out + LORA_CHANNEL_HEADER_BYTES, channel.name, name_length);
  *out_length = LORA_CHANNEL_HEADER_BYTES + name_length;
  return SPI_STATUS_OK;
}

static uint8_t handle_peer_key(const uint8_t *payload,
                               uint16_t length,
                               uint8_t *out,
                               uint16_t capacity,
                               uint16_t *out_length) {
  if (length < 1 ||
      (payload[0] != sizeof(uint32_t) && payload[0] != LORA_SESSION_PUBLIC_KEY_BYTES) ||
      length != 1 + payload[0] || capacity < 1 + LORA_SESSION_PUBLIC_KEY_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio) ||
      lora_session_active() != s_owned_proto)
    return SPI_STATUS_BUSY;
  bool has_key = false;
  esp_err_t error = lora_session_peer_key(payload + 1, payload[0], out + 1, &has_key);
  if (error != ESP_OK)
    return SPI_STATUS_ERROR;
  out[0] = has_key;
  *out_length = 1 + LORA_SESSION_PUBLIC_KEY_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t handle_trace(uint16_t command,
                            const uint8_t *payload,
                            uint16_t length,
                            uint8_t *out,
                            uint16_t capacity,
                            uint16_t *out_length) {
  bool is_start = command == SPI_ID_LORACHAT_TRACE_START;
  bool is_cancel = command == SPI_ID_LORACHAT_TRACE_CANCEL;
  if (length != (is_start ? sizeof(uint32_t) : 0) || (is_start && payload == NULL) ||
      (!is_cancel && capacity < LORA_TRACE_BYTES))
    return SPI_STATUS_INVALID_ARG;
  if (is_cancel) {
    esp_err_t error = mt_mod_traceroute_cancel_owned(&s_trace_owner);
    return error == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_BUSY;
  }
  if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio) ||
      s_owned_proto != LORA_PROTO_MESHTASTIC || lora_session_active() != LORA_PROTO_MESHTASTIC)
    return SPI_STATUS_BUSY;
  if (is_start) {
    uint32_t target;
    memcpy(&target, payload, sizeof(target));
    esp_err_t error = mt_mod_traceroute_start_owned(target, &s_trace_owner);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Cannot start traceroute: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG : SPI_STATUS_ERROR;
    }
    ESP_LOGI(TAG, "Traceroute queued");
    led_signal_info();
  }
  mt_mod_traceroute_snapshot_t snapshot;
  if (mt_mod_traceroute_snapshot(&s_trace_owner, &snapshot) != ESP_OK)
    return SPI_STATUS_BUSY;
  memset(out, 0, LORA_TRACE_BYTES);
  out[0] = LORA_TRACE_VERSION;
  out[1] = snapshot.is_pending;
  out[2] = snapshot.is_ready;
  out[3] = snapshot.count;
  put_u32(out + sizeof(uint32_t), snapshot.target);
  for (uint8_t index = 0; index < snapshot.count; index++)
    put_u32(out + LORA_TRACE_HEADER_BYTES + index * sizeof(uint32_t), snapshot.hops[index]);
  *out_length = LORA_TRACE_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t handle_alerts(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  bool is_save = command == SPI_ID_LORACFG_ALERTS_SET;
  if (capacity < 1 || length != (is_save ? 1 : 0) || (is_save && payload[0] > 1))
    return SPI_STATUS_INVALID_ARG;
  if (!ui_acquire())
    return SPI_STATUS_BUSY;
  esp_err_t error = is_save ? lora_notify_ui_set_enabled(payload[0] != 0) : lora_notify_ui_init();
  if (error == ESP_OK)
    out[0] = lora_notify_ui_enabled();
  ui_release();
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Message alert preference failed: %s", esp_err_to_name(error));
    if (is_save)
      led_signal_warning();
    return SPI_STATUS_ERROR;
  }
  if (is_save) {
    ESP_LOGI(TAG, "Message alerts %s", out[0] ? "enabled" : "disabled");
    led_signal_info();
  }
  *out_length = 1;
  return SPI_STATUS_OK;
}

static uint8_t handle_position(uint16_t command,
                               const uint8_t *payload,
                               uint16_t length,
                               uint8_t *out,
                               uint16_t capacity,
                               uint16_t *out_length) {
  bool is_meshcore =
      command == SPI_ID_LORACFG_MC_POSITION_GET || command == SPI_ID_LORACFG_MC_POSITION_SET;
  bool is_save =
      command == SPI_ID_LORACFG_POSITION_SET || command == SPI_ID_LORACFG_MC_POSITION_SET;
  lora_proto_t protocol = is_meshcore ? LORA_PROTO_MESHCORE : LORA_PROTO_MESHTASTIC;
  if ((!is_save && length != 0) || (is_save && (length != LORA_POSITION_BYTES || payload[0] > 1)) ||
      capacity < LORA_POSITION_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!atomic_load(&s_owns_radio) || !atomic_load(&s_chat_active) || s_owned_proto != protocol ||
      lora_session_active() != protocol)
    return SPI_STATUS_BUSY;
  mt_mod_position_snapshot_t position = {0};
  esp_err_t error = ESP_OK;
  if (is_save) {
    int32_t latitude, longitude, altitude;
    memcpy(&latitude, payload + 1, sizeof(latitude));
    memcpy(&longitude, payload + 5, sizeof(longitude));
    memcpy(&altitude, payload + 9, sizeof(altitude));
    if (is_meshcore) {
      if (payload[0] && (latitude < -LORA_LATITUDE_E7_LIMIT || latitude > LORA_LATITUDE_E7_LIMIT ||
                         longitude < -LORA_LONGITUDE_E7_LIMIT ||
                         longitude > LORA_LONGITUDE_E7_LIMIT || altitude != 0))
        return SPI_STATUS_INVALID_ARG;
      error = meshcore_set_advert_latlon(
          latitude / LORA_POSITION_SCALE, longitude / LORA_POSITION_SCALE, payload[0] != 0);
    } else {
      error = payload[0] ? mt_mod_position_set_fixed(latitude, longitude, altitude)
                         : mt_mod_position_remove_fixed();
    }
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Position update failed: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG : SPI_STATUS_ERROR;
    }
    ESP_LOGI(TAG, "Mesh position saved");
    led_signal_info();
  }
  if (is_meshcore) {
    meshcore_get_advert_latlon(&position.latitude_e7, &position.longitude_e7, &position.is_enabled);
    position.latitude_e7 *= LORA_POSITION_SCALE;
    position.longitude_e7 *= LORA_POSITION_SCALE;
  } else {
    error = mt_mod_position_snapshot(&position);
    if (error != ESP_OK)
      return SPI_STATUS_ERROR;
  }
  out[0] = position.is_enabled;
  put_u32(out + 1, (uint32_t)position.latitude_e7);
  put_u32(out + 5, (uint32_t)position.longitude_e7);
  put_u32(out + 9, (uint32_t)position.altitude_m);
  *out_length = LORA_POSITION_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t
handle_telemetry(uint16_t length, uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (length != 0 || capacity < LORA_TELEMETRY_BYTES)
    return SPI_STATUS_INVALID_ARG;
  memset(out, 0, LORA_TELEMETRY_BYTES);
  out[0] = 1;
  if (atomic_load(&s_owns_radio) && atomic_load(&s_chat_active) && sx1262_is_running()) {
    out[1] = LORA_TELEMETRY_RUNNING;
    int16_t rssi = 0;
    sx1262_stats_t stats = {0};
    if (sx1262_get_rssi_inst(&rssi) == ESP_OK) {
      out[1] |= LORA_TELEMETRY_RSSI;
      memcpy(out + 2, &rssi, sizeof(rssi));
    }
    if (sx1262_get_stats(&stats) == ESP_OK) {
      out[1] |= LORA_TELEMETRY_STATS;
      memcpy(out + 4, &stats.nb_pkt_received, sizeof(stats.nb_pkt_received));
      memcpy(out + 6, &stats.nb_crc_error, sizeof(stats.nb_crc_error));
      memcpy(out + 8, &stats.nb_header_error, sizeof(stats.nb_header_error));
    }
  }
  *out_length = LORA_TELEMETRY_BYTES;
  return SPI_STATUS_OK;
}

uint8_t host_lora_handle(uint16_t cmd,
                         const uint8_t *payload,
                         uint16_t plen,
                         uint8_t *out_data,
                         uint16_t out_cap,
                         uint16_t *out_len) {
  if (out_len == NULL || out_data == NULL || (plen != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_len = 0;

  switch (cmd) {
    case SPI_ID_LORACFG_ALERTS_GET:
    case SPI_ID_LORACFG_ALERTS_SET:
      return handle_alerts(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_LAB_START:
    case SPI_ID_LORACHAT_LAB_STOP:
    case SPI_ID_LORACHAT_LAB_STATUS:
    case SPI_ID_LORACHAT_LAB_RESET:
      return host_lora_lab_handle(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACFG_MC_POSITION_GET:
    case SPI_ID_LORACFG_MC_POSITION_SET:
    case SPI_ID_LORACFG_POSITION_GET:
    case SPI_ID_LORACFG_POSITION_SET:
      return handle_position(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_TELEMETRY:
      return handle_telemetry(plen, out_data, out_cap, out_len);
    case SPI_ID_LORACFG_CHANNEL_GET:
    case SPI_ID_LORACFG_CHANNEL_SET:
    case SPI_ID_LORACFG_MC_CHANNEL_GET:
    case SPI_ID_LORACFG_MC_CHANNEL_SET:
      return handle_channel(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACFG_MESHTASTIC_GET:
    case SPI_ID_LORACFG_MESHTASTIC_SET:
      return handle_mt_config(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACFG_MESHCORE_GET:
    case SPI_ID_LORACFG_MESHCORE_SET:
      return handle_mesh_config(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_PEER_KEY:
      return handle_peer_key(payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_NODES:
      return handle_nodes(payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_STATUS: {
      if (plen != 0 || out_cap < LORA_STATUS_BYTES)
        return SPI_STATUS_INVALID_ARG;
      lora_tx_status_t status = {0};
      if (lora_session_tx_status(&status) != ESP_OK)
        return SPI_STATUS_ERROR;
      out_data[0] = (uint8_t)lora_session_active();
      out_data[1] = atomic_load(&s_owns_radio);
      out_data[2] = atomic_load(&s_chat_active);
      memcpy(out_data + 3, &status.queued, sizeof(status.queued));
      out_data[5] = status.processing;
      put_u32(out_data + 6, status.completed);
      put_u32(out_data + 10, (uint32_t)status.last_error);
      *out_len = LORA_STATUS_BYTES;
      return SPI_STATUS_OK;
    }
    case SPI_ID_LORACHAT_DIRECT: {
      if (plen < 2 || (payload[0] != 4 && payload[0] != 32) || plen <= 1 + payload[0] ||
          plen > 1 + payload[0] + LORA_TEXT_MAX ||
          memchr(payload + 1 + payload[0], 0, plen - 1 - payload[0]) != NULL)
        return SPI_STATUS_INVALID_ARG;
      if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio))
        return SPI_STATUS_BUSY;
      char text[LORA_TEXT_MAX + 1];
      size_t length = plen - 1 - payload[0];
      memcpy(text, payload + 1 + payload[0], length);
      text[length] = '\0';
      return lora_session_send_direct(text, payload + 1, payload[0]) == ESP_OK ? SPI_STATUS_OK
                                                                               : SPI_STATUS_ERROR;
    }
    case SPI_ID_LORACHAT_ADVERTISE:
      if (plen != 0)
        return SPI_STATUS_INVALID_ARG;
      if (!atomic_load(&s_chat_active) || !atomic_load(&s_owns_radio))
        return SPI_STATUS_BUSY;
      return lora_session_advertise() == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    case SPI_ID_LORACFG_GET:
      return handle_cfg_get(out_data, out_cap, out_len);
    case SPI_ID_LORACFG_SET:
      return handle_cfg_set(payload, plen);
    case SPI_ID_LORACHAT_START:
      if (host_lora_is_active())
        return SPI_STATUS_BUSY;
      s_owned_proto = LORA_PROTO_MESHCORE;
      return handle_chat_start(payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_JOIN:
      if (payload == NULL || plen < 1 ||
          (payload[0] != LORA_PROTO_MESHTASTIC && payload[0] != LORA_PROTO_MESHCORE))
        return SPI_STATUS_INVALID_ARG;
      if (host_lora_is_active())
        return SPI_STATUS_BUSY;
      s_owned_proto = (lora_proto_t)payload[0];
      return handle_chat_start(payload + 1, plen - 1, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_TRACE_START:
    case SPI_ID_LORACHAT_TRACE_STATUS:
    case SPI_ID_LORACHAT_TRACE_CANCEL:
      return handle_trace(cmd, payload, plen, out_data, out_cap, out_len);
    case SPI_ID_LORACHAT_STOP:
      host_lora_stop();
      return SPI_STATUS_OK;
    case SPI_ID_LORACHAT_SEND:
      return handle_chat_send(payload, plen);
    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}
