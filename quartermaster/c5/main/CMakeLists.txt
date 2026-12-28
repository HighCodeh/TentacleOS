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

get_filename_component(QM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(BOARD "${QM_ROOT}/../firmware_c5/components/Drivers")
idf_component_register(SRCS "qm_radio.c" "${QM_ROOT}/../firmware_p4/components/Core/qm_core/qm_wire.c" "${BOARD}/pins/board_pins.c"
  INCLUDE_DIRS "${QM_ROOT}/../firmware_p4/components/Core/qm_radio_core/include" "${QM_ROOT}/../firmware_p4/components/Core/qm_core/include" "${QM_ROOT}/../firmware_p4/components/Service/wardrive/include"
  "${BOARD}/pins/include" "${BOARD}/sys_prio/include"
  REQUIRES esp_wifi esp_event esp_netif nvs_flash bt esp_driver_gpio esp_driver_spi esp_timer)
