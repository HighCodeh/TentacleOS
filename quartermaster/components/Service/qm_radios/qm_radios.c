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

#include "qm_radios.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "qm_board.h"
#include "sx1262.h"
#include "sx1262_regs.h"
#include "sys_prio.h"
#include "esp_rtl_sdr.h"
#define QM_RADIO_EVENTS 16
#define QM_SDR_BUFFER 8192
#define QM_SDR_RING (256*1024)
static const char *TAG="QM_RADIOS";
static StaticQueue_t s_event_control;
static QueueHandle_t s_lora_commands,s_sdr_commands,s_events;
static SemaphoreHandle_t s_lora_lock,s_sdr_lock;
static qm_lora_view_t *s_lora;
static qm_sdr_view_t *s_sdr;
static atomic_bool s_usb_requested,s_usb_ready,s_power;
static atomic_uint s_event_drops;
static void lora_publish(const qm_lora_view_t *view) {
  xSemaphoreTake(s_lora_lock,portMAX_DELAY); *s_lora=*view; xSemaphoreGive(s_lora_lock);
}
static void sdr_publish(const qm_sdr_view_t *view) {
  xSemaphoreTake(s_sdr_lock,portMAX_DELAY); *s_sdr=*view; xSemaphoreGive(s_sdr_lock);
}
static void lora_task(void *argument) {
  (void)argument; qm_lora_view_t view={0}; bool initialized=false, wanted=false;
  uint32_t last_stats=0; uint16_t crc_before=0,header_before=0;
  snprintf(view.message,sizeof(view.message),"Choose preset, then listen"); lora_publish(&view);
  for (;;) {
    qm_radios_command_t command;
    while (xQueueReceive(s_lora_commands,&command,0)==pdTRUE) {
      if (command==QM_RADIOS_LORA_TOGGLE) wanted=!wanted;
      if (command==QM_RADIOS_LORA_PROFILE && !initialized) view.profile=(view.profile+1)%qm_lora_profile_count();
    }
    if (!atomic_load(&s_power)) wanted=false;
    if (wanted && !initialized) {
      uint8_t profile=view.profile; memset(&view,0,sizeof(view)); view.profile=profile; crc_before=header_before=0;
      view.state=QM_RECEIVER_STARTING; snprintf(view.message,sizeof(view.message),"Starting SX1262..."); lora_publish(&view);
      const qm_lora_profile_t *p=qm_lora_profile(view.profile);
      sx1262_config_t config={.frequency_hz=p->frequency_hz,.sf=p->spreading_factor,
        .bw=p->bandwidth_khz==250 ? SX1262_LORA_BW_250 : SX1262_LORA_BW_125,
        .cr=p->coding_rate,.preamble_len=p->preamble,.is_crc_on=true,.sync_word=p->sync_word,
        .is_public_network=p->protocol==QM_LORA_LORAWAN,.tx_power_dbm=0};
      esp_err_t err=sx1262_hal_create(&config.hal);
      if (err==ESP_OK) err=sx1262_init(&config);
      if (err==ESP_OK) { initialized=true; err=sx1262_start(); }
      if (err==ESP_OK) err=sx1262_receive_continuous();
      if (err!=ESP_OK) {
        view.state=QM_RECEIVER_ERROR; view.errors++; wanted=false;
        snprintf(view.message,sizeof(view.message),"%s",err==ESP_ERR_NO_MEM ? "LoRa needs memory" : "LoRa radio not responding");
        ESP_LOGW(TAG,"LoRa start: %s",esp_err_to_name(err));
        if (!initialized) sx1262_hal_destroy();
      } else { view.state=QM_RECEIVER_LISTENING; snprintf(view.message,sizeof(view.message),"Receiving - one preset"); }
    }
    if (!wanted && initialized) {
      esp_err_t err=sx1262_deinit();
      if (err==ESP_OK) { initialized=false; if (view.state!=QM_RECEIVER_ERROR) view.state=QM_RECEIVER_OFF; }
      else { view.state=QM_RECEIVER_ERROR; snprintf(view.message,sizeof(view.message),"Stopping radio: retrying"); }
    }
    if (wanted && initialized) {
      if (qm_board_now()-last_stats>=1000) {
        sx1262_stats_t stats;
        if (sx1262_get_stats(&stats)==ESP_OK) {
          view.errors+=(uint16_t)(stats.nb_crc_error-crc_before)+(uint16_t)(stats.nb_header_error-header_before);
          crc_before=stats.nb_crc_error; header_before=stats.nb_header_error;
        }
        last_stats=qm_board_now();
      }
      sx1262_packet_t packet;
      for (unsigned i=0;i<8 && sx1262_get_packet(&packet)==ESP_OK;i++) {
        if (packet.has_crc_error || packet.has_header_error) { view.errors++; continue; }
        qm_lora_packet_t input={.received_ms=qm_board_now(),.length=packet.len,.rssi=packet.rssi_pkt_dbm,.snr=packet.snr_pkt_db};
        memcpy(input.bytes,packet.buf,packet.len);
        if (qm_lora_accept(&view,&input)) {
          qm_radio_event_t event={.kind=1,.received_ms=input.received_ms,.lora=view.recent[0]};
          if (xQueueSend(s_events,&event,0)!=pdTRUE) atomic_fetch_add(&s_event_drops,1);
        }
      }
    }
    view.dropped=atomic_load(&s_event_drops); lora_publish(&view); vTaskDelay(pdMS_TO_TICKS(20));
  }
}
static void sdr_task(void *argument) {
  (void)argument; qm_sdr_view_t view={0};
  qm_sdr_decoder_t *decoder=heap_caps_calloc(1,sizeof(*decoder),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  uint8_t *iq=heap_caps_malloc(QM_SDR_BUFFER,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if (!decoder || !iq) {
    ESP_LOGE(TAG,"SDR buffer allocation failed");
    free(decoder); free(iq); view.state=QM_RECEIVER_ERROR;
    snprintf(view.message,sizeof(view.message),"SDR needs PSRAM"); sdr_publish(&view); vTaskDelete(NULL); return;
  }
  view.frequency_hz=100100000; view.sample_rate=1024000; view.peak_dbfs=-120;
  snprintf(view.message,sizeof(view.message),"Use powered USB host adapter"); sdr_publish(&view);
  esp_rtl_sdr_handle_t handle=NULL; bool wanted=false, streaming=false, stopping=false;
  uint32_t started=0,last_publish=0,last_data=0,last_drops=0;
  uint32_t logged_at[QM_AIRCRAFT_COUNT]={0},logged_id[QM_AIRCRAFT_COUNT]={0};
  for (;;) {
    qm_radios_command_t command;
    while (xQueueReceive(s_sdr_commands,&command,0)==pdTRUE) {
      if (command==QM_RADIOS_SDR_TOGGLE && !stopping) { wanted=!wanted; started=qm_board_now(); }
      if (command==QM_RADIOS_SDR_MODE && !wanted && !streaming && !stopping) {
        view.mode=(view.mode+1)%2; view.frequency_hz=view.mode ? 1090000000 : 100100000;
        view.sample_rate=view.mode ? 2000000 : 1024000;
      }
      if (command==QM_RADIOS_SDR_TUNE && !wanted && !streaming && !view.mode && !stopping) {
        view.frequency_hz+=1000000; if (view.frequency_hz>108000000) view.frequency_hz=88000000;
      }
    }
    uint32_t now=qm_board_now();
    if (!atomic_load(&s_power)) wanted=false;
    if (wanted && !streaming && !stopping) {
      atomic_store(&s_usb_requested,true);
      view.state=QM_RECEIVER_STARTING;
      snprintf(view.message,sizeof(view.message),"Waiting for USB / R820T2");
      if (atomic_load(&s_usb_ready)) {
        esp_err_t err=ESP_OK;
        if (!handle) {
          esp_rtl_sdr_config_t config; esp_rtl_sdr_config_default(&config);
          config.delivery_mode=ESP_RTL_SDR_DELIVERY_READ; config.pull_ring_bytes=QM_SDR_RING;
          config.transfer_bytes=4096; config.transfer_count=4;
          config.usb_task_core_id=SYS_CORE_RADIO; config.usb_task_priority=SYS_PRIO_SERVICE_HI;
          err=esp_rtl_sdr_install(&config,&handle);
        }
        esp_rtl_sdr_device_info_t info={0};
        if (err==ESP_OK && esp_rtl_sdr_get_device_info(handle,&info)==ESP_OK && info.present) {
          if (!esp_rtl_sdr_is_rate_supported(view.sample_rate)) err=ESP_ERR_NOT_SUPPORTED;
          else err=esp_rtl_sdr_start_hz(handle,view.frequency_hz,view.sample_rate);
          if (err==ESP_OK) {
            uint32_t frequency=view.frequency_hz,rate=view.sample_rate; uint8_t mode=view.mode;
            qm_sdr_reset(decoder,&view); view.frequency_hz=frequency; view.sample_rate=rate; view.mode=mode;
            memset(logged_id,0,sizeof(logged_id)); memset(logged_at,0,sizeof(logged_at)); streaming=true; last_data=now; last_drops=0;
            view.state=QM_RECEIVER_LISTENING;
            snprintf(view.message,sizeof(view.message),"%s",esp_rtl_sdr_profile_to_name(esp_rtl_sdr_get_profile(handle)));
          }
        }
        if (err!=ESP_OK) {
          wanted=false; stopping=handle!=NULL; view.state=QM_RECEIVER_ERROR;
          snprintf(view.message,sizeof(view.message),"%s",err==ESP_ERR_NO_MEM ? "SDR needs more memory" : "Receiver setup failed");
          ESP_LOGW(TAG,"SDR start: %s",esp_rtl_sdr_err_to_name(err));
        }
      }
      if (now-started>15000U && !streaming) {
        wanted=false; stopping=handle!=NULL; view.state=QM_RECEIVER_ERROR;
        snprintf(view.message,sizeof(view.message),"No receiver - check USB power");
      }
    }
    if (streaming && wanted) {
      size_t received=0; esp_err_t err=esp_rtl_sdr_read(handle,iq,QM_SDR_BUFFER,20,&received);
      esp_rtl_sdr_metrics_t metrics={0};
      if (esp_rtl_sdr_get_metrics(handle,&metrics)==ESP_OK) {
        view.dropped=metrics.slot_starve_blocks+metrics.ring_overrun_blocks+metrics.pull_lock_miss_blocks;
        if (view.dropped!=last_drops) { memset(decoder,0,sizeof(*decoder)); last_drops=view.dropped; }
      }
      if (err==ESP_OK && received) {
        uint32_t before=view.messages, counts[QM_AIRCRAFT_COUNT];
        for (unsigned i=0;i<QM_AIRCRAFT_COUNT;i++) counts[i]=view.aircraft[i].messages;
        qm_sdr_iq(decoder,&view,iq,received); last_data=now;
        if (view.messages!=before) {
          for (unsigned i=0;i<view.aircraft_count;i++) {
            qm_aircraft_t *aircraft=&view.aircraft[i];
            if (aircraft->messages==counts[i] && logged_id[i]==aircraft->icao) continue;
            if (logged_id[i]==aircraft->icao && now-logged_at[i]<1000) continue;
            logged_id[i]=aircraft->icao; logged_at[i]=now;
            qm_radio_event_t event={.kind=2,.received_ms=now,.aircraft=*aircraft};
            if (xQueueSend(s_events,&event,0)!=pdTRUE) atomic_fetch_add(&s_event_drops,1);
          }
        }
      } else if (err!=ESP_OK && err!=ESP_RTL_SDR_ERR_TIMEOUT && err!=ESP_ERR_TIMEOUT) {
        wanted=false; view.state=QM_RECEIVER_ERROR;
        snprintf(view.message,sizeof(view.message),"SDR stream: disconnected/error");
      }
      if (now-last_data>3000U || !atomic_load(&s_usb_ready)) {
        wanted=false; view.state=QM_RECEIVER_ERROR; snprintf(view.message,sizeof(view.message),"USB stream lost");
      }
    }
    if (!wanted && (streaming || stopping)) {
      stopping=true; esp_err_t err=esp_rtl_sdr_stop(handle,100);
      if (err==ESP_OK) {
        stopping=streaming=false;
        if (view.state!=QM_RECEIVER_ERROR) { view.state=QM_RECEIVER_OFF; snprintf(view.message,sizeof(view.message),"Receiver stopped"); }
      } else { view.state=QM_RECEIVER_ERROR; snprintf(view.message,sizeof(view.message),"Draining USB - retrying"); }
    }
    if (!wanted && !streaming && !stopping) atomic_store(&s_usb_requested,false);
    if (now-last_publish>=100) { sdr_publish(&view); last_publish=now; }
    if (streaming) taskYIELD(); else vTaskDelay(pdMS_TO_TICKS(50));
  }
}
esp_err_t qm_radios_init(void) {
  if (s_events) return ESP_ERR_INVALID_STATE;
  TaskHandle_t lora_task_handle=NULL;
  s_lora=heap_caps_calloc(1,sizeof(*s_lora),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  s_sdr=heap_caps_calloc(1,sizeof(*s_sdr),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  s_lora_lock=xSemaphoreCreateMutex(); s_sdr_lock=xSemaphoreCreateMutex();
  s_lora_commands=xQueueCreate(4,sizeof(qm_radios_command_t)); s_sdr_commands=xQueueCreate(4,sizeof(qm_radios_command_t));
  uint8_t *events=heap_caps_malloc(QM_RADIO_EVENTS*sizeof(qm_radio_event_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if (!events) goto cleanup;
  s_events=xQueueCreateStatic(QM_RADIO_EVENTS,sizeof(qm_radio_event_t),events,&s_event_control);
  if (!s_lora || !s_sdr || !s_lora_lock || !s_sdr_lock || !s_lora_commands || !s_sdr_commands || !s_events) goto cleanup;
  if (xTaskCreatePinnedToCore(lora_task,"qm_lora",8192,NULL,SYS_PRIO_SERVICE_LO,&lora_task_handle,SYS_CORE_RADIO)!=pdPASS) goto cleanup;
  if (xTaskCreatePinnedToCore(sdr_task,"qm_sdr",12288,NULL,SYS_PRIO_BACKGROUND,NULL,SYS_CORE_RADIO)!=pdPASS) goto cleanup;
  return ESP_OK;
cleanup:
  ESP_LOGE(TAG,"Radio service allocation failed");
  if (lora_task_handle) vTaskDelete(lora_task_handle);
  if (s_events) { vQueueDelete(s_events); s_events=NULL; }
  free(events);
  if (s_lora_commands) { vQueueDelete(s_lora_commands); s_lora_commands=NULL; }
  if (s_sdr_commands) { vQueueDelete(s_sdr_commands); s_sdr_commands=NULL; }
  if (s_lora_lock) { vSemaphoreDelete(s_lora_lock); s_lora_lock=NULL; }
  if (s_sdr_lock) { vSemaphoreDelete(s_sdr_lock); s_sdr_lock=NULL; }
  free(s_lora); s_lora=NULL; free(s_sdr); s_sdr=NULL;
  return ESP_ERR_NO_MEM;
}
void qm_radios_command(qm_radios_command_t action) {
  if (action>=QM_RADIOS_COMMAND_COUNT) return;
  QueueHandle_t queue=(action==QM_RADIOS_LORA_TOGGLE || action==QM_RADIOS_LORA_PROFILE) ? s_lora_commands : s_sdr_commands;
  if (xQueueSend(queue,&action,0)!=pdTRUE) ESP_LOGW(TAG,"Radio command queue full");
}
void qm_radios_snapshot(qm_snapshot_t *view) {
  if (xSemaphoreTake(s_lora_lock,pdMS_TO_TICKS(5))==pdTRUE) { view->lora=*s_lora; xSemaphoreGive(s_lora_lock); }
  if (xSemaphoreTake(s_sdr_lock,pdMS_TO_TICKS(5))==pdTRUE) { view->sdr=*s_sdr; xSemaphoreGive(s_sdr_lock); }
}
bool qm_radios_event(qm_radio_event_t *event) { return xQueueReceive(s_events,event,0)==pdTRUE; }
bool qm_radios_usb_requested(void) { return atomic_load(&s_usb_requested); }
void qm_radios_usb_ready(bool ready) { atomic_store(&s_usb_ready,ready); }
void qm_radios_power(bool ready) { atomic_store(&s_power,ready); }
