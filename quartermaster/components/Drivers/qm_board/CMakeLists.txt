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

get_filename_component(VENDOR "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(DRIVERS "${VENDOR}/firmware_p4/components/Drivers")
idf_component_register(SRCS "qm_board.c" "${DRIVERS}/pins/board_pins.c" "${DRIVERS}/i2c_init/i2c_init.c"
  "${DRIVERS}/husb320/husb320.c" "${DRIVERS}/bq25896/bq25896.c"
  INCLUDE_DIRS "include" "${DRIVERS}/pins/include" "${DRIVERS}/sys_prio/include"
  "${DRIVERS}/i2c_init/include" "${DRIVERS}/husb320/include" "${DRIVERS}/bq25896/include"
  REQUIRES qm_core lvgl__lvgl esp_lcd esp_driver_spi esp_driver_gpio esp_driver_uart esp_driver_sdmmc
  esp_driver_i2c esp_driver_i2s esp_timer fatfs sdmmc)
target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_HIGHBOY_BOARD_V203=1)
