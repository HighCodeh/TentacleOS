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

#include "ui_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "misc/cache/instance/lv_image_cache.h"

#include "assets_manager.h"
#include "cJSON.h"
#include "storage_assets.h"
#include "tos_config.h"
#include "tos_path.h"

#include "tos_flash_paths.h"
#define THEME_CONFIG_PATH     FLASH_CONFIG_THEMES
#define INTERFACE_CONFIG_PATH FLASH_CONFIG_INTERFACE

#define THEME_TEXT_MIN_LUMINANCE   96
#define THEME_SECONDARY_TEXT_COLOR 0xA0A0A0
#define THEME_LEGACY_PURPLE_ACCENT 0x834EC6
#define THEME_PURPLE_SELECTED      0x00E676
#define THEME_SELECTION_MIX        96
#define THEME_COLOR_DIGITS         6
#define THEME_COUNT                2
#define CONF_KV_BUF_SIZE           64
#define THEME_PATH_MAX             128
#define ASSET_DIR_PATH_MAX         160
#define CONF_SECTION_NONE          0
#define CONF_SECTION_COLORS        1
#define CONF_SECTION_PROTOCOL      2

static const char *TAG = "UI_THEME";

ui_theme_t current_theme;
int theme_idx = 0;
static protocol_id_t active_protocol = PROTOCOL_NONE;

const char *theme_names[] = {"default", "cyber_blue"};

static void clear_image_cache(void) {
  // The boot theme is loaded before LVGL creates its caches.
  if (lv_is_initialized())
    lv_image_cache_drop(NULL);
}

// Derive missing icon and focus colors from the same text shown on the black page.
static lv_color_t main_text_on_black(void) {
  if (lv_color_luminance(current_theme.text_main) < THEME_TEXT_MIN_LUMINANCE)
    return lv_color_white();
  return current_theme.text_main;
}

static void apply_black_background(void) {
  clear_image_cache();
  current_theme.screen_base = lv_color_black();
  current_theme.bg_primary = lv_color_black();
  current_theme.text_main = main_text_on_black();
  if (lv_color_luminance(current_theme.text_secondary) < THEME_TEXT_MIN_LUMINANCE)
    current_theme.text_secondary = lv_color_hex(THEME_SECONDARY_TEXT_COLOR);
}

static uint32_t hex_to_int(const char *hex) {
  if (hex == NULL)
    return 0;
  return (uint32_t)strtol(hex, NULL, 16);
}

static void load_default_coverflow(void) {
  current_theme.icon_coverflow = current_theme.border_accent;
  current_theme.icon_coverflow_original =
      lv_color_eq(current_theme.border_accent, lv_color_hex(THEME_LEGACY_PURPLE_ACCENT));
}

static void load_default_selection(void) {
  current_theme.border_selected =
      lv_color_eq(current_theme.border_accent, lv_color_hex(THEME_LEGACY_PURPLE_ACCENT))
          ? lv_color_hex(THEME_PURPLE_SELECTED)
          : lv_color_mix(main_text_on_black(), current_theme.border_accent, THEME_SELECTION_MIX);
}

static bool parse_selection_color(const char *value, lv_color_t *out_color) {
  if (value == NULL)
    return false;
  if (strncmp(value, "0x", 2) == 0 || strncmp(value, "0X", 2) == 0)
    value += 2;
  if (strspn(value, "0123456789abcdefABCDEF") != THEME_COLOR_DIGITS)
    return false;
  const char *end = value + THEME_COLOR_DIGITS;
  if (end[strspn(end, " \t\r")] != '\0')
    return false;
  *out_color = lv_color_hex(hex_to_int(value));
  return true;
}

static void load_selection_color(cJSON *colors) {
  load_default_selection();
  cJSON *selection = cJSON_GetObjectItem(colors, "border_selected");
  if (cJSON_IsString(selection))
    (void)parse_selection_color(selection->valuestring, &current_theme.border_selected);
}

static void load_icon_colors(cJSON *colors) {
  cJSON *info = cJSON_GetObjectItem(colors, "icon_info");
  cJSON *coverflow = cJSON_GetObjectItem(colors, "icon_coverflow");
  current_theme.icon_info =
      cJSON_IsString(info) ? lv_color_hex(hex_to_int(info->valuestring)) : main_text_on_black();
  load_default_coverflow();
  if (cJSON_IsString(coverflow)) {
    current_theme.icon_coverflow_original = strcmp(coverflow->valuestring, "original") == 0;
    if (!current_theme.icon_coverflow_original)
      current_theme.icon_coverflow = lv_color_hex(hex_to_int(coverflow->valuestring));
  }
}

