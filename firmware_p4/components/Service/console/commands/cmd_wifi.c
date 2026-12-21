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

#include "console_service.h"

#include <string.h>

#include "argtable3/argtable3.h"
#include "esp_console.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ap_scanner.h"
#include "beacon_spam.h"
#include "client_scanner.h"
#include "deauther_detector.h"
#include "evil_twin.h"
#include "common_ports.h"
#include "port_scanner.h"
#include "probe_monitor.h"
#include "signal_monitor.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "target_scanner.h"
#include "tos_flash_paths.h"
#include "wifi_deauther.h"
#include "led_control.h"
#include "wifi_service.h"
#include "wifi_sniffer.h"

#define PORT_SCAN_DEFAULT_LAST 1024
#define PORT_SCAN_POLL_MS      200
#define WIFI_MAC_BYTES         6

static const char *TAG = "CMD_WIFI";

// --- SCAN ---
static struct {
  struct arg_end *end;
} s_scan_args;

static int subcmd_scan(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_scan_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_scan_args.end, "wifi scan");
    return 1;
  }

  printf("Starting Wi-Fi Scan...\n");
  esp_err_t scan_err = wifi_service_scan();
  if (scan_err != ESP_OK) {
    led_signal_error(); // scan failed on the ESP/bridge
    printf("Scan failed: %s\n", esp_err_to_name(scan_err));
    return 1;
  }

  uint16_t count = wifi_service_get_ap_count();
  if (count > 0)
    led_signal_info(); // success with results
  else
    led_signal_warning(); // completed but found nothing
  printf("Found %d networks:\n", count);
  printf("%-32s | %-17s | %s | %s | %s\n", "SSID", "BSSID", "CH", "RSSI", "WPS");
  printf("--------------------------------------------------------------------------------\n");

  for (int i = 0; i < count; i++) {
    wifi_ap_record_t *rec = wifi_service_get_ap_record(i);
    if (rec) {
      printf("%-32s | %02x:%02x:%02x:%02x:%02x:%02x | %2d | %4d | %s\n",
             rec->ssid,
             rec->bssid[0],
             rec->bssid[1],
             rec->bssid[2],
             rec->bssid[3],
             rec->bssid[4],
             rec->bssid[5],
             rec->primary,
             rec->rssi,
             rec->wps ? "Yes" : "No ");
    }
  }
  return 0;
}

// --- CONNECT ---
static struct {
  struct arg_str *ssid;
  struct arg_str *password;
  struct arg_end *end;
} s_connect_args;

static int subcmd_connect(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_connect_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_connect_args.end, "wifi connect");
    return 1;
  }

  const char *ssid = s_connect_args.ssid->sval[0];
  const char *pass = (s_connect_args.password->count > 0) ? s_connect_args.password->sval[0] : NULL;

  printf("Connecting to '%s'...\n", ssid);
  esp_err_t err = wifi_service_connect_to_ap(ssid, pass);
  if (err == ESP_OK) {
    led_signal_info();
    printf("Connection request sent.\n");
  } else {
    led_signal_error();
    printf("Error initiating connection: %s\n", esp_err_to_name(err));
  }
  return 0;
}

// --- AP CONFIG ---
static struct {
  struct arg_str *ssid;
  struct arg_str *password;
  struct arg_end *end;
} s_ap_args;

static int subcmd_ap(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_ap_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_ap_args.end, "wifi ap");
    return 1;
  }

  const char *ssid = s_ap_args.ssid->sval[0];
  const char *pass = (s_ap_args.password->count > 0) ? s_ap_args.password->sval[0] : "";

  printf("Configuring AP: SSID='%s', Pass='%s'\n", ssid, pass);
  wifi_service_set_ap_ssid(ssid);
  wifi_service_set_ap_password(pass);
  printf("AP Configuration updated.\n");
  return 0;
}

// --- CONFIG ---
static struct {
  struct arg_int *enabled;
  struct arg_str *ip;
  struct arg_int *max_conn;
  struct arg_end *end;
} s_config_args;

