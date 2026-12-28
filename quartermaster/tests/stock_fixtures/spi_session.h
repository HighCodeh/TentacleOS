// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#ifndef QM_TEST_SPI_SESSION_H
#define QM_TEST_SPI_SESSION_H
#include "qm_test_hal.h"
#include "spi_protocol.h"
uint32_t spi_session_start(spi_id_t,const uint8_t *,uint8_t,void (*)(const uint8_t *,uint8_t),void (*)(uint32_t,spi_id_t));
uint32_t spi_session_callback_id(void);
bool spi_session_is_active(uint32_t);
esp_err_t spi_session_stop(uint32_t);
#endif
