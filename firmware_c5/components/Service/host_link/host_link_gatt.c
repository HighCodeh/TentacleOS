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

#include "host_link_gatt.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_bt.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "sys_prio.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "bluetooth_service.h"
#include "host_transport.h"

extern void ble_store_config_init(void);

static const char *TAG = "HOST_GATT";

#define HOST_PREFERRED_MTU   512
#define HOST_RX_FRAME_MAX    512
#define HOST_DEVICE_NAME_LEN 32

// TentacleOS companion host-link service (NUS-style, byte 14 = 0x54 'T' to keep
// it distinct from the MeshCore NUS variant). UUIDs are TBD-final.
static const ble_uuid128_t HOST_SERVICE_UUID = BLE_UUID128_INIT(
    0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x54, 0x6E);
static const ble_uuid128_t HOST_RX_UUID = BLE_UUID128_INIT(
    0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x02, 0x00, 0x54, 0x6E);
static const ble_uuid128_t HOST_TX_UUID = BLE_UUID128_INIT(
    0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x03, 0x00, 0x54, 0x6E);

static bool s_is_running = false;
static bool s_has_stop_ack;
static bool s_has_host;
static SemaphoreHandle_t s_host_exited;
static TaskHandle_t s_host_task;
#define GATT_HOST_EXIT_TIMEOUT_MS 500
static bool s_is_connected = false;
static bool s_is_subscribed = false;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_tx_attr_handle = 0;
static uint8_t s_own_addr_type = 0;
static char s_device_name[HOST_DEVICE_NAME_LEN] = {0};
static uint8_t s_rx_buf[HOST_RX_FRAME_MAX];
static bool s_has_rx_write;

static void advertise_start(void);
static int gap_event(struct ble_gap_event *event, void *arg);
static int rx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static int tx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static void on_sync(void);
static void on_reset(int reason);
static void host_task(void *param);

static const struct ble_gatt_svc_def GATT_SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &HOST_SERVICE_UUID.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = &HOST_RX_UUID.u,
                    .access_cb = rx_access,
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                },
                {
                    .uuid = &HOST_TX_UUID.u,
                    .access_cb = tx_access,
                    .val_handle = &s_tx_attr_handle,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                },
                {0},
            },
    },
    {0},
};

esp_err_t host_link_gatt_init(const char *name_prefix) {
  if (name_prefix == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (s_is_running) {
    return ESP_ERR_INVALID_STATE;
  }
  if (bluetooth_service_is_running()) {
    ESP_LOGE(TAG, "bluetooth_service already owns NimBLE — refuse init");
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t ret = host_transport_init();
  if (ret != ESP_OK) {
    return ret;
  }

  ret = nvs_flash_init();
  // Integrated build: never erase existing NVS on an init error.
  // Fail closed below; migration/recovery requires a separate reviewed action.
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(ret));
    return ret;
  }

  s_is_connected = false;
  s_is_subscribed = false;
  s_conn_handle = BLE_HS_CONN_HANDLE_NONE;

  uint8_t mac[6] = {0};
  ret = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Cannot read device MAC: %s", esp_err_to_name(ret));
    return ret;
  }
  snprintf(s_device_name, sizeof(s_device_name), "%s-%02X%02X", name_prefix, mac[4], mac[5]);

  ret = nimble_port_init();
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(ret));
    return ret;
  }

  s_is_running = true;
  s_has_host = true;
  s_has_stop_ack = true;
  s_host_exited = xSemaphoreCreateBinary();
  if (s_host_exited == NULL) {
    ESP_LOGE(TAG, "Cannot allocate host exit semaphore");
    ret = ESP_ERR_NO_MEM;
    goto cleanup;
  }

  // "Just works" LE Secure Connections + bonding. App-level auth (PSK/HMAC) on
  // the P4 is the trust boundary, so no MITM passkey is required here.
  ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
  ble_hs_cfg.sm_bonding = 1;
  ble_hs_cfg.sm_mitm = 0;
  ble_hs_cfg.sm_sc = 1;
  ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.reset_cb = on_reset;
  ble_hs_cfg.sync_cb = on_sync;
  ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

  ble_svc_gap_init();
  ble_svc_gatt_init();
  ble_svc_gap_device_name_set(s_device_name);

  int rc = ble_gatts_count_cfg(GATT_SERVICES);
  if (rc != 0) {
    ESP_LOGE(TAG, "ble_gatts_count_cfg failed rc=%d", rc);
    ret = ESP_FAIL;
    goto cleanup;
  }
  rc = ble_gatts_add_svcs(GATT_SERVICES);
  if (rc != 0) {
    ESP_LOGE(TAG, "ble_gatts_add_svcs failed rc=%d", rc);
    ret = ESP_FAIL;
    goto cleanup;
  }

  ble_att_set_preferred_mtu(HOST_PREFERRED_MTU);
  ble_store_config_init();
  if (xTaskCreatePinnedToCore(host_task,
                              "gatt_host",
                              NIMBLE_HS_STACK_SIZE,
                              NULL,
                              SYS_PRIO_BLE_HOST,
                              &s_host_task,
                              SYS_CORE_MAIN) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create GATT host task");
    ret = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  s_has_stop_ack = false;

  s_is_running = true;
  ESP_LOGI(TAG, "Initialized — name='%s'", s_device_name);
  return ESP_OK;
cleanup:
  host_link_gatt_stop();
  return ret;
}

