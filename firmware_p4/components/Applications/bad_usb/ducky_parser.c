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

#include "ducky_parser.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "class/hid/hid_device.h"

#include "hid_hal.h"
#include "hid_layouts.h"
#include "led_control.h"
#include "storage_assets.h"
#include "storage_read.h"

static const char *TAG = "DUCKY_PARSER";

#define LINE_DELAY_MS   20
#define REM_PREFIX_LEN  3
#define MIN_LINE_LEN    2
#define MAX_SCRIPT_SIZE 8192

typedef struct {
  const char *name;
  uint8_t code;
} ducky_key_map_entry_t;

static const ducky_key_map_entry_t KEY_MAP[] = {
    {"ENTER", HID_KEY_ENTER},
    {"RETURN", HID_KEY_ENTER},
    {"ESC", HID_KEY_ESCAPE},
    {"ESCAPE", HID_KEY_ESCAPE},
    {"BACKSPACE", HID_KEY_BACKSPACE},
    {"TAB", HID_KEY_TAB},
    {"SPACE", HID_KEY_SPACE},
    {"CAPSLOCK", HID_KEY_CAPS_LOCK},
    {"PRINTSCREEN", HID_KEY_PRINT_SCREEN},
    {"SCROLLLOCK", HID_KEY_SCROLL_LOCK},
    {"PAUSE", HID_KEY_PAUSE},
    {"INSERT", HID_KEY_INSERT},
    {"HOME", HID_KEY_HOME},
    {"PAGEUP", HID_KEY_PAGE_UP},
    {"DELETE", HID_KEY_DELETE},
    {"END", HID_KEY_END},
    {"PAGEDOWN", HID_KEY_PAGE_DOWN},
    {"RIGHT", HID_KEY_ARROW_RIGHT},
    {"RIGHTARROW", HID_KEY_ARROW_RIGHT},
    {"LEFT", HID_KEY_ARROW_LEFT},
    {"LEFTARROW", HID_KEY_ARROW_LEFT},
    {"DOWN", HID_KEY_ARROW_DOWN},
    {"DOWNARROW", HID_KEY_ARROW_DOWN},
    {"UP", HID_KEY_ARROW_UP},
    {"UPARROW", HID_KEY_ARROW_UP},
    {"NUMLOCK", HID_KEY_NUM_LOCK},
    {"APP", HID_KEY_APPLICATION},
    {"MENU", HID_KEY_APPLICATION},
    {"F1", HID_KEY_F1},
    {"F2", HID_KEY_F2},
    {"F3", HID_KEY_F3},
    {"F4", HID_KEY_F4},
    {"F5", HID_KEY_F5},
    {"F6", HID_KEY_F6},
    {"F7", HID_KEY_F7},
    {"F8", HID_KEY_F8},
    {"F9", HID_KEY_F9},
    {"F10", HID_KEY_F10},
    {"F11", HID_KEY_F11},
    {"F12", HID_KEY_F12},
    {NULL, 0},
};

static atomic_bool s_is_abort_requested = false;
static __thread ducky_abort_cb_t s_abort_callback;
#define DUCKY_ABORT_POLL_MS 25
static ducky_progress_cb_t s_progress_cb = NULL;
static ducky_layout_t s_layout = DUCKY_LAYOUT_US;
static ducky_output_mode_t s_output_mode = DUCKY_OUTPUT_USB;

static uint8_t find_key_code(const char *str);
static void trim_newline(char *str);
static bool is_modifier(const char *word, uint8_t *out_mod);
static void process_line(char *line);
static int count_lines(const char *script);

void ducky_set_output_mode(ducky_output_mode_t mode) {
  s_output_mode = mode;
  ESP_LOGI(TAG, "Output mode set to: %s", mode == DUCKY_OUTPUT_BLUETOOTH ? "Bluetooth" : "USB");
}

void ducky_set_progress_callback(ducky_progress_cb_t cb) {
  s_progress_cb = cb;
}

