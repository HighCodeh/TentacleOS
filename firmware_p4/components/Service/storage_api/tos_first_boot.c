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

#include "tos_first_boot.h"
#include "tos_config.h"
#include "tos_storage_paths.h"
#include "tos_flash_paths.h"
#include "storage_init.h"
#include "storage_impl.h"
#include "storage_mkdir.h"
#include "cJSON.h"
#include "esp_log.h"
#include "led_control.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

static const char *TAG = "TOS_FIRST_BOOT";

#define THEME_CONF_BUF_SIZE   512
#define COPY_BUF_SIZE         512
#define PATH_CHECK_ATTEMPTS   3U
#define PATH_CHECK_DELAY_MS   300U
#define CONFIG_TEMP_PATH_SIZE 256

static const char *const FIRST_BOOT_DIRS[] = {
    // Protocol roots
    TOS_PATH_NFC,
    TOS_PATH_RFID,
    TOS_PATH_SUBGHZ,
    TOS_PATH_IR,
    TOS_PATH_WIFI,
    TOS_PATH_BLE,
    TOS_PATH_LORA,
    TOS_PATH_BADUSB,

    // Protocol assets
    TOS_PATH_NFC_ASSETS,
    TOS_PATH_NFC_DICT,
    TOS_PATH_RFID_ASSETS,
    TOS_PATH_SUBGHZ_ASSETS,
    TOS_PATH_IR_ASSETS,
    TOS_PATH_WIFI_ASSETS,
    TOS_PATH_BLE_ASSETS,
    TOS_PATH_LORA_ASSETS,
    TOS_PATH_BADUSB_ASSETS,

    // WiFi loot
    TOS_PATH_WIFI_LOOT,
    TOS_PATH_WIFI_LOOT_HS,
    TOS_PATH_WIFI_LOOT_PCAPS,
    TOS_PATH_WIFI_LOOT_DEAUTH,

    // BLE & LoRa loot
    TOS_PATH_BLE_LOOT,
    TOS_PATH_LORA_LOOT,

    // LoRa messages
    TOS_PATH_LORA_MSGS,

    // Captive portal
    TOS_PATH_CAPTIVE,
    TOS_PATH_CAPTIVE_TMPL,

    // Config
    TOS_PATH_CONFIG_DIR,

    // System
    TOS_PATH_THEMES,
    TOS_PATH_RINGTONES,
    TOS_PATH_APPS,
    TOS_PATH_APPS_DATA,
    TOS_PATH_SCRIPTS,
    TOS_PATH_LOGS,
    TOS_PATH_BACKUP,
    TOS_PATH_CACHE,
    TOS_PATH_UPDATE,

    NULL};

static esp_err_t check_path(const char *path) {
  bool has_io_error = false;
  int last_error = 0;
  for (unsigned attempt = 0; attempt < PATH_CHECK_ATTEMPTS; ++attempt) {
    struct stat st;
    if (stat(path, &st) == 0)
      return ESP_OK;
    last_error = errno;
    if (last_error != ENOENT)
      has_io_error = true;
    if (attempt + 1 < PATH_CHECK_ATTEMPTS)
      vTaskDelay(pdMS_TO_TICKS(PATH_CHECK_DELAY_MS));
  }
  if (has_io_error) {
    ESP_LOGE(
        TAG, "Cannot verify %s after retries (last errno=%d); preserving files", path, last_error);
    led_signal_error();
    return ESP_FAIL;
  }
  return ESP_ERR_NOT_FOUND;
}

static esp_err_t config_is_missing(const char *path) {
  esp_err_t result = check_path(path);
  if (result != ESP_ERR_NOT_FOUND)
    return result;
  // A completed atomic-write temporary file belongs to the config loader's recovery path.
  char temporary[CONFIG_TEMP_PATH_SIZE];
  int length = snprintf(temporary, sizeof(temporary), "%s.tmp", path);
  if (length < 0 || (size_t)length >= sizeof(temporary))
    return ESP_FAIL;
  return check_path(temporary);
}

static void mark_setup_done(void) {
  FILE *f = fopen(TOS_PATH_SETUP_MARKER, "w");
  if (f) {
    fclose(f);
    ESP_LOGI(TAG, "Marker created: %s", TOS_PATH_SETUP_MARKER);
  } else {
    ESP_LOGW(TAG, "Failed to create marker: %s", TOS_PATH_SETUP_MARKER);
  }
}

// Default protocol colors applied to every migrated theme
static const char *DEFAULT_PROTOCOL_COLORS = "[protocol_colors]\n"
                                             "nfc    = 0x3498DB\n"
                                             "wifi   = 0x9B59B6\n"
                                             "ble    = 0x1ABC9C\n"
                                             "subghz = 0x2ECC71\n"
                                             "rfid   = 0xE67E22\n"
                                             "ir     = 0xE74C3C\n"
                                             "lora   = 0xF1C40F\n";