void host_link_gatt_stop(void) {
  if (!s_is_running) {
    return;
  }
  if (!s_has_stop_ack) {
    ble_gap_adv_stop();
    if (s_is_connected && s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
      ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    }
    int stop_error = nimble_port_stop();
    if (stop_error != 0) {
      ESP_LOGE(TAG, "NimBLE stop failed: %d; retaining ownership", stop_error);
      return;
    }
    s_has_stop_ack = true;
  }
  if (s_host_task != NULL) {
    if (xSemaphoreTake(s_host_exited, pdMS_TO_TICKS(GATT_HOST_EXIT_TIMEOUT_MS)) != pdTRUE) {
      ESP_LOGE(TAG, "Host exit timed out; retaining ownership");
      return;
    }
    vTaskDelete(s_host_task);
    s_host_task = NULL;
  }
  if (s_has_host) {
    esp_err_t error = esp_nimble_deinit();
    if (error != ESP_OK) {
      ESP_LOGE(TAG, "NimBLE deinit failed: %s; retaining ownership", esp_err_to_name(error));
      return;
    }
    s_has_host = false;
  }
  esp_err_t error = ESP_OK;
  if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED)
    error = esp_bt_controller_disable();
  if (error == ESP_OK && esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED)
    error = esp_bt_controller_deinit();
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Controller deinit failed: %s; retaining ownership", esp_err_to_name(error));
    return;
  }
  if (s_host_exited != NULL) {
    vSemaphoreDelete(s_host_exited);
    s_host_exited = NULL;
  }
  s_has_stop_ack = false;
  s_is_running = false;
  s_is_connected = false;
  s_is_subscribed = false;
  s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
  host_transport_reset();
}

bool host_link_gatt_is_running(void) {
  return s_is_running;
}

bool host_link_gatt_is_connected(void) {
  return s_is_connected;
}

bool host_link_gatt_is_subscribed(void) {
  return s_is_subscribed;
}

void host_link_gatt_notify(const uint8_t *frame, uint16_t len) {
  if (frame == NULL || len == 0) {
    return;
  }
  if (!s_is_connected || s_tx_attr_handle == 0) {
    return;
  }

  // A notification can carry at most (ATT_MTU - 3) bytes. Frames larger than
  // that span multiple notifications; the app reassembles by the host-frame
  // LEN field (notifications are ordered on the ATT connection).
  uint16_t mtu = ble_att_mtu(s_conn_handle);
  uint16_t slice_max = (mtu > 3) ? (uint16_t)(mtu - 3) : 20;

  uint16_t offset = 0;
  while (offset < len) {
    uint16_t slice = (uint16_t)(len - offset);
    if (slice > slice_max) {
      slice = slice_max;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(frame + offset, slice);
    if (om == NULL) {
      ESP_LOGW(TAG, "mbuf alloc failed (%u bytes)", slice);
      return;
    }
    int rc = ble_gatts_notify_custom(s_conn_handle, s_tx_attr_handle, om);
    if (rc != 0) {
      ESP_LOGW(TAG, "notify failed rc=%d", rc);
      return;
    }
    offset += slice;
  }
}

static int rx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
  (void)conn;
  (void)attr;
  (void)arg;
  if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
    return BLE_ATT_ERR_UNLIKELY;
  }
  uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
  if (len == 0 || len > sizeof(s_rx_buf)) {
    return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
  }
  if (os_mbuf_copydata(ctxt->om, 0, len, s_rx_buf) != 0) {
    return BLE_ATT_ERR_UNLIKELY;
  }
  if (!host_transport_send_to_p4(s_rx_buf, len)) {
    ESP_LOGW(TAG, "RX relay rejected bytes=%u", (unsigned)len);
    return BLE_ATT_ERR_INSUFFICIENT_RES;
  }
  if (!s_has_rx_write) {
    s_has_rx_write = true;
    ESP_LOGI(TAG, "First RX queued to P4 bytes=%u", (unsigned)len);
  }
  return 0;
}