void ducky_set_layout(ducky_layout_t layout) {
  s_layout = layout;
  ESP_LOGI(TAG, "Keyboard layout set to: %s", layout == DUCKY_LAYOUT_ABNT2 ? "ABNT2" : "US");
}

static bool should_abort(void) {
  return s_is_abort_requested || (s_abort_callback != NULL && s_abort_callback());
}

void ducky_set_abort_callback(ducky_abort_cb_t callback) {
  s_abort_callback = callback;
  hid_layouts_set_abort_callback(should_abort);
}

void ducky_abort(void) {
  s_is_abort_requested = true;
}

void ducky_parse_and_run(const char *script) {
  if (script == NULL) {
    return;
  }

  s_is_abort_requested = false;

  char *script_copy = strdup(script);
  if (script_copy == NULL) {
    ESP_LOGE(TAG, "Failed to allocate script copy");
    return;
  }

  int total_lines = count_lines(script);
  int current_line = 0;
  char *saveptr = NULL;
  char *line = strtok_r(script_copy, "\n", &saveptr);

  while (line != NULL) {
    if (should_abort()) {
      ESP_LOGW(TAG, "Script aborted at line %d/%d", current_line, total_lines);
      break;
    }

    current_line++;
    if (s_progress_cb != NULL) {
      s_progress_cb(current_line, total_lines);
    }

    trim_newline(line);
    process_line(line);
    vTaskDelay(pdMS_TO_TICKS(LINE_DELAY_MS));

    line = strtok_r(NULL, "\n", &saveptr);
  }

  if (s_progress_cb != NULL) {
    s_progress_cb(total_lines, total_lines);
  }

  free(script_copy);
  // Single execution chokepoint: both console and UI script runs pass here, so
  // the status LED fires regardless of trigger.
  should_abort() ? led_signal_warning() : led_signal_info();
}

esp_err_t ducky_run_from_assets(const char *filename) {
  size_t size = 0;
  char *buffer = (char *)storage_assets_load_file(filename, &size);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Asset not found: %s", filename);
    led_signal_error();
    return ESP_ERR_NOT_FOUND;
  }

  char *script_str = malloc(size + 1);
  if (script_str == NULL) {
    free(buffer);
    ESP_LOGE(TAG, "Failed to allocate script buffer");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }

  memcpy(script_str, buffer, size);
  script_str[size] = '\0';
  free(buffer);

  ducky_parse_and_run(script_str);
  free(script_str);

  return ESP_OK;
}

