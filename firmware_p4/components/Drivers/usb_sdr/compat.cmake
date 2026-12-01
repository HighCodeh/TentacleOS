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


idf_component_get_property(SDR_LIB esp_rtl_sdr COMPONENT_LIB)
idf_component_get_property(SDR_DIR esp_rtl_sdr COMPONENT_DIR)
set(SDR_PREPARE "${CMAKE_CURRENT_LIST_DIR}/../../../../tools/sdr_spectrum/prepare.py")
set(SDR_PATCHED "${CMAKE_BINARY_DIR}/components/Drivers/usb_sdr/esp_rtl_sdr.cpp")
execute_process(COMMAND "${PYTHON}" "${SDR_PREPARE}" "${SDR_DIR}/src/esp_rtl_sdr.cpp" "${SDR_PATCHED}" RESULT_VARIABLE SDR_RESULT)
if(NOT SDR_RESULT EQUAL 0)
  message(FATAL_ERROR "RTL-SDR Highboy adaptation failed")
endif()
get_target_property(SDR_SOURCES ${SDR_LIB} SOURCES)
list(REMOVE_ITEM SDR_SOURCES "${SDR_DIR}/src/esp_rtl_sdr.cpp" "src/esp_rtl_sdr.cpp")
list(APPEND SDR_SOURCES "${SDR_PATCHED}")
set_property(TARGET ${SDR_LIB} PROPERTY SOURCES "${SDR_SOURCES}")
target_include_directories(${SDR_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../sys_prio/include")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SDR_PREPARE}" "${SDR_DIR}/src/esp_rtl_sdr.cpp")
