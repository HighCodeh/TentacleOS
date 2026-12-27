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

#include "ota_audit.h"
#include "console_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "driver/uart.h"
#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "board_pins.h"
#include "ethernet_share.h"
#include "c5_flasher.h"
#include "hb_muse_p4_service.h"
#include "led_control.h"
#include "power_sleep.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "sys_time.h"

#define C5_WAIT_STEP_MS    500U
#define C5_WAIT_DEFAULT_MS 10000U
#define C5_WAIT_MAX_MS     60000U
#define P4_BOOT_ARG_COUNT  2
#define P4_BOOT_DRAIN_MS   1000U

static const char *TAG = "CMD_SYSTEM";

static esp_err_t c5_wait_for_link(uint32_t timeout_ms) {
  if (timeout_ms < C5_WAIT_STEP_MS)
    timeout_ms = C5_WAIT_STEP_MS;
  if (timeout_ms > C5_WAIT_MAX_MS)
    timeout_ms = C5_WAIT_MAX_MS;

  uint32_t elapsed_ms = 0;
  do {
    esp_err_t r = c5_flasher_sync();
    if (r == ESP_OK)
      return ESP_OK;
    vTaskDelay(pdMS_TO_TICKS(C5_WAIT_STEP_MS));
    elapsed_ms += C5_WAIT_STEP_MS;
  } while (elapsed_ms < timeout_ms);
  return ESP_ERR_TIMEOUT;
}

static void c5_print_usage(void) {
  printf("usage: c5 "
         "<status|diagnostics|ping|linktest|spiclock|info|sync|wait|reboot|boot|ota|rom|"
         "passthrough|release>\n");
  printf("  status          show bridge state and query the running C5\n");
  printf("  ping            test the running C5 over SPI\n");
  printf("  linktest [n]    read-only PING/version/Grok-status test, 1..100 cycles (default 50)\n");
  printf("  spiclock [MHz]  show/set volatile SPI clock: 2, 4 or 10; close Muse first\n");
  printf("  info            show C5 silicon, MAC and free heap\n");
  printf("  sync            perform one bridge reconnection attempt\n");
  printf("  wait [seconds]  retry bridge reconnection (default: 10 s)\n");
  printf("  reboot          reboot C5 and wait until the app reconnects\n");
  printf("  boot [spi|physical]  enter C5 ROM download mode (default: spi)\n");
  printf("  ota <spi|uart>  update the C5 application from the microSD\n");
  printf("  rom             flash embedded recovery images to a C5 in ROM mode\n");
  printf("  passthrough     bridge host esptool <-> C5 until P4 reboot/BACK\n");
  printf("  release         release C5 UART pins for an external programmer\n");
}

static bool c5_test_idle(void) {
  if (hb_muse_p4_is_active()) {
    printf("Close Muse before link qualification or clock changes.\n");
    return false;
  }
  return true;
}

static int c5_linktest(unsigned cycles) {
  if (!c5_test_idle())
    return 1;
  if (!spi_bridge_is_alive()) {
    printf("C5 link is down; run c5 sync first.\n");
    return 1;
  }
  const spi_id_t ids[] = {SPI_ID_SYSTEM_PING, SPI_ID_SYSTEM_PROTO_VERSION, SPI_ID_GROK_STATUS};
  unsigned ok = 0, failed = 0, consecutive = 0, attempted = 0;
  int64_t begin = esp_timer_get_time(), worst = 0;
  printf("C5 link test: %lu Hz, %u read-only requests. No Grok START, microphone or API call.\n",
         (unsigned long)spi_bridge_get_clock_hz(),
         cycles * 3);
  for (unsigned i = 0; i < cycles * 3 && consecutive < 3; ++i) {
    if (esp_timer_get_time() - begin >= 15000000)
      break;
    // A UI start during qualification must stop the test before the next RPC.
    if (hb_muse_p4_is_active())
      break;
    uint8_t data[14] = {0};
    spi_header_t header = {0};
    spi_id_t id = ids[i % 3];
    int64_t started = esp_timer_get_time();
    esp_err_t ret = spi_bridge_send_command(id, NULL, 0, &header, data, sizeof(data), 200);
    int64_t elapsed = esp_timer_get_time() - started;
    if (elapsed > worst)
      worst = elapsed;
    attempted++;
    bool shape = id == SPI_ID_SYSTEM_PING ? header.length == 0
                 : id == SPI_ID_SYSTEM_PROTO_VERSION
                     ? (header.length == 2 &&
                        ((unsigned)data[0] | (unsigned)data[1] << 8) == SPI_PROTOCOL_VERSION)
                     : (header.length == 14 && data[0] <= 4);
    if (ret == ESP_OK && shape) {
      ok++;
      consecutive = 0;
    } else {
      failed++;
      consecutive++;
      printf("C5 test request=%u cmd=0x%04x error=0x%x shape=%u\n",
             attempted,
             (unsigned)id,
             (unsigned)ret,
             (unsigned)shape);
    }
    vTaskDelay(1);
  }
  bool passed = attempted == cycles * 3 && failed == 0;
  printf("C5 LINK %s: ok=%u failed=%u attempted=%u/%u worst_us=%lld elapsed_ms=%lld\n",
         passed ? "PASS" : "FAIL",
         ok,
         failed,
         attempted,
         cycles * 3,
         (long long)worst,
         (long long)((esp_timer_get_time() - begin) / 1000));
  printf("This checks the SPI link only, not TLS, Grok API or voice.\n");
  return passed ? 0 : 1;
}

