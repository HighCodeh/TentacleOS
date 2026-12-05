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


#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FINISHED 0x10c
#define ESP_INTR_FLAG_LEVEL1 1
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_SERVICE_HI 4
#define SYS_CORE_RADIO 1
#define USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS 1
#define USB_B_DESCRIPTOR_TYPE_INTERFACE 4
#define CDC_ACM_HOST_DEVICE_DISCONNECTED 1
#define CDC_ACM_HOST_ERROR 2
typedef void *QueueHandle_t;
typedef struct { int unused; } StaticQueue_t;
typedef void *usb_device_handle_t;
typedef struct { uint16_t idVendor, idProduct; } usb_device_desc_t;
typedef struct { uint8_t bLength, bDescriptorType; uint16_t wTotalLength; } usb_config_desc_t;
typedef struct { uint8_t bytes[9]; } usb_intf_desc_t;
typedef struct { unsigned num_clients, num_devices; } usb_host_lib_info_t;
typedef struct { int intr_flags; bool (*enum_filter_cb)(const usb_device_desc_t *, uint8_t *); } usb_host_config_t;
typedef void *cdc_acm_dev_hdl_t;
typedef struct { int type; } cdc_acm_host_dev_event_data_t;
typedef struct { size_t driver_task_stack_size; int driver_task_priority, xCoreID; void (*new_dev_cb)(usb_device_handle_t); } cdc_acm_host_driver_config_t;
typedef struct {
  unsigned connection_timeout_ms; size_t in_buffer_size, out_buffer_size;
  bool (*data_cb)(const uint8_t *, size_t, void *);
  void (*event_cb)(const cdc_acm_host_dev_event_data_t *, void *);
} cdc_acm_host_device_config_t;
typedef struct { uint32_t dwDTERate; uint8_t bCharFormat, bParityType, bDataBits; } cdc_acm_line_coding_t;
void *heap_caps_malloc(size_t,unsigned);
QueueHandle_t xQueueCreateStatic(unsigned,unsigned,uint8_t *,StaticQueue_t *);
int xQueueReceive(QueueHandle_t,void *,unsigned);
int xQueueSend(QueueHandle_t,const void *,unsigned);
int xQueueOverwrite(QueueHandle_t,const void *);
void xQueueReset(QueueHandle_t);
void vQueueDelete(QueueHandle_t);
int xTaskCreatePinnedToCoreWithCaps(void (*)(void *),const char *,unsigned,void *,unsigned,void *,unsigned,unsigned);
void vTaskDelay(unsigned);
void vTaskDeleteWithCaps(void *);
esp_err_t usb_host_install(const usb_host_config_t *);
esp_err_t usb_host_uninstall(void);
esp_err_t usb_host_lib_info(usb_host_lib_info_t *);
esp_err_t usb_host_device_free_all(void);
esp_err_t usb_host_lib_handle_events(unsigned,uint32_t *);
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t,const usb_device_desc_t **);
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t,const usb_config_desc_t **);
esp_err_t cdc_acm_host_install(const cdc_acm_host_driver_config_t *);
esp_err_t cdc_acm_host_uninstall(void);
esp_err_t cdc_acm_host_close(cdc_acm_dev_hdl_t);
esp_err_t cdc_acm_host_line_coding_set(cdc_acm_dev_hdl_t,const cdc_acm_line_coding_t *);
esp_err_t cdc_acm_host_set_control_line_state(cdc_acm_dev_hdl_t,bool,bool);
esp_err_t ch34x_vcp_open(unsigned,unsigned,const cdc_acm_host_device_config_t *,cdc_acm_dev_hdl_t *);