static int subcmd_config(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_config_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_config_args.end, "wifi config");
    return 1;
  }

  if (s_config_args.enabled->count > 0) {
    bool en = (s_config_args.enabled->ival[0] != 0);
    printf("Setting Wi-Fi Enabled: %s\n", en ? "True" : "False");
    wifi_service_set_enabled(en);
  }

  if (s_config_args.ip->count > 0) {
    const char *ip = s_config_args.ip->sval[0];
    printf("Setting AP IP: %s\n", ip);
    wifi_service_set_ap_ip(ip);
  }

  if (s_config_args.max_conn->count > 0) {
    int max = s_config_args.max_conn->ival[0];
    printf("Setting Max Connections: %d\n", max);
    wifi_service_set_ap_max_conn((uint8_t)max);
  }

  return 0;
}

// --- SPAM ---
static struct {
  struct arg_lit *random;
  struct arg_lit *list;
  struct arg_lit *stop;
  struct arg_end *end;
} s_spam_args;

static int subcmd_spam(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_spam_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_spam_args.end, "wifi spam");
    return 1;
  }

  if (s_spam_args.stop->count > 0) {
    beacon_spam_stop();
    printf("Beacon spam stopped.\n");
    return 0;
  }

  if (s_spam_args.random->count > 0) {
    if (beacon_spam_start_random()) {
      printf("Random Beacon Spam started.\n");
    } else {
      printf("Failed to start Random Beacon Spam.\n");
    }
    return 0;
  }

  if (s_spam_args.list->count > 0) {
    if (beacon_spam_start_custom(FLASH_STORAGE_WIFI_BEACONS)) {
      printf("Custom List Beacon Spam started.\n");
    } else {
      printf("Failed to start Custom Beacon Spam (Check /assets/config/wifi/beacon_list.json).\n");
    }
    return 0;
  }

  printf("Usage: wifi spam -r (random) | -l (list) | -s (stop)\n");
  return 0;
}

// --- DEAUTH ---
static struct {
  struct arg_str *mac; // Target MAC
  struct arg_int *channel;
  struct arg_lit *stop;
  struct arg_end *end;
} s_deauth_args;

static int subcmd_deauth(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_deauth_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_deauth_args.end, "wifi deauth");
    return 1;
  }

  if (s_deauth_args.stop->count > 0) {
    wifi_deauther_stop();
    ESP_LOGI(TAG, "Deauther stopped");
    return 0;
  }

  if (s_deauth_args.mac->count == 0) {
    ESP_LOGE(TAG, "Target MAC required");
    led_signal_error();
    return 1;
  }

  const char *mac_str = s_deauth_args.mac->sval[0];
  uint8_t mac[6];
  int parsed = sscanf(mac_str,
                      "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                      &mac[0],
                      &mac[1],
                      &mac[2],
                      &mac[3],
                      &mac[4],
                      &mac[5]);

  if (parsed != 6) {
    ESP_LOGE(TAG, "Invalid MAC format. Use XX:XX:XX:XX:XX:XX");
    led_signal_error();
    return 1;
  }

  int channel = (s_deauth_args.channel->count > 0) ? s_deauth_args.channel->ival[0] : 1;

  wifi_ap_record_t target_ap;
  memset(&target_ap, 0, sizeof(wifi_ap_record_t));
  memcpy(target_ap.bssid, mac, 6);
  target_ap.primary = channel;

  if (!wifi_deauther_start(&target_ap, WIFI_DEAUTHER_TYPE_AUTO, true)) {
    ESP_LOGE(TAG, "Failed to start deauth session");
    return 1;
  }
  ESP_LOGI(TAG, "Deauth session started for %s (channel %d)", mac_str, channel);
  return 0;
}

// --- SNIFFER ---
static struct {
  struct arg_str *type; // beacon, probe, pwn (eapol/pmkid), raw
  struct arg_int *channel;
  struct arg_str *file;    // Save to file
  struct arg_lit *verbose; // Print to console
  struct arg_lit *stop;
  struct arg_end *end;
} s_sniff_args;