void ui_theme_load_settings(void) {
  if (!storage_assets_is_mounted())
    return;

  FILE *f = fopen(INTERFACE_CONFIG_PATH, "r");
  if (f == NULL)
    return;

  fseek(f, 0, SEEK_END);
  long fsize = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *data = malloc(fsize + 1);

  if (data) {
    fread(data, 1, fsize, f);
    data[fsize] = 0;
    cJSON *root = cJSON_Parse(data);
    if (root) {
      cJSON *theme = cJSON_GetObjectItem(root, "theme");
      if (cJSON_IsString(theme)) {
        for (int i = 0; i < THEME_COUNT; i++) {
          if (strcmp(theme->valuestring, theme_names[i]) == 0) {
            theme_idx = i;
            break;
          }
        }
      }
      cJSON_Delete(root);
    }
    free(data);
  }
  fclose(f);
}

void ui_theme_load_idx(int color_idx) {
  assets_unload_sd();
  clear_image_cache();
  if (color_idx < 0 || color_idx > (THEME_COUNT - 1))
    color_idx = 0;

  theme_idx = color_idx;

  FILE *f = fopen(THEME_CONFIG_PATH, "r");
  if (f == NULL) {
    ESP_LOGW(TAG, "Theme file not found, using built-in default palette");
    current_theme.bg_primary = lv_color_hex(0x000000);
    current_theme.bg_secondary = lv_color_hex(0x0A0014);
    current_theme.bg_item_top = lv_color_hex(0x0A0014);
    current_theme.bg_item_bot = lv_color_hex(0x0A0014);
    current_theme.border_accent = lv_color_hex(0xCC00FF);
    current_theme.border_selected = lv_color_hex(THEME_PURPLE_SELECTED);
    current_theme.border_interface = lv_color_hex(0xBF00FF);
    current_theme.border_inactive = lv_color_hex(0x2A2A2A);
    current_theme.text_main = lv_color_hex(0xFFFFFF);
    current_theme.text_secondary = lv_color_hex(0x8A8594);
    current_theme.icon_info = current_theme.text_main;
    load_default_coverflow();
    current_theme.screen_base = lv_color_hex(0x000000);
    current_theme.protocol_nfc = lv_color_hex(0xCC00FF);
    current_theme.protocol_wifi = lv_color_hex(0xBF00FF);
    current_theme.protocol_ble = lv_color_hex(0xD158F2);
    current_theme.protocol_subghz = lv_color_hex(0x4CAF50);
    current_theme.protocol_rfid = lv_color_hex(0xFFC107);
    current_theme.protocol_ir = lv_color_hex(0xF44336);
    current_theme.protocol_lora = lv_color_hex(0x00BCD4);
    return;
  }

  fseek(f, 0, SEEK_END);
  long fsize = ftell(f);
  fseek(f, 0, SEEK_SET);

  char *data = malloc(fsize + 1);
  if (data == NULL) {
    fclose(f);
    return;
  }

  fread(data, 1, fsize, f);
  data[fsize] = 0;
  fclose(f);

  cJSON *root = cJSON_Parse(data);
  if (root) {
    cJSON *theme_node = cJSON_GetObjectItem(root, theme_names[color_idx]);
    if (theme_node) {
      current_theme.bg_primary =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "bg_primary")->valuestring));
      current_theme.bg_secondary =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "bg_secondary")->valuestring));
      current_theme.bg_item_top =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "bg_item_top")->valuestring));
      current_theme.bg_item_bot =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "bg_item_bot")->valuestring));
      current_theme.border_accent =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "border_accent")->valuestring));
      current_theme.border_interface = lv_color_hex(
          hex_to_int(cJSON_GetObjectItem(theme_node, "border_interface")->valuestring));
      current_theme.border_inactive =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "border_inactive")->valuestring));
      current_theme.text_main =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "text_main")->valuestring));
      current_theme.screen_base =
          lv_color_hex(hex_to_int(cJSON_GetObjectItem(theme_node, "screen_base")->valuestring));

      load_icon_colors(theme_node);
      load_selection_color(theme_node);
      cJSON *v;
      v = cJSON_GetObjectItem(theme_node, "text_secondary");
      current_theme.text_secondary =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0x8A8594);
      v = cJSON_GetObjectItem(theme_node, "protocol_nfc");
      current_theme.protocol_nfc =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0x2196F3);
      v = cJSON_GetObjectItem(theme_node, "protocol_wifi");
      current_theme.protocol_wifi =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0x834EC6);
      v = cJSON_GetObjectItem(theme_node, "protocol_ble");
      current_theme.protocol_ble =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0x0082FC);
      v = cJSON_GetObjectItem(theme_node, "protocol_subghz");
      current_theme.protocol_subghz =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0x4CAF50);
      v = cJSON_GetObjectItem(theme_node, "protocol_rfid");
      current_theme.protocol_rfid =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0xFFC107);
      v = cJSON_GetObjectItem(theme_node, "protocol_ir");
      current_theme.protocol_ir =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0xF44336);
      v = cJSON_GetObjectItem(theme_node, "protocol_lora");
      current_theme.protocol_lora =
          v ? lv_color_hex(hex_to_int(v->valuestring)) : lv_color_hex(0x00BCD4);
    }
    cJSON_Delete(root);
  }
  free(data);
  apply_black_background();
}

