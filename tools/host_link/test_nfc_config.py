#!/usr/bin/env python3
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

"""Validate NFC configuration ticket bounds and session retirement."""
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[2]
source = root / 'firmware_p4/components/Service/host_link/host_link_nfc_config.c'
fixture = r"""
#include <assert.h>
#include <string.h>
#include "host_link_nfc_config.h"
#include "nfc_config_service.h"
#include "spi_protocol.h"
static bool idle=true,active;
static nfc_config_status_t snapshot;
static unsigned requests;
bool host_link_operations_are_idle(void){return idle;}
bool nfc_config_service_is_active(const void *owner){(void)owner;return active;}
esp_err_t nfc_config_service_start(const void *owner){assert(owner);active=true;return ESP_OK;}
esp_err_t nfc_config_service_stop(const void *owner){assert(owner);active=false;return ESP_OK;}
esp_err_t nfc_config_service_request(const void *owner,nfc_config_operation_t operation){assert(owner&&operation<NFC_CONFIG_OPERATION_COUNT);requests++;return ESP_OK;}
esp_err_t nfc_config_service_status(const void *owner,nfc_config_status_t *out){assert(owner);*out=snapshot;return ESP_OK;}
int main(void){
 uint8_t out[32],payload[5]={0};
 host_rf_request_t req={.command=SPI_ID_NFC_CONFIG_START,.out=out,.capacity=32};
 idle=false;assert(host_nfc_config_handle(&req)==SPI_STATUS_BUSY);idle=true;
 req.capacity=3;assert(host_nfc_config_handle(&req)==SPI_STATUS_INVALID_ARG);req.capacity=32;
 assert(host_nfc_config_handle(&req)==SPI_STATUS_OK&&req.out_length==4&&active);
 memcpy(payload,out,4);
 assert(host_nfc_config_handle(&req)==SPI_STATUS_BUSY);
 req.command=SPI_ID_NFC_CONFIG_STATUS;req.payload=payload;req.length=4;
 snapshot=(nfc_config_status_t){.running=true,.ready=true,.field_on=true,.diagnostic_valid=true,.identity=6,.amplitude=19,.regulator_mv=3300,.revision=7,.guard_time_us=5000,.fdt_min_us=123,.validate_fdt=true};
 assert(host_nfc_config_handle(&req)==SPI_STATUS_OK&&req.out_length==32);
 assert(out[4]==1&&out[5]==51&&out[6]==6&&out[7]==19&&out[28]==1);
 uint32_t value;memcpy(&value,out+20,4);assert(value==5000);
 memcpy(&value,out+24,4);assert(value==123);
 req.capacity=31;assert(host_nfc_config_handle(&req)==SPI_STATUS_INVALID_ARG);req.capacity=32;
 payload[0]^=1;assert(host_nfc_config_handle(&req)==SPI_STATUS_INVALID_ARG);payload[0]^=1;
 req.command=SPI_ID_NFC_CONFIG_SUBMIT;req.length=5;payload[4]=NFC_CONFIG_POLL_FAST;
 assert(host_nfc_config_handle(&req)==SPI_STATUS_OK&&requests==1);
 payload[4]=NFC_CONFIG_OPERATION_COUNT;assert(host_nfc_config_handle(&req)==SPI_STATUS_INVALID_ARG&&requests==1);
 req.command=SPI_ID_NFC_CONFIG_STOP;req.length=4;assert(host_nfc_config_handle(&req)==SPI_STATUS_OK&&!active);
 host_nfc_config_disconnect();req.command=SPI_ID_NFC_CONFIG_STATUS;
 assert(host_nfc_config_handle(&req)==SPI_STATUS_INVALID_ARG);
 req.command=SPI_ID_NFC_CONFIG_START;req.length=0;assert(host_nfc_config_handle(&req)==SPI_STATUS_OK);
 req.command=SPI_ID_NFC_CONFIG_STATUS;req.length=4;assert(host_nfc_config_handle(&req)==SPI_STATUS_INVALID_ARG);
 host_nfc_config_disconnect();assert(!active);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory)
 (p/'esp_err.h').write_text('#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n')
 (p/'esp_log.h').write_text('#define ESP_LOGD(tag,...) ((void)(tag))\n')
 (p/'host_link.h').write_text('bool host_link_operations_are_idle(void);\n')
 (p/'spi_protocol.h').write_text('#define SPI_STATUS_OK 0\n#define SPI_STATUS_INVALID_ARG 1\n#define SPI_STATUS_BUSY 2\n'+''.join(f'#define SPI_ID_NFC_CONFIG_{name} {index}\n' for index,name in enumerate(('START','STATUS','STOP','SUBMIT'))))
 (p/'test.c').write_text(fixture)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(p),'-I'+str(source.parent/'include'),'-I'+str(root/'firmware_p4/components/Drivers/st25r3916/include'),'-I'+str(root/'firmware_p4/components/Service/nfc_config/include'),str(source),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('NFC configuration wire bounds, snapshot encoding, admission and stale tickets passed')