static int cmd_c5(int argc, char **argv) {
  if (argc < 2 || strcmp(argv[1], "help") == 0) {
    c5_print_usage();
    return 1;
  }
  if (strcmp(argv[1], "spiclock") == 0) {
    if (argc == 2) {
      printf("C5 SPI clock: %lu Hz (volatile; reboot restores default)\n",
             (unsigned long)spi_bridge_get_clock_hz());
      return 0;
    }
    if (argc != 3 || (strcmp(argv[2], "2") && strcmp(argv[2], "4") && strcmp(argv[2], "10"))) {
      printf("usage: c5 spiclock [2|4|10]\n");
      return 1;
    }
    if (!c5_test_idle())
      return 1;
    esp_err_t ret = spi_bridge_set_clock_hz((uint32_t)strtoul(argv[2], NULL, 10) * 1000000u);
    printf("C5 SPI clock: %lu Hz; %s. No reboot or flash performed.\n",
           (unsigned long)spi_bridge_get_clock_hz(),
           esp_err_to_name(ret));
    return ret == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "linktest") == 0) {
    unsigned long cycles = 50;
    char *end = NULL;
    if (argc == 3)
      cycles = strtoul(argv[2], &end, 10);
    if (argc > 3 || cycles == 0 || cycles > 100 || (argc == 3 && (end == argv[2] || *end))) {
      printf("usage: c5 linktest [cycles: 1..100]\n");
      return 1;
    }
    return c5_linktest((unsigned)cycles);
  }
  if (strcmp(argv[1], "diagnostics") == 0) {
    bool is_clear = argc == 3 && strcmp(argv[2], "clear") == 0;
    if (argc > 3 || (argc == 3 && !is_clear))
      return 1;
    spi_bridge_failure_t failures[SPI_BRIDGE_FAILURE_COUNT];
    if (spi_bridge_get_failures(failures, is_clear) != ESP_OK)
      return 1;
    static const char *const PHASES[SPI_BRIDGE_PHASE_COUNT] = {
        "local", "lock", "send", "receive", "validate", "peer"};
    for (size_t i = 0; i < SPI_BRIDGE_FAILURE_COUNT; ++i) {
      const spi_bridge_failure_t *failure = &failures[i];
      ESP_LOGI(
          TAG,
          "SPI failure group=%u count=%lu cmd=0x%04X phase=%s error=%s at=%lldus elapsed=%lldus",
          (unsigned)i,
          (unsigned long)failure->count,
          failure->command,
          PHASES[failure->phase],
          esp_err_to_name(failure->error),
          (long long)failure->time_us,
          (long long)failure->elapsed_us);
    }
    led_signal_info();
    return 0;
  }
  if (strcmp(argv[1], "status") == 0) {
    printf("C5 bridge: %s\n", spi_bridge_is_alive() ? "ALIVE" : "DOWN");
    esp_err_t r = c5_flasher_ping();
    printf("C5 ping: %s\n", esp_err_to_name(r));
    if (r == ESP_OK)
      r = c5_flasher_info();
    r == ESP_OK ? led_signal_info() : led_signal_error();
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "ota") == 0) {
    uint8_t transport = SPI_OTA_TRANSPORT_SPI;
    if (argc >= 3 && strcmp(argv[2], "uart") == 0) {
      transport = SPI_OTA_TRANSPORT_UART;
    } else if (argc >= 3 && strcmp(argv[2], "spi") != 0) {
      printf("usage: c5 ota <spi|uart>\n");
      return 1;
    }
    if (transport == SPI_OTA_TRANSPORT_UART) {
      c5_flasher_init();
    }
    esp_err_t r = c5_flasher_update(NULL, 0, transport);
    printf("C5 OTA (%s): %s\n",
           (transport == SPI_OTA_TRANSPORT_UART) ? "uart" : "spi",
           esp_err_to_name(r));
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "ping") == 0) {
    esp_err_t r = c5_flasher_ping();
    printf("C5 ping: %s\n", esp_err_to_name(r));
    r == ESP_OK ? led_signal_info() : led_signal_error();
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "info") == 0) {
    esp_err_t r = c5_flasher_info();
    if (r != ESP_OK) {
      printf("C5 info: %s\n", esp_err_to_name(r));
    }
    r == ESP_OK ? led_signal_info() : led_signal_error();
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "sync") == 0) {
    esp_err_t r = c5_flasher_sync();
    printf("C5 sync: %s\n", esp_err_to_name(r));
    r == ESP_OK ? led_signal_info() : led_signal_error();
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "wait") == 0) {
    uint32_t timeout_ms = C5_WAIT_DEFAULT_MS;
    if (argc >= 3) {
      char *end = NULL;
      unsigned long seconds = strtoul(argv[2], &end, 10);
      if (end == argv[2] || *end != '\0' || seconds == 0 || seconds > 60) {
        printf("usage: c5 wait [seconds: 1..60]\n");
        return 1;
      }
      timeout_ms = (uint32_t)seconds * 1000U;
    }
    printf("Waiting up to %lu ms for the C5 application...\n", (unsigned long)timeout_ms);
    esp_err_t r = c5_wait_for_link(timeout_ms);
    printf("C5 link: %s\n", r == ESP_OK ? "ALIVE" : "TIMEOUT");
    r == ESP_OK ? led_signal_info() : led_signal_error();
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "boot") == 0 || strcmp(argv[1], "download") == 0) {
    if (argc > 3 ||
        (argc == 3 && strcmp(argv[2], "spi") != 0 && strcmp(argv[2], "physical") != 0)) {
      printf("usage: c5 boot [spi|physical]\n");
      return 1;
    }
    bool is_physical = argc == 3 && strcmp(argv[2], "physical") == 0;
    printf("Entering C5 ROM bootloader via %s. The SPI link will go down.\n",
           is_physical ? "BOOT/RESET pins" : "SPI");
    esp_err_t r = is_physical ? c5_flasher_enter_download_physical() : c5_flasher_enter_download();
    printf("C5 ROM boot: %s\n", esp_err_to_name(r));
    if (r == ESP_OK) {
      spi_bridge_set_alive(false);
      printf("Flash through the C5 USB serial port now.\n");
      printf("After flashing, power-cycle the board to clear forced ROM boot.\n");
    }
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "rom") == 0) {
    c5_flasher_init();
    esp_err_t r = c5_flasher_rom_flash();
    printf("C5 ROM flash: %s\n", esp_err_to_name(r));
    return r == ESP_OK ? 0 : 1;
  }
  if (strcmp(argv[1], "passthrough") == 0) {
    c5_passthrough_run();
    return 1;
  }
  if (strcmp(argv[1], "release") == 0) {
    c5_flasher_release_uart();
    return 0;
  }
  if (strcmp(argv[1], "reboot") == 0) {
    esp_err_t r = c5_flasher_reboot();
    printf("C5 reboot: %s\n", esp_err_to_name(r));
    if (r == ESP_OK) {
      spi_bridge_set_alive(false);
      printf("Waiting for the C5 application to reconnect...\n");
      vTaskDelay(pdMS_TO_TICKS(C5_WAIT_STEP_MS));
      r = c5_wait_for_link(C5_WAIT_DEFAULT_MS);
      printf("C5 link: %s\n", r == ESP_OK ? "ALIVE" : "TIMEOUT");
    }
    r == ESP_OK ? led_signal_info() : led_signal_error();
    return r == ESP_OK ? 0 : 1;
  }
  printf("unknown C5 subcommand '%s'\n", argv[1]);
  c5_print_usage();
  return 1;
}