static const char *COLOR_KEYS[] = {"bg_primary",
                                   "bg_secondary",
                                   "bg_item_top",
                                   "bg_item_bot",
                                   "border_accent",
                                   "border_interface",
                                   "border_inactive",
                                   "text_main",
                                   "screen_base",
                                   NULL};

static char *read_file_to_str(const char *path) {
  FILE *f = fopen(path, "r");
  if (f == NULL)
    return NULL;

  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);

  if (size <= 0) {
    fclose(f);
    return NULL;
  }

  char *buf = malloc(size + 1);
  if (buf == NULL) {
    fclose(f);
    return NULL;
  }

  fread(buf, 1, size, f);
  buf[size] = '\0';
  fclose(f);
  return buf;
}

static void migrate_themes_to_sd(void) {
  // Only migrate if default theme doesn't exist yet
  if (check_path(TOS_PATH_THEMES "/default/theme.conf") != ESP_ERR_NOT_FOUND) {
    return;
  }

  char *json_str = read_file_to_str(FLASH_CONFIG_THEMES);
  if (json_str == NULL) {
    ESP_LOGW(TAG, "Cannot read %s for theme migration", FLASH_CONFIG_THEMES);
    return;
  }

  cJSON *root = cJSON_Parse(json_str);
  free(json_str);
  if (root == NULL) {
    ESP_LOGE(TAG, "Failed to parse themes JSON");
    return;
  }

  int count = 0;
  cJSON *theme = NULL;
  cJSON_ArrayForEach(theme, root) {
    const char *name = theme->string;
    if (name == NULL)
      continue;

    // Create theme dir
    char dir[96];
    snprintf(dir, sizeof(dir), TOS_PATH_THEMES "/%s", name);
    storage_mkdir_recursive(dir);

    // Build theme.conf content
    char conf[THEME_CONF_BUF_SIZE];
    int off = 0;

    // [meta]
    off += snprintf(conf + off,
                    sizeof(conf) - off,
                    "[meta]\nname    = %s\nauthor  = High Code\nversion = 1.0.0\n\n",
                    name);

    // [colors]
    off += snprintf(conf + off, sizeof(conf) - off, "[colors]\n");
    for (int i = 0; COLOR_KEYS[i]; i++) {
      cJSON *v = cJSON_GetObjectItem(theme, COLOR_KEYS[i]);
      if (cJSON_IsString(v) && v->valuestring) {
        off +=
            snprintf(conf + off, sizeof(conf) - off, "%-16s = %s\n", COLOR_KEYS[i], v->valuestring);
      }
    }

    // [protocol_colors] — defaults
    off += snprintf(conf + off, sizeof(conf) - off, "\n%s", DEFAULT_PROTOCOL_COLORS);

    // Write file
    char filepath[128];
    snprintf(filepath, sizeof(filepath), "%s/theme.conf", dir);
    if (check_path(filepath) != ESP_ERR_NOT_FOUND)
      continue;
    FILE *f = fopen(filepath, "w");
    if (f) {
      fputs(conf, f);
      fclose(f);
      count++;
    }
  }

  cJSON_Delete(root);
  ESP_LOGI(TAG, "Migrated %d themes to SD", count);
}

// Assets to copy from flash → SD on first boot (never overwrite)
typedef struct {
  const char *src; // flash path (/assets/...)
  const char *dst; // SD path (/sdcard/...)
} asset_copy_t;

static const asset_copy_t FIRST_BOOT_ASSETS[] = {
    // Captive portal HTML templates
    {FLASH_CAPTIVE_TEMPLATES "/evil_twin_index.html",
     TOS_PATH_CAPTIVE_TMPL "/evil_twin_index.html"},
    {FLASH_CAPTIVE_TEMPLATES "/evil_twin_thank_you.html",
     TOS_PATH_CAPTIVE_TMPL "/evil_twin_thank_you.html"},

    // Captive portal passwords
    {FLASH_MOUNT "/storage/captive_portal/passwords.json", TOS_PATH_CAPTIVE "/passwords.json"},

    // BadUSB example scripts
    {FLASH_STORAGE_BADUSB "/rickroll.txt", TOS_PATH_BADUSB_ASSETS "/rickroll.txt"},

    // Large optional resources live primarily on the microSD. The flash copy
    // remains a factory/fallback source so a blank card can self-provision.
    {FLASH_MOUNT "/storage/ghost_cyberpunk_boot.mp3",
     TOS_PATH_RINGTONES "/ghost_cyberpunk_boot.mp3"},
    {FLASH_MOUNT "/ir/ac.ir", TOS_PATH_IR_ASSETS "/ac.ir"},
    {FLASH_MOUNT "/ir/audio.ir", TOS_PATH_IR_ASSETS "/audio.ir"},
    {FLASH_MOUNT "/ir/tv.ir", TOS_PATH_IR_ASSETS "/tv.ir"},

    {FLASH_NFC_DICT "/mf_classic_default.dic", TOS_PATH_NFC_DICT "/mf_classic_default.dic"},
    {FLASH_NFC_DICT "/mf_classic_user.dic", TOS_PATH_NFC_DICT "/mf_classic_user.dic"},
    {FLASH_NFC_DICT "/mf_ulc_default.dic", TOS_PATH_NFC_DICT "/mf_ulc_default.dic"},

    {NULL, NULL}};

