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

set(RECOVERY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../common/ota_recovery")
idf_component_register(SRCS "${RECOVERY_ROOT}/ota_recovery.c"
                            "${RECOVERY_ROOT}/ota_relocation.c"
                            "${RECOVERY_ROOT}/ota_migration.c"
                       INCLUDE_DIRS "${RECOVERY_ROOT}"
                       REQUIRES app_update spi_flash bootloader_support firmware_crypto
                                esp_system freertos heap efuse)
