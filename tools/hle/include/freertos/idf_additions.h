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

#pragma once

#include "FreeRTOS.h"

#define xTaskCreatePinnedToCoreWithCaps(func, name, stack, params, prio, handle, core, caps) \
    xTaskCreatePinnedToCore(func, name, stack, params, prio, handle, core)
#define xTaskCreateWithCaps(func, name, stack, params, prio, handle, caps) \
    xTaskCreatePinnedToCore(func, name, stack, params, prio, handle, 0)
#define xTaskCreateStaticPinnedToCore(func, name, stack, params, prio, stack_buf, task_buf, core) \
    xTaskCreateStatic(func, name, stack, params, prio, stack_buf, task_buf)
#define vTaskDeleteWithCaps(handle) vTaskDelete(handle)

#define xQueueCreateWithCaps(len, size, caps) xQueueCreate(len, size)
#define vQueueDeleteWithCaps(queue) vQueueDelete(queue)

#define xSemaphoreCreateBinaryWithCaps(caps) xSemaphoreCreateBinary()
#define xSemaphoreCreateMutexWithCaps(caps) xSemaphoreCreateMutex()
#define xSemaphoreCreateCountingWithCaps(max, initial, caps) xSemaphoreCreateCounting(max, initial)
#define xSemaphoreCreateRecursiveMutexWithCaps(caps) xSemaphoreCreateRecursiveMutex()
#define vSemaphoreDeleteWithCaps(sem) vSemaphoreDelete(sem)
