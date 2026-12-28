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

#ifndef QM_TEST_HAL_H
#define QM_TEST_HAL_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_TIMEOUT 0x107
typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1U
#define MALLOC_CAP_8BIT 2U
#define pdTRUE 1
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_BACKGROUND 3
#define SYS_PRIO_BACKGROUND_LO 2
#define SYS_CORE_RADIO 0
#define RES_WIFI 0
#define RES_BLE 1
#define RES_LANE_MAIN 0
#define RES_OWNER_UI 2
#define USB_MSC_IDLE 0
typedef struct {uint8_t *bytes;size_t width,capacity,head,count;bool alive;} StaticQueue_t;
typedef StaticQueue_t *QueueHandle_t;
typedef struct {uint16_t freq_hz,dur_ms;} audio_note_t;
void *heap_caps_calloc(size_t,size_t,unsigned);
void *heap_caps_malloc(size_t,unsigned);
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *,uint32_t,void *,int,void *,int,unsigned);
void vTaskDeleteWithCaps(void *);
void vTaskDelay(uint32_t);
QueueHandle_t xQueueCreateStatic(size_t,size_t,uint8_t *,StaticQueue_t *);
int xQueueSend(QueueHandle_t,const void *,uint32_t);
int xQueueReceive(QueueHandle_t,void *,uint32_t);
void vQueueDelete(QueueHandle_t);
int64_t esp_timer_get_time(void);
uint32_t esp_random(void);
const char *esp_err_to_name(esp_err_t);
void led_signal_info(void);
void led_signal_warning(void);
void led_signal_error(void);
esp_err_t audio_i2s_play_song(const audio_note_t *,int,float);
bool vfs_sdcard_try_acquire(void);
void vfs_sdcard_release(void);
bool vfs_sdcard_is_mounted(void);
int usb_msc_get_state(void);
bool resource_available(int,int,int);
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
static inline uint16_t esp_rom_crc16_le(uint16_t value,const uint8_t *bytes,uint32_t length) {
 (void)bytes;(void)length;return value;
}
#endif
