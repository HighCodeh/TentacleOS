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

#ifndef TEST_PLATFORM_H
#define TEST_PLATFORM_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#ifdef __GLIBC__
#include <stdlib.h>
#include <sys/types.h>
typedef struct {void *cookie;int (*write)(void *,const char *,int);} fixture_stream_t;
static inline ssize_t fixture_stream_write(void *context,const char *data,size_t size) {
 fixture_stream_t *stream=context;return stream->write(stream->cookie,data,(int)size);
}
static inline int fixture_stream_close(void *context) {free(context);return 0;}
static inline FILE *fixture_funopen(void *cookie,int (*write)(void *,const char *,int)) {
 fixture_stream_t *stream=malloc(sizeof(*stream));
 assert(stream);*stream=(fixture_stream_t){cookie,write};
 return fopencookie(stream,"w",(cookie_io_functions_t){.write=fixture_stream_write,.close=fixture_stream_close});
}
#define funopen(cookie,read,write,seek,close) fixture_funopen(cookie,write)
#endif
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_PM_CPU_FREQ_MAX 0
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ 400
#define CONFIG_PM_LIGHT_SLEEP_CALLBACKS CONFIG_PM_ENABLE
#define CONFIG_ESP_SLEEP_DEBUG CONFIG_PM_ENABLE
typedef struct {int sleep_request_result;} esp_sleep_context_t;

typedef int esp_err_t;
typedef struct {esp_err_t (*enter_cb)(int64_t,void*);esp_err_t (*exit_cb)(int64_t,void*);} esp_pm_sleep_cbs_register_config_t;
esp_err_t esp_pm_light_sleep_register_cbs(esp_pm_sleep_cbs_register_config_t *);
void esp_sleep_set_sleep_context(esp_sleep_context_t *);
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(lock) assert(pthread_mutex_lock(lock)==0)
#define portEXIT_CRITICAL(lock) assert(pthread_mutex_unlock(lock)==0)
typedef void *esp_pm_lock_handle_t;
typedef struct {int max_freq_mhz,min_freq_mhz;bool light_sleep_enable;} esp_pm_config_t;
static unsigned s_errors,s_warnings;
#define ESP_LOGE(tag, ...) ((void)(tag),++s_errors)
#define ESP_LOGW(tag, ...) ((void)(tag),++s_warnings)
#define ESP_LOGI(tag, ...) ((void)(tag))
const char *esp_err_to_name(esp_err_t);
esp_err_t esp_pm_lock_create(int,int,const char *,esp_pm_lock_handle_t *);
esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t);
esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t);
esp_err_t esp_pm_lock_delete(esp_pm_lock_handle_t);
esp_err_t esp_pm_configure(const esp_pm_config_t *);
esp_err_t esp_pm_dump_locks(FILE *);
#endif