static int subcmd_sniff(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_sniff_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_sniff_args.end, "wifi sniff");
    return 1;
  }

  if (s_sniff_args.stop->count > 0) {
    wifi_sniffer_stop();
    printf("Sniffer stopped.\n");
    return 0;
  }

  wifi_sniffer_type_t type = WIFI_SNIFFER_TYPE_RAW;
  if (s_sniff_args.type->count > 0) {
    const char *t = s_sniff_args.type->sval[0];
    if (strcmp(t, "beacon") == 0)
      type = WIFI_SNIFFER_TYPE_BEACON;
    else if (strcmp(t, "probe") == 0)
      type = WIFI_SNIFFER_TYPE_PROBE;
    else if (strcmp(t, "pwn") == 0)
      type = WIFI_SNIFFER_TYPE_EAPOL;
  }

  uint8_t ch =
      (s_sniff_args.channel->count > 0) ? (uint8_t)s_sniff_args.channel->ival[0] : 0; // 0 = Hopping

  wifi_sniffer_set_verbose(s_sniff_args.verbose->count > 0);

  if (s_sniff_args.file->count > 0) {
    if (wifi_sniffer_start_capture(s_sniff_args.file->sval[0])) {
      if (wifi_sniffer_start_stream(type, ch, NULL)) {
        printf("Sniffer started (streaming to %s)\n", s_sniff_args.file->sval[0]);
      } else {
        wifi_sniffer_stop_capture();
        printf("Failed to start sniffer stream.\n");
      }
    } else {
      printf("Failed to open capture file.\n");
    }
  } else {
    if (wifi_sniffer_start(type, ch)) {
      printf("Sniffer started (RAM buffer).\n");
    } else {
      printf("Failed to start sniffer.\n");
    }
  }
  return 0;
}

// --- PROBE MONITOR ---
static struct {
  struct arg_lit *start;
  struct arg_lit *stop;
  struct arg_end *end;
} s_probe_args;

static int subcmd_probe(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_probe_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_probe_args.end, "wifi probe");
    return 1;
  }

  if (s_probe_args.stop->count > 0) {
    probe_monitor_stop();
    printf("Probe monitor stopped.\n");
    return 0;
  }

  if (probe_monitor_start()) {
    printf("Probe monitor started. Use 'wifi status' to see results count.\n");
  } else {
    printf("Failed to start probe monitor.\n");
  }
  return 0;
}

// --- CLIENT SCAN ---
static struct {
  struct arg_lit *start;
  struct arg_lit *stop;
  struct arg_end *end;
} s_clients_args;

static int subcmd_clients(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_clients_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_clients_args.end, "wifi clients");
    return 1;
  }

  if (s_clients_args.stop->count > 0) {
    // client scanner stops automatically usually, but we can force it by stopping global sniffer
    wifi_service_promiscuous_stop();
    printf("Client scanner stopped.\n");
    return 0;
  }

  if (client_scanner_start()) {
    printf("Client scanner started (15s duration).\n");
  } else {
    printf("Failed to start client scanner.\n");
  }
  return 0;
}

// --- TARGET SCAN ---
static struct {
  struct arg_str *mac;
  struct arg_int *channel;
  struct arg_lit *stop;
  struct arg_end *end;
} s_target_args;

static int subcmd_target(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_target_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_target_args.end, "wifi target");
    return 1;
  }

  if (s_target_args.stop->count > 0) {
    // No explicit stop function in public API except destroying task?
    // Usually stops itself. Force stop sniff.
    wifi_service_promiscuous_stop();
    printf("Target scanner stopped.\n");
    return 0;
  }

  if (s_target_args.mac->count == 0 || s_target_args.channel->count == 0) {
    printf("Error: Target MAC and Channel required.\n");
    return 1;
  }

  const char *mac_str = s_target_args.mac->sval[0];
  uint8_t mac[6];
  sscanf(mac_str,
         "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
         &mac[0],
         &mac[1],
         &mac[2],
         &mac[3],
         &mac[4],
         &mac[5]);
  uint8_t ch = (uint8_t)s_target_args.channel->ival[0];

  if (target_scanner_start(mac, ch)) {
    printf("Target scanner started for %s on Ch %d.\n", mac_str, ch);
  } else {
    printf("Failed to start target scanner.\n");
  }
  return 0;
}