esp_err_t ducky_run_from_sdcard(const char *path) {
  if (path == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  char *script_str = malloc(MAX_SCRIPT_SIZE);
  if (script_str == NULL) {
    ESP_LOGE(TAG, "Failed to allocate script buffer");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }

  esp_err_t err = storage_read_string(path, script_str, MAX_SCRIPT_SIZE);
  if (err != ESP_OK) {
    free(script_str);
    ESP_LOGE(TAG, "Failed to read script from SD: %s", path);
    led_signal_error();
    return err;
  }

  ducky_parse_and_run(script_str);
  free(script_str);

  return ESP_OK;
}

static uint8_t find_key_code(const char *str) {
  if (strlen(str) == 1) {
    char c = toupper((unsigned char)str[0]);
    if (c >= 'A' && c <= 'Z') {
      return HID_KEY_A + (c - 'A');
    }
    if (c >= '1' && c <= '9') {
      return HID_KEY_1 + (c - '1');
    }
    if (c == '0') {
      return HID_KEY_0;
    }
  }

  for (int i = 0; KEY_MAP[i].name != NULL; i++) {
    if (strcasecmp(KEY_MAP[i].name, str) == 0) {
      return KEY_MAP[i].code;
    }
  }

  return 0;
}

static void trim_newline(char *str) {
  size_t len = strlen(str);
  while (len > 0 && (str[len - 1] == '\r' || str[len - 1] == '\n')) {
    str[len - 1] = '\0';
    len--;
  }
}

static bool is_modifier(const char *word, uint8_t *out_mod) {
  if (strcasecmp(word, "CTRL") == 0 || strcasecmp(word, "CONTROL") == 0) {
    *out_mod |= KEYBOARD_MODIFIER_LEFTCTRL;
    return true;
  }
  if (strcasecmp(word, "SHIFT") == 0) {
    *out_mod |= KEYBOARD_MODIFIER_LEFTSHIFT;
    return true;
  }
  if (strcasecmp(word, "ALT") == 0) {
    *out_mod |= KEYBOARD_MODIFIER_LEFTALT;
    return true;
  }
  if (strcasecmp(word, "GUI") == 0 || strcasecmp(word, "WINDOWS") == 0 ||
      strcasecmp(word, "SUPER") == 0 || strcasecmp(word, "COMMAND") == 0) {
    *out_mod |= KEYBOARD_MODIFIER_LEFTGUI;
    return true;
  }
  return false;
}

static void process_line(char *line) {
  if (strlen(line) < MIN_LINE_LEN || strncmp(line, "REM", REM_PREFIX_LEN) == 0) {
    return;
  }

  char *saveptr = NULL;
  char *cmd = strtok_r(line, " ", &saveptr);
  if (cmd == NULL) {
    return;
  }

  if (strcmp(cmd, "DELAY") == 0) {
    char *arg = strtok_r(NULL, " ", &saveptr);
    if (arg != NULL) {
      int ms = atoi(arg);
      if (ms > 0) {
        while (ms > 0 && !should_abort()) {
          int step = ms < DUCKY_ABORT_POLL_MS ? ms : DUCKY_ABORT_POLL_MS;
          TickType_t ticks = pdMS_TO_TICKS(step);
          vTaskDelay(ticks == 0 ? 1 : ticks);
          ms -= step;
        }
      }
    }
  } else if (strcmp(cmd, "STRING") == 0) {
    char *text = strtok_r(NULL, "", &saveptr);
    if (text != NULL) {
      if (s_layout == DUCKY_LAYOUT_ABNT2) {
        hid_layouts_type_string_abnt2(text);
      } else {
        hid_layouts_type_string_us(text);
      }
    }
  } else if (strcmp(cmd, "MOUSE_MOVE") == 0) {
    char *arg_x = strtok_r(NULL, " ", &saveptr);
    char *arg_y = strtok_r(NULL, " ", &saveptr);
    if (arg_x != NULL && arg_y != NULL) {
      hid_hal_mouse_move((int8_t)atoi(arg_x), (int8_t)atoi(arg_y));
    }
  } else if (strcmp(cmd, "MOUSE_CLICK") == 0 || strcmp(cmd, "LCLICK") == 0) {
    hid_hal_mouse_click(MOUSE_BUTTON_LEFT);
  } else if (strcmp(cmd, "MOUSE_RIGHT_CLICK") == 0 || strcmp(cmd, "RCLICK") == 0) {
    hid_hal_mouse_click(MOUSE_BUTTON_RIGHT);
  } else if (strcmp(cmd, "MOUSE_SCROLL") == 0) {
    char *arg_w = strtok_r(NULL, " ", &saveptr);
    if (arg_w != NULL) {
      hid_hal_mouse_scroll((int8_t)atoi(arg_w));
    }
  } else {
    uint8_t modifiers = 0;
    uint8_t keycode = 0;

    if (is_modifier(cmd, &modifiers)) {
      char *token;
      while ((token = strtok_r(NULL, " ", &saveptr)) != NULL) {
        if (!is_modifier(token, &modifiers)) {
          keycode = find_key_code(token);
        }
      }
    } else {
      keycode = find_key_code(cmd);
    }

    if (keycode != 0 || modifiers != 0) {
      hid_hal_press_key(keycode, modifiers);
    }
  }
}

static int count_lines(const char *script) {
  int total = 0;
  const char *p = script;
  while (*p != '\0') {
    if (*p == '\n') {
      total++;
    }
    p++;
  }
  if (p > script && *(p - 1) != '\n') {
    total++;
  }
  return total;
}
