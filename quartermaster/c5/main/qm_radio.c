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

#include "qm_core.h"
#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/spi_slave.h"
#include "driver/gpio.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "board_pins.h"
#include "pin_def.h"
#include "sys_prio.h"
#define QM_QUEUE_CAPACITY 256
#define QM_LEASE_MS 3000U
#define QM_WIFI_AP_LIMIT 128
static QueueHandle_t s_records;
static StaticQueue_t s_records_control;
static atomic_bool s_recording, s_scanning, s_wifi_ok, s_ble_ready, s_ble_active, s_amp, s_amp_actual;
static atomic_bool s_usb_disabled,s_usb_actual;
static atomic_uint s_dropped, s_observation_sequence, s_last_host;
static uint8_t s_ble_address;
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static void enqueue(qm_observation_t *observation) {
  observation->sequence = atomic_fetch_add(&s_observation_sequence, 1) + 1;
  if (xQueueSend(s_records, observation, 0) != pdTRUE) atomic_fetch_add(&s_dropped, 1);
}
static int ble_event(struct ble_gap_event *event, void *context) {
  (void)context;
  if (event->type == BLE_GAP_EVENT_DISC && atomic_load(&s_recording)) {
    qm_observation_t observation = {0};
    observation.source = QM_BLE; observation.address_type = event->disc.addr.type;
    observation.rssi = event->disc.rssi; observation.received_ms = now_ms();
    for (unsigned i = 0; i < 6; i++) observation.mac[i] = event->disc.addr.val[5-i];
    observation.adv_length = event->disc.length_data < QM_BLE_BYTES ? event->disc.length_data : QM_BLE_BYTES;
    memcpy(observation.adv, event->disc.data, observation.adv_length);
    for (unsigned offset = 0; offset + 1 < observation.adv_length;) {
      unsigned length = observation.adv[offset];
      if (!length || offset + length + 1 > observation.adv_length) break;
      uint8_t type = observation.adv[offset+1];
      if (type == 8 || type == 9) {
        unsigned count = length - 1; if (count >= QM_NAME_BYTES) count = QM_NAME_BYTES-1;
        memcpy(observation.name, observation.adv + offset + 2, count); observation.name[count]=0;
      }
      offset += length + 1;
    }
    enqueue(&observation);
  } else if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) atomic_store(&s_ble_active, false);
  return 0;
}
static void ble_sync(void) {
  if (ble_hs_id_infer_auto(0, &s_ble_address) == 0) atomic_store(&s_ble_ready, true);
}
static void ble_reset(int reason) {
  (void)reason; atomic_store(&s_ble_ready, false); atomic_store(&s_ble_active, false);
}
static void ble_host(void *argument) { (void)argument; nimble_port_run(); vTaskDelete(NULL); }
static void radio_control(void *argument) {
  (void)argument;
  for (;;) {
    if (now_ms() - atomic_load(&s_last_host) > QM_LEASE_MS) {
      atomic_store(&s_recording, false); atomic_store(&s_amp, false); atomic_store(&s_usb_disabled,false);
    }
    bool usb_disabled=atomic_load(&s_usb_disabled);
    if (gpio_set_level(GPIO_USB_MUX_OE_PIN,usb_disabled)==ESP_OK) atomic_store(&s_usb_actual,usb_disabled);
    bool requested_amp=atomic_load(&s_amp);
    if (gpio_set_level(GPIO_AUDIO_EN_PIN,requested_amp)==ESP_OK) atomic_store(&s_amp_actual,requested_amp);
    if (atomic_load(&s_ble_ready)) {
      if (atomic_load(&s_recording) && !atomic_load(&s_ble_active)) {
        struct ble_gap_disc_params parameters = {0};
        parameters.passive = 1; parameters.itvl = 160; parameters.window = 80;
        parameters.filter_duplicates = 0;
        int result = ble_gap_disc(s_ble_address, BLE_HS_FOREVER, &parameters, ble_event, NULL);
        if (result == 0 || result == BLE_HS_EALREADY) atomic_store(&s_ble_active, true);
      } else if (!atomic_load(&s_recording) && atomic_load(&s_ble_active)) {
        int result=ble_gap_disc_cancel();
        if (result==BLE_HS_EALREADY) atomic_store(&s_ble_active,false);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}
static void wifi_scan(void *argument) {
  (void)argument;
  wifi_ap_record_t *access_points = heap_caps_calloc(QM_WIFI_AP_LIMIT, sizeof(*access_points), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (access_points == NULL) { atomic_store(&s_wifi_ok, false); vTaskDelete(NULL); return; }
  for (;;) {
    if (!atomic_load(&s_recording) || !atomic_load(&s_wifi_ok)) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    wifi_scan_config_t scan = {0}; scan.show_hidden = true; scan.scan_type = WIFI_SCAN_TYPE_PASSIVE;
    scan.scan_time.passive = 120;
    atomic_store(&s_scanning, true);
    if (!atomic_load(&s_recording)) { atomic_store(&s_scanning,false); continue; }
    uint32_t scan_started = now_ms();
    esp_err_t result = esp_wifi_scan_start(&scan, true);
    if (result == ESP_OK) {
      uint16_t count = QM_WIFI_AP_LIMIT, total = 0;
      esp_wifi_scan_get_ap_num(&total);
      if (total > QM_WIFI_AP_LIMIT) atomic_fetch_add(&s_dropped, total - QM_WIFI_AP_LIMIT);
      result = esp_wifi_scan_get_ap_records(&count, access_points);
      if (result == ESP_OK) for (uint16_t i = 0; i < count; i++) {
        qm_observation_t observation = {0};
        observation.source = QM_WIFI; observation.rssi = access_points[i].rssi;
        observation.auth = (uint8_t)access_points[i].authmode; observation.channel = access_points[i].primary;
        // Scan summaries have no per-AP timestamp. Use the sweep start conservatively.
        observation.received_ms = scan_started;
        memcpy(observation.mac, access_points[i].bssid, 6);
        memcpy(observation.name, access_points[i].ssid, 32); observation.name[32]=0;
        enqueue(&observation);
      }
    }
    if (result != ESP_OK) { esp_wifi_clear_ap_list(); atomic_fetch_add(&s_dropped, 1); }
    atomic_store(&s_scanning, false);
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}
static void bridge(void *argument) {
  (void)argument;
  qm_wire_t *tx = heap_caps_calloc(1, sizeof(*tx), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  qm_wire_t *rx = heap_caps_calloc(1, sizeof(*rx), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  ESP_ERROR_CHECK(tx && rx ? ESP_OK : ESP_ERR_NO_MEM);
  spi_bus_config_t bus = {.mosi_io_num=GPIO_BRIDGE_MOSI_PIN,.miso_io_num=GPIO_BRIDGE_MISO_PIN,
    .sclk_io_num=GPIO_BRIDGE_SCLK_PIN,.quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=QM_WIRE_BYTES};
  spi_slave_interface_config_t interface = {.spics_io_num=GPIO_BRIDGE_CS_PIN,.mode=0,.queue_size=2};
  ESP_ERROR_CHECK(spi_slave_initialize(SPI2_HOST,&bus,&interface,SPI_DMA_CH_AUTO));
  uint32_t epoch = esp_random(); if (!epoch) epoch=1;
  uint32_t sequence = 1;
  for (;;) {
    if (tx->count == 0) {
      while (tx->count < QM_WIRE_RECORDS && xQueueReceive(s_records, &tx->records[tx->count], 0) == pdTRUE) tx->count++;
      tx->sequence = sequence++;
    }
    tx->epoch=epoch; tx->now_ms=now_ms(); tx->dropped=atomic_load(&s_dropped);
    tx->flags = (atomic_load(&s_wifi_ok) ? QM_FLAG_RADIO_OK : 0) |
      (atomic_load(&s_ble_active) ? QM_FLAG_BLE_OK : 0) |
      (atomic_load(&s_scanning) ? QM_FLAG_SCANNING : 0) |
      (atomic_load(&s_amp_actual) ? QM_FLAG_AMPLIFIER : 0) |
      (atomic_load(&s_usb_actual) ? QM_FLAG_USB_DISABLED : 0);
    if (!atomic_load(&s_recording) && !atomic_load(&s_scanning) && !atomic_load(&s_ble_active) &&
        uxQueueMessagesWaiting(s_records)==0 && tx->count==0) tx->flags |= QM_FLAG_DRAINED;
    qm_wire_seal(tx); memset(rx,0,sizeof(*rx));
    spi_slave_transaction_t transaction = {.length=QM_WIRE_BYTES*8,.tx_buffer=tx,.rx_buffer=rx};
    if (spi_slave_transmit(SPI2_HOST,&transaction,portMAX_DELAY)!=ESP_OK ||
        transaction.trans_len!=QM_WIRE_BYTES*8 || !qm_wire_valid(rx)) continue;
    atomic_store(&s_last_host,now_ms());
    atomic_store(&s_recording,(rx->flags & QM_FLAG_RECORD)!=0);
    atomic_store(&s_usb_disabled,(rx->flags & QM_FLAG_USB_DISABLED)!=0);
    atomic_store(&s_amp,(rx->flags & QM_FLAG_AMPLIFIER)!=0);
    if (rx->epoch==epoch && rx->acknowledgement==tx->sequence) tx->count=0;
  }
}
void app_main(void) {
  ESP_ERROR_CHECK(board_pins_init());
  ESP_ERROR_CHECK(nvs_flash_init());
  ESP_ERROR_CHECK(esp_netif_init()); ESP_ERROR_CHECK(esp_event_loop_create_default());
  wifi_init_config_t wifi=WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&wifi)); ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA)); ESP_ERROR_CHECK(esp_wifi_start());
  ESP_ERROR_CHECK(esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO));
  atomic_store(&s_wifi_ok,true);
  uint8_t *queue_storage=heap_caps_malloc(QM_QUEUE_CAPACITY*sizeof(qm_observation_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  ESP_ERROR_CHECK(queue_storage ? ESP_OK : ESP_ERR_NO_MEM);
  s_records=xQueueCreateStatic(QM_QUEUE_CAPACITY,sizeof(qm_observation_t),queue_storage,&s_records_control);
  ESP_ERROR_CHECK(s_records ? ESP_OK : ESP_ERR_NO_MEM);
  ESP_ERROR_CHECK(nimble_port_init()); ble_hs_cfg.sync_cb=ble_sync; ble_hs_cfg.reset_cb=ble_reset;
  configASSERT(xTaskCreatePinnedToCore(ble_host,"qm_ble",6144,NULL,SYS_PRIO_SERVICE_HI,NULL,SYS_CORE_MAIN)==pdPASS);
  configASSERT(xTaskCreatePinnedToCore(radio_control,"qm_control",4096,NULL,SYS_PRIO_BACKGROUND,NULL,SYS_CORE_MAIN)==pdPASS);
  configASSERT(xTaskCreatePinnedToCore(wifi_scan,"qm_scan",6144,NULL,SYS_PRIO_SERVICE_LO,NULL,SYS_CORE_MAIN)==pdPASS);
  configASSERT(xTaskCreatePinnedToCore(bridge,"qm_bridge",4096,NULL,SYS_PRIO_SERVICE_HI,NULL,SYS_CORE_MAIN)==pdPASS);
  ESP_LOGI("QM","Passive Wi-Fi/BLE radio ready; waiting for paired P4");
}