// --- EVIL TWIN ---
static struct {
  struct arg_str *ssid;
  struct arg_lit *stop;
  struct arg_end *end;
} s_evil_args;

static int subcmd_evil(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_evil_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_evil_args.end, "wifi evil");
    return 1;
  }

  if (s_evil_args.stop->count > 0) {
    evil_twin_stop_attack();
    printf("Evil Twin stopped.\n");
    return 0;
  }

  if (s_evil_args.ssid->count > 0) {
    const char *ssid = s_evil_args.ssid->sval[0];
    evil_twin_start_attack(ssid);
    printf("Evil Twin started with SSID: %s\n", ssid);
    return 0;
  }

  printf("Usage: wifi evil -ssid <ssid> | --stop (stop)\n");
  return 0;
}

// --- PORT SCAN ---
static struct {
  struct arg_str *ip;
  struct arg_int *min;
  struct arg_int *max;
  struct arg_lit *common;
  struct arg_str *protocol;
  struct arg_end *end;
} s_port_args;

static int subcmd_portscan(int argc, char **argv) {
  int nerrors = arg_parse(argc, argv, (void **)&s_port_args);
  if (nerrors != 0) {
    arg_print_errors(stderr, s_port_args.end, "wifi portscan");
    return 1;
  }

  if (s_port_args.ip->count == 0) {
    printf("Error: IP required.\n");
    return 1;
  }

  port_scanner_config_t config = {.target_mode = PORT_SCANNER_HOST,
                                  .port_mode = s_port_args.common->count > 0
                                                   ? PORT_SCANNER_COMMON_PORTS
                                                   : PORT_SCANNER_CUSTOM_PORTS};
  if (s_port_args.protocol->count > 0) {
    const char *protocol = s_port_args.protocol->sval[0];
    if (strcmp(protocol, "udp") == 0)
      config.protocol_mode = PORT_SCANNER_UDP;
    else if (strcmp(protocol, "both") == 0)
      config.protocol_mode = PORT_SCANNER_BOTH;
    else if (strcmp(protocol, "tcp") != 0) {
      ESP_LOGW(TAG, "Protocol must be tcp, udp or both");
      led_signal_warning();
      return 1;
    }
  }
  snprintf(config.target, sizeof(config.target), "%s", s_port_args.ip->sval[0]);
  snprintf(config.ports,
           sizeof(config.ports),
           "%d-%d",
           s_port_args.min->count > 0 ? s_port_args.min->ival[0] : 1,
           s_port_args.max->count > 0 ? s_port_args.max->ival[0] : PORT_SCAN_DEFAULT_LAST);
  esp_err_t error = port_scanner_start(&config);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Cannot start port scan: %s", esp_err_to_name(error));
    led_signal_warning();
    return 1;
  }
  port_scanner_snapshot_t status;
  do {
    vTaskDelay(pdMS_TO_TICKS(PORT_SCAN_POLL_MS));
    port_scanner_get_snapshot(&status);
  } while (status.is_busy);
  ESP_LOGI(TAG,
           "Scan: %lu found, %u retained, %s",
           (unsigned long)status.found,
           status.stored,
           esp_err_to_name(status.error));
  for (uint16_t i = 0; i < status.stored; ++i) {
    port_scan_result_t result;
    if (port_scanner_get_result(i, &result))
      ESP_LOGI(TAG,
               "%s:%d/%s %s: %s",
               result.ip_str,
               result.port,
               result.protocol == PORT_SCAN_PROTO_TCP ? "TCP" : "UDP",
               result.status == PORT_SCAN_STATUS_OPEN       ? "OPEN"
               : result.status == PORT_SCAN_STATUS_FILTERED ? "FILTERED"
                                                            : "OPEN|FILTERED",
               result.banner);
  }
  if (status.error != ESP_OK)
    return 1;
  return 0;
}

