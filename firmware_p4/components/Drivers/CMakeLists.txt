# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

file(GLOB_RECURSE ST25R3916_SRCS "st25r3916/*.c")
file(GLOB_RECURSE YS_RFID2_SRCS "ys_rfid2/*.c")
file(GLOB_RECURSE SX1262_SRCS "sx1262/*.c")
file(GLOB_RECURSE LF_RFID_SRCS "lf_rfid/*.c")
file(GLOB_RECURSE RF_FRONTEND_SRCS "rf_frontend/*.c")


idf_component_register(SRCS
  "usb_gps/usb_gps.c"
  "usb_thermal/usb_thermal.c"
  "usb_uhf/usb_uhf.c"
  "rtl_sdr/rtl_sdr_frontend.c"
  "rtl_sdr/rtl_sdr_usb.c"
  "rtl_sdr/upstream/tuner_fc0013.c"
  "rtl_sdr/upstream/tuner_r82xx.c"
  "usb_ethernet/usb_ethernet.c"
  "usb_ethernet/usb_ethernet_ntb.c"
  "pins/board_pins.c"
  "pins/board_control.c"
  "husb320/husb320.c"
  "tusb_desc/usb_mux.c"
  "bq25896/bq25896.c"
  "bq25896/bq25896_ext.c"
  "bq25896/battery_service.c"
  "bq25896/bq27220.c"
  "cc1101/cc1101.c"
  "cc1101/cc1101_audio.c"
  "cc1101/cc1101_bench.c"
  "cc1101/cc1101_config.c"
  "cc1101/cc1101_lease.c"
  "st7789/st7789.c"
  "led/led_control.c"
  "spi/spi.c"
  "i2c_init/i2c_init.c"
  "tusb_desc/tusb_desc.c"
  "buttons_gpio/buttons_gpio.c"
  "gpio_header/gpio_header.c"
  "header_spi/header_spi.c"
  "input_manager/input_manager.c"
  "spi_bridge_phy/spi_bridge_phy.c"
  "audio_i2s/audio_i2s.c"
  "grok_usb_audio/grok_usb_audio.c"
  "aw8623/aw8623.c"
  "qmi8658a/qmi8658a.c"
  ${ST25R3916_SRCS}
  ${YS_RFID2_SRCS}
  ${SX1262_SRCS}
  ${LF_RFID_SRCS}
  ${RF_FRONTEND_SRCS}

  INCLUDE_DIRS
  "usb_gps/include"
  "usb_thermal/include"
  "usb_uhf/include"
  "rtl_sdr/include"
  "usb_ethernet/include"
  "sys_prio/include"
  "input_manager/include"
  "bq25896/include"
  "cc1101/include"
  "st7789/include"
  "led/include"
  "pins/include"
  "husb320/include"
  "spi/include"
  "i2c_init/include"
  "tusb_desc/include"
  "buttons_gpio/include"
  "gpio_header/include"
  "header_spi/include"
  "spi_bridge_phy/include"
  "audio_i2s/include"
  "grok_usb_audio/include"
  "aw8623/include"
  "qmi8658a/include"
  "st25r3916/include"
  "st25r3916/hal/include"
  "ys_rfid2/include"
  "ys_rfid2/hal/include"
  "sx1262/include"
  "lf_rfid/include"
  "rf_frontend/include"

  REQUIRES
  resource_mgr
  driver
  esp_driver_i2s
  esp_driver_gpio
  esp_driver_i2c
  esp_driver_ledc
  esp_driver_pcnt
  esp_driver_spi
  esp_driver_rmt
  esp_driver_uart
  Service
  esp_lcd
  PRIV_REQUIRES
  efuse
  esp_timer
  usb
  usb_host_cdc_acm
  usb_host_ch34x_vcp
  esp_tinyusb
  soc
  "led_strip")

# Airtime policy is not a radio timing path; keep its accounting compact.
set_source_files_properties("sx1262/sx1262_airtime.c" PROPERTIES
  COMPILE_OPTIONS "-Os;-flto=2;-ffat-lto-objects")

# Compact control services; retain interrupt, pulse-timing and radio-transfer policies.
set_source_files_properties(
  "cc1101/cc1101_lease.c" "rf_frontend/rf_frontend.c"
  "bq25896/battery_service.c" "bq25896/bq25896_ext.c" "bq25896/bq25896.c"
  "st25r3916/st25r3916_core.c" "st25r3916/highboy_nfc.c"
  "buttons_gpio/buttons_gpio.c" "input_manager/input_manager.c"
  PROPERTIES COMPILE_OPTIONS "-Os")

# Upstream tuner translation units retain their own warnings and license.
set_source_files_properties("rtl_sdr/upstream/tuner_fc0013.c" "rtl_sdr/upstream/tuner_r82xx.c"
  PROPERTIES COMPILE_OPTIONS "-Wno-unused-variable;-Wno-unused-function;-Wno-unused-const-variable;-Wno-unused-parameter")