static int cmd_free(int argc, char **argv) {
  printf("Internal RAM:\n");
  printf("  Free: %lu bytes\n", (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  printf("  Min Free: %lu bytes\n",
         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));

  printf("SPIRAM (PSRAM):\n");
  printf("  Free: %lu bytes\n", (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  printf("  Min Free: %lu bytes\n",
         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
  return 0;
}

static int cmd_reboot(int argc, char **argv) {
  printf("Rebooting...\n");
  esp_restart();
  return 0;
}

static int cmd_p4(int argc, char **argv) {
  if (argc == P4_BOOT_ARG_COUNT && strcmp(argv[1], "light-sleep") == 0) {
    power_sleep_request_light();
    ESP_LOGI(TAG,
             "Light sleep requested. Return Home/main menu first; enable Battery saver, "
             "stop radios/apps and unplug USB. Any button wakes the display.");
    led_signal_info();
    return 0;
  }
  if (argc == P4_BOOT_ARG_COUNT && strcmp(argv[1], "sleep") == 0) {
    power_sleep_request_deep(true);
    ESP_LOGI(TAG,
             "Deep sleep armed for 30 seconds (2-second minimum delay). Enable Battery saver, "
             "return Home, stop "
             "radios/apps and unplug USB. BACK wakes; p4 sleep-cancel cancels.");
    led_signal_info();
    return 0;
  }
  if (argc == P4_BOOT_ARG_COUNT && strcmp(argv[1], "sleep-cancel") == 0) {
    power_sleep_request_deep(false);
    ESP_LOGI(TAG, "Manual deep sleep cancelled");
    led_signal_info();
    return 0;
  }
  if (argc != P4_BOOT_ARG_COUNT || strcmp(argv[1], "boot") != 0) {
    ESP_LOGW(TAG, "Usage: p4 <boot|light-sleep|sleep|sleep-cancel>");
    led_signal_warning();
    return 1;
  }

  ESP_LOGI(TAG,
           "Entering P4 ROM download mode; close the monitor and use esptool --before no-reset");
  led_signal_info();
  esp_err_t ret = uart_wait_tx_done(CONFIG_ESP_CONSOLE_UART_NUM, pdMS_TO_TICKS(P4_BOOT_DRAIN_MS));
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "P4 boot aborted: console drain failed: %s", esp_err_to_name(ret));
    led_signal_error();
    return 1;
  }
  ret = board_pins_prepare_download_p4();
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "P4 ROM download unavailable: %s", esp_err_to_name(ret));
    led_signal_error();
    return 1;
  }
  esp_restart();
  return 0;
}

