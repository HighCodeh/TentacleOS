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

#include "wifi_service.h"
#include "ethernet_router.h"

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include "lwip/inet.h"
#include "nvs_flash.h"

#include "cJSON.h"
#include "hb_muse_wifi_json_bound.h"
#include "led_control.h"
#include "storage_assets.h"
#include "spi_protocol.h"

#define AP_PASSWORD_MIN_BYTES    8
#define AP_MAX_CLIENTS           8
#define AP_CONFIG_LOCK_MS        1000
#define RADIO_DIAG_UNAVAILABLE   (-1)
#define REGION_SAFE_LAST_CHANNEL 11U

static const char *TAG = "WIFI_SERVICE";

#define HOPPER_STACK_SIZE        4096
#define HOPPER_DELAY_MS          250
#define CAPTURE_HOP_LAB_CAPACITY 64
#define CAPTURE_HOP_LAB_ATTEMPTS 3
#define CAPTURE_HOP_LAB_HOLD_US  15000000LL

#define CAPTURE_HOP_IE_HEADER_LEN         2
#define CAPTURE_HOP_SSID_TAG              0
#define CAPTURE_HOP_RSN_TAG               0x30
#define CAPTURE_HOP_VENDOR_TAG            0xDD
#define CAPTURE_HOP_WPA_OUI_0             0x00
#define CAPTURE_HOP_WPA_OUI_1             0x50
#define CAPTURE_HOP_WPA_OUI_2             0xF2
#define CAPTURE_HOP_WPA_OUI_TYPE          0x01
#define CAPTURE_HOP_WPA_OUI_LEN           4
#define CAPTURE_HOP_SECURITY_WORD_LEN     2
#define CAPTURE_HOP_SECURITY_SELECTOR_LEN 4
#define CAPTURE_HOP_SECURITY_LIST_COUNT   2
#define CAPTURE_HOP_SECURITY_VERSION      1
#define CAPTURE_HOP_BYTE_SHIFT            8
#define CAPTURE_HOP_PMKID_LEN             16
#define CAPTURE_HOP_US_PER_SECOND         1000000LL
#define CAPTURE_HOP_EMPTY_MS              120
#define CAPTURE_HOP_AP_MS                 200
#define CAPTURE_HOP_ASSOC_MS              750
#define CAPTURE_HOP_EAPOL_MS              1000
#define CAPTURE_HOP_MAX_MS                2000
#define CAPTURE_HOP_POLL_MS               20
#define CAPTURE_HOP_CHANNEL_CAPACITY      32
#define CAPTURE_HOP_AP_CAPACITY           64
#define CAPTURE_HOP_BSSID_LEN             6
#define CAPTURE_HOP_DECAY_US              30000000LL
#define CAPTURE_HOP_REVISIT_US            5000000LL
#define CAPTURE_HOP_ACTIVITY_US           1000000LL
#define CAPTURE_HOP_SCORE_MAX             64
#define CAPTURE_HOP_SCORE_BITS            16
#define CAPTURE_HOP_ASSOC_WEIGHT          4
#define CAPTURE_HOP_EAPOL_WEIGHT          8
#define CAPTURE_HOP_AGE_UNIT_US           250000LL
#define CAPTURE_HOP_AGE_MAX               20
#define MAX_WIFI_CHANNEL                  13
#define SCAN_STEP_DWELL_MS                120
#define SCAN_DFS_FIRST_CHANNEL            52
#define SCAN_DFS_LAST_CHANNEL             144
#define SCAN_COMPANION_DWELL_MS           120
#define SCAN_COMPANION_HOME_MS            120
#define SCAN_COMPANION_YIELD_MS           500
#define SCAN_MUTEX_TIMEOUT_MS             1000
#define SCAN_ACTIVE_MIN_MS                100
#define SCAN_ACTIVE_MAX_MS                300
#define SSID_MAX_LEN                      32
#define PASSWORD_MAX_LEN                  64
#define IP_ADDR_MAX_LEN                   16
#define DEFAULT_MAX_CONN                  4
#define HOTSPOT_DRIVER_MAX_CONNECTION     (DEFAULT_MAX_CONN + 1U)
#define DEFAULT_AP_CHANNEL                1
#define DEFAULT_BEACON_INTERVAL           100
#define WIFI_CMD_TIMEOUT_MS               100
#define SCAN_DWELL_MIN_MS                 20
#define SCAN_DWELL_MAX_MS                 1500
#define CAPTURE_BAND_2G                   1
#define CAPTURE_BAND_5G                   2
#define CAPTURE_CHANNEL_2G_MAX            14
#define CAPTURE_US_PER_MS                 1000
#define KNOWN_NETWORK_QUEUE_LENGTH        4
#define KNOWN_NETWORK_LIST_MAX_BYTES      32768
#define KNOWN_NETWORK_LIST_ENTRY_BYTES    1024
#define KNOWN_NETWORK_STACK_SIZE          8192
#define AP_MAC_LEN                        6U

typedef struct {
  char ssid[SSID_MAX_LEN + 1];
  char password[PASSWORD_MAX_LEN + 1];
  bool is_forget;
} wifi_service_known_network_t;

typedef struct {
  bool is_used;
  uint8_t mac[AP_MAC_LEN];
  uint16_t aid;
  int64_t connected_at_us;
} wifi_service_hotspot_client_t;

static StaticQueue_t s_known_network_queue_storage;
static _Atomic(QueueHandle_t) s_known_network_queue;
static atomic_bool s_is_known_network_starting;
static atomic_bool s_is_known_forget_pending;
static atomic_uint s_known_forget_ticket;
static atomic_int s_known_forget_error;

static wifi_ap_record_t *s_stored_aps;
static uint16_t s_stored_ap_count = 0;
static SemaphoreHandle_t s_mutex = NULL;
static bool s_is_active = false;
static bool s_is_connected = false;
static bool s_promiscuous_active = false;
static uint8_t s_analysis_band = 0;
static uint8_t s_saved_ap_mac[AP_MAC_LEN];
static bool s_has_saved_ap_mac = false;
static wifi_mode_t s_hotspot_previous_mode;
static wifi_config_t s_hotspot_previous_ap_config;
static bool s_hotspot_previous_active;
static bool s_has_saved_hotspot_state;
static bool s_hotspot_queue_enabled;
static uint8_t s_hotspot_queue_limit = DEFAULT_MAX_CONN;
static uint8_t s_hotspot_queue_count;
static wifi_service_hotspot_client_t s_hotspot_queue[AP_MAX_CLIENTS];
static portMUX_TYPE s_hotspot_queue_lock = portMUX_INITIALIZER_UNLOCKED;
typedef struct {
  bool is_capture;
  bool has_ap_hold;
  bool has_action_pending;
  uint8_t bssid[CAPTURE_HOP_BSSID_LEN];
  uint8_t channel;
  int64_t started_us;
  int64_t deadline_us;
} wifi_service_hop_state_t;

// Scheduling ideas credited to Gutem/pwnagotchi-esp32; see docs/wifi/README.md.
typedef struct {
  uint8_t channel;
  uint16_t score;
  bool is_visited;
  int64_t visited_us;
  int64_t decay_us;
} wifi_service_hop_channel_t;

typedef struct {
  uint8_t bssid[CAPTURE_HOP_BSSID_LEN];
  uint8_t channel;
  uint8_t seen_mask;
  int64_t credited_us[WIFI_SERVICE_CAPTURE_ACTIVITY_COUNT];
  int64_t touched_us;
} wifi_service_hop_ap_t;

typedef struct {
  uint8_t bssid[CAPTURE_HOP_BSSID_LEN];
  uint8_t attempts;
  bool is_captured;
} wifi_service_hop_lab_t;

// Never evict: replacement would reset a BSSID's per-boot budget.
static wifi_service_hop_lab_t s_hop_labs[CAPTURE_HOP_LAB_CAPACITY];
static wifi_service_hop_channel_t *s_hop_channels;
static wifi_service_hop_ap_t *s_hop_aps;
static size_t s_hop_channel_count;
static portMUX_TYPE s_hop_lock = portMUX_INITIALIZER_UNLOCKED;
static wifi_service_hop_state_t s_hop_state;
static wifi_service_capture_action_cb_t s_capture_action;
static wifi_service_capture_status_t s_capture_status;
static TaskHandle_t s_hopper_task_handle = NULL;
static StaticSemaphore_t s_hopper_action_storage;
static SemaphoreHandle_t s_hopper_action_mutex;

static void
event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
static void region_from_country(const wifi_country_t *country, wifi_region_state_t *out_state);

static void channel_hopper_task(void *pvParameters);
static void save_known_network(const char *ssid, const char *password);
static esp_err_t forget_known_network(const char *ssid);
static esp_err_t init_known_network_writer(void);
static void known_network_writer_task(void *arg);
static void queue_known_network(void);
static bool get_known_network_password(const char *ssid, char *out_password, size_t buffer_size);
static void load_ap_config(
    char *out_ssid, char *out_passwd, uint8_t *out_max_conn, char *out_ip_addr, bool *out_enabled);
static void get_config_defaults(char *out_ssid,
                                char *out_password,
                                uint8_t *out_max_conn,
                                char *out_ip_addr,
                                bool *out_enabled);
static esp_err_t configure_radio(void);
static esp_err_t start_radio(void);
static void log_radio_diagnostics(void);
static void restore_ap_mac(void);
static esp_err_t restore_hotspot_state(void);
static void clear_hotspot_queue(void);
static bool record_hotspot_client(const uint8_t mac[AP_MAC_LEN],
                                  uint16_t aid,
                                  uint8_t oldest_mac[AP_MAC_LEN],
                                  uint16_t *out_oldest_aid);
static void remove_hotspot_client(const uint8_t mac[AP_MAC_LEN]);
static void evict_hotspot_client(const uint8_t mac[AP_MAC_LEN], uint16_t aid);
static atomic_bool s_companion_ap_lease;
static atomic_bool s_node_lease;
static wifi_mode_t s_node_previous;
static bool s_node_started;
static bool s_companion_ap_ready;
static bool s_companion_ap_borrowed;
static bool s_companion_was_active;
static wifi_mode_t s_companion_previous_mode;

static const uint8_t s_scan_channels[] = {
    1,   2,   3,   4,   5,   6,   7,   8,   9,   10,  11,  12,  13,  14,
    36,  40,  44,  48,  52,  56,  60,  64,  100, 104, 108, 112, 116, 120,
    124, 128, 132, 136, 140, 144, 149, 153, 157, 161, 165, 169, 173, 177,
};
_Static_assert(sizeof(s_scan_channels) == SPI_WIFI_SCAN_SLOT_COUNT, "Scan slot/channel mismatch");

static bool scan_channel_requires_passive(uint8_t channel) {
  return channel >= SCAN_DFS_FIRST_CHANNEL && channel <= SCAN_DFS_LAST_CHANNEL;
}

void wifi_service_init(void) {
  esp_err_t err;
  if (s_stored_aps == NULL) {
    s_stored_aps = heap_caps_calloc(
        WIFI_SCAN_LIST_SIZE, sizeof(*s_stored_aps), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_stored_aps == NULL) {
      ESP_LOGE(TAG, "Cannot allocate Wi-Fi results in PSRAM");
      return;
    }
  }

  err = nvs_flash_init();
  // Integrated build: never erase existing NVS on an init error.
  // Fail closed below; migration/recovery requires a separate reviewed action.
  ESP_ERROR_CHECK(err);

  err = esp_netif_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    ESP_ERROR_CHECK(err);
  }

  err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    ESP_ERROR_CHECK(err);
  }

  esp_netif_t *netif_ap = esp_netif_create_default_wifi_ap();
  esp_netif_create_default_wifi_sta();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  err = esp_wifi_init(&cfg);
  if (err == ESP_ERR_INVALID_STATE) {
    ESP_LOGW(TAG, "Wi-Fi driver already initialized");
  } else {
    ESP_ERROR_CHECK(err);
  }

  esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL);
  esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL);

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
  ESP_ERROR_CHECK(configure_radio());

  char target_ssid[SSID_MAX_LEN + 1] = "Darth Maul";
  char target_password[PASSWORD_MAX_LEN] = "MyPassword123";
  uint8_t target_max_conn = DEFAULT_MAX_CONN;
  char target_ip[IP_ADDR_MAX_LEN] = "172.0.0.1";
  bool is_enabled = true;

  load_ap_config(target_ssid, target_password, &target_max_conn, target_ip, &is_enabled);

  if (netif_ap != NULL) {
    esp_netif_dhcps_stop(netif_ap);
    esp_netif_ip_info_t ip_info;
    esp_netif_str_to_ip4(target_ip, &ip_info.ip);
    esp_netif_str_to_ip4(target_ip, &ip_info.gw);
    IP4_ADDR(&ip_info.netmask, 255, 255, 255, 0);
    esp_netif_set_ip_info(netif_ap, &ip_info);
    esp_netif_dhcps_start(netif_ap);
  }

  wifi_config_t ap_config = {
      .ap =
          {
              .channel = DEFAULT_AP_CHANNEL,
              .max_connection = target_max_conn,
              .beacon_interval = DEFAULT_BEACON_INTERVAL,
          },
  };

  strncpy((char *)ap_config.ap.ssid, target_ssid, sizeof(ap_config.ap.ssid));
  ap_config.ap.ssid_len = strlen(target_ssid);
  strncpy((char *)ap_config.ap.password, target_password, sizeof(ap_config.ap.password));

  if (strlen(target_password) == 0) {
    ap_config.ap.authmode = WIFI_AUTH_OPEN;
  } else {
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
  }

  esp_err_t ap_cfg_err = esp_wifi_set_config(WIFI_IF_AP, &ap_config);
  if (ap_cfg_err != ESP_OK) {
    ESP_LOGE(TAG, "esp_wifi_set_config(AP) failed: %s", esp_err_to_name(ap_cfg_err));
  }

  if (is_enabled) {
    ESP_ERROR_CHECK(start_radio());
    s_is_active = true;
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    ESP_LOGI(TAG, "Wi-Fi AP started with SSID: %s", target_ssid);
  } else {
    ESP_LOGI(TAG, "Wi-Fi AP initialized but disabled by config");
  }

  if (s_mutex == NULL) {
    s_mutex = xSemaphoreCreateMutex();
  }
}

