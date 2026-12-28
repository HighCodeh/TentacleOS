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
#
get_filename_component(VENDOR "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(SX "${VENDOR}/firmware_p4/components/Drivers/sx1262")
idf_component_register(SRCS "qm_radios.c" "${SX}/sx1262.c" "${SX}/sx1262_cmd.c" "${SX}/sx1262_fsm.c"
  "${SX}/sx1262_hal.c" "${SX}/sx1262_irq.c" "${SX}/sx1262_radio.c" "${SX}/sx1262_airtime.c"
  INCLUDE_DIRS "include" "${SX}/include" "${VENDOR}/firmware_p4/components/Drivers/spi/include"
  REQUIRES qm_board qm_core esp_rtl_sdr)