static void apply_conf_color(const char *key, const char *value, int section) {
  uint32_t hex = (uint32_t)strtol(value, NULL, 16);
  lv_color_t color = lv_color_hex(hex);

  if (section == CONF_SECTION_COLORS) {
    if (strcmp(key, "bg_primary") == 0)
      current_theme.bg_primary = color;
    else if (strcmp(key, "bg_secondary") == 0)
      current_theme.bg_secondary = color;
    else if (strcmp(key, "bg_item_top") == 0)
      current_theme.bg_item_top = color;
    else if (strcmp(key, "bg_item_bot") == 0)
      current_theme.bg_item_bot = color;
    else if (strcmp(key, "border_accent") == 0)
      current_theme.border_accent = color;
    else if (strcmp(key, "border_interface") == 0)
      current_theme.border_interface = color;
    else if (strcmp(key, "border_inactive") == 0)
      current_theme.border_inactive = color;
    else if (strcmp(key, "icon_info") == 0)
      current_theme.icon_info = color;
    else if (strcmp(key, "icon_coverflow") == 0) {
      current_theme.icon_coverflow = color;
      current_theme.icon_coverflow_original = strcmp(value, "original") == 0;
    } else if (strcmp(key, "text_main") == 0)
      current_theme.text_main = color;
    else if (strcmp(key, "text_secondary") == 0)
      current_theme.text_secondary = color;
    else if (strcmp(key, "screen_base") == 0)
      current_theme.screen_base = color;
  } else if (section == CONF_SECTION_PROTOCOL) {
    if (strcmp(key, "nfc") == 0)
      current_theme.protocol_nfc = color;
    else if (strcmp(key, "wifi") == 0)
      current_theme.protocol_wifi = color;
    else if (strcmp(key, "ble") == 0)
      current_theme.protocol_ble = color;
    else if (strcmp(key, "subghz") == 0)
      current_theme.protocol_subghz = color;
    else if (strcmp(key, "rfid") == 0)
      current_theme.protocol_rfid = color;
    else if (strcmp(key, "ir") == 0)
      current_theme.protocol_ir = color;
    else if (strcmp(key, "lora") == 0)
      current_theme.protocol_lora = color;
  }
}