static int cmd_firstboot(int argc, char **argv) {
  (void)argc;
  (void)argv;
  nvs_handle_t h;
  if (nvs_open("tutorial", NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_key(h, "done");
    nvs_commit(h);
    nvs_close(h);
  }
  if (nvs_open("scrtips", NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_key(h, "seen");
    nvs_erase_key(h, "skip");
    nvs_commit(h);
    nvs_close(h);
  }
  printf("First-boot wizard + screen tips cleared. Will run on the next reset.\n");
  return 0;
}

static int cmd_capprep(int argc, char **argv) {
  (void)argc;
  (void)argv;
  nvs_handle_t h;
  if (nvs_open("tutorial", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "done", 1);
    nvs_commit(h);
    nvs_close(h);
  }
  if (nvs_open("scrtips", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "skip", 1);
    nvs_commit(h);
    nvs_close(h);
  }
  printf("Onboarding skipped (wizard + tips). Restarting clean for capture...\n");
  esp_restart();
  return 0;
}

static void print_interface_info(uint8_t iface, const char *name) {
  spi_header_t resp_hdr = {0};
  uint8_t resp_buf[SPI_MAX_PAYLOAD] = {0};

  esp_err_t ret = spi_bridge_send_command(
      SPI_ID_WIFI_GET_IP_INFO, &iface, 1, &resp_hdr, resp_buf, sizeof(resp_buf), 2000);

  if (ret != ESP_OK || resp_hdr.length != sizeof(spi_wifi_ip_info_t) || resp_buf[0] != iface) {
    printf("%s Interface: unavailable\n", name);
    return;
  }

  spi_wifi_ip_info_t *info = (spi_wifi_ip_info_t *)resp_buf;

  printf("%s Interface:\n", name);
  printf("  IP: %u.%u.%u.%u\n",
         (unsigned)(info->ip & 0xFF),
         (unsigned)((info->ip >> 8) & 0xFF),
         (unsigned)((info->ip >> 16) & 0xFF),
         (unsigned)((info->ip >> 24) & 0xFF));
  printf("  Mask: %u.%u.%u.%u\n",
         (unsigned)(info->netmask & 0xFF),
         (unsigned)((info->netmask >> 8) & 0xFF),
         (unsigned)((info->netmask >> 16) & 0xFF),
         (unsigned)((info->netmask >> 24) & 0xFF));
  printf("  GW: %u.%u.%u.%u\n",
         (unsigned)(info->gw & 0xFF),
         (unsigned)((info->gw >> 8) & 0xFF),
         (unsigned)((info->gw >> 16) & 0xFF),
         (unsigned)((info->gw >> 24) & 0xFF));
  printf("  MAC: %02x:%02x:%02x:%02x:%02x:%02x\n",
         info->mac[0],
         info->mac[1],
         info->mac[2],
         info->mac[3],
         info->mac[4],
         info->mac[5]);
}

static int cmd_ip(int argc, char **argv) {
  print_interface_info(0, "STA");
  print_interface_info(1, "AP");
  return 0;
}

static int cmd_tasks(int argc, char **argv) {
  const size_t bytes_per_task = 40;
  char *task_list_buffer = malloc(uxTaskGetNumberOfTasks() * bytes_per_task);

  if (task_list_buffer == NULL) {
    printf("Error: Failed to allocate memory for task list.\n");
    return 1;
  }

  printf("Task Name       State   Prio    Stack   Num\n");
  printf("-------------------------------------------\n");
  vTaskList(task_list_buffer);
  printf("%s", task_list_buffer);
  printf("-------------------------------------------\n");

  free(task_list_buffer);
  return 0;
}

#define STACK_SNAPSHOT_MARGIN 5
#define STACK_LOW_FREE_BYTES  512
#define STACK_CUT_SLACK_PCT   60
#define STACK_FULL_PCT        100

typedef struct {
  const char *name;
  uint16_t alloc;
} stack_alloc_t;

static const stack_alloc_t STACK_ALLOC[] = {
    {"spi_stream", 16384},
    {"console_task", 8192},
    {"host_link", 8192},
    {"ui_fb", 6144},
    {"sd_cd", 6144},
    {"battery_svc", 6144},
    {"c5_link_mon", 6144},
    {"hl_log", 6144},
    {"SysMonitor", 4096},
    {"wifi_status", 4096},
    {"hl_ble", 4096},
};
#define STACK_ALLOC_COUNT (sizeof(STACK_ALLOC) / sizeof(STACK_ALLOC[0]))

static uint32_t stack_alloc_lookup(const char *name) {
  for (size_t i = 0; i < STACK_ALLOC_COUNT; i++) {
    if (strcmp(name, STACK_ALLOC[i].name) == 0)
      return STACK_ALLOC[i].alloc;
  }
  return 0;
}

static int stack_cmp_watermark(const void *a, const void *b) {
  const TaskStatus_t *ta = (const TaskStatus_t *)a;
  const TaskStatus_t *tb = (const TaskStatus_t *)b;
  if (ta->usStackHighWaterMark < tb->usStackHighWaterMark)
    return -1;
  if (ta->usStackHighWaterMark > tb->usStackHighWaterMark)
    return 1;
  return 0;
}

static int cmd_stack(int argc, char **argv) {
  UBaseType_t cap = uxTaskGetNumberOfTasks() + STACK_SNAPSHOT_MARGIN;
  TaskStatus_t *snap = malloc(cap * sizeof(TaskStatus_t));
  if (snap == NULL) {
    printf("Error: out of memory for task snapshot.\n");
    return 1;
  }

  UBaseType_t count = uxTaskGetSystemState(snap, cap, NULL);
  if (count == 0) {
    printf("Error: uxTaskGetSystemState failed (trace facility off?).\n");
    free(snap);
    return 1;
  }

  qsort(snap, count, sizeof(TaskStatus_t), stack_cmp_watermark);

  printf("Task              Alloc  MinFree  Slack  Flag\n");
  printf("----------------------------------------------\n");
  for (UBaseType_t i = 0; i < count; i++) {
    uint32_t min_free = (uint32_t)snap[i].usStackHighWaterMark;
    uint32_t alloc = stack_alloc_lookup(snap[i].pcTaskName);
    uint32_t slack = alloc != 0 ? (min_free * STACK_FULL_PCT / alloc) : 0;
    const char *flag = "";
    if (min_free < STACK_LOW_FREE_BYTES)
      flag = "LOW";
    else if (alloc != 0 && slack > STACK_FULL_PCT)
      flag = "chk";
    else if (alloc != 0 && slack >= STACK_CUT_SLACK_PCT)
      flag = "cut";

    if (alloc == 0)
      printf("%-16.16s     -  %6u B      -  %s\n", snap[i].pcTaskName, (unsigned)min_free, flag);
    else
      printf("%-16.16s %5u  %6u B   %3u%%  %s\n",
             snap[i].pcTaskName,
             (unsigned)alloc,
             (unsigned)min_free,
             (unsigned)slack,
             flag);
  }
  printf("----------------------------------------------\n");
  printf("Tasks: %u   Heap free: %u B (min %u B)\n",
         (unsigned)count,
         (unsigned)esp_get_free_heap_size(),
         (unsigned)esp_get_minimum_free_heap_size());
  printf("Flags: LOW=<512B free  cut=reclaim candidate  chk=alloc table stale\n");

  free(snap);
  return 0;
}

#define TM_YEAR_BASE 1900

static const char *date_source_name(sys_time_source_t src) {
  switch (src) {
    case SYS_TIME_SOURCE_MANUAL:
      return "manual";
    case SYS_TIME_SOURCE_HOST:
      return "host";
    case SYS_TIME_SOURCE_SNTP:
      return "sntp";
    default:
      return "none";
  }
}

static int cmd_date(int argc, char **argv) {
  if (argc == 1) {
    char buf[32];
    sys_time_format(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S");
    const char *state = (sys_time_state() == SYS_TIME_STATE_SYNCED) ? "synced" : "estimated";
    printf("Clock: %s UTC (%s, source: %s)\n", buf, state, date_source_name(sys_time_source()));
    return 0;
  }

  if (argc == 3) {
    int y, mo, d, h, mi, s;
    if (sscanf(argv[1], "%d-%d-%d", &y, &mo, &d) != 3 ||
        sscanf(argv[2], "%d:%d:%d", &h, &mi, &s) != 3) {
      printf("usage: date <YYYY-MM-DD> <HH:MM:SS>  (UTC)\n");
      return 1;
    }
    struct tm tm = {0};
    tm.tm_year = y - TM_YEAR_BASE;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;

    esp_err_t err = sys_time_set(timegm(&tm), SYS_TIME_SOURCE_MANUAL);
    if (err != ESP_OK) {
      printf("Error: could not set time (%s)\n", esp_err_to_name(err));
      return 1;
    }
    printf("Clock set to %04d-%02d-%02d %02d:%02d:%02d UTC\n", y, mo, d, h, mi, s);
    return 0;
  }

  printf("usage: date [<YYYY-MM-DD> <HH:MM:SS>]  (UTC)\n");
  return 1;
}

static int cmd_ethernet(int argc, char **argv) {
  (void)argv;
  if (argc != 1)
    return 1;
  ethernet_share_snapshot_t snapshot = {0};
  ethernet_share_get(&snapshot);
  const uint8_t *ip = (const uint8_t *)&snapshot.ip;
  ESP_LOGI(TAG,
           "Ethernet state=%u stage=%s error=%s IP=%u.%u.%u.%u RX=%lu TX=%lu",
           (unsigned)snapshot.state,
           ethernet_share_stage_name(snapshot.stage),
           esp_err_to_name(snapshot.error),
           ip[0],
           ip[1],
           ip[2],
           ip[3],
           (unsigned long)snapshot.received,
           (unsigned long)snapshot.transmitted);
  if (snapshot.power_detail[0] != '\0')
    ESP_LOGI(TAG, "%s", snapshot.power_detail);
  led_signal_info();
  return 0;
}

#define AUDIT_COMMAND_ARGC       5
#define AUDIT_COMMAND_SHA_LENGTH 64U

static int cmd_ota_log(int argc, char **argv) {
  if (argc != AUDIT_COMMAND_ARGC || (strcmp(argv[1], "p4") != 0 && strcmp(argv[1], "c5") != 0) ||
      (strcmp(argv[2], "prepare") != 0 && strcmp(argv[2], "verified") != 0 &&
       strcmp(argv[2], "failed") != 0) ||
      strlen(argv[3]) != AUDIT_COMMAND_SHA_LENGTH ||
      strspn(argv[3], "0123456789abcdef") != AUDIT_COMMAND_SHA_LENGTH ||
      (strcmp(argv[4], "app") != 0 && strcmp(argv[4], "full") != 0))
    return 1;
  char detail[128];
  snprintf(detail, sizeof(detail), "mode=%s expected_elf_sha256=%s", argv[4], argv[3]);
  const char *event = strcmp(argv[2], "prepare") == 0    ? "host_update_started"
                      : strcmp(argv[2], "verified") == 0 ? "host_write_verified"
                                                         : "host_update_failed";
  esp_err_t error = ota_audit_record(
      "cable", argv[1], event, strcmp(argv[2], "failed") == 0 ? ESP_FAIL : ESP_OK, detail);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "OTA audit unavailable: %s", esp_err_to_name(error));
    return 1;
  }
  ESP_LOGI(TAG, "OTA audit saved");
  return 0;
}

void register_system_commands(void) {
  const esp_console_cmd_t audit_cmd = {
      .command = "ota-log",
      .help = "Record cable update: chip prepare|verified|failed ELF_SHA256 app|full",
      .func = &cmd_ota_log,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&audit_cmd));
  const esp_console_cmd_t cmd_ethernet_def = {
      .command = "ethernet",
      .help = "Show local Ethernet sharing state and retained power failure",
      .func = &cmd_ethernet,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_ethernet_def));

  const esp_console_cmd_t cmd_tasks_def = {
      .command = "tasks",
      .help = "List running FreeRTOS tasks",
      .hint = NULL,
      .func = &cmd_tasks,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_tasks_def));

  const esp_console_cmd_t cmd_stack_def = {
      .command = "stack",
      .help = "Stack budget report: allocated vs high-water free per task",
      .hint = NULL,
      .func = &cmd_stack,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_stack_def));

  const esp_console_cmd_t cmd_date_def = {
      .command = "date",
      .help = "Show or set the UTC wall-clock: date [<YYYY-MM-DD> <HH:MM:SS>]",
      .hint = NULL,
      .func = &cmd_date,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_date_def));

  const esp_console_cmd_t cmd_ip_def = {
      .command = "ip",
      .help = "Show network interfaces",
      .hint = NULL,
      .func = &cmd_ip,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_ip_def));

  const esp_console_cmd_t cmd_free_def = {
      .command = "free",
      .help = "Show remaining memory",
      .hint = NULL,
      .func = &cmd_free,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_free_def));

  const esp_console_cmd_t cmd_reboot_def = {
      .command = "reboot",
      .help = "Reboot the Highboy (P4)",
      .hint = NULL,
      .func = &cmd_reboot,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_reboot_def));

  const esp_console_cmd_t cmd_p4_def = {
      .command = "p4",
      .help = "P4: boot, light-sleep (display off), sleep (deep sleep), sleep-cancel",
      .hint = NULL,
      .func = &cmd_p4,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_p4_def));

  const esp_console_cmd_t cmd_firstboot_def = {
      .command = "firstboot",
      .help = "Clear the first-boot onboarding flag so it runs on the next reset",
      .hint = NULL,
      .func = &cmd_firstboot,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_firstboot_def));

  const esp_console_cmd_t cmd_capprep_def = {
      .command = "capprep",
      .help = "Skip onboarding (wizard + tips) and restart clean, for screen capture",
      .hint = NULL,
      .func = &cmd_capprep,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_capprep_def));

  const esp_console_cmd_t cmd_c5_def = {
      .command = "c5",
      .help = "C5: ota | ping | info | sync | reboot | download | rom | passthrough | release",
      .hint = NULL,
      .func = &cmd_c5,
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&cmd_c5_def));
}