// --- STATUS ---
static int subcmd_region(int argc, char **argv) {
  if (argc > 2 || (argc == 2 && strcmp(argv[1], "list") != 0 &&
                   wifi_region_find(argv[1]) == WIFI_REGION_NOT_FOUND)) {
    printf("Usage: wifi region [list|CC]\n");
    return 1;
  }
  if (argc == 2 && strcmp(argv[1], "list") == 0) {
    for (size_t index = 0; index < WIFI_REGION_COUNT; ++index)
      printf("%s  %s\n", WIFI_REGIONS[index].code, WIFI_REGIONS[index].name);
    return 0;
  }
  wifi_region_state_t region = {0};
  esp_err_t error =
      argc == 2 ? wifi_service_set_region(argv[1], &region) : wifi_service_get_region(&region);
  if (error != ESP_OK) {
    printf("Wi-Fi region unavailable: %s\n", esp_err_to_name(error));
    if (error == ESP_ERR_INVALID_STATE)
      printf("Stop scans/sessions and disconnect the uplink before changing region.\n");
    ESP_LOGW(TAG, "Wi-Fi region command failed: %s", esp_err_to_name(error));
    led_signal_warning();
    return 1;
  }
  int32_t index = wifi_region_find(region.code);
  printf("Wi-Fi region: %s (%s), %s\n",
         region.code,
         index >= 0 ? WIFI_REGIONS[index].name : "Unknown",
         region.is_auto ? "automatic country policy" : "selected country policy");
  printf("2.4 GHz channels: %u-%u\n",
         region.first_channel,
         region.first_channel + region.channel_count - 1U);
  printf("5 GHz channel mask: 0x%08lx; AP/DFS limits still apply\n",
         (unsigned long)region.channel_mask);
  if (argc == 2) {
    ESP_LOGI(TAG, "Wi-Fi region %s applied and saved", region.code);
    led_signal_info();
  }
  return 0;
}

static int subcmd_status(int argc, char **argv) {
  printf("--- Wi-Fi Status ---\n");
  printf("Service Active: %s\n", wifi_service_is_active() ? "Yes" : "No");

  const char *conn_ssid = wifi_service_get_connected_ssid();
  printf("Connected STA:  %s\n", conn_ssid ? conn_ssid : "Disconnected");

  spi_header_t resp_hdr = {0};
  uint8_t resp_buf[SPI_MAX_PAYLOAD] = {0};

  uint8_t iface_sta = 0;
  if (spi_bridge_send_command(
          SPI_ID_WIFI_GET_MAC, &iface_sta, 1, &resp_hdr, resp_buf, sizeof(resp_buf), 2000) ==
          ESP_OK &&
      resp_hdr.length == WIFI_MAC_BYTES) {
    printf("MAC STA:        %02x:%02x:%02x:%02x:%02x:%02x\n",
           resp_buf[0],
           resp_buf[1],
           resp_buf[2],
           resp_buf[3],
           resp_buf[4],
           resp_buf[5]);
  } else {
    printf("MAC STA:        unavailable\n");
  }

  uint8_t iface_ap = 1;
  if (spi_bridge_send_command(
          SPI_ID_WIFI_GET_MAC, &iface_ap, 1, &resp_hdr, resp_buf, sizeof(resp_buf), 2000) ==
          ESP_OK &&
      resp_hdr.length == WIFI_MAC_BYTES) {
    printf("MAC AP:         %02x:%02x:%02x:%02x:%02x:%02x\n",
           resp_buf[0],
           resp_buf[1],
           resp_buf[2],
           resp_buf[3],
           resp_buf[4],
           resp_buf[5]);
  } else {
    printf("MAC AP:         unavailable\n");
  }

  printf("--- Applications ---\n");
  printf("Beacon Spam:    %s\n", beacon_spam_is_running() ? "RUNNING" : "Stopped");
  printf("Deauther:       %s\n", wifi_deauther_is_running() ? "RUNNING" : "Stopped");
  // pcap_buffer is private, using packet count as proxy for activity or just generic status
  printf("Sniffer Pkts:   %lu\n", wifi_sniffer_get_packet_count());
  printf("Deauth Det:     %lu events detected\n", deauther_detector_get_count());

  return 0;
}

