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
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_log.h"
#include "qm_board.h"
#include "qm_storage.h"
#include "qm_ui.h"
#include "qm_radios.h"
#include "sys_prio.h"
#define QM_SESSION_ROOT "/sdcard/quartermaster"
#define QM_LINK_TIMEOUT_MS 3000U
#define QM_STOP_TIMEOUT_MS 12000U
typedef struct { uint32_t received_ms; uint16_t count; char bytes[128]; } qm_gps_chunk_t;
static qm_core_t *s_core;
static qm_storage_t s_storage;
static qm_snapshot_t s_snapshot;
static SemaphoreHandle_t s_snapshot_lock;
static QueueHandle_t s_actions,s_gps_chunks,s_sounds;
static atomic_bool s_quiet,s_audio_requested,s_audio_confirmed,s_power_ok;
static atomic_uint s_gps_drops;
static void action(qm_action_t requested) { xQueueSend(s_actions,&requested,0); }
static bool alert(const qm_alert_t *entry,void *context) {
  bool saved=qm_storage_alert(entry,context);
  if (!atomic_load(&s_quiet)) { uint8_t category=entry->match.category; xQueueSend(s_sounds,&category,0); }
  return saved;
}
static void gps_task(void *argument) {
  (void)argument;
  for (;;) {
    qm_gps_chunk_t chunk;
    int count=uart_read_bytes(UART_NUM_3,chunk.bytes,sizeof(chunk.bytes),pdMS_TO_TICKS(30));
    if (count>0) {
      chunk.count=(uint16_t)count; chunk.received_ms=qm_board_now();
      if (xQueueSend(s_gps_chunks,&chunk,0)!=pdTRUE) atomic_fetch_add(&s_gps_drops,1);
    }
  }
}
static bool sound_allowed(void) { return !atomic_load(&s_quiet) && atomic_load(&s_power_ok) && atomic_load(&s_audio_confirmed); }
static void sound_task(void *argument) {
  (void)argument; uint8_t category;
  for (;;) {
    if (xQueueReceive(s_sounds,&category,portMAX_DELAY)!=pdTRUE || atomic_load(&s_quiet)) continue;
    if (qm_board_audio_prepare()!=ESP_OK) continue;
    atomic_store(&s_audio_requested,true);
    uint32_t deadline=qm_board_now();
    while (!atomic_load(&s_audio_confirmed) && qm_board_now()-deadline<500) vTaskDelay(pdMS_TO_TICKS(10));
    if (atomic_load(&s_audio_confirmed) && !atomic_load(&s_quiet)) qm_board_tone(category,sound_allowed);
    atomic_store(&s_audio_requested,false);
    deadline=qm_board_now();
    while (atomic_load(&s_audio_confirmed) && qm_board_now()-deadline<500) vTaskDelay(pdMS_TO_TICKS(10));
    qm_board_audio_stop();
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}
static void power_task(void *argument) {
  (void)argument;
  for (;;) {
    atomic_store(&s_power_ok,qm_board_power_ok());
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}
static void ui_task(void *argument) {
  (void)argument; ESP_ERROR_CHECK(qm_board_display()); qm_ui_init(action,false);
  qm_snapshot_t snapshot={0};
  for (;;) {
    if (xSemaphoreTake(s_snapshot_lock,pdMS_TO_TICKS(5))==pdTRUE) {
      snapshot=s_snapshot; xSemaphoreGive(s_snapshot_lock);
    }
    int key=qm_board_key(); if (key>=0) qm_ui_key((qm_key_t)key);
    qm_ui_update(&snapshot,qm_board_now()); lv_timer_handler(); vTaskDelay(pdMS_TO_TICKS(10));
  }
}
static void service_task(void *argument) {
  (void)argument;
  bool sd_ready=qm_board_storage()==ESP_OK;
  if (sd_ready) qm_storage_recover(QM_SESSION_ROOT);
  qm_config_t config; qm_config_defaults(&config);
  if (sd_ready) qm_storage_config(QM_SESSION_ROOT "/quartermaster.conf",&config);
  qm_core_init(s_core,&config); s_core->record=qm_storage_observation; s_core->alert=alert; s_core->context=&s_storage;
  s_core->view.storage_ok=sd_ready;
  ESP_ERROR_CHECK(qm_board_gps(config.gps_baud));
  configASSERT(xTaskCreatePinnedToCore(gps_task,"qm_gps",4096,NULL,SYS_PRIO_SERVICE_HI,NULL,SYS_CORE_RADIO)==pdPASS);
  qm_wire_t *tx=heap_caps_calloc(1,sizeof(*tx),MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
  qm_wire_t *rx=heap_caps_calloc(1,sizeof(*rx),MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
  ESP_ERROR_CHECK(tx && rx ? ESP_OK : ESP_ERR_NO_MEM);
  uint32_t epoch=0,sequence=0,last_link=0,last_flush=0,stop_started=0,minimum_time=0,drop_previous=0;
  bool stopping=false,drained=false,power_ok=false;
  int32_t clock_offset=0;
  bool usb_native=false,usb_target=false,usb_disabled=false;
  unsigned usb_phase=0; uint32_t usb_since=0;
  for (;;) {
    uint32_t now=qm_board_now();
    power_ok=atomic_load(&s_power_ok); qm_radios_power(power_ok);
    if (!usb_phase && qm_radios_usb_requested()!=usb_native) {
      usb_target=qm_radios_usb_requested(); usb_phase=1; usb_since=now; usb_disabled=true;
      qm_radios_usb_ready(false);
    }
    if (usb_phase==2 && now-usb_since>=100) { usb_disabled=false; usb_phase=3; }
    if (usb_phase && now-usb_since>2000) {
      qm_board_usb_select(false); usb_native=false; usb_phase=0; usb_disabled=false; qm_radios_usb_ready(false);
    }
    qm_gps_chunk_t chunk;
    while (xQueueReceive(s_gps_chunks,&chunk,0)==pdTRUE) qm_core_nmea(s_core,chunk.bytes,chunk.count,chunk.received_ms);
    uint32_t gps_drops=atomic_load(&s_gps_drops);
    if (gps_drops!=drop_previous) {
      wardrive_gps_init(&s_core->gps); memset(s_core->fixes,0,sizeof(s_core->fixes));
      s_core->fix_count=s_core->fix_head=0;
      s_core->view.dropped+=gps_drops-drop_previous; drop_previous=gps_drops;
    }
    qm_action_t requested;
    while (xQueueReceive(s_actions,&requested,0)==pdTRUE) {
      if (requested>=QM_ACTION_LORA) {
        switch (requested) {
          case QM_ACTION_LORA: qm_radios_command(QM_RADIOS_LORA_TOGGLE); break;
          case QM_ACTION_LORA_PROFILE: qm_radios_command(QM_RADIOS_LORA_PROFILE); break;
          case QM_ACTION_SDR: qm_radios_command(QM_RADIOS_SDR_TOGGLE); break;
          case QM_ACTION_SDR_MODE: qm_radios_command(QM_RADIOS_SDR_MODE); break;
          case QM_ACTION_SDR_TUNE: qm_radios_command(QM_RADIOS_SDR_TUNE); break;
          default: break;
        }
        continue;
      }
      if (requested==QM_ACTION_START && !s_core->view.running && !stopping) {
        if (!sd_ready || !s_core->view.radio_ok || !drained || !power_ok) {
          snprintf(s_core->view.message,sizeof(s_core->view.message),"%s",!sd_ready ? "Insert SD, then restart" : !power_ok ? "Check battery / power" : "Waiting for paired C5");
        } else if (qm_storage_open(&s_storage,QM_SESSION_ROOT,esp_random())) {
          s_core->view.storage_ok=true; qm_core_start(s_core,now); minimum_time=now;
        } else { s_core->view.storage_ok=false; snprintf(s_core->view.message,sizeof(s_core->view.message),"Cannot create session"); }
      } else if (requested==QM_ACTION_STOP && s_core->view.running && !stopping) {
        stopping=true; stop_started=now;
      } else if (requested==QM_ACTION_PAUSE && s_core->view.running && !stopping) {
        s_core->view.paused=!s_core->view.paused; if (!s_core->view.paused) minimum_time=now;
      } else if (requested==QM_ACTION_QUIET) {
        qm_core_quiet(s_core,now); atomic_store(&s_quiet,s_core->view.quiet);
      } else if (requested==QM_ACTION_BAUD && !s_core->view.running) {
        const uint32_t bauds[]={4800,9600,19200,38400,57600,115200};
        for (unsigned i=0;i<6;i++) if (s_core->config.gps_baud==bauds[i]) {
          s_core->config.gps_baud=bauds[(i+1)%6]; break;
        }
        uart_set_baudrate(UART_NUM_3,s_core->config.gps_baud); uart_flush_input(UART_NUM_3);
        xQueueReset(s_gps_chunks); wardrive_gps_init(&s_core->gps); memset(s_core->fixes,0,sizeof(s_core->fixes));
        s_core->fix_count=s_core->fix_head=0;
      }
    }
    if (s_core->view.running && !stopping && (!power_ok || !s_core->view.storage_ok)) { stopping=true; stop_started=now; }
    tx->epoch=epoch; tx->acknowledgement=sequence; tx->now_ms=now;
    tx->flags=(s_core->view.running && !s_core->view.paused && !stopping ? QM_FLAG_RECORD : 0) |
      (atomic_load(&s_audio_requested) && !atomic_load(&s_quiet) ? QM_FLAG_AMPLIFIER : 0) |
      (usb_disabled ? QM_FLAG_USB_DISABLED : 0);
    qm_wire_seal(tx); memset(rx,0,sizeof(*rx));
    if (qm_board_exchange(tx,rx)==ESP_OK && qm_wire_valid(rx)) {
      if (usb_phase==1 && (rx->flags&QM_FLAG_USB_DISABLED)) {
        if (qm_board_usb_select(usb_target)==ESP_OK) { usb_phase=2; usb_since=now; }
      } else if (usb_phase==3 && !(rx->flags&QM_FLAG_USB_DISABLED)) {
        usb_native=usb_target; usb_phase=0; qm_radios_usb_ready(usb_native);
      }
      last_link=now; drained=(rx->flags&QM_FLAG_DRAINED)!=0;
      s_core->view.radio_ok=(rx->flags&QM_FLAG_RADIO_OK)!=0;
      s_core->view.ble_ok=(rx->flags&QM_FLAG_BLE_OK)!=0;
      s_core->view.dropped=rx->dropped+gps_drops;
      atomic_store(&s_audio_confirmed,(rx->flags&QM_FLAG_AMPLIFIER)!=0);
      int32_t measured_offset=(int32_t)(now-rx->now_ms);
      if (epoch!=rx->epoch || measured_offset<clock_offset) clock_offset=measured_offset;
      if (epoch!=rx->epoch || sequence!=rx->sequence) {
        if (epoch && epoch!=rx->epoch && s_core->view.running) {
          s_core->view.invalid++; snprintf(s_core->view.message,sizeof(s_core->view.message),"C5 restarted during drive");
        }
        for (unsigned i=0;i<rx->count;i++) {
          qm_observation_t observation=rx->records[i];
          uint32_t age=rx->now_ms-observation.received_ms;
          if (age>60000) { s_core->view.invalid++; continue; }
          observation.received_ms+=(uint32_t)clock_offset;
          if ((int32_t)(observation.received_ms-minimum_time)>=0) qm_core_observe(s_core,&observation);
        }
        epoch=rx->epoch; sequence=rx->sequence;
      }
    } else if (now-last_link>QM_LINK_TIMEOUT_MS) {
      qm_radios_usb_ready(false); qm_board_usb_select(false); usb_native=false; usb_phase=0; usb_disabled=false;
      s_core->view.radio_ok=s_core->view.ble_ok=false; drained=false;
      atomic_store(&s_audio_confirmed,false);
      if (s_core->view.running && !stopping) { stopping=true; stop_started=now; }
    }
    qm_radio_event_t radio_event;
    for (unsigned i=0;i<16 && qm_radios_event(&radio_event);i++) {
      if (!s_core->view.running || s_core->view.paused || (stopping && (int32_t)(radio_event.received_ms-stop_started)>0) || (int32_t)(radio_event.received_ms-minimum_time)<0) continue;
      qm_core_radio_alert(s_core,&radio_event);
      wardrive_fix_t fix; bool located=qm_core_position(s_core,radio_event.received_ms,&fix);
      if (!qm_storage_radio(&s_storage,&radio_event,located ? &fix : NULL)) {
        s_core->view.storage_ok=false; s_core->view.storage_errors++;
      }
    }
    if (stopping && (drained || now-stop_started>=QM_STOP_TIMEOUT_MS)) {
      bool complete=drained;
      s_core->view.storage_ok=qm_storage_finish(&s_storage,&s_core->view); qm_core_stop(s_core);
      if (!complete && s_core->view.storage_ok) snprintf(s_core->view.message,sizeof(s_core->view.message),"Saved - radio drain timed out");
      stopping=false;
    }
    if (s_core->view.running && now-last_flush>=3000) {
      if (!qm_storage_flush(&s_storage)) { s_core->view.storage_ok=false; s_core->view.storage_errors++; }
      last_flush=now;
    }
    if (stopping) snprintf(s_core->view.message,sizeof(s_core->view.message),"Finishing radio / saving...");
    s_core->view.finishing=stopping; s_core->view.power_ok=power_ok;
    qm_radios_snapshot(&s_core->view);
    qm_core_tick(s_core,now); atomic_store(&s_quiet,s_core->view.quiet);
    if (xSemaphoreTake(s_snapshot_lock,pdMS_TO_TICKS(20))==pdTRUE) {
      s_snapshot=s_core->view; xSemaphoreGive(s_snapshot_lock);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
void app_main(void) {
  ESP_ERROR_CHECK(qm_board_init());
  s_core=heap_caps_calloc(1,sizeof(*s_core),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  s_snapshot_lock=xSemaphoreCreateMutex(); s_actions=xQueueCreate(8,sizeof(qm_action_t));
  s_gps_chunks=xQueueCreate(32,sizeof(qm_gps_chunk_t)); s_sounds=xQueueCreate(4,sizeof(uint8_t));
  ESP_ERROR_CHECK(s_core && s_snapshot_lock && s_actions && s_gps_chunks && s_sounds ? ESP_OK : ESP_ERR_NO_MEM);
  ESP_ERROR_CHECK(qm_radios_init());
  configASSERT(xTaskCreatePinnedToCore(ui_task,"qm_ui",12288,NULL,SYS_PRIO_RENDER,NULL,SYS_CORE_UI)==pdPASS);
  configASSERT(xTaskCreatePinnedToCore(service_task,"qm_service",12288,NULL,SYS_PRIO_SERVICE_LO,NULL,SYS_CORE_RADIO)==pdPASS);
  configASSERT(xTaskCreatePinnedToCore(sound_task,"qm_sound",4096,NULL,SYS_PRIO_SERVICE_LO,NULL,SYS_CORE_RADIO)==pdPASS);
  configASSERT(xTaskCreatePinnedToCore(power_task,"qm_power",4096,NULL,SYS_PRIO_BACKGROUND,NULL,SYS_CORE_RADIO)==pdPASS);
}
