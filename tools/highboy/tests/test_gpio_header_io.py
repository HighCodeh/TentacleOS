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

"""Exercise actual GPIO mode/write/PWM failure and cleanup paths."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
DRIVER=ROOT/"firmware_p4/components/Drivers/gpio_header"
notice=(DRIVER/"gpio_header.c").read_text().split("#include",1)[0]
with tempfile.TemporaryDirectory(prefix="gpio-io-") as temporary:
    work=Path(temporary);(work/"driver").mkdir()
    (work/"esp_err.h").write_text(notice+'''#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_NOT_ALLOWED 4
static inline const char *esp_err_to_name(int error) {(void)error;return "test";}
''')
    (work/"esp_log.h").write_text(notice+"#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (work/"driver/gpio.h").write_text(notice+'''#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef int gpio_mode_t;
#define GPIO_MODE_DISABLE 0
#define GPIO_MODE_INPUT 1
#define GPIO_MODE_OUTPUT 2
#define GPIO_PULLUP_DISABLE 0
#define GPIO_PULLDOWN_DISABLE 0
#define GPIO_INTR_DISABLE 0
typedef struct {uint64_t pin_bit_mask; int mode,pull_up_en,pull_down_en,intr_type;} gpio_config_t;
int gpio_config(const gpio_config_t *config);
int gpio_set_level(int gpio,int level);
int gpio_get_level(int gpio);
''')
    (work/"driver/ledc.h").write_text(notice+'''#pragma once
#include "esp_err.h"
#define LEDC_LOW_SPEED_MODE 0
#define LEDC_TIMER_1 1
#define LEDC_CHANNEL_1 1
#define LEDC_TIMER_10_BIT 10
#define LEDC_AUTO_CLK 0
typedef struct {int speed_mode,timer_num,duty_resolution,freq_hz,clk_cfg;} ledc_timer_config_t;
typedef struct {int gpio_num,speed_mode,channel,timer_sel,duty,hpoint;} ledc_channel_config_t;
int ledc_timer_config(const ledc_timer_config_t *config);
int ledc_channel_config(const ledc_channel_config_t *config);
int ledc_timer_resume(int mode,int timer);
int ledc_timer_pause(int mode,int timer);
int ledc_stop(int mode,int channel,int idle);
int ledc_set_duty(int mode,int channel,int duty);
int ledc_update_duty(int mode,int channel);
''')
    (work/"test.c").write_text(notice+r'''
#include <assert.h>
#include "gpio_header.h"
#include "header_pin_lease.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
static int fail,mode,calls,level;
enum {PAD=1,LEVEL,TIMER,CHANNEL,RESUME,PAUSE,STOP,DUTY,UPDATE};
static int result(int op){calls++;return fail==op?ESP_FAIL:ESP_OK;}
int gpio_config(const gpio_config_t *config){assert(config->pin_bit_mask==(1ULL<<12));mode=config->mode;return result(PAD);}
int gpio_set_level(int gpio,int value){assert(gpio==12);level=value;return result(LEVEL);}
int gpio_get_level(int gpio){assert(gpio==12);return 1;}
int ledc_timer_config(const ledc_timer_config_t *config){assert(config->freq_hz==1000);return result(TIMER);}
int ledc_channel_config(const ledc_channel_config_t *config){assert(config->gpio_num==12);return result(CHANNEL);}
int ledc_timer_resume(int m,int t){(void)m;(void)t;return result(RESUME);}
int ledc_timer_pause(int m,int t){(void)m;(void)t;return result(PAUSE);}
int ledc_stop(int m,int c,int i){(void)m;(void)c;assert(i==0);return result(STOP);}
int ledc_set_duty(int m,int c,int d){(void)m;(void)c;(void)d;return result(DUTY);}
int ledc_update_duty(int m,int c){(void)m;(void)c;return result(UPDATE);}
int main(void){
 const int pin=12;
 assert(gpio_header_set_mode(pin,GPIO_HDR_MODE_OUTPUT)==ESP_ERR_INVALID_STATE);
 assert(gpio_header_begin()==ESP_OK);
 assert(gpio_header_read(pin)==-1);
 for(int i=0;i<18;i++)if(i!=pin)assert(gpio_header_set_mode(i,GPIO_HDR_MODE_OUTPUT)==ESP_ERR_NOT_ALLOWED);
 int before=calls;assert(gpio_header_set_mode(pin,99)==ESP_ERR_INVALID_ARG);assert(calls==before);
 assert(gpio_header_set_mode(pin,GPIO_HDR_MODE_HIZ)==ESP_OK && mode==GPIO_MODE_DISABLE);
 assert(gpio_header_read(pin)==-1);
 assert(gpio_header_set_mode(pin,GPIO_HDR_MODE_INPUT)==ESP_OK && gpio_header_read(pin)==1);
 assert(gpio_header_set_mode(pin,GPIO_HDR_MODE_OUTPUT)==ESP_OK && level==0);
 fail=LEVEL;assert(gpio_header_write(pin,true)==ESP_FAIL);assert(!gpio_header_level(pin));
 fail=0;assert(gpio_header_write(pin,true)==ESP_ERR_INVALID_STATE);
 assert(gpio_header_restore_all()==ESP_OK);
 for(int failure=TIMER;failure<=RESUME;failure++){
  assert(gpio_header_begin()==ESP_OK);fail=failure;
  assert(gpio_header_set_mode(pin,GPIO_HDR_MODE_PWM)==ESP_FAIL);
  fail=0;assert(gpio_header_restore_all()==ESP_OK);
 }
 assert(gpio_header_begin()==ESP_OK);assert(gpio_header_set_mode(pin,GPIO_HDR_MODE_PWM)==ESP_OK);
 assert(gpio_header_pwm_duty(pin,101)==ESP_ERR_INVALID_ARG);
 fail=UPDATE;assert(gpio_header_pwm_duty(pin,50)==ESP_FAIL);assert(gpio_header_pwm_get(pin)==0);
 fail=STOP;assert(gpio_header_restore_all()==ESP_FAIL);uint32_t token;
 assert(header_pin_lease_acquire(&token)==ESP_ERR_INVALID_STATE);
 fail=PAUSE;assert(gpio_header_restore_all()==ESP_FAIL);
 fail=PAD;assert(gpio_header_restore_all()==ESP_FAIL);
 fail=0;assert(gpio_header_restore_all()==ESP_OK);assert(gpio_header_restore_all()==ESP_OK);
 assert(header_pin_lease_acquire(&token)==ESP_OK);assert(header_pin_lease_release(token)==ESP_OK);
 return 0;
}
''')
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-I",str(work),"-I",str(DRIVER/"include"),"-I",str(ROOT/"firmware_p4/components/Drivers/pins/include"),str(DRIVER/"gpio_header.c"),str(DRIVER/"header_pin_lease.c"),str(work/"test.c"),"-o",str(work/"test")],check=True)
    subprocess.run([str(work/"test")],check=True)
print("GPIO validated modes, driver failures, PWM and retryable lease cleanup passed")
