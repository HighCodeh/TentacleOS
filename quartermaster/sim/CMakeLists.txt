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
project(quartermaster_highboy_sim C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 14)
if(MINGW)
  # Match ESP-IDF's GCC packed wire layouts instead of Microsoft's struct ABI.
  add_compile_options(-mno-ms-bitfields)
endif()
get_filename_component(QM_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(QM_CORE "${QM_ROOT}/../firmware_p4/components/Core")
set(QM_UI "${QM_ROOT}/../firmware_p4/components/Applications/qm_ui")
set(QM_STORAGE "${QM_ROOT}/../firmware_p4/components/Service/qm_storage")
set(QM_GPS "${QM_ROOT}/../firmware_p4/components/Service/wardrive")
if(NOT QM_LVGL_DIR)
  message(FATAL_ERROR "Set QM_LVGL_DIR to LVGL 9.4.0")
endif()
option(QM_BUILD_SIMULATOR "Build the interactive SDL simulator" ON)
if(QM_BUILD_SIMULATOR AND WIN32 AND NOT QM_SDL_DIR)
  message(FATAL_ERROR "Set QM_SDL_DIR to the matching SDL2 MinGW development directory")
endif()
set(LV_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE STRING "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
add_subdirectory("${QM_LVGL_DIR}" lvgl)
add_library(qm_core STATIC "${QM_CORE}/qm_radio_core/qm_tones.c" "${QM_CORE}/qm_radio_core/qm_radio_core.c" "${QM_CORE}/qm_core/qm_core.c" "${QM_CORE}/qm_core/qm_wire.c" "${QM_CORE}/qm_core/qm_credentials.c" "${QM_ROOT}/../common/quartermaster/qm_console.c" "${QM_GPS}/wardrive_gps.c"
  "${QM_CORE}/qm_classifier/qm_classifier.cpp"
  "${QM_CORE}/qm_classifier/ported/drive.cpp" "${QM_CORE}/qm_classifier/ported/signatures.cpp"
  "${QM_CORE}/qm_classifier/ported/zero_signatures.cpp" "${QM_CORE}/qm_classifier/ported/zero_wifi.cpp"
  "${QM_STORAGE}/qm_storage.c" "${QM_ROOT}/../common/quartermaster/qm_upload.c" "${QM_ROOT}/../common/quartermaster/qm_theme.c" "${QM_ROOT}/../common/quartermaster/qm_node.c" "${QM_ROOT}/../common/quartermaster/qm_logbook.c")
target_include_directories(qm_core PUBLIC "${QM_ROOT}/../common/quartermaster")
target_include_directories(qm_core PUBLIC "${QM_CORE}/qm_radio_core/include" "${QM_CORE}/qm_core/include" "${QM_GPS}/include" "${QM_STORAGE}/include")
target_include_directories(qm_core PRIVATE "${QM_CORE}/qm_classifier/ported")
target_compile_options(qm_core PRIVATE -Wall -Wextra)
add_library(qm_ui STATIC "${QM_UI}/qm_ui.c" "${QM_UI}/qm_assets.c" "${QM_UI}/qm_node_assets.c")
target_include_directories(qm_ui PUBLIC "${QM_UI}/include")
target_link_libraries(qm_ui PUBLIC qm_core lvgl)
if(QM_BUILD_SIMULATOR)
add_executable(quartermaster_highboy_sim qm_sim.c)
target_sources(quartermaster_highboy_sim PRIVATE "${QM_ROOT}/../firmware_p4/components/Service/host_link/host_link_quartermaster.c")
target_include_directories(quartermaster_highboy_sim PRIVATE "${CMAKE_CURRENT_LIST_DIR}/console_hal"
 "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include"
 "${QM_ROOT}/../firmware_p4/components/Service/host_link/include"
 "${QM_ROOT}/../firmware_p4/components/Service/spi_bridge/include")

target_compile_definitions(quartermaster_highboy_sim PRIVATE SDL_MAIN_HANDLED)
if(WIN32)
  target_include_directories(quartermaster_highboy_sim PRIVATE "${QM_SDL_DIR}/include/SDL2")
  target_link_libraries(quartermaster_highboy_sim PRIVATE qm_ui "${QM_SDL_DIR}/lib/libSDL2.dll.a")
  target_link_options(quartermaster_highboy_sim PRIVATE -mwindows)
  add_custom_command(TARGET quartermaster_highboy_sim POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${QM_SDL_DIR}/bin/SDL2.dll" "$<TARGET_FILE_DIR:quartermaster_highboy_sim>")
else()
  find_package(SDL2 REQUIRED)
  target_link_libraries(quartermaster_highboy_sim PRIVATE qm_ui SDL2::SDL2)
endif()
endif()
if(NOT WIN32)
  target_link_libraries(qm_core PUBLIC m)
endif()
add_executable(qm_core_tests "${QM_ROOT}/tests/test_core.cpp")
target_link_libraries(qm_core_tests PRIVATE qm_core)
enable_testing()
add_test(NAME core COMMAND qm_core_tests)

add_executable(qm_alert_reference_tests "${QM_ROOT}/tests/test_alert_reference.cpp")
target_link_libraries(qm_alert_reference_tests PRIVATE qm_core)
add_test(NAME alert_reference COMMAND qm_alert_reference_tests)

add_executable(qm_radio_tests "${QM_ROOT}/tests/test_radios.cpp")
target_link_libraries(qm_radio_tests PRIVATE qm_core)
add_test(NAME radios COMMAND qm_radio_tests)

add_executable(qm_ui_tests "${QM_ROOT}/tests/test_ui.cpp")
target_link_libraries(qm_ui_tests PRIVATE qm_ui)
add_test(NAME ui COMMAND qm_ui_tests)

foreach(test_target qm_core_tests qm_alert_reference_tests qm_radio_tests qm_ui_tests)
  target_compile_options(${test_target} PRIVATE -UNDEBUG)
endforeach()
if(MINGW)
  foreach(target qm_core_tests qm_alert_reference_tests qm_radio_tests qm_ui_tests)
    target_link_options(${target} PRIVATE -static-libgcc -static-libstdc++)
  endforeach()
  if(QM_BUILD_SIMULATOR)
    target_link_options(quartermaster_highboy_sim PRIVATE -static-libgcc -static-libstdc++)
  endif()
endif()

add_executable(qm_stock_service_tests "${QM_ROOT}/tests/test_stock_service.c"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/quartermaster_service.c")
target_include_directories(qm_stock_service_tests BEFORE PRIVATE "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include"
  "${QM_ROOT}/../firmware_p4/components/Service/spi_bridge/include")
target_link_libraries(qm_stock_service_tests PRIVATE qm_core)
target_compile_options(qm_stock_service_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
  target_link_options(qm_stock_service_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME stock_service COMMAND qm_stock_service_tests)

add_executable(qm_stock_ui_tests "${QM_ROOT}/tests/test_stock_ui.c")
target_include_directories(qm_stock_ui_tests BEFORE PRIVATE "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include"
  "${QM_ROOT}/../firmware_p4/components/Applications/ui/screens/quartermaster/include")
target_link_libraries(qm_stock_ui_tests PRIVATE qm_ui)
target_compile_options(qm_stock_ui_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
  target_link_options(qm_stock_ui_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME stock_ui COMMAND qm_stock_ui_tests)

set(QM_CJSON_DIR "${QM_ROOT}/../firmware_p4/managed_components/espressif__cjson/cJSON" CACHE PATH "Managed cJSON source for host tests")
if(EXISTS "${QM_CJSON_DIR}/cJSON.c")
  add_library(qm_test_cjson STATIC "${QM_CJSON_DIR}/cJSON.c")
  target_include_directories(qm_test_cjson PUBLIC "${QM_CJSON_DIR}")
else()
  find_package(cJSON CONFIG REQUIRED)
  find_path(QM_CJSON_INCLUDE_DIR cJSON.h PATH_SUFFIXES cjson REQUIRED)
  add_library(qm_test_cjson INTERFACE)
  target_include_directories(qm_test_cjson INTERFACE "${QM_CJSON_INCLUDE_DIR}")
  target_link_libraries(qm_test_cjson INTERFACE cjson)
endif()
target_link_libraries(qm_core PUBLIC qm_test_cjson)
add_executable(qm_stock_host_tests "${QM_ROOT}/tests/test_stock_host.c"
  "${QM_ROOT}/../firmware_p4/components/Service/host_link/host_link_quartermaster.c")
target_include_directories(qm_stock_host_tests BEFORE PRIVATE "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include"
  "${QM_ROOT}/../firmware_p4/components/Service/host_link/include"
  "${QM_ROOT}/../firmware_p4/components/Service/spi_bridge/include")
target_link_libraries(qm_stock_host_tests PRIVATE qm_core qm_test_cjson)
target_compile_options(qm_stock_host_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
  target_link_options(qm_stock_host_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME stock_host COMMAND qm_stock_host_tests)

add_executable(qm_credentials_tests "${QM_ROOT}/tests/test_credentials.c"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/quartermaster_preferences.c")
target_include_directories(qm_credentials_tests BEFORE PRIVATE "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include")
target_link_libraries(qm_credentials_tests PRIVATE qm_core)
target_compile_options(qm_credentials_tests PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME credentials COMMAND qm_credentials_tests)
add_executable(qm_home_ui_tests "${QM_ROOT}/tests/test_home_ui.cpp")
target_link_libraries(qm_home_ui_tests PRIVATE qm_ui)
target_compile_options(qm_home_ui_tests PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME home_ui COMMAND qm_home_ui_tests)
if(MINGW)
  target_link_options(qm_credentials_tests PRIVATE -static-libgcc -static-libstdc++)
  target_link_options(qm_home_ui_tests PRIVATE -static-libgcc -static-libstdc++)
endif()

add_executable(qm_upload_tests "${QM_ROOT}/tests/test_upload.cpp")
target_link_libraries(qm_upload_tests PRIVATE qm_core)
target_compile_options(qm_upload_tests PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME upload COMMAND qm_upload_tests)
add_executable(qm_upload_http_tests "${QM_ROOT}/tests/test_upload_http.c")
target_include_directories(qm_upload_http_tests BEFORE PRIVATE "${QM_ROOT}/tests/upload_fixtures" "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_c5/components/Service/spi_bridge/include")
target_link_libraries(qm_upload_http_tests PRIVATE qm_core)
target_compile_options(qm_upload_http_tests PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME upload_http COMMAND qm_upload_http_tests)
if(MINGW)
  target_link_options(qm_upload_tests PRIVATE -static -static-libgcc -static-libstdc++)
  target_link_options(qm_upload_http_tests PRIVATE -static-libgcc -static-libstdc++)
endif()

add_executable(qm_upload_worker_tests "${QM_ROOT}/tests/test_upload_worker.c")
target_include_directories(qm_upload_worker_tests BEFORE PRIVATE "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include"
  "${QM_ROOT}/../firmware_p4/components/Service/spi_bridge/include")
target_link_libraries(qm_upload_worker_tests PRIVATE qm_core)
target_compile_options(qm_upload_worker_tests PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME upload_worker COMMAND qm_upload_worker_tests)
if(MINGW)
  target_link_options(qm_upload_worker_tests PRIVATE -static-libgcc -static-libstdc++)
endif()

foreach(target qm_stock_service_tests qm_stock_ui_tests qm_stock_host_tests)
  target_sources(${target} PRIVATE "${QM_ROOT}/tests/stock_radio_mocks.c")
endforeach()

add_executable(qm_stock_radio_tests "${QM_ROOT}/tests/test_stock_radio.c")
target_include_directories(qm_stock_radio_tests BEFORE PRIVATE "${QM_ROOT}/tests/radio_fixtures" "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include" "${QM_ROOT}/../firmware_p4/components/Service/sdr_spectrum/include")
target_link_libraries(qm_stock_radio_tests PRIVATE qm_core)
target_compile_options(qm_stock_radio_tests PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME stock_radio COMMAND qm_stock_radio_tests)
if(MINGW)
  target_link_options(qm_stock_radio_tests PRIVATE -static-libgcc -static-libstdc++)
endif()

add_executable(qm_node_tests "${QM_ROOT}/tests/test_nodes.c")
target_link_libraries(qm_node_tests PRIVATE qm_core)
target_compile_options(qm_node_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
  target_link_options(qm_node_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME nodes COMMAND qm_node_tests)

add_executable(qm_node_worker_tests "${QM_ROOT}/tests/test_node_worker.c")
target_include_directories(qm_node_worker_tests BEFORE PRIVATE "${QM_ROOT}/tests/node_fixtures" "${QM_ROOT}/tests/stock_fixtures"
 "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include" "${QM_ROOT}/../firmware_p4/components/Service/spi_bridge/include")
target_link_libraries(qm_node_worker_tests PRIVATE qm_core)
target_compile_options(qm_node_worker_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
 target_link_options(qm_node_worker_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME node_worker COMMAND qm_node_worker_tests)

add_executable(qm_node_radio_tests "${QM_ROOT}/tests/test_node_radio.c")
target_include_directories(qm_node_radio_tests BEFORE PRIVATE "${QM_ROOT}/tests/node_radio_fixtures" "${QM_ROOT}/tests/stock_fixtures"
 "${QM_ROOT}/../firmware_c5/components/Service/spi_bridge/include")
target_link_libraries(qm_node_radio_tests PRIVATE qm_core)
target_compile_options(qm_node_radio_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
 target_link_options(qm_node_radio_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME node_radio COMMAND qm_node_radio_tests)

add_executable(qm_console_tests "${QM_ROOT}/tests/test_console.c" "${QM_ROOT}/tests/stock_radio_mocks.c"
  "${QM_ROOT}/../firmware_p4/components/Service/host_link/host_link_quartermaster.c")
target_include_directories(qm_console_tests BEFORE PRIVATE "${QM_ROOT}/tests/console_fixtures" "${QM_ROOT}/tests/stock_fixtures"
  "${QM_ROOT}/../firmware_p4/components/Service/console/include"
  "${QM_ROOT}/../firmware_p4/components/Service/quartermaster/include"
  "${QM_ROOT}/../firmware_p4/components/Service/host_link/include"
  "${QM_ROOT}/../firmware_p4/components/Service/spi_bridge/include")
target_link_libraries(qm_console_tests PRIVATE qm_core qm_test_cjson)
target_compile_options(qm_console_tests PRIVATE -UNDEBUG -Wall -Wextra)
if(MINGW)
  target_link_options(qm_console_tests PRIVATE -static-libgcc -static-libstdc++)
endif()
add_test(NAME console COMMAND qm_console_tests)