static void parse_theme_conf(const char *data) {
  bool has_icon_info = false;
  bool has_icon_coverflow = false;
  bool has_selection = false;
  lv_color_t selection = {0};
  int section = CONF_SECTION_NONE;
  const char *p = data;

  while (p && *p) {
    const char *eol = strchr(p, '\n');
    int len = eol ? (int)(eol - p) : (int)strlen(p);

    int trimmed = len;
    if (trimmed > 0 && p[trimmed - 1] == '\r')
      trimmed--;

    if (trimmed == 0 || p[0] == '#' || p[0] == ';') {
      p = eol ? eol + 1 : NULL;
      continue;
    }

    if (p[0] == '[') {
      if (strncmp(p, "[colors]", 8) == 0)
        section = CONF_SECTION_COLORS;
      else if (strncmp(p, "[protocol_colors]", 17) == 0)
        section = CONF_SECTION_PROTOCOL;
      else if (strncmp(p, "[meta]", 6) == 0)
        section = CONF_SECTION_NONE;
      else
        section = CONF_SECTION_NONE;
      p = eol ? eol + 1 : NULL;
      continue;
    }

    if (section > CONF_SECTION_NONE) {
      const char *eq = memchr(p, '=', trimmed);
      if (eq) {
        int klen = (int)(eq - p);
        int vlen = trimmed - klen - 1;
        if (klen > 0 && klen < CONF_KV_BUF_SIZE && vlen > 0 && vlen < CONF_KV_BUF_SIZE) {
          char key[CONF_KV_BUF_SIZE], val[CONF_KV_BUF_SIZE];
          memcpy(key, p, klen);
          key[klen] = '\0';
          memcpy(val, eq + 1, vlen);
          val[vlen] = '\0';
          int ki = klen - 1;
          while (ki >= 0 && key[ki] == ' ')
            key[ki--] = '\0';
          char *kp = key;
          while (*kp == ' ')
            kp++;
          char *vp = val;
          while (*vp == ' ')
            vp++;
          apply_conf_color(kp, vp, section);
          if (section == CONF_SECTION_COLORS) {
            has_icon_info |= strcmp(kp, "icon_info") == 0;
            has_icon_coverflow |= strcmp(kp, "icon_coverflow") == 0;
            if (strcmp(kp, "border_selected") == 0)
              has_selection = parse_selection_color(vp, &selection);
          }
        }
      }
    }

    p = eol ? eol + 1 : NULL;
  }
  if (!has_icon_info)
    current_theme.icon_info = main_text_on_black();
  if (!has_icon_coverflow)
    load_default_coverflow();
  load_default_selection();
  if (has_selection)
    current_theme.border_selected = selection;
}

static void parse_theme_json(const char *data) {
  cJSON *root = cJSON_Parse(data);
  if (root == NULL)
    return;

  cJSON *colors = cJSON_GetObjectItem(root, "colors");
  if (colors == NULL)
    colors = root;

  cJSON *v;
  v = cJSON_GetObjectItem(colors, "bg_primary");
  if (v)
    current_theme.bg_primary = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "bg_secondary");
  if (v)
    current_theme.bg_secondary = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "bg_item_top");
  if (v)
    current_theme.bg_item_top = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "bg_item_bot");
  if (v)
    current_theme.bg_item_bot = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "border_accent");
  if (v)
    current_theme.border_accent = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "border_interface");
  if (v)
    current_theme.border_interface = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "border_inactive");
  if (v)
    current_theme.border_inactive = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "text_main");
  if (v)
    current_theme.text_main = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "text_secondary");
  if (v)
    current_theme.text_secondary = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "screen_base");
  if (v)
    current_theme.screen_base = lv_color_hex(hex_to_int(v->valuestring));

  load_icon_colors(colors);
  load_selection_color(colors);

  v = cJSON_GetObjectItem(colors, "protocol_nfc");
  if (v)
    current_theme.protocol_nfc = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "protocol_wifi");
  if (v)
    current_theme.protocol_wifi = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "protocol_ble");
  if (v)
    current_theme.protocol_ble = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "protocol_subghz");
  if (v)
    current_theme.protocol_subghz = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "protocol_rfid");
  if (v)
    current_theme.protocol_rfid = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "protocol_ir");
  if (v)
    current_theme.protocol_ir = lv_color_hex(hex_to_int(v->valuestring));
  v = cJSON_GetObjectItem(colors, "protocol_lora");
  if (v)
    current_theme.protocol_lora = lv_color_hex(hex_to_int(v->valuestring));

  cJSON_Delete(root);
}

static char *read_file_alloc(const char *path) {
  FILE *f = fopen(path, "r");
  if (f == NULL)
    return NULL;

  fseek(f, 0, SEEK_END);
  long fsize = ftell(f);
  fseek(f, 0, SEEK_SET);

  char *data = malloc(fsize + 1);
  if (data == NULL) {
    fclose(f);
    return NULL;
  }

  fread(data, 1, fsize, f);
  data[fsize] = 0;
  fclose(f);
  return data;
}