// =============================================================================
// MAIN WIFI COMMAND DISPATCHER
// =============================================================================

static int cmd_wifi(int argc, char **argv) {
  if (argc < 2) {
    printf("Usage: wifi <command> [options]\n\n");
    printf("Commands:\n");
    printf("  scan       Scan networks\n");
    printf("  connect    Connect to AP\n");
    printf("             -s <ssid> -p <pass>\n");
    printf("  ap         Config Hotspot\n");
    printf("             -s <ssid> -p <pass>\n");
    printf("  config     Advanced Config\n");
    printf("             -e <0/1> (Enable) | -i <ip> | -m <max_conn>\n");
    printf("  spam       Beacon Spam Attack\n");
    printf("             -r (Random) | -l (List) | -s (Stop)\n");
    printf("  deauth     Deauth Attack\n");
    printf("             -t <mac> [-c <ch>] | -s (Stop)\n");
    printf("  sniff      Packet Sniffer\n");
    printf("             -t <type> -c <ch> -f <file> -v (Verbose) | -s (Stop)\n");
    printf("  probe      Probe Request Monitor\n");
    printf("             start | -s (Stop)\n");
    printf("  clients    Scan Connected Clients\n");
    printf("             start | -s (Stop)\n");
    printf("  target     Target Scan\n");
    printf("             -t <mac> -c <ch> | -s (Stop)\n");
    printf("  evil       Evil Twin Attack\n");
    printf("             -s <ssid> | -s (Stop)\n");
    printf("  portscan   Port Scanner\n");
    printf("             -i <ip> [-min <port>] [-max <port>]\n");
    printf("  region     Show, list or select country: [list|CC]\n");
    printf("  status     Show current status\n");
    return 0;
  }
  const char *subcmd = argv[1];
  int sub_argc = argc - 1;
  char **sub_argv = &argv[1];

  if (strcmp(subcmd, "scan") == 0)
    return subcmd_scan(sub_argc, sub_argv);
  if (strcmp(subcmd, "connect") == 0)
    return subcmd_connect(sub_argc, sub_argv);
  if (strcmp(subcmd, "ap") == 0)
    return subcmd_ap(sub_argc, sub_argv);
  if (strcmp(subcmd, "config") == 0)
    return subcmd_config(sub_argc, sub_argv);
  if (strcmp(subcmd, "spam") == 0)
    return subcmd_spam(sub_argc, sub_argv);
  if (strcmp(subcmd, "deauth") == 0)
    return subcmd_deauth(sub_argc, sub_argv);
  if (strcmp(subcmd, "region") == 0)
    return subcmd_region(sub_argc, sub_argv);
  if (strcmp(subcmd, "status") == 0)
    return subcmd_status(sub_argc, sub_argv);
  // New Commands
  if (strcmp(subcmd, "sniff") == 0)
    return subcmd_sniff(sub_argc, sub_argv);
  if (strcmp(subcmd, "probe") == 0)
    return subcmd_probe(sub_argc, sub_argv);
  if (strcmp(subcmd, "clients") == 0)
    return subcmd_clients(sub_argc, sub_argv);
  if (strcmp(subcmd, "target") == 0)
    return subcmd_target(sub_argc, sub_argv);
  if (strcmp(subcmd, "evil") == 0)
    return subcmd_evil(sub_argc, sub_argv);
  if (strcmp(subcmd, "portscan") == 0)
    return subcmd_portscan(sub_argc, sub_argv);

  printf("Unknown wifi command: %s\n", subcmd);
  return 1;
}

