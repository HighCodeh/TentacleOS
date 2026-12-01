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

#ifndef SLEEP_FIXTURE_H
#define SLEEP_FIXTURE_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT 7
#define SPI_POWER_ACTIVE 0
static inline uint8_t power_manager_companion_state(void) {return 1;}
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_NOT_SUPPORTED 4
#define ESP_ERR_INVALID_ARG 5
#define TOS_APP_NAME_CAP 16
#define RES_COUNT 2
#define RES_DISPLAY 1
#define RES_OWNER_UI 1
#define INPUT_BTN_COUNT 6
typedef int input_button_t;
typedef struct {int id,holder,used;} res_status_t;
typedef struct {bool present,vbus_present;} battery_snapshot_t;
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
static int64_t now_us = 1;
static bool busy,peer_busy,button,usb,app,battery_bad,mounted=true;
static bool resource_held,power_held,bridge_held,maintenance_held;
static int deep_calls,unmount_calls,cancel_calls,light_calls;
static int fail_stage, peer_requests, peer_resets;
static bool peer_capable=true, peer_intent;
static uint32_t activity;
static inline bool battery_service_get(battery_snapshot_t *b) {*b=(battery_snapshot_t){true,usb};return !battery_bad;}
static inline int64_t esp_timer_get_time(void) {return now_us;}
static inline bool power_manager_is_idle(void) {return !busy && !usb;}
static inline bool board_service_deep_sleep_supported(void) {return peer_capable;}
typedef struct {bool is_known,wifi_on,ble_on;} connection_settings_radio_state_t;
static inline void connection_settings_get_radios(connection_settings_radio_state_t *out){*out=(connection_settings_radio_state_t){true,false,false};}
static inline const char *board_service_idle_blocker(void){return "C5 other operation";}
static inline bool board_service_idle_confirmed(void) {return !peer_busy;}
static inline bool busb_host_owned(void) {return usb;}
static inline bool usb_mux_is_native(void) {return usb;}
static inline bool busb_msc_is_exposed(void) {return usb;}
static inline bool input_is_down(input_button_t b) {(void)b;return button;}
static inline uint32_t input_last_activity_ms(void) {return activity;}
static inline int tos_app_mgr_list(char names[][TOS_APP_NAME_CAP],int max) {(void)names;(void)max;return app;}
static inline int resource_snapshot(res_status_t *s,int max) {assert(max==2);s[0]=(res_status_t){0,0,busy};s[1]=(res_status_t){RES_DISPLAY,RES_OWNER_UI,1};return 2;}
static inline int resource_suspend_begin(void) {if(fail_stage==1)return ESP_FAIL;resource_held=true;return ESP_OK;}
static inline int power_manager_suspend_begin(void) {assert(resource_held);if(fail_stage==2)return ESP_FAIL;power_held=true;return ESP_OK;}
static inline int spi_bridge_maintenance_begin(void) {assert(power_held);if(fail_stage==3)return ESP_FAIL;maintenance_held=true;return ESP_OK;}
static inline int spi_bridge_lock(unsigned ms) {assert(ms && maintenance_held);if(fail_stage==4)return ESP_FAIL;bridge_held=true;return ESP_OK;}
static inline int board_pins_prepare_sleep(void) {assert(bridge_held);return fail_stage==5?ESP_FAIL:ESP_OK;}
static inline bool storage_is_mounted(void) {return mounted;}
static inline int storage_deinit(void) {++unmount_calls;if(fail_stage==6)return ESP_FAIL;mounted=false;return ESP_OK;}
static inline int storage_init(void) {mounted=true;return ESP_OK;}
static inline int board_pins_hold_c5_controls(void) {assert(!mounted);return fail_stage==7?ESP_FAIL:ESP_OK;}
static inline void board_pins_note_c5_sleep(bool value) {peer_intent=value;}
static inline int board_pins_wake_c5(void) {assert(bridge_held && peer_intent);peer_resets++;peer_intent=false;return ESP_OK;}
static inline int spi_bridge_request_deep_sleep_locked(unsigned ms) {
 assert(ms && bridge_held && !mounted && peer_intent);peer_requests++;
 if(fail_stage==11)return ESP_FAIL;
 if(fail_stage==12)return ESP_ERR_INVALID_STATE;
 if(fail_stage==13)activity++;
 return ESP_OK;
}
static inline int esp_deep_sleep_try_to_start(void) {assert(resource_held && power_held && maintenance_held && bridge_held && !mounted);++deep_calls;return ESP_FAIL;}
static inline int board_pins_cancel_sleep(void) {++cancel_calls;return ESP_OK;}
static inline void spi_bridge_unlock(void) {bridge_held=false;}
static inline void spi_bridge_maintenance_end(void) {maintenance_held=false;}
static inline void power_manager_suspend_cancel(void) {power_held=false;}
static inline void resource_suspend_cancel(void) {resource_held=false;}
static inline void led_clear(void) {}
static inline void led_signal_warning(void) {}
static inline void power_manager_sample_sleep_locks(void) {}
static unsigned sleep_led_calls;
static inline void led_signal_sleep(void) {++sleep_led_calls;}
static inline bool power_manager_external_power(void) {return usb;}
static inline int input_configure_wake_source(void) {return fail_stage==8?ESP_FAIL:ESP_OK;}
static inline int board_pins_prepare_light_sleep(void) {return fail_stage==9?ESP_FAIL:ESP_OK;}
static inline int power_manager_set_light_sleep(bool on) {(void)on;++light_calls;return fail_stage==10?ESP_FAIL:ESP_OK;}

#endif