esp_err_t ui_theme_load_from_name(const char *theme_name) {
  if (theme_name == NULL) {
    ui_theme_load_idx(0);
    return ESP_OK;
  }

  if (strnlen(theme_name, sizeof(g_config_screen.theme)) >= sizeof(g_config_screen.theme)) {
    ESP_LOGW(TAG, "Theme name too long");
    return ESP_ERR_INVALID_SIZE;
  }
  char directory[THEME_PATH_MAX];
  esp_err_t err = tos_path_join("/sdcard/themes", theme_name, directory, sizeof(directory));
  if (err != ESP_OK)
    return err;

  char path[THEME_PATH_MAX];
  char *data = NULL;
  int is_conf = 0;

  err = tos_path_join(directory, "theme.conf", path, sizeof(path));
  if (err != ESP_OK)
    return err;
  data = read_file_alloc(path);
  if (data) {
    is_conf = 1;
  } else {
    err = tos_path_join(directory, "theme.json", path, sizeof(path));
    if (err != ESP_OK)
      return err;
    data = read_file_alloc(path);
  }

  if (data == NULL) {
    ESP_LOGI(TAG, "SD theme not found (%s), using flash", theme_name);
    int idx = 0;
    for (int i = 0; i < THEME_COUNT; i++) {
      if (strcmp(theme_name, theme_names[i]) == 0) {
        idx = i;
        break;
      }
    }
    ui_theme_load_idx(idx);
    return ESP_OK;
  }

  ESP_LOGI(TAG, "Loading theme from SD: %s (%s)", theme_name, is_conf ? ".conf" : ".json");

  if (is_conf) {
    parse_theme_conf(data);
  } else {
    parse_theme_json(data);
  }

  free(data);
  apply_black_background();

  for (int i = 0; i < THEME_COUNT; i++) {
    if (strcmp(theme_name, theme_names[i]) == 0) {
      theme_idx = i;
      break;
    }
  }

  assets_unload_sd();

  char asset_dir[ASSET_DIR_PATH_MAX];
  int total = 0;

  err = tos_path_join(directory, "icons", asset_dir, sizeof(asset_dir));
  if (err != ESP_OK)
    return err;
  total += assets_load_from_sd(asset_dir, "/assets/icons");

  err = tos_path_join(directory, "frames", asset_dir, sizeof(asset_dir));
  if (err != ESP_OK)
    return err;
  total += assets_load_from_sd(asset_dir, "/assets/frames");

  err = tos_path_join(directory, "fonts", asset_dir, sizeof(asset_dir));
  if (err != ESP_OK)
    return err;
  total += assets_load_from_sd(asset_dir, "/assets/fonts");

  err = tos_path_join(directory, "img", asset_dir, sizeof(asset_dir));
  if (err != ESP_OK)
    return err;
  total += assets_load_from_sd(asset_dir, "/assets/img");

  if (total > 0) {
    assets_manager_warm("/assets/frames");
    ESP_LOGI(TAG, "Theme '%s': loaded %d SD asset override(s)", theme_name, total);
  }
  return ESP_OK;
}

void ui_theme_set_protocol(protocol_id_t protocol) {
  active_protocol = protocol;
}

lv_color_t ui_theme_get_accent(void) {
  switch (active_protocol) {
    case PROTOCOL_NFC:
      return current_theme.protocol_nfc;
    case PROTOCOL_WIFI:
      return current_theme.protocol_wifi;
    case PROTOCOL_BLE:
      return current_theme.protocol_ble;
    case PROTOCOL_SUBGHZ:
      return current_theme.protocol_subghz;
    case PROTOCOL_RFID:
      return current_theme.protocol_rfid;
    case PROTOCOL_IR:
      return current_theme.protocol_ir;
    case PROTOCOL_LORA:
      return current_theme.protocol_lora;
    default:
      return current_theme.border_accent;
  }
}

void ui_theme_load_from_sd(void) {
  const char *name = g_config_screen.theme;

  if (name == NULL || name[0] == '\0') {
    ESP_LOGI(TAG, "No theme in config, using default from flash");
    ui_theme_load_idx(0);
    return;
  }

  ESP_LOGI(TAG, "Loading theme from config: %s", name);
  ui_theme_load_from_name(name);
}

void ui_theme_init(void) {
  if (g_config_screen.theme[0] != '\0') {
    ESP_LOGI(TAG, "Theme already loaded from config: %s", g_config_screen.theme);
    return;
  }

  ui_theme_load_settings();
  ui_theme_load_idx(theme_idx);
  ESP_LOGI(TAG, "Theme initialized: %s", theme_names[theme_idx]);
}