void register_wifi_commands(void) {
  // Initialize Arg Tables
  s_scan_args.end = arg_end(1);

  s_connect_args.ssid = arg_str1("s", "ssid", "<ssid>", "Network SSID");
  s_connect_args.password = arg_str0("p", "pass", "<password>", "Password");
  s_connect_args.end = arg_end(1);

  s_ap_args.ssid = arg_str1("s", "ssid", "<ssid>", "AP SSID");
  s_ap_args.password = arg_str0("p", "pass", "<password>", "AP Password");
  s_ap_args.end = arg_end(1);

  s_config_args.enabled = arg_int0("e", "enabled", "<0/1>", "Enable/Disable Wi-Fi");
  s_config_args.ip = arg_str0("i", "ip", "<ip>", "Static IP");
  s_config_args.max_conn = arg_int0("m", "max", "<val>", "Max Connections");
  s_config_args.end = arg_end(1);

  s_spam_args.random = arg_lit0("r", "random", "Random SSIDs");
  s_spam_args.list = arg_lit0("l", "list", "Use beacon_list.json");
  s_spam_args.stop = arg_lit0("s", "stop", "Stop spam");
  s_spam_args.end = arg_end(1);

  s_deauth_args.mac = arg_str0("t", "target", "<mac>", "Target BSSID");
  s_deauth_args.channel = arg_int0("c", "channel", "<ch>", "Channel");
  s_deauth_args.stop = arg_lit0("s", "stop", "Stop attack");
  s_deauth_args.end = arg_end(1);

  s_sniff_args.type = arg_str0("t", "type", "<beacon|probe|pwn|raw>", "Sniff Type");
  s_sniff_args.channel = arg_int0("c", "channel", "<ch>", "Channel (0=Hop)");
  s_sniff_args.file = arg_str0("f", "file", "<path>", "Save to .pcap");
  s_sniff_args.verbose = arg_lit0("v", "verbose", "Print packets");
  s_sniff_args.stop = arg_lit0("s", "stop", "Stop sniffer");
  s_sniff_args.end = arg_end(1);

  s_probe_args.start = arg_lit0(NULL, "start", "Start monitor");
  s_probe_args.stop = arg_lit0("s", "stop", "Stop monitor");
  s_probe_args.end = arg_end(1);

  s_clients_args.start = arg_lit0(NULL, "start", "Start scan");
  s_clients_args.stop = arg_lit0("s", "stop", "Stop scan");
  s_clients_args.end = arg_end(1);

  s_target_args.mac = arg_str0("t", "target", "<mac>", "BSSID");
  s_target_args.channel = arg_int0("c", "channel", "<ch>", "Channel");
  s_target_args.stop = arg_lit0("s", "stop", "Stop scan");
  s_target_args.end = arg_end(1);

  s_evil_args.ssid = arg_str0("s", "ssid", "<ssid>", "Fake AP Name");
  s_evil_args.stop = arg_lit0(NULL, "stop", "Stop attack"); // arg_lit0 name fixed to match flag
  s_evil_args.end = arg_end(1);

  s_port_args.ip = arg_str1("i", "ip", "<ip>", "Target IP");
  s_port_args.min = arg_int0(NULL, "min", "<port>", "Start Port");
  s_port_args.max = arg_int0(NULL, "max", "<port>", "End Port");
  s_port_args.common = arg_lit0(NULL, "common-ports", "Scan only the common ports");
  s_port_args.protocol =
      arg_str0(NULL, "protocol", "<tcp|udp|both>", "Scan transport (default tcp)");
  s_port_args.end = arg_end(2);

  const esp_console_cmd_t wifi_cmd = {.command = "wifi",
                                      .help = "Wi-Fi Management & Attacks",
                                      .hint = "<scan|connect|ap|spam|deauth|sniff|evil|...> ...",
                                      .func = &cmd_wifi,
                                      .argtable = NULL};
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_console_cmd_register(&wifi_cmd));
}