void wifi_service_deinit(void) {
  if (atomic_load(&s_node_lease))
    return;
  ESP_LOGI(TAG, "Starting Wi-Fi deactivation");
  esp_err_t err;

  err = esp_wifi_stop();
  if (err == ESP_ERR_WIFI_NOT_INIT) {
    ESP_LOGW(TAG, "Wi-Fi was already deactivated or not initialized");
    return;
  } else if (err != ESP_OK) {
    ESP_LOGE(TAG, "Error stopping Wi-Fi: %s", esp_err_to_name(err));
  }
  restore_ap_mac();

  s_is_active = false;
  s_is_connected = false;
  s_hotspot_queue_enabled = false;
  clear_hotspot_queue();

  err = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Failed to unregister WIFI_EVENT handler: %s", esp_err_to_name(err));
  }

  err = esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED, &event_handler);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Failed to unregister IP_EVENT handler: %s", esp_err_to_name(err));
  }

  err = esp_wifi_deinit();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Error deinitializing Wi-Fi driver: %s", esp_err_to_name(err));
  }

  if (s_mutex != NULL) {
    vSemaphoreDelete(s_mutex);
    s_mutex = NULL;
  }

  s_stored_ap_count = 0;
  if (s_stored_aps != NULL)
    memset(s_stored_aps, 0, WIFI_SCAN_LIST_SIZE * sizeof(*s_stored_aps));

  ESP_LOGI(TAG, "Wi-Fi deactivated and resources released");
}

void wifi_service_stop(void) {
  if (atomic_load(&s_node_lease))
    return;
  esp_err_t err = esp_wifi_stop();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Error stopping Wi-Fi: %s", esp_err_to_name(err));
  }
  restore_ap_mac();
  s_is_active = false;
  s_is_connected = false;
  s_hotspot_queue_enabled = false;
  clear_hotspot_queue();

  s_stored_ap_count = 0;
  if (s_stored_aps != NULL)
    memset(s_stored_aps, 0, WIFI_SCAN_LIST_SIZE * sizeof(*s_stored_aps));
  ESP_LOGI(TAG, "Wi-Fi stopped");
}

esp_err_t wifi_service_stop_hotspot(void) {
  s_hotspot_queue_enabled = false;
  clear_hotspot_queue();
  esp_err_t error = esp_wifi_stop();
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Error stopping Evil Twin Wi-Fi: %s", esp_err_to_name(error));
    return error;
  }

  s_is_active = false;
  s_is_connected = false;
  error = restore_hotspot_state();
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Failed to restore Wi-Fi after Evil Twin: %s", esp_err_to_name(error));
    return error;
  }

  s_stored_ap_count = 0;
  if (s_stored_aps != NULL)
    memset(s_stored_aps, 0, WIFI_SCAN_LIST_SIZE * sizeof(*s_stored_aps));
  ESP_LOGI(TAG, "Evil Twin Wi-Fi stopped and previous Wi-Fi state restored");
  return ESP_OK;
}

void wifi_service_start(void) {
  if (atomic_load(&s_node_lease))
    return;
  if (s_is_active)
    return;
  esp_err_t err = start_radio();
  if (err == ESP_OK) {
    s_is_active = true;
  } else {
    ESP_LOGE(TAG, "Error starting Wi-Fi: %s", esp_err_to_name(err));
  }
}

bool wifi_service_companion_ap_is_reserved(void) {
  return atomic_load(&s_companion_ap_lease);
}

esp_err_t wifi_service_companion_ap_start(void) {
  if (s_mutex == NULL || s_promiscuous_active)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_OK;
  if (s_companion_ap_lease) {
    error = s_companion_ap_ready ? ESP_OK : ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  error = esp_wifi_get_mode(&s_companion_previous_mode);
  if (error != ESP_OK)
    goto cleanup;
  s_companion_was_active = s_is_active;
  s_companion_ap_lease = true;
  s_companion_ap_ready = false;
  wifi_mode_t requested = s_companion_previous_mode;
  if (requested == WIFI_MODE_STA)
    requested = WIFI_MODE_APSTA;
  else if (requested == WIFI_MODE_NULL)
    requested = WIFI_MODE_AP;
  if (requested != s_companion_previous_mode) {
    error = esp_wifi_set_mode(requested);
    if (error != ESP_OK)
      goto cleanup;
  }
  if (!s_is_active) {
    error = start_radio();
    if (error == ESP_OK)
      s_is_active = true;
  }
  s_companion_ap_ready = error == ESP_OK;
cleanup:
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t wifi_service_companion_ap_borrow(void) {
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (s_companion_ap_lease && s_companion_ap_ready && s_is_active && !s_companion_ap_borrowed &&
      !s_promiscuous_active) {
    s_companion_ap_borrowed = true;
    error = ESP_OK;
  }
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t wifi_service_companion_ap_return(void) {
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  s_companion_ap_borrowed = false;
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t wifi_service_companion_ap_stop(void) {
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_OK;
  if (!s_companion_ap_lease)
    goto cleanup;
  if (s_companion_ap_borrowed) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  s_companion_ap_ready = false;
  if (!s_companion_was_active && s_is_active) {
    error = esp_wifi_stop();
    if (error != ESP_OK)
      goto cleanup;
    s_is_active = false;
    s_is_connected = false;
  }
  error = esp_wifi_set_mode(s_companion_previous_mode);
  if (error == ESP_OK)
    s_companion_ap_lease = false;
cleanup:
  xSemaphoreGive(s_mutex);
  return error;
}

static void restore_ap_mac(void) {
  if (!s_has_saved_ap_mac)
    return;
  esp_err_t err = esp_wifi_set_mac(WIFI_IF_AP, s_saved_ap_mac);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Failed to restore AP MAC: %s", esp_err_to_name(err));
  s_has_saved_ap_mac = false;
}

static esp_err_t restore_hotspot_state(void) {
  if (!s_has_saved_hotspot_state) {
    restore_ap_mac();
    return ESP_OK;
  }

  esp_err_t error = esp_wifi_set_mode(s_hotspot_previous_mode);
  if (error == ESP_OK)
    error = esp_wifi_set_config(WIFI_IF_AP, &s_hotspot_previous_ap_config);
  restore_ap_mac();
  if (error != ESP_OK)
    return error;

  if (s_hotspot_previous_active) {
    error = start_radio();
    if (error == ESP_OK)
      s_is_active = true;
  }
  if (error == ESP_OK) {
    s_has_saved_hotspot_state = false;
    s_hotspot_previous_active = false;
  }
  return error;
}

void wifi_service_change_to_hotspot(const char *new_ssid) {
  (void)wifi_service_change_to_hotspot_with_bssid(new_ssid, NULL);
}

esp_err_t wifi_service_change_to_hotspot_with_bssid(const char *new_ssid, const uint8_t *bssid) {
  return wifi_service_change_to_hotspot_with_bssid_and_channel(new_ssid, bssid, 0);
}

esp_err_t wifi_service_change_to_hotspot_with_bssid_and_channel(const char *new_ssid,
                                                                const uint8_t *bssid,
                                                                uint8_t channel) {
  if (new_ssid == NULL || new_ssid[0] == '\0' || strnlen(new_ssid, SSID_MAX_LEN + 1) > SSID_MAX_LEN)
    return ESP_ERR_INVALID_ARG;
  if (s_has_saved_hotspot_state)
    return ESP_ERR_INVALID_STATE;
  uint8_t hotspot_channel = channel != 0 ? channel : DEFAULT_AP_CHANNEL;

  esp_err_t err = esp_wifi_get_mode(&s_hotspot_previous_mode);
  if (err != ESP_OK)
    return err;
  err = esp_wifi_get_config(WIFI_IF_AP, &s_hotspot_previous_ap_config);
  if (err != ESP_OK)
    return err;
  s_hotspot_previous_active = s_is_active;
  s_has_saved_hotspot_state = true;

  ESP_LOGI(TAG, "Changing AP SSID to: %s (open)", new_ssid);

  if (bssid != NULL && !s_has_saved_ap_mac) {
    esp_err_t mac_err = esp_wifi_get_mac(WIFI_IF_AP, s_saved_ap_mac);
    if (mac_err != ESP_OK) {
      ESP_LOGE(TAG, "Failed to read current AP MAC: %s", esp_err_to_name(mac_err));
      s_has_saved_hotspot_state = false;
      return mac_err;
    }
    s_has_saved_ap_mac = true;
  }

  err = esp_wifi_stop();
  vTaskDelay(pdMS_TO_TICKS(WIFI_CMD_TIMEOUT_MS));
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to stop Wi-Fi: %s", esp_err_to_name(err));
    led_blink_red();
    (void)restore_hotspot_state();
    return err;
  }
  s_is_active = false;
  s_is_connected = false;

  wifi_config_t new_ap_config = {
      .ap =
          {
              .ssid_len = strlen(new_ssid),
              .channel = hotspot_channel,
              .authmode = WIFI_AUTH_OPEN,
              .max_connection = HOTSPOT_DRIVER_MAX_CONNECTION,
          },
  };

  err = esp_wifi_set_mode(WIFI_MODE_AP);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to set AP mode: %s", esp_err_to_name(err));
    (void)restore_hotspot_state();
    return err;
  }

  if (bssid != NULL) {
    err = esp_wifi_set_mac(WIFI_IF_AP, bssid);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Failed to clone AP MAC: %s", esp_err_to_name(err));
      (void)restore_hotspot_state();
      return err;
    }
    ESP_LOGI(TAG,
             "Cloned AP MAC: %02X:%02X:%02X:%02X:%02X:%02X",
             bssid[0],
             bssid[1],
             bssid[2],
             bssid[3],
             bssid[4],
             bssid[5]);
  }

  strncpy((char *)new_ap_config.ap.ssid, new_ssid, sizeof(new_ap_config.ap.ssid) - 1);
  new_ap_config.ap.ssid[sizeof(new_ap_config.ap.ssid) - 1] = '\0';
  new_ap_config.ap.password[0] = '\0';

  err = esp_wifi_set_config(WIFI_IF_AP, &new_ap_config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to set AP configuration: %s", esp_err_to_name(err));
    led_blink_red();
    (void)restore_hotspot_state();
    return err;
  }

  s_hotspot_queue_limit = DEFAULT_MAX_CONN;
  clear_hotspot_queue();
  s_hotspot_queue_enabled = true;
  err = start_radio();
  if (err != ESP_OK) {
    s_hotspot_queue_enabled = false;
    clear_hotspot_queue();
    ESP_LOGE(TAG, "Failed to start Wi-Fi: %s", esp_err_to_name(err));
    led_blink_red();
    (void)restore_hotspot_state();
    return err;
  }

  s_is_active = true;
  ESP_LOGI(TAG, "Wi-Fi AP SSID changed to: %s (open)", new_ssid);
  led_blink_green();
  return ESP_OK;
}

esp_err_t wifi_service_connect_to_ap(const char *ssid, const char *password) {
  if (ssid == NULL || ssid[0] == '\0' || strnlen(ssid, SSID_MAX_LEN + 1) > SSID_MAX_LEN ||
      (password != NULL && strnlen(password, PASSWORD_MAX_LEN + 1) > PASSWORD_MAX_LEN))
    return ESP_ERR_INVALID_ARG;

  char effective_password[PASSWORD_MAX_LEN + 1] = {0};
  if (password != NULL) {
    memcpy(effective_password, password, strlen(password));
  } else if (!get_known_network_password(ssid, effective_password, sizeof(effective_password))) {
    return ESP_ERR_NOT_FOUND;
  }

  esp_err_t err = init_known_network_writer();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Cannot prepare credential saving: %s", esp_err_to_name(err));
    return err;
  }

  ESP_LOGI(TAG, "Configuring Wi-Fi connection to: %s", ssid);

  wifi_config_t wifi_config = {0};
  strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));

  if (effective_password[0] != '\0') {
    strncpy((char *)wifi_config.sta.password, effective_password, sizeof(wifi_config.sta.password));
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
  } else {
    wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;
  }

  wifi_config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
  wifi_config.sta.pmf_cfg.capable = true;
  wifi_config.sta.pmf_cfg.required = false;

  esp_wifi_disconnect();
  s_is_connected = false;

  err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to configure STA: %s", esp_err_to_name(err));
    return err;
  }

  err = esp_wifi_connect();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to initiate connection: %s", esp_err_to_name(err));
    return err;
  }

  ESP_LOGI(TAG, "Connection request sent");
  return ESP_OK;
}

bool wifi_service_is_connected(void) {
  return s_is_connected;
}

bool wifi_service_is_active(void) {
  return s_is_active;
}

const char *wifi_service_get_connected_ssid(void) {
  static char s_connected_ssid[SSID_MAX_LEN + 1];

  if (!s_is_connected) {
    return NULL;
  }

  wifi_config_t config;
  if (esp_wifi_get_config(WIFI_IF_STA, &config) == ESP_OK) {
    strncpy(s_connected_ssid, (char *)config.sta.ssid, SSID_MAX_LEN);
    s_connected_ssid[SSID_MAX_LEN] = '\0';
    return s_connected_ssid;
  }
  return NULL;
}

static wifi_band_mode_t band_mode_from_selector(uint8_t band) {
  if (band == 1)
    return WIFI_BAND_MODE_2G_ONLY;
  if (band == 2)
    return WIFI_BAND_MODE_5G_ONLY;
  return WIFI_BAND_MODE_AUTO;
}

esp_err_t wifi_service_set_analysis_band(uint8_t band) {
  if (band > 2)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = esp_wifi_set_band_mode(band_mode_from_selector(band));
  if (err == ESP_OK)
    s_analysis_band = band;
  else
    ESP_LOGW(TAG, "Band selection %u failed: %s", band, esp_err_to_name(err));
  return err;
}

