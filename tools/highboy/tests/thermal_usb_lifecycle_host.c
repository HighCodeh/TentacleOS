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
#include <stdio.h>
#include <stdlib.h>
/* macOS declares POSIX daemon(); the embedded worker is translation-unit local. */
#define daemon thermal_test_daemon
#include "usb_thermal.c"
#undef daemon

static esp_err_t close_error, uninstall_error;
static unsigned clients, devices, cdc_calls, host_calls, close_calls, deleted, delays;
static bool sdk_global_gone;
void *heap_caps_malloc(size_t n, unsigned c) { (void)c; return malloc(n); }
QueueHandle_t xQueueCreateStatic(unsigned a,unsigned b,uint8_t *c,StaticQueue_t *d) { (void)a;(void)b;(void)c;return d; }
int xQueueReceive(QueueHandle_t a,void *b,unsigned c) { (void)a;(void)b;(void)c;return 0; }
int xQueueSend(QueueHandle_t a,const void *b,unsigned c) { (void)a;(void)b;(void)c;return pdTRUE; }
int xQueueOverwrite(QueueHandle_t a,const void *b) { (void)a;(void)b;return pdTRUE; }
void xQueueReset(QueueHandle_t a) { (void)a; }
void vQueueDelete(QueueHandle_t a) { assert(a);deleted++; }
int xTaskCreatePinnedToCoreWithCaps(void (*a)(void *),const char *b,unsigned c,void *d,unsigned e,void *f,unsigned g,unsigned h) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;return pdPASS; }
void vTaskDelay(unsigned n) { (void)n;delays++;assert(delays<1000); }
void vTaskDeleteWithCaps(void *a) { (void)a; }
esp_err_t usb_host_install(const usb_host_config_t *c) { (void)c;return ESP_OK; }
esp_err_t usb_host_uninstall(void) { assert(clients==0 && devices==0);host_calls++;return ESP_OK; }
esp_err_t usb_host_lib_info(usb_host_lib_info_t *i) { i->num_clients=clients;i->num_devices=devices;return ESP_OK; }
esp_err_t usb_host_device_free_all(void) { return ESP_OK; }
esp_err_t usb_host_lib_handle_events(unsigned n,uint32_t *f) { (void)n;*f=0;return ESP_OK; }
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t h,const usb_device_desc_t **d) { (void)h;(void)d;return ESP_FAIL; }
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t h,const usb_config_desc_t **d) { (void)h;(void)d;return ESP_FAIL; }
esp_err_t cdc_acm_host_install(const cdc_acm_host_driver_config_t *c) { (void)c;return ESP_OK; }
esp_err_t cdc_acm_host_uninstall(void) {
  cdc_calls++;
  if(sdk_global_gone) return ESP_ERR_INVALID_STATE;
  if(uninstall_error==ESP_ERR_NOT_FINISHED) sdk_global_gone=true;
  return uninstall_error;
}
esp_err_t cdc_acm_host_close(cdc_acm_dev_hdl_t h) { assert(h);close_calls++;return close_error; }
esp_err_t cdc_acm_host_line_coding_set(cdc_acm_dev_hdl_t h,const cdc_acm_line_coding_t *l) { (void)h;(void)l;return ESP_OK; }
esp_err_t cdc_acm_host_set_control_line_state(cdc_acm_dev_hdl_t h,bool a,bool b) { (void)h;(void)a;(void)b;return ESP_OK; }
esp_err_t ch34x_vcp_open(unsigned p,unsigned i,const cdc_acm_host_device_config_t *c,cdc_acm_dev_hdl_t *h) { (void)p;(void)i;(void)c;(void)h;return ESP_OK; }

static void prepare(void) {
  assert(s_storage==NULL);
  close_error=uninstall_error=ESP_OK;
  clients=devices=cdc_calls=host_calls=close_calls=deleted=delays=0;
  sdk_global_gone=false;
  s_has_host=s_has_cdc=true;
  s_is_cdc_draining=false;
  s_storage=malloc(32);assert(s_storage);
  s_rx=&s_rx_control;s_devices=&s_devices_control;s_device=&s_device_storage;
  atomic_store(&s_requires_restart,false);
  atomic_store(&s_is_daemon_done,true);
}
int main(void) {
  prepare();
  assert(usb_thermal_stop()==ESP_OK);
  assert(close_calls==1 && cdc_calls==1 && host_calls==1 && deleted==2 && !s_storage);
  assert(usb_thermal_stop()==ESP_OK && deleted==2);

  prepare();close_error=ESP_FAIL;
  assert(usb_thermal_stop()==ESP_FAIL);
  assert(s_device && s_storage && cdc_calls==0 && deleted==0);
  close_error=ESP_OK;assert(usb_thermal_stop()==ESP_OK);

  prepare();uninstall_error=ESP_ERR_NOT_FINISHED;clients=1;
  assert(usb_thermal_stop()==ESP_ERR_NOT_FINISHED);
  assert(cdc_calls==1 && host_calls==0 && deleted==0 && s_storage);
  assert(!s_has_cdc && s_is_cdc_draining && atomic_load(&s_requires_restart));
  assert(usb_thermal_stop()==ESP_ERR_NOT_FINISHED);
  assert(cdc_calls==1 && deleted==0); /* Recalling SDK uninstall would now fail INVALID_STATE. */
  clients=0;assert(usb_thermal_stop()==ESP_OK);
  assert(cdc_calls==1 && host_calls==1 && deleted==2 && !s_storage);
  assert(usb_thermal_start()==ESP_ERR_INVALID_STATE); /* SDK object leak quarantined until reboot. */

  prepare();devices=1;
  assert(usb_thermal_stop()==ESP_ERR_TIMEOUT);
  assert(cdc_calls==1 && deleted==0 && s_storage && host_calls==0);
  devices=0;assert(usb_thermal_stop()==ESP_OK);
  assert(cdc_calls==1 && deleted==2 && !s_storage);
  puts("USB lifecycle assertions passed");
  return 0;
}
