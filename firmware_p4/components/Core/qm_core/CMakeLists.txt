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
set(QM_GPS_SOURCE "${VENDOR}/firmware_p4/components/Service/wardrive/wardrive_gps.c")
if(QM_STOCK_APP)
  set(QM_GPS_SOURCE "")
endif()
idf_component_register(SRCS "qm_core.c" "qm_wire.c" "qm_credentials.c" "${VENDOR}/common/quartermaster/qm_console.c" "${VENDOR}/common/quartermaster/qm_upload.c" "${VENDOR}/common/quartermaster/qm_theme.c" "${VENDOR}/common/quartermaster/qm_node.c" ${QM_GPS_SOURCE}
  INCLUDE_DIRS "include" "${VENDOR}/common/quartermaster" "${VENDOR}/firmware_p4/components/Service/wardrive/include" REQUIRES qm_classifier qm_radio_core cjson)
