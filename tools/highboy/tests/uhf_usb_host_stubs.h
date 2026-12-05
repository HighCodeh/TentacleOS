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
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_NOT_FINISHED 0x10c
#define ESP_INTR_FLAG_LEVEL1 1
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
typedef unsigned portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) fixture_enter_critical(lock)
#define portEXIT_CRITICAL(lock) fixture_exit_critical(lock)
void fixture_enter_critical(portMUX_TYPE *);
void fixture_exit_critical(portMUX_TYPE *);
#define SYS_PRIO_SERVICE_HI 4
#define SYS_CORE_RADIO 1
#define USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS 1
#define USB_HOST_LIB_EVENT_FLAGS_ALL_FREE 2
#define USB_HOST_CLIENT_EVENT_NEW_DEV 1
#define USB_HOST_CLIENT_EVENT_DEV_GONE 2
#define USB_TRANSFER_STATUS_COMPLETED 0
#define USB_B_DESCRIPTOR_TYPE_INTERFACE 4
#define USB_B_DESCRIPTOR_TYPE_ENDPOINT 5
typedef void *usb_device_handle_t;
typedef void *usb_host_client_handle_t;
typedef struct { uint16_t idVendor, idProduct; uint8_t bMaxPacketSize0; } usb_device_desc_t;
typedef struct __attribute__((packed)) { uint8_t bLength, bDescriptorType; uint16_t wTotalLength; uint8_t bNumInterfaces,bConfigurationValue,iConfiguration,bmAttributes,bMaxPower; } usb_config_desc_t;
typedef struct __attribute__((packed)) { uint8_t bmRequestType,bRequest; uint16_t wValue,wIndex,wLength; } usb_setup_packet_t;
typedef struct usb_transfer usb_transfer_t;
struct usb_transfer { uint8_t *data_buffer; size_t data_buffer_size; int num_bytes,actual_num_bytes,status; uint8_t bEndpointAddress; usb_device_handle_t device_handle; void (*callback)(usb_transfer_t *); void *context; };
typedef struct { int event; struct { uint8_t address; } new_dev; struct { usb_device_handle_t dev_hdl; } dev_gone; } usb_host_client_event_msg_t;
typedef struct { bool is_synchronous; unsigned max_num_event_msg; struct { void (*client_event_callback)(const usb_host_client_event_msg_t *,void *);void *callback_arg; } async; } usb_host_client_config_t;
typedef struct { unsigned num_clients,num_devices; } usb_host_lib_info_t;
typedef struct { int intr_flags; bool (*enum_filter_cb)(const usb_device_desc_t *, uint8_t *); } usb_host_config_t;
void *heap_caps_calloc(size_t,size_t,unsigned);
int xTaskCreatePinnedToCoreWithCaps(void (*)(void *),const char *,unsigned,void *,unsigned,void *,unsigned,unsigned);
void vTaskDeleteWithCaps(void *);
void vTaskDelay(unsigned);
int64_t esp_timer_get_time(void);
esp_err_t usb_host_install(const usb_host_config_t *);
esp_err_t usb_host_uninstall(void);
esp_err_t usb_host_lib_info(usb_host_lib_info_t *);
esp_err_t usb_host_device_free_all(void);
esp_err_t usb_host_lib_handle_events(unsigned,uint32_t *);
esp_err_t usb_host_lib_set_root_port_power(bool);
esp_err_t usb_host_client_register(const usb_host_client_config_t *,usb_host_client_handle_t *);
esp_err_t usb_host_client_deregister(usb_host_client_handle_t);
esp_err_t usb_host_client_handle_events(usb_host_client_handle_t,unsigned);
esp_err_t usb_host_device_open(usb_host_client_handle_t,uint8_t,usb_device_handle_t *);
esp_err_t usb_host_device_close(usb_host_client_handle_t,usb_device_handle_t);
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t,const usb_device_desc_t **);
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t,const usb_config_desc_t **);
esp_err_t usb_host_interface_claim(usb_host_client_handle_t,usb_device_handle_t,uint8_t,uint8_t);
esp_err_t usb_host_interface_release(usb_host_client_handle_t,usb_device_handle_t,uint8_t);
esp_err_t usb_host_endpoint_halt(usb_device_handle_t,uint8_t);
esp_err_t usb_host_endpoint_flush(usb_device_handle_t,uint8_t);
esp_err_t usb_host_transfer_alloc(size_t,int,usb_transfer_t **);
esp_err_t usb_host_transfer_free(usb_transfer_t *);
esp_err_t usb_host_transfer_submit(usb_transfer_t *);
esp_err_t usb_host_transfer_submit_control(usb_host_client_handle_t,usb_transfer_t *);