void wifi_service_scan(void) {
  wifi_service_scan_ex(0, false, SCAN_ACTIVE_MIN_MS, SCAN_ACTIVE_MAX_MS);
}

static esp_err_t
scan_with_companion_ap(uint8_t band, bool passive, uint16_t dwell_min_ms, uint16_t dwell_max_ms) {
  const int64_t started_us = esp_timer_get_time();
  int64_t max_scan_us = 0;
  uint8_t slowest_channel = 0;
  uint16_t scan_calls = 0;
  esp_err_t error = ESP_OK;
  wifi_ap_record_t *records = NULL;
  s_stored_ap_count = 0;
  if (!s_companion_ap_ready || !s_is_active || s_stored_aps == NULL) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  records =
      heap_caps_calloc(WIFI_SCAN_LIST_SIZE, sizeof(*records), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (records == NULL) {
    ESP_LOGE(TAG, "Cannot allocate Companion scan results in PSRAM");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  wifi_band_mode_t current_band;
  error = esp_wifi_get_band_mode(&current_band);
  if (error != ESP_OK)
    goto cleanup;
  if (dwell_max_ms > SCAN_COMPANION_DWELL_MS)
    dwell_max_ms = SCAN_COMPANION_DWELL_MS;
  if (dwell_min_ms > dwell_max_ms)
    dwell_min_ms = dwell_max_ms;
  for (size_t slot = 0; slot < sizeof(s_scan_channels); ++slot) {
    bool is_2g = slot < SPI_WIFI_SCAN_2G_SLOTS;
    if ((is_2g && (band == SPI_WIFI_BAND_5G || current_band == WIFI_BAND_MODE_5G_ONLY)) ||
        (!is_2g && (band == SPI_WIFI_BAND_2G || current_band == WIFI_BAND_MODE_2G_ONLY)))
      continue;
    wifi_scan_config_t config = {
        .channel = s_scan_channels[slot],
        .show_hidden = true,
        .scan_type = passive || scan_channel_requires_passive(s_scan_channels[slot])
                         ? WIFI_SCAN_TYPE_PASSIVE
                         : WIFI_SCAN_TYPE_ACTIVE,
        .home_chan_dwell_time = SCAN_COMPANION_HOME_MS,
        .coex_background_scan = true,
    };
    if (config.scan_type == WIFI_SCAN_TYPE_PASSIVE)
      config.scan_time.passive = dwell_max_ms;
    else {
      config.scan_time.active.min = dwell_min_ms;
      config.scan_time.active.max = dwell_max_ms;
    }
    const int64_t scan_started_us = esp_timer_get_time();
    error = esp_wifi_scan_start(&config, true);
    const int64_t scan_us = esp_timer_get_time() - scan_started_us;
    ++scan_calls;
    if (scan_us > max_scan_us) {
      max_scan_us = scan_us;
      slowest_channel = config.channel;
    }
    if (error == ESP_ERR_INVALID_ARG) {
      // The SDK rejects channels outside the active regulatory domain.
      esp_wifi_clear_ap_list();
      error = ESP_OK;
      continue;
    }
    if (error != ESP_OK)
      goto cleanup;
    uint16_t count = WIFI_SCAN_LIST_SIZE;
    error = esp_wifi_scan_get_ap_records(&count, records);
    esp_wifi_clear_ap_list();
    if (error != ESP_OK)
      goto cleanup;
    for (uint16_t index = 0; index < count; ++index) {
      uint16_t match = 0;
      for (; match < s_stored_ap_count; ++match) {
        if (memcmp(s_stored_aps[match].bssid, records[index].bssid, sizeof(records[index].bssid)) ==
            0)
          break;
      }
      if (match == s_stored_ap_count) {
        if (s_stored_ap_count < WIFI_SCAN_LIST_SIZE)
          ++s_stored_ap_count;
        else {
          match = 0;
          for (uint16_t candidate = 1; candidate < s_stored_ap_count; ++candidate) {
            if (s_stored_aps[candidate].rssi < s_stored_aps[match].rssi)
              match = candidate;
          }
          if (records[index].rssi <= s_stored_aps[match].rssi)
            continue;
        }
      }
      s_stored_aps[match] = records[index];
    }
    // Allow more time between SDK scans; actual AP airtime remains driver-controlled.
    vTaskDelay(pdMS_TO_TICKS(SCAN_COMPANION_YIELD_MS));
  }
cleanup:
  if (error != ESP_OK) {
    if (records != NULL)
      esp_wifi_clear_ap_list();
    s_stored_ap_count = 0;
  }
  if (records != NULL)
    free(records);
  ESP_LOGI(TAG,
           "Companion scan timing: total_us=%lld calls=%u max_us=%lld channel=%u result=0x%x",
           (long long)(esp_timer_get_time() - started_us),
           (unsigned)scan_calls,
           (long long)max_scan_us,
           (unsigned)slowest_channel,
           (unsigned)error);
  return error;
}

void wifi_service_scan_ex(uint8_t band,
                          bool passive,
                          uint16_t dwell_min_ms,
                          uint16_t dwell_max_ms) {
  if (s_mutex == NULL) {
    s_mutex = xSemaphoreCreateMutex();
  }

  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(SCAN_MUTEX_TIMEOUT_MS)) != pdTRUE) {
    ESP_LOGE(TAG, "Failed to obtain mutex for scan");
    return;
  }

  wifi_service_promiscuous_stop();
  wifi_service_stop_channel_hopping();

  if (!s_is_active) {
    wifi_service_start();
  }

  if (band > 2)
    band = 0;
  if (dwell_min_ms == 0)
    dwell_min_ms = SCAN_ACTIVE_MIN_MS;
  if (dwell_max_ms == 0)
    dwell_max_ms = SCAN_ACTIVE_MAX_MS;
  if (dwell_min_ms < SCAN_DWELL_MIN_MS)
    dwell_min_ms = SCAN_DWELL_MIN_MS;
  if (dwell_max_ms > SCAN_DWELL_MAX_MS)
    dwell_max_ms = SCAN_DWELL_MAX_MS;
  if (dwell_max_ms < dwell_min_ms)
    dwell_max_ms = dwell_min_ms;

  if (s_companion_ap_lease) {
    esp_err_t error = scan_with_companion_ap(band, passive, dwell_min_ms, dwell_max_ms);
    if (error != ESP_OK)
      ESP_LOGE(TAG, "Companion network scan failed: %s", esp_err_to_name(error));
    else
      ESP_LOGI(TAG, "Companion network scan found %u access points", s_stored_ap_count);
    xSemaphoreGive(s_mutex);
    return;
  }

  esp_err_t band_err = esp_wifi_set_band_mode(band_mode_from_selector(band));
  if (band_err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to select scan band %u: %s", band, esp_err_to_name(band_err));
    xSemaphoreGive(s_mutex);
    return;
  }

  wifi_scan_config_t scan_config = {
      .ssid = NULL,
      .bssid = NULL,
      .channel = 0,
      .show_hidden = true,
      .scan_type = passive ? WIFI_SCAN_TYPE_PASSIVE : WIFI_SCAN_TYPE_ACTIVE,
  };

  if (passive) {
    scan_config.scan_time.passive = dwell_max_ms;
  } else {
    scan_config.scan_time.active.min = dwell_min_ms;
    scan_config.scan_time.active.max = dwell_max_ms;
  }

  ESP_LOGI(TAG,
           "Starting %s network scan (band=%u dwell=%u-%u ms)",
           passive ? "passive" : "active",
           band,
           dwell_min_ms,
           dwell_max_ms);

  esp_err_t ret = esp_wifi_scan_start(&scan_config, true);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to start scan: %s", esp_err_to_name(ret));
    led_blink_red();
    esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);
    s_analysis_band = 0;
    xSemaphoreGive(s_mutex);
    return;
  }

  uint16_t ap_count = WIFI_SCAN_LIST_SIZE;
  ret = esp_wifi_scan_get_ap_records(&ap_count, s_stored_aps);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to get scan results: %s", esp_err_to_name(ret));
    led_blink_red();
  } else {
    s_stored_ap_count = ap_count;
    ESP_LOGI(TAG, "Found %d access points", s_stored_ap_count);
    led_blink_blue();
  }

  // Survey band selection is scoped to this scan. Restore dual-band so the
  // hotspot/STA service is not accidentally left constrained afterwards.
  esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);
  s_analysis_band = 0;

  xSemaphoreGive(s_mutex);
}