static int tx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
  (void)conn;
  (void)attr;
  (void)ctxt;
  (void)arg;
  return 0;
}

static int gap_event(struct ble_gap_event *event, void *arg) {
  (void)arg;
  switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
      if (event->connect.status == 0) {
        s_conn_handle = event->connect.conn_handle;
        s_has_rx_write = false;
        s_is_connected = true;
        s_is_subscribed = false;
        ESP_LOGI(TAG, "Companion connected handle=%u", s_conn_handle);
        ble_gattc_exchange_mtu(s_conn_handle, NULL, NULL);
      } else {
        ESP_LOGW(TAG, "Connect failed status=%d", event->connect.status);
        advertise_start();
      }
      break;

    case BLE_GAP_EVENT_DISCONNECT:
      ESP_LOGI(TAG, "Companion disconnected reason=0x%x", event->disconnect.reason);
      s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
      s_is_connected = false;
      s_is_subscribed = false;
      host_transport_reset();
      advertise_start();
      break;

    case BLE_GAP_EVENT_MTU:
      ESP_LOGI(TAG, "MTU updated to %u", event->mtu.value);
      break;

    case BLE_GAP_EVENT_SUBSCRIBE:
      if (event->subscribe.attr_handle == s_tx_attr_handle) {
        s_is_subscribed = (event->subscribe.cur_notify != 0);
        ESP_LOGI(TAG, "TX subscribe=%d", s_is_subscribed);
      }
      break;

    case BLE_GAP_EVENT_ENC_CHANGE:
      ESP_LOGI(TAG, "Encryption status=%d", event->enc_change.status);
      break;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
      struct ble_gap_conn_desc desc;
      if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) != 0) {
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
      }
      ble_store_util_delete_peer(&desc.peer_id_addr);
      return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    default:
      break;
  }
  return 0;
}

static void advertise_start(void) {
  struct ble_gap_adv_params adv = {
      .conn_mode = BLE_GAP_CONN_MODE_UND,
      .disc_mode = BLE_GAP_DISC_MODE_GEN,
  };

  struct ble_hs_adv_fields fields = {0};
  fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  fields.tx_pwr_lvl_is_present = 1;
  fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
  fields.name = (uint8_t *)s_device_name;
  fields.name_len = strlen(s_device_name);
  fields.name_is_complete = 1;
  ble_gap_adv_set_fields(&fields);

  struct ble_hs_adv_fields rsp = {0};
  rsp.uuids128 = (ble_uuid128_t *)&HOST_SERVICE_UUID;
  rsp.num_uuids128 = 1;
  rsp.uuids128_is_complete = 1;
  ble_gap_adv_rsp_set_fields(&rsp);

  int rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv, gap_event, NULL);
  if (rc != 0 && rc != BLE_HS_EALREADY) {
    ESP_LOGE(TAG, "adv_start failed rc=%d", rc);
    return;
  }
  ESP_LOGI(TAG, "Advertising '%s'", s_device_name);
}

static void on_sync(void) {
  ble_hs_util_ensure_addr(0);
  ble_hs_id_infer_auto(0, &s_own_addr_type);
  advertise_start();
}

static void on_reset(int reason) {
  ESP_LOGW(TAG, "NimBLE reset reason=%d", reason);
}

static void host_task(void *param) {
  (void)param;
  ESP_LOGI(TAG, "NimBLE host task running");
  nimble_port_run();
  xSemaphoreGive(s_host_exited);
  vTaskSuspend(NULL);
}
