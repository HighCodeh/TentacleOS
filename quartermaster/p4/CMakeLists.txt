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

cmake_minimum_required(VERSION 3.20)
set(IDF_TARGET esp32p4)
set(PROJECT_VER "highboy-preview")
set(EXTRA_COMPONENT_DIRS "../components/Service/qm_radios" "../../firmware_p4/components/Core/qm_radio_core" "../../firmware_p4/components/Core/qm_core" "../../firmware_p4/components/Core/qm_classifier"
  "../../firmware_p4/components/Applications/qm_ui" "../../firmware_p4/components/Service/qm_storage" "../components/Drivers/qm_board")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(quartermaster_highboy_p4)
