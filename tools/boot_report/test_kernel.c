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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
typedef int BaseType_t;
typedef void *TaskHandle_t;
#define ESP_OK 0
typedef int ota_recovery_state_t;
#define OTA_RECOVERY_TESTING 1
static int ota_migration_recovery_state(ota_recovery_state_t *out) {*out=0;return ESP_OK;}
static void esp_restart(void) {assert(0 && "unexpected recovery restart");}
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define pdPASS 1
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define INPUT_BTN_OK 1
#define INPUT_BTN_BACK 2
#define LV_SYMBOL_WARNING "warning"
#define pdMS_TO_TICKS(value) (value)
#define ESP_LOGE(...) fixture_log(__VA_ARGS__)
#define ESP_LOGW(...) fixture_log(__VA_ARGS__)
#define ESP_LOGI(...) fixture_log(__VA_ARGS__)
#define ESP_ERROR_CHECK(expr) assert((expr)==ESP_OK)
static void fixture_log(const char *tag,const char *format,...) {(void)tag;(void)format;}
static const char *esp_err_to_name(esp_err_t result) {(void)result;return "fixture";}
static unsigned s_sd,s_config,s_theme,s_radios,s_normal_ui,s_safe_ui,s_indev,s_lvgl,s_panel,s_monitor,s_complete,s_sound;
static int s_nvs_result,s_assets_result,s_panel_result,s_lvgl_result;
static bool s_required_ok=true,s_loop,s_combo,s_expect_ui=true;
static struct {unsigned info_color,warning_color,error_color,brightness;} g_config_led;
static struct {unsigned rotation;} g_config_screen;
static struct {unsigned volume;bool ui_sound_fx;} g_config_system={50,true};
static struct {bool enabled;struct {char ssid[33],password[65],ip_addr[16];unsigned max_conn;} ap;} g_config_wifi;
static struct {bool enabled,advertising;char name[32];uint8_t max_conn;} g_config_ble;
static unsigned s_wifi_config,s_ble_config,s_ble_init,s_ble_start,s_ble_adv;
static int s_ble_config_result;
static esp_err_t wifi_service_save_ap_config(const char *ssid,const char *password,uint8_t max_conn,const char *ip,bool enabled) {
  assert(strcmp(ssid,"Saved AP")==0 && strcmp(password,"password")==0);
  assert(max_conn==2 && strcmp(ip,"192.168.4.1")==0 && enabled==g_config_wifi.enabled);
  ++s_wifi_config;return ESP_OK;
}
static esp_err_t bluetooth_service_save_announce_config(const char *name,uint8_t max_conn) {
  assert(strcmp(name,"Saved BLE")==0 && max_conn==2);++s_ble_config;return s_ble_config_result;
}
static esp_err_t bluetooth_service_init(void) {++s_ble_init;return ESP_OK;}
static esp_err_t bluetooth_service_start(void) {assert(s_ble_init);++s_ble_start;return ESP_OK;}
static esp_err_t bluetooth_service_start_advertising(void) {assert(s_ble_start);++s_ble_adv;return ESP_OK;}
static bool s_board_ready;
static unsigned s_i2c_calls,s_charger_calls,s_typec_calls,s_usb_power_calls;
static int s_i2c_result,s_charger_result,s_typec_result;
static int init_i2c(void) {assert(s_board_ready);assert(++s_i2c_calls==1);return s_i2c_result;}
static int bq25896_init(void) {assert(s_i2c_calls==1 && s_i2c_result==ESP_OK);assert(++s_charger_calls==1);return s_charger_result;}
static int husb320_init(void) {assert(s_charger_calls==1);assert(++s_typec_calls==1);return s_typec_result;}
static int usb_power_init(void) {assert(s_i2c_calls==1);++s_usb_power_calls;return s_i2c_result==ESP_OK?s_charger_result:ESP_FAIL;}
static void assert_power_attempted(void) {
  assert(s_i2c_calls==1);
  assert(s_charger_calls==(s_i2c_result==ESP_OK));
  assert(s_typec_calls==(s_i2c_result==ESP_OK));
}
static int board_pins_init(void) {s_board_ready=true;return ESP_OK;}
static int nvs_flash_init(void) {assert(s_board_ready);assert_power_attempted();return s_nvs_result;}
static void boot_report_reset(void) {s_required_ok=true;}
static void boot_report_record(const char *name,bool required,int result) {(void)name;if(required && result!=0)s_required_ok=false;}
static bool boot_report_all_required_ok(void) {return s_required_ok;}
static bool boot_report_in_bootloop(void) {return s_loop;}
static void boot_report_complete(void) {++s_complete;}
static int storage_init(void) {assert_power_attempted();++s_sd;return ESP_OK;}
static int storage_assets_init(void) {assert_power_attempted();return s_assets_result;}
static bool storage_is_mounted(void) {return false;}
static int storage_check_health(void) {return ESP_OK;}
static int storage_remount(void) {return ESP_OK;}
static bool input_is_down(int button) {(void)button;return s_combo;}
static int st7789_init(void) {assert_power_attempted();++s_panel;return s_panel_result;}
static int lvgl_glue_init(void) {assert(s_panel_result==ESP_OK);++s_lvgl;return s_lvgl_result;}
static void lv_port_indev_init(void) {assert(s_lvgl_result==ESP_OK && s_panel_result==ESP_OK);++s_indev;}
static void ui_init(void) {assert(s_indev);++s_normal_ui;}
static void ui_init_safe_mode(void) {assert(s_indev);++s_safe_ui;}
static void sys_monitor_expect_ui(bool expected) {s_expect_ui=expected;}
static int sys_monitor_start(bool verbose) {(void)verbose;++s_monitor;return ESP_OK;}
static void tos_first_boot_setup(void) {++s_config;}
static void tos_config_load_all(void) {++s_config;}
static void tos_theme_load_from_sd(void) {++s_theme;}
static void cc1101_init(void) {++s_radios;}
static void bridge_manager_init(void) {++s_radios;}
static int boot_sound_play(const char *path) {assert(path[0]=='/');++s_sound;return ESP_OK;}
static void vTaskDelay(unsigned delay) {(void)delay;}
static void vTaskDelete(void *task) {(void)task;}
static int xTaskCreatePinnedToCore(void (*task)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *handle,unsigned core) {
  (void)task;(void)name;(void)stack;(void)arg;(void)priority;(void)handle;(void)core;return pdPASS;
}
static void heap_caps_register_failed_alloc_callback(void (*callback)(size_t,uint32_t,const char *)) {(void)callback;}
static void led_set_signal_config(unsigned a,unsigned b,unsigned c,unsigned d) {(void)a;(void)b;(void)c;(void)d;}
static int gpio_install_isr_service(unsigned flags) {(void)flags;return ESP_OK;}
static const void *board_service_controls(void) {return (void *)1;}
static void audio_i2s_bind_controls(const void *ops) {(void)ops;}
static void usb_mux_bind_controls(const void *ops) {(void)ops;}
static void audio_i2s_set_volume(uint8_t volume) {(void)volume;}
static bool lvgl_glue_is_ready(void) {return s_panel_result==ESP_OK && s_lvgl_result==ESP_OK;}
static bool lvgl_glue_is_landscape(void) {return false;}
static bool lvgl_glue_toggle_rotation(void) {return true;}
static bool spi_bridge_is_alive(void) {return true;}
static bool ui_acquire(void) {return false;}
static void ui_release(void) {}
static void msgbox_open(const char *icon,const char *message,const char *button,void *cb,void *ctx) {(void)icon;(void)message;(void)button;(void)cb;(void)ctx;}
#define FAKE(name) static int name(void) {return ESP_OK;}
FAKE(led_rgb_init) FAKE(led_signal_error) FAKE(console_service_init)
FAKE(time_sync_start) FAKE(sys_time_init) FAKE(boot_report_capture_crash) FAKE(sys_shutdown_init) FAKE(power_manager_init)
FAKE(lf_rfid_init) FAKE(spi_init) FAKE(input_manager_init) FAKE(storage_assets_print_info)
FAKE(battery_service_init) FAKE(config_sync_start) FAKE(buttons_init) FAKE(audio_i2s_init)
FAKE(wifi_service_init)
FAKE(usb_mux_init) FAKE(host_link_state_init) FAKE(host_link_stream_init) FAKE(host_link_init)
FAKE(host_link_cdc_init) FAKE(led_signal_warning) FAKE(led_signal_info)
/* MODULE */
static void reset(void) {s_board_ready=false;
  g_config_wifi.enabled=false;strcpy(g_config_wifi.ap.ssid,"Saved AP");strcpy(g_config_wifi.ap.password,"password");
  strcpy(g_config_wifi.ap.ip_addr,"192.168.4.1");g_config_wifi.ap.max_conn=2;
  g_config_ble.enabled=false;g_config_ble.advertising=true;strcpy(g_config_ble.name,"Saved BLE");g_config_ble.max_conn=2;
  s_wifi_config=s_ble_config=s_ble_init=s_ble_start=s_ble_adv=0;s_ble_config_result=ESP_OK;
  s_i2c_calls=s_charger_calls=s_typec_calls=s_usb_power_calls=0;
  s_i2c_result=s_charger_result=s_typec_result=ESP_OK;
  s_sd=s_config=s_theme=s_radios=s_normal_ui=s_safe_ui=s_indev=s_lvgl=s_panel=s_monitor=s_complete=s_sound=0;
  s_nvs_result=s_assets_result=s_panel_result=s_lvgl_result=ESP_OK;s_loop=s_combo=false;s_expect_ui=true;
}
static void minimal(void) {assert(s_usb_power_calls==0);assert(!s_wifi_config && !s_ble_config && !s_ble_init && !s_ble_start && !s_ble_adv);assert(s_config==0 && s_theme==0 && s_radios==0 && s_normal_ui==0 && s_sound==0 && s_monitor==1 && s_complete==1);}
int main(void) {
  reset();s_nvs_result=ESP_FAIL;assert(kernel_init()!=ESP_OK);minimal();assert(s_sd==0 && s_safe_ui==1);
  reset();s_loop=true;assert(kernel_init()!=ESP_OK);minimal();assert(s_sd==0 && s_safe_ui==1);
  reset();s_combo=true;assert(kernel_init()!=ESP_OK);minimal();assert(s_sd==0 && s_safe_ui==1);
  reset();s_assets_result=ESP_FAIL;assert(kernel_init()!=ESP_OK);minimal();assert(s_safe_ui==1);
  reset();s_loop=true;s_panel_result=ESP_FAIL;assert(kernel_init()!=ESP_OK);minimal();assert(!s_expect_ui && s_lvgl==0 && s_safe_ui==0 && s_panel==2);
  reset();s_loop=true;s_lvgl_result=ESP_FAIL;assert(kernel_init()!=ESP_OK);minimal();assert(!s_expect_ui && s_indev==0 && s_safe_ui==0);
  reset();s_lvgl_result=ESP_FAIL;assert(kernel_init()!=ESP_OK);assert(s_radios==0 && s_normal_ui==0 && s_monitor==1 && !s_expect_ui);
  reset();assert(kernel_init()==ESP_OK);assert(s_config==2 && s_theme==1 && s_radios==2 && s_normal_ui==1 && s_sound==1 && s_monitor==1 && s_complete==1);
  assert(s_usb_power_calls==1);
  assert(s_wifi_config==1 && s_ble_config==1 && !s_ble_init && !s_ble_start && !s_ble_adv);
  reset();g_config_wifi.enabled=true;g_config_ble.enabled=true;assert(kernel_init()==ESP_OK);
  assert(s_wifi_config==1 && s_ble_config==1 && s_ble_init==1 && s_ble_start==1 && s_ble_adv==1);
  reset();g_config_ble.enabled=true;g_config_ble.advertising=false;assert(kernel_init()==ESP_OK);
  assert(s_ble_init==1 && s_ble_start==1 && !s_ble_adv);
  reset();g_config_ble.enabled=true;s_ble_config_result=ESP_FAIL;assert(kernel_init()==ESP_OK);
  assert(s_ble_config==1 && !s_ble_init && !s_ble_start && !s_ble_adv);
  reset();s_i2c_result=ESP_FAIL;assert(kernel_init()==ESP_OK);assert_power_attempted();
  reset();s_charger_result=ESP_FAIL;assert(kernel_init()==ESP_OK);assert_power_attempted();
  reset();s_typec_result=ESP_FAIL;assert(kernel_init()==ESP_OK);assert_power_attempted();
  puts("PASS: boot restores saved radio settings; BLE stays off by default and gates startup/advertising on preferences and config success");
  puts("PASS: early power initialization precedes NVS/storage/display, runs once and tolerates bus/charger/Type-C failures");
  puts("PASS: real kernel recovery preserves NVS, skips config/SD/radios, gates UI on display/LVGL and completes healthy boot");
}