static esp_err_t copy_file_cross_fs(const char *src, const char *dst) {
  FILE *fin = fopen(src, "r");
  if (fin == NULL)
    return ESP_ERR_NOT_FOUND;

  FILE *fout = fopen(dst, "w");
  if (fout == NULL) {
    fclose(fin);
    return ESP_FAIL;
  }

  char buf[COPY_BUF_SIZE];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), fin)) > 0) {
    if (fwrite(buf, 1, n, fout) != n) {
      fclose(fin);
      fclose(fout);
      return ESP_FAIL;
    }
  }

  fclose(fin);
  fclose(fout);
  return ESP_OK;
}

static void copy_flash_assets_to_sd(void) {
  int copied = 0, skipped = 0;

  for (int i = 0; FIRST_BOOT_ASSETS[i].src != NULL; i++) {
    // Never overwrite existing user files
    if (check_path(FIRST_BOOT_ASSETS[i].dst) != ESP_ERR_NOT_FOUND) {
      continue;
    }

    esp_err_t ret = copy_file_cross_fs(FIRST_BOOT_ASSETS[i].src, FIRST_BOOT_ASSETS[i].dst);
    if (ret == ESP_OK) {
      copied++;
    } else if (ret == ESP_ERR_NOT_FOUND) {
      skipped++; // source doesn't exist in flash yet
    } else {
      ESP_LOGW(
          TAG, "Asset copy failed: %s -> %s", FIRST_BOOT_ASSETS[i].src, FIRST_BOOT_ASSETS[i].dst);
    }
  }

  if (copied > 0) {
    ESP_LOGI(TAG, "Copied %d flash assets to SD (%d sources not found)", copied, skipped);
  }
}

esp_err_t tos_first_boot_setup(void) {
  if (!storage_is_mounted()) {
    ESP_LOGW(TAG, "Storage not mounted, skipping first boot setup");
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t marker_state = check_path(TOS_PATH_SETUP_MARKER);
  if (marker_state != ESP_OK && marker_state != ESP_ERR_NOT_FOUND)
    return marker_state;

  // Always reconcile the directory tree.  Older cards may already carry the
  // setup marker but not directories introduced by a newer firmware release.
  int created = 0;
  int failed = 0;
  for (int i = 0; FIRST_BOOT_DIRS[i] != NULL; i++) {
    esp_err_t ret = storage_mkdir_recursive(FIRST_BOOT_DIRS[i]);
    if (ret == ESP_OK) {
      created++;
    } else {
      ESP_LOGW(TAG, "Failed to create: %s (%s)", FIRST_BOOT_DIRS[i], esp_err_to_name(ret));
      failed++;
    }
  }

  if (failed != 0)
    return ESP_FAIL;

  if (marker_state == ESP_OK) {
    // Firmware updates can add new SD-first resources after .setup_done was
    // created. Re-run the idempotent, never-overwrite copy list every boot.
    copy_flash_assets_to_sd();
    ESP_LOGI(TAG, "Setup already done; directory tree and SD-first assets checked");
    return (failed == 0) ? ESP_OK : ESP_FAIL;
  }

  ESP_LOGI(TAG, "First boot detected — creating folder structure");

  ESP_LOGI(TAG, "Folders: %d created, %d failed", created, failed);

  // Create default .conf files on SD if they don't exist
  const char *confs[] = {"screen", "wifi", "ble", "lora", "system", "led"};
  const char *paths[] = {TOS_PATH_CONFIG_SCREEN,
                         TOS_PATH_CONFIG_WIFI,
                         TOS_PATH_CONFIG_BLE,
                         TOS_PATH_CONFIG_LORA,
                         TOS_PATH_CONFIG_SYSTEM,
                         TOS_PATH_CONFIG_LED};

  for (size_t i = 0; i < sizeof(confs) / sizeof(confs[0]); i++) {
    esp_err_t state = config_is_missing(paths[i]);
    if (state == ESP_ERR_NOT_FOUND) {
      if (tos_config_save(paths[i], confs[i]) == ESP_OK) {
        ESP_LOGI(TAG, "Created default: %s", paths[i]);
        led_signal_info();
      } else {
        ++failed;
        ESP_LOGE(TAG, "Failed to create default: %s", paths[i]);
        led_signal_error();
      }
    } else if (state != ESP_OK) {
      return state;
    }
  }

  if (failed != 0)
    return ESP_FAIL;

  migrate_themes_to_sd();

  // Copy flash assets to SD (templates, example scripts, etc.)
  copy_flash_assets_to_sd();

  if (failed == 0) {
    mark_setup_done();
  }

  return (failed == 0) ? ESP_OK : ESP_FAIL;
}