esp_err_t wifi_service_scan_step(uint8_t slot) {
  if (slot >= SPI_WIFI_SCAN_SLOT_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(SCAN_MUTEX_TIMEOUT_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t err = ESP_OK;
  wifi_band_mode_t previous_band;
  bool has_band = false;
  s_stored_ap_count = 0;
  if (s_promiscuous_active || s_hopper_task_handle != NULL) {
    err = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  if (!s_is_active) {
    wifi_service_start();
    if (!s_is_active) {
      err = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
  }
  if ((err = esp_wifi_get_band_mode(&previous_band)) != ESP_OK)
    goto cleanup;
  has_band = true;
  if (previous_band != WIFI_BAND_MODE_AUTO &&
      (err = esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO)) != ESP_OK)
    goto cleanup;
  // A specific channel avoids AUTO bitmap bypass warnings; IDF validates the country policy.
  wifi_scan_config_t config = {
      .channel = s_scan_channels[slot],
      .show_hidden = true,
      .scan_type = scan_channel_requires_passive(s_scan_channels[slot]) ? WIFI_SCAN_TYPE_PASSIVE
                                                                        : WIFI_SCAN_TYPE_ACTIVE,
      .scan_time = {.active = {.min = SCAN_STEP_DWELL_MS, .max = SCAN_STEP_DWELL_MS},
                    .passive = SCAN_STEP_DWELL_MS},
  };
  err = esp_wifi_scan_start(&config, true);
  if (err == ESP_OK) {
    uint16_t count = WIFI_SCAN_LIST_SIZE;
    err = esp_wifi_scan_get_ap_records(&count, s_stored_aps);
    if (err == ESP_OK)
      s_stored_ap_count = count;
  }
  esp_wifi_clear_ap_list();
cleanup:
  if (has_band && previous_band != WIFI_BAND_MODE_AUTO) {
    esp_err_t restore_err = esp_wifi_set_band_mode(previous_band);
    if (err == ESP_OK)
      err = restore_err;
  }
  if (err != ESP_OK)
    s_stored_ap_count = 0;
  xSemaphoreGive(s_mutex);
  return err;
}

uint16_t wifi_service_get_ap_count(void) {
  return s_stored_ap_count;
}

wifi_ap_record_t *wifi_service_get_ap_record(uint16_t index) {
  if (index < s_stored_ap_count) {
    return &s_stored_aps[index];
  }
  return NULL;
}

esp_err_t wifi_service_get_region(wifi_region_state_t *out_state) {
  if (out_state == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_state, 0, sizeof(*out_state));
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  wifi_country_t country = {0};
  esp_err_t error = esp_wifi_get_country(&country);
  if (error == ESP_OK)
    region_from_country(&country, out_state);
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t wifi_service_set_region(const char *code, wifi_region_state_t *out_state) {
  if (out_state == NULL || wifi_region_find(code) == WIFI_REGION_NOT_FOUND)
    return ESP_ERR_INVALID_ARG;
  memset(out_state, 0, sizeof(*out_state));
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_ERR_INVALID_STATE;
  wifi_country_t previous = {0}, current = {0};
  if (s_promiscuous_active || s_is_connected || s_has_saved_hotspot_state ||
      s_hopper_task_handle != NULL)
    goto cleanup;
  if (s_is_active) {
    uint8_t channel = 0;
    wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
    error = esp_wifi_get_channel(&channel, &secondary);
    if (error != ESP_OK)
      goto cleanup;
    // Keep the active AP on a channel shared by every supported country.
    if (channel == 0 || channel > REGION_SAFE_LAST_CHANNEL || secondary != WIFI_SECOND_CHAN_NONE) {
      error = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
  }
  error = esp_wifi_get_country(&previous);
  if (error != ESP_OK)
    goto cleanup;
  error = esp_wifi_set_country_code(code, false);
  if (error == ESP_OK) {
    error = esp_wifi_get_country(&current);
    if (error == ESP_OK && (memcmp(current.cc, code, WIFI_REGION_CODE_BYTES) != 0 ||
                            current.policy != WIFI_COUNTRY_POLICY_MANUAL))
      error = ESP_ERR_INVALID_RESPONSE;
  }
  if (error != ESP_OK) {
    esp_err_t restore_error = esp_wifi_set_country(&previous);
    if (restore_error != ESP_OK)
      ESP_LOGE(TAG, "Region rollback failed: %s", esp_err_to_name(restore_error));
    goto cleanup;
  }
  region_from_country(&current, out_state);
  ESP_LOGI(TAG, "Wi-Fi region %s applied and saved", code);
cleanup:
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Wi-Fi region not confirmed: %s", esp_err_to_name(error));
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t wifi_service_save_ap_config(
    const char *ssid, const char *password, uint8_t max_conn, const char *ip_addr, bool enabled) {
  if (ssid == NULL || strnlen(ssid, SSID_MAX_LEN + 1) == 0 ||
      strnlen(ssid, SSID_MAX_LEN + 1) > SSID_MAX_LEN || max_conn < 1 || max_conn > AP_MAX_CLIENTS)
    return ESP_ERR_INVALID_ARG;
  size_t password_len = password != NULL ? strnlen(password, PASSWORD_MAX_LEN + 1) : 0;
  if (password_len != 0 &&
      (password_len < AP_PASSWORD_MIN_BYTES || password_len >= PASSWORD_MAX_LEN))
    return ESP_ERR_INVALID_ARG;
  if (s_mutex == NULL || s_promiscuous_active)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AP_CONFIG_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;

  esp_err_t error = ESP_FAIL;
  cJSON *root = NULL;
  char *json_string = NULL;
  wifi_config_t previous_config;
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  esp_netif_ip_info_t previous_ip, requested_ip;
  bool was_active = s_is_active;
  bool has_changed = false;
  error = esp_wifi_get_config(WIFI_IF_AP, &previous_config);
  if (error != ESP_OK || netif == NULL) {
    if (error == ESP_OK)
      error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  error = esp_netif_get_ip_info(netif, &previous_ip);
  if (error != ESP_OK)
    goto cleanup;
  requested_ip = previous_ip;
  if (ip_addr != NULL && ip_addr[0] != '\0') {
    if (strnlen(ip_addr, IP_ADDR_MAX_LEN) >= IP_ADDR_MAX_LEN ||
        esp_netif_str_to_ip4(ip_addr, &requested_ip.ip) != ESP_OK) {
      error = ESP_ERR_INVALID_ARG;
      goto cleanup;
    }
    requested_ip.gw = requested_ip.ip;
  }
  root = cJSON_CreateObject();
  if (root == NULL || cJSON_AddStringToObject(root, "ssid", ssid) == NULL ||
      cJSON_AddStringToObject(root, "password", password != NULL ? password : "") == NULL ||
      cJSON_AddNumberToObject(root, "max_conn", max_conn) == NULL ||
      cJSON_AddBoolToObject(root, "enabled", enabled) == NULL ||
      (ip_addr != NULL && cJSON_AddStringToObject(root, "ip_addr", ip_addr) == NULL)) {
    error = ESP_ERR_NO_MEM;
    ESP_LOGE(TAG, "Cannot allocate AP configuration");
    goto cleanup;
  }
  json_string = cJSON_PrintUnformatted(root);
  if (json_string == NULL) {
    error = ESP_ERR_NO_MEM;
    ESP_LOGE(TAG, "Cannot serialize AP configuration");
    goto cleanup;
  }
  wifi_config_t config = previous_config;
  memset(config.ap.ssid, 0, sizeof(config.ap.ssid));
  memset(config.ap.password, 0, sizeof(config.ap.password));
  memcpy(config.ap.ssid, ssid, strlen(ssid));
  config.ap.ssid_len = strlen(ssid);
  if (password_len != 0)
    memcpy(config.ap.password, password, password_len);
  config.ap.authmode = password_len != 0 ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
  config.ap.max_connection = max_conn;
  if (was_active) {
    error = esp_wifi_stop();
    if (error != ESP_OK)
      goto cleanup;
    s_is_active = false;
    s_is_connected = false;
  }
  has_changed = true;
  error = esp_wifi_set_config(WIFI_IF_AP, &config);
  if (error != ESP_OK)
    goto rollback;
  if (requested_ip.ip.addr != previous_ip.ip.addr) {
    error = esp_netif_dhcps_stop(netif);
    if (error != ESP_OK && error != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
      goto rollback;
    error = esp_netif_set_ip_info(netif, &requested_ip);
    if (error != ESP_OK)
      goto rollback;
    error = esp_netif_dhcps_start(netif);
    if (error != ESP_OK && error != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
      goto rollback;
  }
  if (enabled) {
    error = start_radio();
    if (error != ESP_OK)
      goto rollback;
    s_is_active = true;
  }
  error = storage_assets_write_file(WIFI_AP_CONFIG_FILE, json_string);
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "AP settings applied and saved");
    goto cleanup;
  }
rollback:
  if (has_changed) {
    if (s_is_active) {
      esp_err_t stop_error = esp_wifi_stop();
      if (stop_error != ESP_OK) {
        ESP_LOGE(TAG, "AP rollback could not stop Wi-Fi: %s", esp_err_to_name(stop_error));
        goto cleanup;
      }
    }
    s_is_active = false;
    esp_err_t restore_error = esp_wifi_set_config(WIFI_IF_AP, &previous_config);
    if (requested_ip.ip.addr != previous_ip.ip.addr) {
      (void)esp_netif_dhcps_stop(netif);
      esp_err_t ip_error = esp_netif_set_ip_info(netif, &previous_ip);
      (void)esp_netif_dhcps_start(netif);
      if (restore_error == ESP_OK)
        restore_error = ip_error;
    }
    if (was_active && restore_error == ESP_OK) {
      restore_error = start_radio();
      if (restore_error == ESP_OK)
        s_is_active = true;
    }
    if (restore_error != ESP_OK)
      ESP_LOGE(TAG, "AP settings rollback failed: %s", esp_err_to_name(restore_error));
  }
cleanup:
  free(json_string);
  cJSON_Delete(root);
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t wifi_service_set_enabled(bool enabled) {
  char ssid[SSID_MAX_LEN + 1];
  char password[PASSWORD_MAX_LEN];
  uint8_t max_conn;
  char ip_addr[IP_ADDR_MAX_LEN];
  bool curr_enabled;

  get_config_defaults(ssid, password, &max_conn, ip_addr, &curr_enabled);
  return wifi_service_save_ap_config(ssid, password, max_conn, ip_addr, enabled);
}

esp_err_t wifi_service_set_ap_ssid(const char *ssid) {
  char curr_ssid[SSID_MAX_LEN + 1];
  char password[PASSWORD_MAX_LEN];
  uint8_t max_conn;
  char ip_addr[IP_ADDR_MAX_LEN];
  bool is_enabled;

  get_config_defaults(curr_ssid, password, &max_conn, ip_addr, &is_enabled);
  return wifi_service_save_ap_config(ssid, password, max_conn, ip_addr, is_enabled);
}

esp_err_t wifi_service_set_ap_password(const char *password) {
  char ssid[SSID_MAX_LEN + 1];
  char curr_password[PASSWORD_MAX_LEN];
  uint8_t max_conn;
  char ip_addr[IP_ADDR_MAX_LEN];
  bool is_enabled;

  get_config_defaults(ssid, curr_password, &max_conn, ip_addr, &is_enabled);
  return wifi_service_save_ap_config(ssid, password, max_conn, ip_addr, is_enabled);
}

esp_err_t wifi_service_set_ap_max_conn(uint8_t max_conn) {
  char ssid[SSID_MAX_LEN + 1];
  char password[PASSWORD_MAX_LEN];
  uint8_t curr_max_conn;
  char ip_addr[IP_ADDR_MAX_LEN];
  bool is_enabled;

  get_config_defaults(ssid, password, &curr_max_conn, ip_addr, &is_enabled);
  return wifi_service_save_ap_config(ssid, password, max_conn, ip_addr, is_enabled);
}

esp_err_t wifi_service_set_ap_ip(const char *ip_addr) {
  char ssid[SSID_MAX_LEN + 1];
  char password[PASSWORD_MAX_LEN];
  uint8_t max_conn;
  char curr_ip_addr[IP_ADDR_MAX_LEN];
  bool is_enabled;

  get_config_defaults(ssid, password, &max_conn, curr_ip_addr, &is_enabled);
  return wifi_service_save_ap_config(ssid, password, max_conn, ip_addr, is_enabled);
}

esp_err_t wifi_service_promiscuous_start_checked(wifi_promiscuous_cb_t cb,
                                                 const wifi_promiscuous_filter_t *filter) {
  esp_err_t error = ESP_OK;
  if (s_promiscuous_active)
    return ESP_ERR_INVALID_STATE;
  if (filter != NULL) {
    error = esp_wifi_set_promiscuous_filter(filter);
    if (error != ESP_OK)
      goto cleanup;
  }
  if (cb != NULL) {
    error = esp_wifi_set_promiscuous_rx_cb(cb);
    if (error != ESP_OK)
      goto cleanup;
  }
  error = esp_wifi_set_promiscuous(true);
  if (error != ESP_OK)
    goto cleanup;
  s_promiscuous_active = true;
  ESP_LOGI(TAG, "Promiscuous mode enabled");
  return ESP_OK;
cleanup:
  (void)esp_wifi_set_promiscuous_rx_cb(NULL);
  ESP_LOGE(TAG, "Cannot enable promiscuous mode: %s", esp_err_to_name(error));
  return error;
}

void wifi_service_promiscuous_start(wifi_promiscuous_cb_t cb, wifi_promiscuous_filter_t *filter) {
  (void)wifi_service_promiscuous_start_checked(cb, filter);
}

void wifi_service_promiscuous_stop(void) {
  esp_err_t err = esp_wifi_set_promiscuous(false);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to disable promiscuous mode: %s", esp_err_to_name(err));
  }

  s_promiscuous_active = false;
  esp_wifi_set_promiscuous_rx_cb(NULL);
  ESP_LOGI(TAG, "Promiscuous mode disabled");
}

bool wifi_service_is_busy(void) {
  return s_promiscuous_active || ethernet_router_is_active() || atomic_load(&s_node_lease);
}

void wifi_service_set_power_save(bool deep) {
  esp_wifi_set_ps(deep ? WIFI_PS_MAX_MODEM : WIFI_PS_MIN_MODEM);
}

esp_err_t wifi_service_set_capture_hopping(bool enabled) {
  wifi_service_hop_channel_t *channels = NULL;
  wifi_service_hop_ap_t *aps = NULL;
  if (enabled && s_hop_channels == NULL) {
    channels = heap_caps_calloc(
        CAPTURE_HOP_CHANNEL_CAPACITY, sizeof(*channels), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (channels == NULL) {
      ESP_LOGE(TAG, "Failed to allocate capture channels in PSRAM");
      goto cleanup;
    }
    aps = heap_caps_calloc(
        CAPTURE_HOP_AP_CAPACITY, sizeof(*aps), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (aps == NULL) {
      ESP_LOGE(TAG, "Failed to allocate capture activity in PSRAM");
      goto cleanup;
    }
    // Configure only while stopped; retain bounded storage for reuse and RX lifetime safety.
    s_hop_channels = channels;
    s_hop_aps = aps;
  }
  portENTER_CRITICAL(&s_hop_lock);
  memset(&s_hop_state, 0, sizeof(s_hop_state));
  s_hop_state.is_capture = enabled;
  if (s_hop_channels != NULL)
    memset(s_hop_channels, 0, CAPTURE_HOP_CHANNEL_CAPACITY * sizeof(*s_hop_channels));
  if (s_hop_aps != NULL)
    memset(s_hop_aps, 0, CAPTURE_HOP_AP_CAPACITY * sizeof(*s_hop_aps));
  s_hop_channel_count = 0;
  memset(&s_capture_status, 0, sizeof(s_capture_status));
  s_capture_action = NULL;
  portEXIT_CRITICAL(&s_hop_lock);
  return ESP_OK;

cleanup:
  free(aps);
  free(channels);
  return ESP_ERR_NO_MEM;
}

static void decay_score(wifi_service_hop_channel_t *channel, int64_t now) {
  int64_t periods = (now - channel->decay_us) / CAPTURE_HOP_DECAY_US;
  if (periods <= 0)
    return;
  channel->score = periods >= CAPTURE_HOP_SCORE_BITS ? 0 : channel->score >> periods;
  channel->decay_us += periods * CAPTURE_HOP_DECAY_US;
}

static void credit_activity(uint8_t channel,
                            wifi_service_capture_activity_t activity,
                            const uint8_t *bssid,
                            int64_t now) {
  if (bssid == NULL || (bssid[0] & 1) != 0)
    return;
  static const uint8_t EMPTY_BSSID[CAPTURE_HOP_BSSID_LEN] = {0};
  if (memcmp(bssid, EMPTY_BSSID, sizeof(EMPTY_BSSID)) == 0)
    return;
  wifi_service_hop_channel_t *history = NULL;
  for (size_t i = 0; i < s_hop_channel_count; i++) {
    if (s_hop_channels[i].channel == channel) {
      history = &s_hop_channels[i];
      break;
    }
  }
  if (history == NULL)
    return;
  wifi_service_hop_ap_t *entry = NULL;
  wifi_service_hop_ap_t *oldest = &s_hop_aps[0];
  for (size_t i = 0; i < CAPTURE_HOP_AP_CAPACITY; i++) {
    wifi_service_hop_ap_t *candidate = &s_hop_aps[i];
    if (candidate->channel == channel &&
        memcmp(candidate->bssid, bssid, CAPTURE_HOP_BSSID_LEN) == 0) {
      entry = candidate;
      break;
    }
    if (candidate->channel == 0 || candidate->touched_us < oldest->touched_us)
      oldest = candidate;
  }
  if (entry == NULL) {
    entry = oldest;
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->bssid, bssid, CAPTURE_HOP_BSSID_LEN);
    entry->channel = channel;
  }
  entry->touched_us = now;
  int64_t interval =
      activity == WIFI_SERVICE_CAPTURE_AP ? CAPTURE_HOP_DECAY_US : CAPTURE_HOP_ACTIVITY_US;
  uint8_t mask = (uint8_t)(1U << activity);
  if ((entry->seen_mask & mask) != 0 && now - entry->credited_us[activity] < interval)
    return;
  entry->seen_mask |= mask;
  entry->credited_us[activity] = now;
  decay_score(history, now);
  uint16_t weight = activity == WIFI_SERVICE_CAPTURE_EAPOL   ? CAPTURE_HOP_EAPOL_WEIGHT
                    : activity == WIFI_SERVICE_CAPTURE_ASSOC ? CAPTURE_HOP_ASSOC_WEIGHT
                                                             : 1;
  uint16_t score = history->score + weight;
  history->score = score > CAPTURE_HOP_SCORE_MAX ? CAPTURE_HOP_SCORE_MAX : score;
}

static size_t select_hop(const uint8_t *channels, size_t count, size_t fallback) {
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  if (!s_hop_state.is_capture || count == 0 || count > CAPTURE_HOP_CHANNEL_CAPACITY) {
    portEXIT_CRITICAL(&s_hop_lock);
    return fallback;
  }
  bool is_same_plan = count == s_hop_channel_count;
  for (size_t i = 0; is_same_plan && i < count; i++)
    is_same_plan = s_hop_channels[i].channel == channels[i];
  if (!is_same_plan) {
    memset(s_hop_channels, 0, CAPTURE_HOP_CHANNEL_CAPACITY * sizeof(*s_hop_channels));
    memset(s_hop_aps, 0, CAPTURE_HOP_AP_CAPACITY * sizeof(*s_hop_aps));
    s_hop_channel_count = count;
    for (size_t i = 0; i < count; i++) {
      s_hop_channels[i].channel = channels[i];
      s_hop_channels[i].decay_us = now;
    }
  }
  size_t oldest = 0;
  size_t best = 0;
  uint32_t best_score = 0;
  int64_t best_age = -1;
  for (size_t i = 0; i < count; i++) {
    wifi_service_hop_channel_t *item = &s_hop_channels[i];
    if (!item->is_visited) {
      oldest = i;
      break;
    }
    decay_score(item, now);
    if (item->visited_us < s_hop_channels[oldest].visited_us)
      oldest = i;
    int64_t age = now - item->visited_us;
    uint32_t age_bonus = (uint32_t)(age / CAPTURE_HOP_AGE_UNIT_US);
    if (age_bonus > CAPTURE_HOP_AGE_MAX)
      age_bonus = CAPTURE_HOP_AGE_MAX;
    uint32_t score = item->score + age_bonus;
    if (score > best_score || (score == best_score && age > best_age)) {
      best = i;
      best_score = score;
      best_age = age;
    }
  }
  size_t selected = !s_hop_channels[oldest].is_visited ||
                            now - s_hop_channels[oldest].visited_us >= CAPTURE_HOP_REVISIT_US
                        ? oldest
                        : best;
  s_hop_channels[selected].is_visited = true;
  s_hop_channels[selected].visited_us = now;
  portEXIT_CRITICAL(&s_hop_lock);
  return selected;
}

void wifi_service_observe_capture(uint8_t channel,
                                  wifi_service_capture_activity_t activity,
                                  const uint8_t *bssid) {
  if (activity < WIFI_SERVICE_CAPTURE_AP || activity >= WIFI_SERVICE_CAPTURE_ACTIVITY_COUNT)
    return;
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  if (s_hop_state.is_capture && channel != 0 && channel == s_hop_state.channel) {
    credit_activity(channel, activity, bssid, now);
    int64_t deadline = s_hop_state.deadline_us;
    if (activity == WIFI_SERVICE_CAPTURE_AP)
      deadline = s_hop_state.started_us + CAPTURE_HOP_AP_MS * CAPTURE_US_PER_MS;
    else if (activity == WIFI_SERVICE_CAPTURE_ASSOC)
      deadline = now + CAPTURE_HOP_ASSOC_MS * CAPTURE_US_PER_MS;
    else if (activity == WIFI_SERVICE_CAPTURE_EAPOL)
      deadline = now + CAPTURE_HOP_EAPOL_MS * CAPTURE_US_PER_MS;
    int64_t maximum = s_hop_state.started_us + CAPTURE_HOP_MAX_MS * CAPTURE_US_PER_MS;
    if (deadline > maximum)
      deadline = maximum;
    if (deadline > s_hop_state.deadline_us)
      s_hop_state.deadline_us = deadline;
  }
  portEXIT_CRITICAL(&s_hop_lock);
}

void wifi_service_set_capture_action(wifi_service_capture_action_cb_t action) {
  portENTER_CRITICAL(&s_hop_lock);
  s_capture_action = action;
  portEXIT_CRITICAL(&s_hop_lock);
}

void wifi_service_get_capture_status(wifi_service_capture_status_t *out_status) {
  if (out_status == NULL)
    return;
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  *out_status = s_capture_status;
  int64_t remaining = s_hop_state.deadline_us - now;
  out_status->hold_seconds =
      s_hop_state.has_ap_hold && s_hop_state.channel != 0 && remaining > 0
          ? (uint8_t)((remaining + CAPTURE_HOP_US_PER_SECOND - 1) / CAPTURE_HOP_US_PER_SECOND)
          : 0;
  portEXIT_CRITICAL(&s_hop_lock);
}

static uint16_t security_word(const uint8_t *data) {
  return (uint16_t)data[0] | ((uint16_t)data[1] << CAPTURE_HOP_BYTE_SHIFT);
}

static bool is_security_body_valid(const uint8_t *body, size_t length, bool is_rsn) {
  if (length < CAPTURE_HOP_SECURITY_WORD_LEN || security_word(body) != CAPTURE_HOP_SECURITY_VERSION)
    return false;
  body += CAPTURE_HOP_SECURITY_WORD_LEN;
  length -= CAPTURE_HOP_SECURITY_WORD_LEN;
  // Omitted trailing fields use protocol defaults; partially present fields are invalid.
  if (length == 0)
    return true;
  if (length < CAPTURE_HOP_SECURITY_SELECTOR_LEN)
    return false;
  body += CAPTURE_HOP_SECURITY_SELECTOR_LEN;
  length -= CAPTURE_HOP_SECURITY_SELECTOR_LEN;
  for (size_t i = 0; i < CAPTURE_HOP_SECURITY_LIST_COUNT; i++) {
    if (length == 0)
      return true;
    if (length < CAPTURE_HOP_SECURITY_WORD_LEN)
      return false;
    uint16_t count = security_word(body);
    body += CAPTURE_HOP_SECURITY_WORD_LEN;
    length -= CAPTURE_HOP_SECURITY_WORD_LEN;
    if (count == 0 || count > length / CAPTURE_HOP_SECURITY_SELECTOR_LEN)
      return false;
    size_t bytes = (size_t)count * CAPTURE_HOP_SECURITY_SELECTOR_LEN;
    body += bytes;
    length -= bytes;
  }
  if (length == 0)
    return true;
  if (length < CAPTURE_HOP_SECURITY_WORD_LEN)
    return false;
  body += CAPTURE_HOP_SECURITY_WORD_LEN;
  length -= CAPTURE_HOP_SECURITY_WORD_LEN;
  if (!is_rsn || length == 0)
    return length == 0;
  if (length < CAPTURE_HOP_SECURITY_WORD_LEN)
    return false;
  uint16_t pmkid_count = security_word(body);
  length -= CAPTURE_HOP_SECURITY_WORD_LEN;
  if (pmkid_count > length / CAPTURE_HOP_PMKID_LEN)
    return false;
  length -= (size_t)pmkid_count * CAPTURE_HOP_PMKID_LEN;
  return length == 0 || length == CAPTURE_HOP_SECURITY_SELECTOR_LEN;
}

static bool has_secured_ie(const uint8_t *ies, size_t length) {
  if (ies == NULL)
    return false;
  bool has_rsn = false;
  bool has_wpa = false;
  while (length != 0) {
    if (length < CAPTURE_HOP_IE_HEADER_LEN || ies[1] > length - CAPTURE_HOP_IE_HEADER_LEN)
      return false;
    uint8_t tag = ies[0];
    uint8_t size = ies[1];
    const uint8_t *body = ies + CAPTURE_HOP_IE_HEADER_LEN;
    if (tag == CAPTURE_HOP_RSN_TAG) {
      if (has_rsn || !is_security_body_valid(body, size, true))
        return false;
      has_rsn = true;
    } else if (tag == CAPTURE_HOP_VENDOR_TAG && size >= CAPTURE_HOP_WPA_OUI_LEN &&
               body[0] == CAPTURE_HOP_WPA_OUI_0 && body[1] == CAPTURE_HOP_WPA_OUI_1 &&
               body[2] == CAPTURE_HOP_WPA_OUI_2 && body[3] == CAPTURE_HOP_WPA_OUI_TYPE) {
      if (has_wpa || !is_security_body_valid(
                         body + CAPTURE_HOP_WPA_OUI_LEN, size - CAPTURE_HOP_WPA_OUI_LEN, false))
        return false;
      has_wpa = true;
    }
    ies += CAPTURE_HOP_IE_HEADER_LEN + size;
    length -= CAPTURE_HOP_IE_HEADER_LEN + size;
  }
  return has_rsn || has_wpa;
}

void wifi_service_mark_captured(const uint8_t *bssid) {
  static const uint8_t EMPTY_MAC[CAPTURE_HOP_BSSID_LEN] = {0};
  if (bssid == NULL || (bssid[0] & 1) != 0 || memcmp(bssid, EMPTY_MAC, sizeof(EMPTY_MAC)) == 0)
    return;
  portENTER_CRITICAL(&s_hop_lock);
  wifi_service_hop_lab_t *entry = NULL;
  wifi_service_hop_lab_t *empty = NULL;
  for (size_t i = 0; i < CAPTURE_HOP_LAB_CAPACITY; i++) {
    wifi_service_hop_lab_t *ap = &s_hop_labs[i];
    if (ap->attempts == 0 && !ap->is_captured) {
      if (empty == NULL)
        empty = ap;
    } else if (memcmp(ap->bssid, bssid, CAPTURE_HOP_BSSID_LEN) == 0) {
      entry = ap;
      break;
    }
  }
  if (entry == NULL)
    entry = empty;
  if (entry != NULL) {
    memcpy(entry->bssid, bssid, CAPTURE_HOP_BSSID_LEN);
    entry->is_captured = true;
  }
  if (s_hop_state.has_action_pending &&
      memcmp(s_hop_state.bssid, bssid, CAPTURE_HOP_BSSID_LEN) == 0)
    s_hop_state.has_action_pending = false;
  portEXIT_CRITICAL(&s_hop_lock);
}

void wifi_service_observe_capture_ap(uint8_t channel,
                                     const uint8_t *bssid,
                                     const uint8_t *ies,
                                     size_t length) {
  static const uint8_t EMPTY_MAC[CAPTURE_HOP_BSSID_LEN] = {0};
  if (bssid == NULL || (bssid[0] & 1) != 0 || memcmp(bssid, EMPTY_MAC, sizeof(EMPTY_MAC)) == 0 ||
      !has_secured_ie(ies, length))
    return;
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  if (!s_hop_state.is_capture || s_capture_action == NULL || channel == 0 ||
      channel != s_hop_state.channel || s_hop_state.has_ap_hold || now >= s_hop_state.deadline_us)
    goto cleanup;
  wifi_service_hop_lab_t *entry = NULL;
  wifi_service_hop_lab_t *empty = NULL;
  for (size_t i = 0; i < CAPTURE_HOP_LAB_CAPACITY; i++) {
    wifi_service_hop_lab_t *ap = &s_hop_labs[i];
    if (ap->attempts == 0 && !ap->is_captured) {
      if (empty == NULL)
        empty = ap;
    } else if (memcmp(ap->bssid, bssid, CAPTURE_HOP_BSSID_LEN) == 0) {
      entry = ap;
      break;
    }
  }
  if (entry == NULL)
    entry = empty;
  if (entry == NULL || entry->is_captured || entry->attempts >= CAPTURE_HOP_LAB_ATTEMPTS)
    goto cleanup;
  memcpy(entry->bssid, bssid, CAPTURE_HOP_BSSID_LEN);
  entry->attempts++;
  s_capture_status.ap_attempt = entry->attempts;
  s_hop_state.has_ap_hold = true;
  s_hop_state.has_action_pending = true;
  memcpy(s_hop_state.bssid, bssid, CAPTURE_HOP_BSSID_LEN);
  s_hop_state.deadline_us = now + CAPTURE_HOP_LAB_HOLD_US;
cleanup:
  portEXIT_CRITICAL(&s_hop_lock);
}

// Caller serializes this task-context operation with hopper stop.
static void process_capture_action(void) {
  uint8_t bssid[CAPTURE_HOP_BSSID_LEN];
  uint8_t channel = 0;
  wifi_service_capture_action_cb_t action = NULL;
  portENTER_CRITICAL(&s_hop_lock);
  if (s_hop_state.is_capture && s_hop_state.has_action_pending) {
    action = s_capture_action;
    channel = s_hop_state.channel;
    memcpy(bssid, s_hop_state.bssid, sizeof(bssid));
    s_hop_state.has_action_pending = false;
  }
  portEXIT_CRITICAL(&s_hop_lock);
  if (action == NULL || channel == 0)
    return;
  esp_err_t err = action(bssid, channel);
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  s_capture_status.attempts++;
  if (err != ESP_OK)
    s_capture_status.failures++;
  s_hop_state.deadline_us = now + CAPTURE_HOP_LAB_HOLD_US;
  portEXIT_CRITICAL(&s_hop_lock);
  if (err == ESP_OK)
    ESP_LOGI(TAG, "Capture TX accepted on channel %u; holding for 15 seconds", channel);
  else
    ESP_LOGW(TAG, "Capture TX failed on channel %u: %s", channel, esp_err_to_name(err));
}

static void begin_hop(uint8_t channel) {
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  s_hop_state.has_ap_hold = false;
  s_hop_state.has_action_pending = false;
  s_hop_state.channel = channel;
  s_hop_state.started_us = now;
  s_hop_state.deadline_us =
      now + (s_hop_state.is_capture ? CAPTURE_HOP_EMPTY_MS : HOPPER_DELAY_MS) * CAPTURE_US_PER_MS;
  portEXIT_CRITICAL(&s_hop_lock);
}

static bool finish_hop(void) {
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_hop_lock);
  bool is_finished = now >= s_hop_state.deadline_us;
  if (is_finished)
    s_hop_state.channel = 0;
  portEXIT_CRITICAL(&s_hop_lock);
  return is_finished;
}

void wifi_service_start_channel_hopping(void) {
  if (s_hopper_task_handle != NULL) {
    ESP_LOGW(TAG, "Channel hopping already running");
    return;
  }

  if (s_hopper_action_mutex == NULL) {
    s_hopper_action_mutex = xSemaphoreCreateMutexStatic(&s_hopper_action_storage);
    if (s_hopper_action_mutex == NULL) {
      ESP_LOGE(TAG, "Failed to create hopper action mutex");
      return;
    }
  }

  if (xTaskCreatePinnedToCoreWithCaps(channel_hopper_task,
                                      "chan_hopper_srv",
                                      HOPPER_STACK_SIZE,
                                      NULL,
                                      SYS_PRIO_SERVICE_HI,
                                      &s_hopper_task_handle,
                                      SYS_CORE_MAIN,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    ESP_LOGE(TAG, "Failed to allocate channel hopper in PSRAM");
    return;
  }

  if (s_hopper_task_handle != NULL) {
    ESP_LOGI(TAG, "Channel hopping started");
  } else {
    ESP_LOGE(TAG, "Failed to start channel hopping task");
  }
}

void wifi_service_stop_channel_hopping(void) {
  if (s_hopper_action_mutex != NULL)
    xSemaphoreTake(s_hopper_action_mutex, portMAX_DELAY);
  wifi_service_set_capture_hopping(false);
  if (s_hopper_task_handle != NULL) {
    vTaskDeleteWithCaps(s_hopper_task_handle);
    s_hopper_task_handle = NULL;
  }

  if (s_hopper_action_mutex != NULL)
    xSemaphoreGive(s_hopper_action_mutex);
  ESP_LOGI(TAG, "Channel hopping stopped");
}

static void
event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
    wifi_event_ap_staconnected_t *event = (wifi_event_ap_staconnected_t *)event_data;
    ESP_LOGI(TAG, "Station connected to AP, MAC: " MACSTR, MAC2STR(event->mac));
    if (s_hotspot_queue_enabled) {
      uint8_t oldest_mac[AP_MAC_LEN] = {0};
      uint16_t oldest_aid = 0;
      if (record_hotspot_client(event->mac, event->aid, oldest_mac, &oldest_aid))
        evict_hotspot_client(oldest_mac, oldest_aid);
    }
  } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED) {
    const wifi_event_ap_stadisconnected_t *event = event_data;
    if (event != NULL)
      remove_hotspot_client(event->mac);
    ESP_LOGI(TAG, "Station disconnected from AP");
  } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
    const wifi_event_sta_disconnected_t *event = event_data;
    ESP_LOGI(TAG, "Disconnected from AP (reason=%u)", event != NULL ? (unsigned)event->reason : 0U);
    s_is_connected = false;
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_AP_STAIPASSIGNED) {
    ESP_LOGI(TAG, "IP assigned to station connected to AP");
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ESP_LOGI(TAG, "Got IP address, Wi-Fi connected");
    s_is_connected = true;
    queue_known_network();
  }
}

static void clear_hotspot_queue(void) {
  portENTER_CRITICAL(&s_hotspot_queue_lock);
  memset(s_hotspot_queue, 0, sizeof(s_hotspot_queue));
  s_hotspot_queue_count = 0;
  portEXIT_CRITICAL(&s_hotspot_queue_lock);
}

static bool record_hotspot_client(const uint8_t mac[AP_MAC_LEN],
                                  uint16_t aid,
                                  uint8_t oldest_mac[AP_MAC_LEN],
                                  uint16_t *out_oldest_aid) {
  if (mac == NULL || oldest_mac == NULL || out_oldest_aid == NULL || !s_hotspot_queue_enabled)
    return false;

  bool should_evict = false;
  portENTER_CRITICAL(&s_hotspot_queue_lock);
  for (size_t index = 0; index < AP_MAX_CLIENTS; index++) {
    if (s_hotspot_queue[index].is_used &&
        memcmp(s_hotspot_queue[index].mac, mac, AP_MAC_LEN) == 0) {
      portEXIT_CRITICAL(&s_hotspot_queue_lock);
      return false;
    }
  }

  size_t free_index = AP_MAX_CLIENTS;
  for (size_t index = 0; index < AP_MAX_CLIENTS; index++) {
    if (!s_hotspot_queue[index].is_used) {
      free_index = index;
      break;
    }
  }
  if (free_index == AP_MAX_CLIENTS) {
    portEXIT_CRITICAL(&s_hotspot_queue_lock);
    return false;
  }

  s_hotspot_queue[free_index].is_used = true;
  memcpy(s_hotspot_queue[free_index].mac, mac, AP_MAC_LEN);
  s_hotspot_queue[free_index].aid = aid;
  s_hotspot_queue[free_index].connected_at_us = esp_timer_get_time();
  s_hotspot_queue_count++;

  if (s_hotspot_queue_count > s_hotspot_queue_limit) {
    size_t oldest_index = AP_MAX_CLIENTS;
    for (size_t index = 0; index < AP_MAX_CLIENTS; index++) {
      if (!s_hotspot_queue[index].is_used || index == free_index)
        continue;
      if (oldest_index == AP_MAX_CLIENTS ||
          s_hotspot_queue[index].connected_at_us < s_hotspot_queue[oldest_index].connected_at_us)
        oldest_index = index;
    }
    if (oldest_index != AP_MAX_CLIENTS) {
      memcpy(oldest_mac, s_hotspot_queue[oldest_index].mac, AP_MAC_LEN);
      *out_oldest_aid = s_hotspot_queue[oldest_index].aid;
      memset(&s_hotspot_queue[oldest_index], 0, sizeof(s_hotspot_queue[oldest_index]));
      s_hotspot_queue_count--;
      should_evict = true;
    }
  }
  portEXIT_CRITICAL(&s_hotspot_queue_lock);
  return should_evict;
}

static void remove_hotspot_client(const uint8_t mac[AP_MAC_LEN]) {
  if (mac == NULL)
    return;
  portENTER_CRITICAL(&s_hotspot_queue_lock);
  for (size_t index = 0; index < AP_MAX_CLIENTS; index++) {
    if (s_hotspot_queue[index].is_used &&
        memcmp(s_hotspot_queue[index].mac, mac, AP_MAC_LEN) == 0) {
      memset(&s_hotspot_queue[index], 0, sizeof(s_hotspot_queue[index]));
      if (s_hotspot_queue_count > 0)
        s_hotspot_queue_count--;
      break;
    }
  }
  portEXIT_CRITICAL(&s_hotspot_queue_lock);
}

static void evict_hotspot_client(const uint8_t mac[AP_MAC_LEN], uint16_t aid) {
  if (aid == 0) {
    ESP_LOGW(TAG, "Cannot evict hotspot station without a valid association id");
    return;
  }
  esp_err_t error = esp_wifi_deauth_sta(aid);
  if (error == ESP_OK)
    ESP_LOGI(TAG, "Evicted oldest hotspot station: " MACSTR, MAC2STR(mac));
  else
    ESP_LOGW(TAG, "Failed to evict hotspot station: %s", esp_err_to_name(error));
}

static const uint8_t HOP_CHANNELS_2G[] = {1, 6, 11, 3, 9, 13, 2, 4, 5, 7, 8, 10, 12};
static const uint8_t HOP_CHANNELS_5G[] = {36, 40, 44, 48, 149, 153, 157, 161, 165};
static const uint8_t HOP_CHANNELS_DUAL[] = {1,   36, 6,   40, 11,  44, 3,   48, 9, 149, 13,
                                            153, 2,  157, 4,  161, 5,  165, 7,  8, 10,  12};
static const uint8_t CAPTURE_CHANNELS_5G[] = {
    36,  40,  44,  48,  52,  56,  60,  64,  100, 104, 108, 112, 116, 120,
    124, 128, 132, 136, 140, 144, 149, 153, 157, 161, 165, 169, 173, 177,
};
#define CAPTURE_CHANNELS_5G_COUNT (sizeof(CAPTURE_CHANNELS_5G) / sizeof(CAPTURE_CHANNELS_5G[0]))

esp_err_t wifi_service_capture_passive(const wifi_service_capture_config_t *config,
                                       wifi_promiscuous_cb_t rx_cb) {
  if (config == NULL || rx_cb == NULL || config->tick_cb == NULL || config->duration_ms == 0 ||
      config->band > CAPTURE_BAND_5G) {
    return ESP_ERR_INVALID_ARG;
  }
  if (s_mutex == NULL || xSemaphoreTake(s_mutex, 0) != pdTRUE) {
    return ESP_ERR_INVALID_STATE;
  }
  esp_err_t err = ESP_ERR_INVALID_STATE;
  wifi_mode_t previous_mode;
  wifi_band_mode_t previous_band;
  wifi_promiscuous_filter_t previous_filter;
  bool is_started = false;
  bool has_mode = false;
  bool has_filter = false;
  bool is_promiscuous = false;
  uint8_t channels[CAPTURE_CHANNEL_2G_MAX + CAPTURE_CHANNELS_5G_COUNT];
  size_t channel_count = 0;
  size_t index = 0;
  const char *stage = "ownership";
  if (s_is_active || s_is_connected || s_promiscuous_active || s_hopper_task_handle != NULL) {
    goto cleanup;
  }
  stage = "read mode";
  if ((err = esp_wifi_get_mode(&previous_mode)) != ESP_OK) {
    goto cleanup;
  }
  has_mode = true;
  stage = "read band";
  if ((err = esp_wifi_get_band_mode(&previous_band)) != ESP_OK) {
    goto cleanup;
  }
  stage = "read promiscuous state";
  if ((err = esp_wifi_get_promiscuous(&is_promiscuous)) != ESP_OK || is_promiscuous) {
    err = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  stage = "read filter";
  if ((err = esp_wifi_get_promiscuous_filter(&previous_filter)) != ESP_OK) {
    goto cleanup;
  }
  has_filter = true;
  wifi_country_t country;
  stage = "read country";
  if ((err = esp_wifi_get_country(&country)) != ESP_OK) {
    goto cleanup;
  }
  if (config->band != CAPTURE_BAND_5G) {
    for (size_t i = 0; i <= sizeof(HOP_CHANNELS_2G); i++) {
      uint8_t channel = i < sizeof(HOP_CHANNELS_2G) ? HOP_CHANNELS_2G[i] : CAPTURE_CHANNEL_2G_MAX;
      if (channel >= country.schan && (uint16_t)channel < (uint16_t)country.schan + country.nchan) {
        channels[channel_count++] = channel;
      }
    }
  }
  if (config->band != CAPTURE_BAND_2G) {
    for (size_t i = 0; i < CAPTURE_CHANNELS_5G_COUNT; i++) {
      if (country.policy != WIFI_COUNTRY_POLICY_MANUAL || country.wifi_5g_channel_mask == 0 ||
          (country.wifi_5g_channel_mask & (1u << (i + 1))) != 0) {
        channels[channel_count++] = CAPTURE_CHANNELS_5G[i];
      }
    }
  }
  stage = "set NULL mode";
  if ((err = esp_wifi_set_mode(WIFI_MODE_NULL)) != ESP_OK) {
    goto cleanup;
  }
  stage = "start driver";
  if ((err = esp_wifi_start()) != ESP_OK) {
    goto cleanup;
  }
  is_started = true;
  // Band selection requires a started driver, including NULL-mode captures.
  stage = "select band";
  if ((err = esp_wifi_set_band_mode(band_mode_from_selector(config->band))) != ESP_OK) {
    goto cleanup;
  }
  wifi_promiscuous_filter_t filter = {
      .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                     WIFI_PROMIS_FILTER_MASK_CTRL,
  };
  stage = "configure capture";
  if ((err = esp_wifi_set_promiscuous_filter(&filter)) != ESP_OK ||
      (err = esp_wifi_set_promiscuous_rx_cb(rx_cb)) != ESP_OK) {
    goto cleanup;
  }
  // Unsupported/regulatory-disallowed channels never consume a capture dwell.
  stage = "tune initial channel";
  for (; index < channel_count; index++) {
    if (esp_wifi_set_channel(channels[index], WIFI_SECOND_CHAN_NONE) == ESP_OK) {
      break;
    }
  }
  if (index == channel_count) {
    err = ESP_ERR_NOT_SUPPORTED;
    goto cleanup;
  }
  stage = "enable promiscuous mode";
  if ((err = esp_wifi_set_promiscuous(true)) != ESP_OK) {
    goto cleanup;
  }
  int64_t start_us = esp_timer_get_time();
  stage = "capture channels";
  while ((uint64_t)(esp_timer_get_time() - start_us) / CAPTURE_US_PER_MS < config->duration_ms) {
    vTaskDelay(pdMS_TO_TICKS(HOPPER_DELAY_MS));
    if (!config->tick_cb(config->ctx)) {
      break;
    }
    size_t attempts = 0;
    do {
      index = (index + 1) % channel_count;
      err = esp_wifi_set_channel(channels[index], WIFI_SECOND_CHAN_NONE);
      attempts++;
    } while (err != ESP_OK && attempts < channel_count);
    if (err != ESP_OK) {
      break;
    }
  }
cleanup:
  if (is_started) {
    esp_err_t cleanup_err = esp_wifi_set_promiscuous(false);
    if (err == ESP_OK) {
      err = cleanup_err;
    }
    cleanup_err = esp_wifi_set_promiscuous_rx_cb(NULL);
    if (err == ESP_OK) {
      err = cleanup_err;
    }
    cleanup_err = esp_wifi_set_band_mode(previous_band);
    if (err == ESP_OK && cleanup_err != ESP_OK) {
      stage = "restore band";
      err = cleanup_err;
    }
    cleanup_err = esp_wifi_stop();
    if (cleanup_err != ESP_OK) {
      // Keep NULL mode if stopping fails; restoring AP/STA could transmit.
      has_mode = false;
      s_is_active = true;
    }
    if (err == ESP_OK) {
      err = cleanup_err;
    }
  }
  if (has_filter) {
    esp_err_t cleanup_err = esp_wifi_set_promiscuous_filter(&previous_filter);
    if (err == ESP_OK) {
      err = cleanup_err;
    }
  }
  if (has_mode) {
    esp_err_t cleanup_err = esp_wifi_set_mode(previous_mode);
    if (err == ESP_OK) {
      err = cleanup_err;
    }
  }
  xSemaphoreGive(s_mutex);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Passive capture ended at %s: %s", stage, esp_err_to_name(err));
  }
  return err;
}

static void channel_hopper_task(void *pvParameters) {
  (void)pvParameters;
  size_t idx = 0;
  while (1) {
    const uint8_t *channels = HOP_CHANNELS_DUAL;
    size_t count = sizeof(HOP_CHANNELS_DUAL) / sizeof(HOP_CHANNELS_DUAL[0]);
    if (s_analysis_band == 1) {
      channels = HOP_CHANNELS_2G;
      count = sizeof(HOP_CHANNELS_2G) / sizeof(HOP_CHANNELS_2G[0]);
    } else if (s_analysis_band == 2) {
      channels = HOP_CHANNELS_5G;
      count = sizeof(HOP_CHANNELS_5G) / sizeof(HOP_CHANNELS_5G[0]);
    }
    if (idx >= count)
      idx = 0;
    idx = select_hop(channels, count, idx);
    esp_err_t err = esp_wifi_set_channel(channels[idx], WIFI_SECOND_CHAN_NONE);
    if (err != ESP_OK)
      ESP_LOGD(TAG, "Skip unsupported channel %u: %s", channels[idx], esp_err_to_name(err));
    begin_hop(err == ESP_OK ? channels[idx] : 0);
    idx++;
    if (idx >= count) {
      idx = 0;
    }
    do {
      vTaskDelay(pdMS_TO_TICKS(CAPTURE_HOP_POLL_MS));
      xSemaphoreTake(s_hopper_action_mutex, portMAX_DELAY);
      process_capture_action();
      xSemaphoreGive(s_hopper_action_mutex);
    } while (!finish_hop());
  }
}

static esp_err_t init_known_network_writer(void) {
  if (atomic_load(&s_known_network_queue) != NULL)
    return ESP_OK;
  bool is_expected = false;
  if (!atomic_compare_exchange_strong(&s_is_known_network_starting, &is_expected, true))
    return ESP_ERR_INVALID_STATE;
  if (atomic_load(&s_known_network_queue) != NULL) {
    atomic_store(&s_is_known_network_starting, false);
    return ESP_OK;
  }

  esp_err_t err = ESP_ERR_NO_MEM;
  QueueHandle_t queue = NULL;
  uint8_t *items = heap_caps_calloc(KNOWN_NETWORK_QUEUE_LENGTH,
                                    sizeof(wifi_service_known_network_t),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (items == NULL) {
    ESP_LOGE(TAG, "Failed to allocate known-network queue in PSRAM");
    goto cleanup;
  }
  queue = xQueueCreateStatic(KNOWN_NETWORK_QUEUE_LENGTH,
                             sizeof(wifi_service_known_network_t),
                             items,
                             &s_known_network_queue_storage);
  if (queue == NULL) {
    ESP_LOGE(TAG, "Failed to create known-network queue");
    goto cleanup;
  }
  // Flash writes require an internal stack; the idle writer blocks on its queue.
  if (xTaskCreatePinnedToCore(known_network_writer_task,
                              "wifi_save",
                              KNOWN_NETWORK_STACK_SIZE,
                              queue,
                              SYS_PRIO_BACKGROUND,
                              NULL,
                              SYS_CORE_MAIN) != pdPASS) {
    ESP_LOGE(TAG, "Failed to create known-network writer");
    goto cleanup;
  }
  // Retain the writer for this boot so radio stop/deinit can finish queued saves.
  atomic_store(&s_known_network_queue, queue);
  atomic_store(&s_is_known_network_starting, false);
  return ESP_OK;

cleanup:
  if (queue != NULL)
    vQueueDelete(queue);
  free(items);
  atomic_store(&s_is_known_network_starting, false);
  return err;
}

static void known_network_writer_task(void *arg) {
  QueueHandle_t queue = (QueueHandle_t)arg;
  wifi_service_known_network_t network;
  while (true) {
    if (xQueueReceive(queue, &network, portMAX_DELAY) == pdTRUE) {
      if (network.is_forget) {
        esp_err_t error = forget_known_network(network.ssid);
        atomic_store(&s_known_forget_error, error);
        atomic_store(&s_is_known_forget_pending, false);
        if (error == ESP_OK)
          ESP_LOGI(TAG, "Saved network removed");
        else
          ESP_LOGE(TAG, "Cannot remove saved network: %s", esp_err_to_name(error));
      } else {
        save_known_network(network.ssid, network.password);
      }
      memset(&network, 0, sizeof(network));
    }
  }
}

static void queue_known_network(void) {
  QueueHandle_t queue = atomic_load(&s_known_network_queue);
  if (queue == NULL) {
    ESP_LOGE(TAG, "Connected, but credential writer is unavailable");
    return;
  }
  wifi_config_t config;
  esp_err_t err = esp_wifi_get_config(WIFI_IF_STA, &config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Cannot snapshot connected credentials: %s", esp_err_to_name(err));
    return;
  }
  wifi_service_known_network_t network = {0};
  memcpy(network.ssid, config.sta.ssid, sizeof(config.sta.ssid));
  memcpy(network.password, config.sta.password, sizeof(config.sta.password));
  if (xQueueSend(queue, &network, 0) != pdTRUE) {
    ESP_LOGE(TAG, "Connected, but credential save queue is full");
  }
}

static void save_known_network(const char *ssid, const char *password) {
  if (ssid == NULL || ssid[0] == '\0' || password == NULL)
    return;
  if (!storage_assets_is_mounted() && storage_assets_init() != ESP_OK) {
    ESP_LOGE(TAG, "Known-network storage unavailable");
    return;
  }

  size_t size = 0;
  char *buffer = (char *)storage_assets_load_file(WIFI_KNOWN_NETWORKS_FILE, &size);
  if (buffer == NULL) {
    esp_err_t err = storage_assets_get_file_size(WIFI_KNOWN_NETWORKS_FILE, &size);
    if (err != ESP_ERR_NOT_FOUND && (err != ESP_OK || size > 0)) {
      ESP_LOGE(TAG, "Cannot load existing known networks");
      return;
    }
  }
  cJSON *root = buffer != NULL && size > 0 ? cJSON_Parse(buffer) : cJSON_CreateArray();
  free(buffer);
  cJSON *new_item = NULL;
  char *json_string = NULL;
  if (root == NULL || !cJSON_IsArray(root)) {
    ESP_LOGE(TAG, "Cannot read known networks");
    goto cleanup;
  }

  cJSON *item = NULL;
  cJSON_ArrayForEach(item, root) {
    cJSON *j_ssid = cJSON_GetObjectItemCaseSensitive(item, "ssid");
    if (!cJSON_IsString(j_ssid) || strcmp(j_ssid->valuestring, ssid) != 0)
      continue;
    cJSON *j_password = cJSON_GetObjectItemCaseSensitive(item, "password");
    if (cJSON_IsString(j_password) && strcmp(j_password->valuestring, password) == 0)
      goto cleanup;
    break;
  }

  new_item = cJSON_CreateObject();
  if (new_item == NULL || cJSON_AddStringToObject(new_item, "ssid", ssid) == NULL ||
      cJSON_AddStringToObject(new_item, "password", password) == NULL) {
    ESP_LOGE(TAG, "Failed to allocate known network");
    goto cleanup;
  }
  if (item != NULL) {
    if (!cJSON_ReplaceItemViaPointer(root, item, new_item)) {
      ESP_LOGE(TAG, "Failed to replace known network");
      goto cleanup;
    }
  } else if (!cJSON_AddItemToArray(root, new_item)) {
    ESP_LOGE(TAG, "Failed to append known network");
    goto cleanup;
  }
  new_item = NULL;
  json_string = cJSON_PrintUnformatted(root);
  if (json_string == NULL) {
    ESP_LOGE(TAG, "Failed to serialize known networks");
    goto cleanup;
  }
  esp_err_t err = storage_assets_write_file(WIFI_KNOWN_NETWORKS_FILE, json_string);
  if (err == ESP_OK)
    ESP_LOGI(TAG, "Known network saved: %s", ssid);
  else
    ESP_LOGE(TAG, "Failed to save known network: %s", esp_err_to_name(err));

cleanup:
  free(json_string);
  cJSON_Delete(new_item);
  cJSON_Delete(root);
}

static esp_err_t
read_known_networks(uint16_t offset,
                    char out_ssids[WIFI_SERVICE_SAVED_PAGE_SIZE][WIFI_SERVICE_SAVED_SSID_BYTES],
                    uint8_t *out_count,
                    bool *out_more,
                    const char *forget) {
  if (out_ssids == NULL || out_count == NULL || out_more == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_count = 0;
  *out_more = false;
  memset(out_ssids, 0, WIFI_SERVICE_SAVED_PAGE_SIZE * WIFI_SERVICE_SAVED_SSID_BYTES);
  if (!storage_assets_is_mounted())
    return ESP_ERR_INVALID_STATE;
  size_t size = 0;
  esp_err_t error = storage_assets_get_file_size(WIFI_KNOWN_NETWORKS_FILE, &size);
  if (error == ESP_ERR_NOT_FOUND || (error == ESP_OK && size == 0))
    return ESP_OK;
  if (error != ESP_OK)
    return error;
  if (size > KNOWN_NETWORK_LIST_MAX_BYTES)
    return ESP_ERR_INVALID_SIZE;
  char *buffer = heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot read saved network names");
    return ESP_ERR_NO_MEM;
  }
  size_t read_size = 0;
  error = storage_assets_read_file(WIFI_KNOWN_NETWORKS_FILE, (uint8_t *)buffer, size, &read_size);
  if (error != ESP_OK || read_size != size) {
    free(buffer);
    return error != ESP_OK ? error : ESP_FAIL;
  }
  buffer[size] = '\0';
  if (!hb_muse_wifi_json_shallow((const uint8_t *)buffer, size)) {
    free(buffer);
    return ESP_FAIL;
  }
  char *cursor = buffer;
  uint32_t index = 0;
  bool needs_entry = false;
  while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r' || *cursor == '\t')
    ++cursor;
  if (*cursor++ != '[') {
    free(buffer);
    return ESP_FAIL;
  }
  char *output = buffer + 1;
  bool kept = false;
  bool removed = false;
  error = ESP_FAIL;
  while (*cursor != '\0') {
    while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r' || *cursor == '\t')
      ++cursor;
    if (*cursor == ']') {
      if (needs_entry)
        break;
      ++cursor;
      while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r' || *cursor == '\t')
        ++cursor;
      error = *cursor == '\0' ? ESP_OK : ESP_FAIL;
      break;
    }
    if (*cursor != '{')
      break;
    char *begin = cursor++;
    bool quoted = false;
    bool escaped = false;
    while (*cursor != '\0') {
      char value = *cursor++;
      if (quoted) {
        if (escaped)
          escaped = false;
        else if (value == '\\')
          escaped = true;
        else if (value == '"')
          quoted = false;
      } else if (value == '"') {
        quoted = true;
      } else if (value == '}') {
        break;
      }
    }
    if ((size_t)(cursor - begin) > KNOWN_NETWORK_LIST_ENTRY_BYTES)
      break;
    char saved = *cursor;
    *cursor = '\0';
    cJSON *entry = cJSON_Parse(begin);
    *cursor = saved;
    if (!cJSON_IsObject(entry)) {
      cJSON_Delete(entry);
      break;
    }
    cJSON *ssid = cJSON_GetObjectItemCaseSensitive(entry, "ssid");
    if (forget != NULL) {
      if (cJSON_IsString(ssid) && strcmp(ssid->valuestring, forget) == 0) {
        removed = true;
      } else {
        if (kept)
          *output++ = ',';
        size_t entry_size = (size_t)(cursor - begin);
        memmove(output, begin, entry_size);
        output += entry_size;
        kept = true;
      }
    }
    if (cJSON_IsString(ssid) && ssid->valuestring[0] != '\0') {
      size_t length = strnlen(ssid->valuestring, WIFI_SERVICE_SAVED_SSID_BYTES);
      if (length < WIFI_SERVICE_SAVED_SSID_BYTES && index++ >= offset) {
        if (*out_count < WIFI_SERVICE_SAVED_PAGE_SIZE)
          memcpy(out_ssids[(*out_count)++], ssid->valuestring, length);
        else
          *out_more = true;
      }
    }
    cJSON_Delete(entry);
    while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r' || *cursor == '\t')
      ++cursor;
    needs_entry = *cursor == ',';
    if (needs_entry)
      ++cursor;
    else if (*cursor != ']')
      break;
  }
  if (error == ESP_OK && forget != NULL && removed) {
    buffer[0] = '[';
    *output++ = ']';
    *output = '\0';
    error = storage_assets_write_file(WIFI_KNOWN_NETWORKS_FILE, buffer);
  }
  free(buffer);
  if (error != ESP_OK) {
    *out_count = 0;
    *out_more = false;
    memset(out_ssids, 0, WIFI_SERVICE_SAVED_PAGE_SIZE * WIFI_SERVICE_SAVED_SSID_BYTES);
  }
  return error;
}

esp_err_t wifi_service_list_known_networks(
    uint16_t offset,
    char out_ssids[WIFI_SERVICE_SAVED_PAGE_SIZE][WIFI_SERVICE_SAVED_SSID_BYTES],
    uint8_t *out_count,
    bool *out_more) {
  return read_known_networks(offset, out_ssids, out_count, out_more, NULL);
}

static esp_err_t forget_known_network(const char *ssid) {
  char names[WIFI_SERVICE_SAVED_PAGE_SIZE][WIFI_SERVICE_SAVED_SSID_BYTES];
  uint8_t count;
  bool more;
  return read_known_networks(0, names, &count, &more, ssid);
}

esp_err_t wifi_service_forget_known_network(const char *ssid, uint32_t *out_ticket) {
  if (ssid == NULL || out_ticket == NULL || ssid[0] == '\0' ||
      strnlen(ssid, WIFI_SERVICE_SAVED_SSID_BYTES) >= WIFI_SERVICE_SAVED_SSID_BYTES)
    return ESP_ERR_INVALID_ARG;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_is_known_forget_pending, &expected, true))
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = init_known_network_writer();
  if (error != ESP_OK) {
    atomic_store(&s_is_known_forget_pending, false);
    return error;
  }
  wifi_service_known_network_t network = {.is_forget = true};
  memcpy(network.ssid, ssid, strlen(ssid));
  uint32_t ticket = atomic_fetch_add(&s_known_forget_ticket, 1) + 1;
  if (ticket == 0)
    ticket = atomic_fetch_add(&s_known_forget_ticket, 1) + 1;
  atomic_store(&s_known_forget_error, ESP_OK);
  if (xQueueSend(atomic_load(&s_known_network_queue), &network, 0) != pdTRUE) {
    atomic_store(&s_known_forget_error, ESP_ERR_NO_MEM);
    atomic_store(&s_is_known_forget_pending, false);
    return ESP_ERR_NO_MEM;
  }
  *out_ticket = ticket;
  return ESP_OK;
}

esp_err_t
wifi_service_known_forget_status(uint32_t ticket, bool *out_pending, esp_err_t *out_error) {
  if (ticket == 0 || out_pending == NULL || out_error == NULL)
    return ESP_ERR_INVALID_ARG;
  if (ticket != atomic_load(&s_known_forget_ticket))
    return ESP_ERR_NOT_FOUND;
  *out_pending = atomic_load(&s_is_known_forget_pending);
  *out_error = atomic_load(&s_known_forget_error);
  return ticket == atomic_load(&s_known_forget_ticket) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static bool get_known_network_password(const char *ssid, char *out_password, size_t buffer_size) {
  if (ssid == NULL || out_password == NULL || buffer_size == 0) {
    return false;
  }

  if (!storage_assets_is_mounted()) {
    storage_assets_init();
  }

  size_t size = 0;
  char *buffer = (char *)storage_assets_load_file(WIFI_KNOWN_NETWORKS_FILE, &size);
  if (buffer == NULL) {
    return false;
  }

  cJSON *root = cJSON_Parse(buffer);
  free(buffer);

  if (root == NULL || !cJSON_IsArray(root)) {
    if (root != NULL) {
      cJSON_Delete(root);
    }
    return false;
  }

  bool is_found = false;
  cJSON *item = NULL;
  cJSON_ArrayForEach(item, root) {
    cJSON *j_ssid = cJSON_GetObjectItem(item, "ssid");
    if (cJSON_IsString(j_ssid) && strcmp(j_ssid->valuestring, ssid) == 0) {
      cJSON *j_pass = cJSON_GetObjectItem(item, "password");
      if (cJSON_IsString(j_pass) && strlen(j_pass->valuestring) < buffer_size) {
        strncpy(out_password, j_pass->valuestring, buffer_size - 1);
        out_password[buffer_size - 1] = '\0';
        is_found = true;
      }
      break;
    }
  }

  cJSON_Delete(root);
  return is_found;
}

static void load_ap_config(
    char *out_ssid, char *out_passwd, uint8_t *out_max_conn, char *out_ip_addr, bool *out_enabled) {
  if (!storage_assets_is_mounted()) {
    storage_assets_init();
  }

  size_t size = 0;
  char *buffer = (char *)storage_assets_load_file(WIFI_AP_CONFIG_FILE, &size);

  if (buffer != NULL) {
    cJSON *root = cJSON_Parse(buffer);
    if (root != NULL) {
      cJSON *j_ssid = cJSON_GetObjectItem(root, "ssid");
      cJSON *j_pass = cJSON_GetObjectItem(root, "password");
      cJSON *j_conn = cJSON_GetObjectItem(root, "max_conn");
      cJSON *j_ip = cJSON_GetObjectItem(root, "ip_addr");
      cJSON *j_enabled = cJSON_GetObjectItem(root, "enabled");

      if (cJSON_IsString(j_ssid) && strlen(j_ssid->valuestring) > 0) {
        strncpy(out_ssid, j_ssid->valuestring, SSID_MAX_LEN);
        out_ssid[SSID_MAX_LEN] = '\0';
      }
      if (cJSON_IsString(j_pass)) {
        strncpy(out_passwd, j_pass->valuestring, PASSWORD_MAX_LEN - 1);
        out_passwd[PASSWORD_MAX_LEN - 1] = '\0';
      }
      if (cJSON_IsNumber(j_conn)) {
        *out_max_conn = (uint8_t)j_conn->valueint;
      }
      if (cJSON_IsString(j_ip) && strlen(j_ip->valuestring) > 0) {
        strncpy(out_ip_addr, j_ip->valuestring, IP_ADDR_MAX_LEN - 1);
        out_ip_addr[IP_ADDR_MAX_LEN - 1] = '\0';
      }
      if (cJSON_IsBool(j_enabled)) {
        *out_enabled = cJSON_IsTrue(j_enabled);
      }

      cJSON_Delete(root);
      ESP_LOGI(TAG, "Configuration loaded from asset storage");
    }
    free(buffer);
  } else {
    ESP_LOGW(TAG, "Config file not found, using defaults");
  }
}

static void get_config_defaults(char *out_ssid,
                                char *out_password,
                                uint8_t *out_max_conn,
                                char *out_ip_addr,
                                bool *out_enabled) {
  strncpy(out_ssid, "Darth Maul", SSID_MAX_LEN);
  strncpy(out_password, "MyPassword123", PASSWORD_MAX_LEN);
  *out_max_conn = DEFAULT_MAX_CONN;
  strncpy(out_ip_addr, "172.0.0.1", IP_ADDR_MAX_LEN);
  *out_enabled = true;

  load_ap_config(out_ssid, out_password, out_max_conn, out_ip_addr, out_enabled);
}

#include "hb_muse_wifi_guard.inc"
#include "hb_muse_wifi_scan.inc"

#define WARD_HOME_DWELL_MS    50U
#define WARD_PASSIVE_DWELL_MS 120U
esp_err_t wifi_service_ward_scan(uint8_t band,
                                 wifi_ap_record_t *records,
                                 uint16_t *out_count,
                                 uint16_t *out_total) {
  bool keep_connection = (band & SPI_WARD_SCAN_CONNECTED) != 0;
  band &= ~SPI_WARD_SCAN_CONNECTED;
  if (records == NULL || out_count == NULL || out_total == NULL || band > 2)
    return ESP_ERR_INVALID_ARG;
  *out_count = *out_total = 0;
  if (s_mutex == NULL || xSemaphoreTake(s_mutex, 0) != pdTRUE)
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = ESP_ERR_INVALID_STATE;
  wifi_mode_t previous = WIFI_MODE_NULL;
  bool has_mode = false, is_started = false, is_borrowed = false;
  if (s_promiscuous_active || s_hopper_task_handle != NULL || s_companion_ap_lease)
    goto cleanup;
  err = esp_wifi_get_mode(&previous);
  if (err != ESP_OK)
    goto cleanup;
  is_borrowed =
      keep_connection && s_is_active && (previous == WIFI_MODE_STA || previous == WIFI_MODE_APSTA);
  if (is_borrowed) {
    wifi_band_mode_t mode;
    err = esp_wifi_get_band_mode(&mode);
    if (err != ESP_OK)
      goto cleanup;
    if (mode != band_mode_from_selector(band)) {
      err = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
  } else {
    if (s_is_active || s_is_connected) {
      err = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    has_mode = true;
    if ((err = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK)
      goto cleanup;
    if ((err = esp_wifi_start()) != ESP_OK)
      goto cleanup;
    is_started = true;
    if ((err = esp_wifi_set_band_mode(band_mode_from_selector(band))) != ESP_OK)
      goto cleanup;
  }
  if ((err = esp_wifi_clear_ap_list()) != ESP_OK)
    goto cleanup;
  wifi_scan_config_t config = {.show_hidden = true,
                               .scan_type = WIFI_SCAN_TYPE_PASSIVE,
                               .scan_time.passive = SCAN_ACTIVE_MAX_MS};
  if (is_borrowed) {
    config.home_chan_dwell_time = WARD_HOME_DWELL_MS;
    config.scan_time.passive = WARD_PASSIVE_DWELL_MS;
  }
  if ((err = esp_wifi_scan_start(&config, true)) != ESP_OK)
    goto cleanup;
  if ((err = esp_wifi_scan_get_ap_num(out_total)) != ESP_OK)
    goto cleanup;
  *out_count = SPI_WARD_MAX_RECORDS;
  err = esp_wifi_scan_get_ap_records(out_count, records);
cleanup:
  if (is_borrowed)
    (void)esp_wifi_clear_ap_list();
  if (is_started) {
    (void)esp_wifi_clear_ap_list();
    esp_err_t stopped = esp_wifi_stop();
    if (stopped != ESP_OK) {
      err = stopped;
      has_mode = false;
      s_is_active = true;
    }
  }
  if (has_mode) {
    esp_err_t restored = esp_wifi_set_mode(previous);
    if (err == ESP_OK)
      err = restored;
  }
  if (err != ESP_OK)
    *out_count = 0;
  xSemaphoreGive(s_mutex);
  return err;
}

static esp_err_t configure_radio(void) {
  wifi_bandwidths_t bandwidths = {.ghz_2g = WIFI_BW20, .ghz_5g = WIFI_BW20};
  wifi_protocols_t protocols = {
      .ghz_2g = WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_11AX,
      .ghz_5g = WIFI_PROTOCOL_11A | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_11AC | WIFI_PROTOCOL_11AX,
  };
  const wifi_interface_t interfaces[] = {WIFI_IF_STA, WIFI_IF_AP};
  for (size_t i = 0; i < sizeof(interfaces) / sizeof(interfaces[0]); ++i) {
    // Set 20 MHz first so a retained HT40 setting cannot downgrade the AX protocols at start.
    esp_err_t err = esp_wifi_set_bandwidths(interfaces[i], &bandwidths);
    if (err == ESP_OK)
      err = esp_wifi_set_protocols(interfaces[i], &protocols);
    if (err != ESP_OK) {
      ESP_LOGE(
          TAG, "Wi-Fi interface %d configuration failed: %s", interfaces[i], esp_err_to_name(err));
      return err;
    }
  }
  return ESP_OK;
}

static esp_err_t start_radio(void) {
  esp_err_t err = esp_wifi_start();
  if (err != ESP_OK)
    return err;
  err = esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Dual-band configuration failed: %s", esp_err_to_name(err));
    esp_err_t stop_err = esp_wifi_stop();
    s_is_active = stop_err != ESP_OK;
    if (stop_err == ESP_OK)
      s_is_connected = false;
    else
      ESP_LOGE(TAG, "Wi-Fi startup cleanup failed: %s", esp_err_to_name(stop_err));
  } else {
    log_radio_diagnostics();
  }
  return err;
}

bool wifi_service_node_reserved(void) {
  return atomic_load(&s_node_lease);
}
esp_err_t wifi_service_node_begin(void) {
  if (!s_mutex || xSemaphoreTake(s_mutex, 0) != pdTRUE)
    return ESP_ERR_INVALID_STATE;
  if (s_is_active || s_is_connected || s_promiscuous_active || s_hopper_task_handle ||
      s_companion_ap_lease || atomic_load(&s_node_lease) || ethernet_router_is_active()) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  esp_err_t error = esp_wifi_get_mode(&s_node_previous);
  if (error != ESP_OK) {
    xSemaphoreGive(s_mutex);
    return error;
  }
  atomic_store(&s_node_lease, true);
  s_node_started = false;
  error = esp_wifi_set_mode(WIFI_MODE_STA);
  if (error == ESP_OK) {
    error = esp_wifi_start();
    s_node_started = error == ESP_OK;
    s_is_active = s_node_started;
  }
  if (error == ESP_OK)
    error = esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);
  if (error == ESP_OK)
    error = esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);
  /* Failed startup retains the lease until node_end confirms cleanup. */
  return error;
}
esp_err_t wifi_service_node_end(void) {
  if (!atomic_load(&s_node_lease))
    return ESP_OK;
  if (s_node_started) {
    esp_err_t error = esp_wifi_stop();
    if (error != ESP_OK)
      return error;
    s_node_started = false;
    s_is_active = false;
  }
  esp_err_t error = esp_wifi_set_mode(s_node_previous);
  if (error != ESP_OK)
    return error;
  atomic_store(&s_node_lease, false);
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

static void log_radio_diagnostics(void) {
  wifi_country_t country = {0};
  wifi_mode_t mode = WIFI_MODE_NULL;
  wifi_band_mode_t band = WIFI_BAND_MODE_AUTO;
  uint8_t primary = 0;
  wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
  esp_err_t country_error = esp_wifi_get_country(&country);
  esp_err_t mode_error = esp_wifi_get_mode(&mode);
  esp_err_t band_error = esp_wifi_get_band_mode(&band);
  esp_err_t channel_error = esp_wifi_get_channel(&primary, &secondary);

  ESP_LOGI(TAG,
           "RADIO_DIAG mode=%d(%s) band=%d(%s) channel=%u/%d(%s)",
           mode_error == ESP_OK ? (int)mode : RADIO_DIAG_UNAVAILABLE,
           esp_err_to_name(mode_error),
           band_error == ESP_OK ? (int)band : RADIO_DIAG_UNAVAILABLE,
           esp_err_to_name(band_error),
           channel_error == ESP_OK ? primary : 0,
           channel_error == ESP_OK ? (int)secondary : RADIO_DIAG_UNAVAILABLE,
           esp_err_to_name(channel_error));
  if (country_error == ESP_OK) {
    ESP_LOGI(TAG,
             "RADIO_DIAG country=%.*s policy=%d schan=%u nchan=%u mask=0x%08lx",
             (int)sizeof(country.cc),
             country.cc,
             (int)country.policy,
             country.schan,
             country.nchan,
             (unsigned long)country.wifi_5g_channel_mask);
  } else {
    ESP_LOGW(TAG, "RADIO_DIAG country unavailable: %s", esp_err_to_name(country_error));
  }
}

static void region_from_country(const wifi_country_t *country, wifi_region_state_t *out_state) {
  *out_state = (wifi_region_state_t){
      .first_channel = country->schan,
      .channel_count = country->nchan,
      .is_auto = country->policy == WIFI_COUNTRY_POLICY_AUTO,
      .channel_mask = country->wifi_5g_channel_mask,
  };
  memcpy(out_state->code, country->cc, WIFI_REGION_CODE_BYTES);
}
