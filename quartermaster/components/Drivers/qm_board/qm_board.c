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

#include "qm_board.h"
#include "qm_tones.h"
#include <math.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "driver/sdmmc_host.h"
#include "driver/i2s_std.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_vfs_fat.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "board_pins.h"
#include "pin_def.h"
#include "i2c_init.h"
#include "husb320.h"
#include "bq25896.h"
#define QM_LCD_WIDTH 240
#define QM_LCD_HEIGHT 320
#define QM_LCD_LINES 40
#define QM_AUDIO_RATE 22050
static spi_device_handle_t s_bridge;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_lcd_done;
static i2s_chan_handle_t s_audio;
static bool s_power_ready;
static SemaphoreHandle_t s_spi3_lock;
static const int BUTTONS[] = {GPIO_BTN_LEFT_PIN,GPIO_BTN_RIGHT_PIN,GPIO_BTN_UP_PIN,GPIO_BTN_DOWN_PIN,GPIO_BTN_OK_PIN,GPIO_BTN_BACK_PIN};
uint32_t qm_board_now(void) { return (uint32_t)(esp_timer_get_time()/1000); }
esp_err_t qm_board_init(void) {
  esp_err_t result=board_pins_init(); if (result!=ESP_OK) return result;
  uint64_t mask=0; for (unsigned i=0;i<6;i++) mask|=1ULL<<BUTTONS[i];
  gpio_config_t buttons={.pin_bit_mask=mask,.mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
  result=gpio_config(&buttons); if (result!=ESP_OK) return result;
  if (init_i2c()==ESP_OK) {
    esp_err_t sink=husb320_init();
    s_power_ready=bq25896_init()==ESP_OK && sink==ESP_OK;
    if (s_power_ready) s_power_ready=bq25896_stop_charge()==ESP_OK;
  }
  spi_bus_config_t bus={.mosi_io_num=GPIO_BRIDGE_MOSI_PIN,.miso_io_num=GPIO_BRIDGE_MISO_PIN,
    .sclk_io_num=GPIO_BRIDGE_SCLK_PIN,.quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=QM_WIRE_BYTES};
  result=spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_CH_AUTO); if (result!=ESP_OK) return result;
  spi_device_interface_config_t device={.clock_speed_hz=2000000,.mode=0,.spics_io_num=GPIO_BRIDGE_CS_PIN,.queue_size=1};
  result=spi_bus_add_device(SPI2_HOST,&device,&s_bridge); if (result!=ESP_OK) return result;
  i2s_chan_config_t audio=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
  result=i2s_new_channel(&audio,&s_audio,NULL); if (result!=ESP_OK) return result;
  i2s_std_config_t format={.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(QM_AUDIO_RATE),
    .slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_MONO),
    .gpio_cfg={.mclk=I2S_GPIO_UNUSED,.bclk=GPIO_AUDIO_BCLK_PIN,.ws=GPIO_AUDIO_LRCLK_PIN,
      .dout=GPIO_AUDIO_DIN_PIN,.din=I2S_GPIO_UNUSED}};
  result=i2s_channel_init_std_mode(s_audio,&format); if (result!=ESP_OK) return result;
  s_spi3_lock=xSemaphoreCreateMutex(); if (!s_spi3_lock) return ESP_ERR_NO_MEM;
  const int selects[]={GPIO_ST7789_CS_PIN,GPIO_CC1101_CS_PIN,GPIO_QMI8658A_CS_PIN,GPIO_NFC_CS_PIN,GPIO_LORA_CS_PIN};
  for (unsigned i=0;i<sizeof(selects)/sizeof(selects[0]);i++) {
    result=gpio_set_level(selects[i],1); if (result!=ESP_OK) return result;
    result=gpio_set_direction(selects[i],GPIO_MODE_OUTPUT); if (result!=ESP_OK) return result;
  }
  spi_bus_config_t shared={.mosi_io_num=GPIO_SPI_MOSI_PIN,.miso_io_num=GPIO_SPI_MISO_PIN,
    .sclk_io_num=GPIO_SPI_SCLK_PIN,.quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=QM_LCD_WIDTH*QM_LCD_LINES*2};
  return spi_bus_initialize(SPI3_HOST,&shared,SPI_DMA_CH_AUTO);
}
static bool lcd_complete(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *context) {
  (void)io; (void)event; (void)context; BaseType_t awakened=pdFALSE;
  xSemaphoreGiveFromISR(s_lcd_done,&awakened); return awakened==pdTRUE;
}
bool spi_bus_lock_take(uint32_t timeout_ms) {
  return s_spi3_lock && xSemaphoreTake(s_spi3_lock,pdMS_TO_TICKS(timeout_ms))==pdTRUE;
}
void spi_bus_lock_give(void) { xSemaphoreGive(s_spi3_lock); }
esp_err_t qm_board_usb_select(bool native) { return gpio_set_level(GPIO_USB_MUX_SEL_PIN,native); }
static void lcd_flush(lv_display_t *display,const lv_area_t *area,uint8_t *pixels) {
  uint32_t count=(uint32_t)(area->x2-area->x1+1)*(area->y2-area->y1+1);
  lv_draw_sw_rgb565_swap(pixels,count);
  if (!spi_bus_lock_take(1000)) { lv_display_flush_ready(display); return; }
  esp_err_t result=esp_lcd_panel_draw_bitmap(s_panel,area->x1,area->y1,area->x2+1,area->y2+1,pixels);
  if (result==ESP_OK) {
    if (xSemaphoreTake(s_lcd_done,pdMS_TO_TICKS(1000))!=pdTRUE) abort();
  } else ESP_LOGE("QM","Display transfer: %s",esp_err_to_name(result));
  spi_bus_lock_give();
  lv_display_flush_ready(display);
}
esp_err_t qm_board_display(void) {
  esp_err_t result;
  s_lcd_done=xSemaphoreCreateBinary(); if (!s_lcd_done) return ESP_ERR_NO_MEM;
  esp_lcd_panel_io_handle_t io;
  esp_lcd_panel_io_spi_config_t settings={.dc_gpio_num=GPIO_ST7789_DC_PIN,.cs_gpio_num=GPIO_ST7789_CS_PIN,
    .pclk_hz=20000000,.lcd_cmd_bits=8,.lcd_param_bits=8,.spi_mode=0,.trans_queue_depth=2,
    .on_color_trans_done=lcd_complete,.flags.psram_dma_direct=false};
  result=esp_lcd_new_panel_io_spi(SPI3_HOST,&settings,&io); if (result!=ESP_OK) return result;
  gpio_set_drive_capability(GPIO_SPI_SCLK_PIN,GPIO_DRIVE_CAP_3);
  gpio_set_drive_capability(GPIO_SPI_MOSI_PIN,GPIO_DRIVE_CAP_3);
  esp_lcd_panel_dev_config_t panel={.reset_gpio_num=GPIO_ST7789_RST_PIN,.rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB,.bits_per_pixel=16};
  result=esp_lcd_new_panel_st7789(io,&panel,&s_panel); if (result!=ESP_OK) return result;
  ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel)); ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel,true));
  ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel,0,0));
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel,true));
  ESP_ERROR_CHECK(gpio_set_direction(GPIO_ST7789_BL_PIN,GPIO_MODE_OUTPUT));
  ESP_ERROR_CHECK(gpio_set_level(GPIO_ST7789_BL_PIN,1));
  lv_init(); lv_tick_set_cb(qm_board_now);
  lv_display_t *display=lv_display_create(QM_LCD_WIDTH,QM_LCD_HEIGHT);
  if (!display) return ESP_ERR_NO_MEM;
  size_t bytes=QM_LCD_WIDTH*QM_LCD_LINES*2;
  void *buffer=heap_caps_malloc(bytes,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
  if (!buffer) return ESP_ERR_NO_MEM;
  lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display,buffer,NULL,bytes,LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display,lcd_flush); return ESP_OK;
}
esp_err_t qm_board_storage(void) {
  sdmmc_host_t host=SDMMC_HOST_DEFAULT(); host.max_freq_khz=SDMMC_FREQ_DEFAULT;
  sdmmc_slot_config_t slot=SDMMC_SLOT_CONFIG_DEFAULT(); slot.width=4;
  slot.clk=GPIO_SDMMC_CLK_PIN; slot.cmd=GPIO_SDMMC_CMD_PIN;
  slot.d0=GPIO_SDMMC_D0_PIN; slot.d1=GPIO_SDMMC_D1_PIN; slot.d2=GPIO_SDMMC_D2_PIN; slot.d3=GPIO_SDMMC_D3_PIN;
  slot.flags|=SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  esp_vfs_fat_sdmmc_mount_config_t mount={.format_if_mount_failed=false,.max_files=8,.allocation_unit_size=16384};
  sdmmc_card_t *card=NULL;
  return esp_vfs_fat_sdmmc_mount("/sdcard",&host,&slot,&mount,&card);
}
esp_err_t qm_board_gps(uint32_t baud) {
  uart_config_t configuration={.baud_rate=(int)baud,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_DISABLE,
    .stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};
  esp_err_t result=uart_param_config(UART_NUM_3,&configuration); if (result!=ESP_OK) return result;
  result=uart_set_pin(UART_NUM_3,UART_PIN_NO_CHANGE,GPIO_GPS_UART_RX_PIN,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE);
  if (result!=ESP_OK) return result;
  if (uart_is_driver_installed(UART_NUM_3)) return ESP_OK;
  return uart_driver_install(UART_NUM_3,4096,0,0,NULL,0);
}
esp_err_t qm_board_exchange(qm_wire_t *request,qm_wire_t *response) {
  spi_transaction_t transaction={.length=QM_WIRE_BYTES*8,.tx_buffer=request,.rx_buffer=response};
  return spi_device_polling_transmit(s_bridge,&transaction);
}
int qm_board_key(void) {
  static int previous=-1, stable=-1; static uint32_t changed;
  int current=-1; for (unsigned i=0;i<6;i++) if (!gpio_get_level(BUTTONS[i])) { current=(int)i; break; }
  uint32_t now=qm_board_now();
  if (current!=previous) { previous=current; changed=now; }
  if (current!=stable && now-changed>=30) { stable=current; return stable; }
  return -1;
}
bool qm_board_power_ok(void) {
  bq25896_telem_t telemetry;
  if (!s_power_ready || bq25896_read_telemetry(&telemetry)!=ESP_OK) return false;
  return telemetry.adc_valid && !telemetry.battery_ovp && !telemetry.boost_fault &&
    telemetry.temperature_decic<600 && (telemetry.power_good || telemetry.vbat_mv>=3300);
}
esp_err_t qm_board_audio_prepare(void) {
  if (!s_audio) return ESP_ERR_INVALID_STATE;
  int16_t silence[256]={0}; size_t written;
  esp_err_t result=i2s_channel_preload_data(s_audio,silence,sizeof(silence),&written);
  if (result!=ESP_OK) return result;
  return i2s_channel_enable(s_audio);
}
void qm_board_audio_stop(void) { if (s_audio) i2s_channel_disable(s_audio); }
void qm_board_tone(uint8_t category, bool (*allowed)(void)) {
  if (!s_audio) return;
  size_t count,written; const int16_t *samples=qm_tones_samples(category,&count);
  for (size_t offset=0;offset<count;offset+=256) {
    if (allowed && !allowed()) break;
    size_t bytes=(count-offset>256 ? 256 : count-offset)*sizeof(int16_t);
    if (i2s_channel_write(s_audio,samples+offset,bytes,&written,100)!=ESP_OK || written!=bytes) break;
  }
  int16_t silence[256]={0};
  for (unsigned i=0;i<4;i++) if (i2s_channel_write(s_audio,silence,sizeof(silence),&written,100)!=ESP_OK) break;
}
