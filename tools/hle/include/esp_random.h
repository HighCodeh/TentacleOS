#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline uint32_t esp_random(void) {
    return (uint32_t)rand();
}

static inline void esp_fill_random(void *buf, size_t len) {
    uint8_t *bytes = (uint8_t *)buf;
    for (size_t i = 0; i < len; ++i) {
        bytes[i] = (uint8_t)rand();
    }
}

#ifdef __cplusplus
}
#endif
