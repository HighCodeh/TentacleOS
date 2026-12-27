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

#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "lf_rfid.h"
#ifdef LF_COUNTER_INTEROP
#include "rf_frontend.h"
int rf_frontend_get_mode(void);
void rfid_diagnostic_window(unsigned ms, bool is_active, int *pulses, uint32_t *edges);
#else
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_INVALID_RESPONSE 4
#define ESP_ERR_NOT_FOUND 5
#define ESP_ERR_NOT_FINISHED 0x10C
#define ESP_ERR_NOT_ALLOWED 0x10D
#endif
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#ifdef LF_COUNTER_INTEROP
#define ESP_LOGE(...) ((void)0)
#else
static unsigned driver_errors;
static const char *driver_message;
#define ESP_LOGE(tag, format, ...) do { driver_errors++; driver_message = (format); } while (0)
#endif
#define ESP_RETURN_ON_ERROR(expr,...) do {int result=(expr);if(result)return result;}while(0)
#include "pin_def.h"
_Static_assert(GPIO_RFID_LF_COIL_PIN == 2 && GPIO_RFID_LF_MOD_PIN == 11, "High Boy V2.03 outputs");
_Static_assert(GPIO_RFID_LF_CARRIER_PIN == 15 && GPIO_RFID_LF_DATA_PIN == 16, "High Boy V2.03 inputs");
#define GPIO_MODE_OUTPUT 1
#define GPIO_MODE_INPUT 2
#define GPIO_PULLUP_DISABLE 0
#define GPIO_PULLDOWN_ENABLE 1
#define GPIO_PULLDOWN_DISABLE 0
#define GPIO_INTR_DISABLE 0
#define GPIO_INTR_ANYEDGE 1
#define PCNT_CHANNEL_EDGE_ACTION_INCREASE 1
#define PCNT_CHANNEL_EDGE_ACTION_HOLD 0
#define PCNT_CHANNEL_LEVEL_ACTION_KEEP 0
#define LEDC_LOW_SPEED_MODE 0
#define LEDC_TIMER_8_BIT 8
#define LEDC_TIMER_3 3
#define LEDC_CHANNEL_7 7
#define LEDC_USE_PLL_DIV_CLK 1
#define LEDC_INTR_DISABLE 0
#ifndef LF_COUNTER_INTEROP
#define RF_FRONTEND_LF_125KHZ 1
#endif
#define RF_FRONTEND_IDLE 0
#define pdMS_TO_TICKS(ms) (ms)
typedef void *pcnt_unit_handle_t;
typedef void *pcnt_channel_handle_t;
static bool enabled, running, interrupts;
static unsigned enables, disables, starts;
static int64_t clock_us;
#ifndef LF_COUNTER_INTEROP
static int signal_hz=125000,output_hz,high_during_window,high_after_drive;
static unsigned scheduler_delay_ms;
static bool stalled_clock,negative_count;
static bool testing,allowed=true,reserved;
static unsigned claims,releases;
#endif
static int route=2,pulses,static_high;
static uint32_t timer_hz=125000,timer_ticks;
static const uint32_t *timer_override;
static unsigned calls,fail_at;
static bool unit_live,channel_live,isr_live,output_active;
static const char *fail_name;
#ifndef LF_COUNTER_INTEROP
static const char *interrupt_control_at, *latch_shutdown_at;
static bool shutdown_latched;
static unsigned stop_after_delay, load_wait_ms, delayed_wake_ms;
static bool isr_ready = true;
static int install_result;
static const uint32_t *load_override;
bool rf_frontend_is_lf_shutting_down(void) { return shutdown_latched; }
static int competing_stop;
static void *request_stop(void *unused) {
  (void)unused;
  competing_stop = lf_rfid_field_stop_checked();
  return NULL;
}
#endif
static int injected(const char *name) {
  calls++;
#ifndef LF_COUNTER_INTEROP
  if (latch_shutdown_at && !strcmp(name, latch_shutdown_at)) {
    latch_shutdown_at = NULL;
    shutdown_latched = true;
  }
  if (interrupt_control_at && !strcmp(name, interrupt_control_at)) {
    interrupt_control_at = NULL;
    pthread_t shutdown;
    assert(!pthread_create(&shutdown, NULL, request_stop, NULL));
    assert(!pthread_join(shutdown, NULL));
  }
#endif
  return calls == fail_at || (fail_name && !strcmp(name, fail_name)) ? 99 : 0;
}
#define IRAM_ATTR
#define portMUX_TYPE pthread_mutex_t
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
static atomic_int interrupt_race;
static void enter_window(pthread_mutex_t *lock,bool from_interrupt){
 if(!from_interrupt&&interrupt_race==2){
  // The callback is still using the current measurement when teardown begins.
  assert(pthread_mutex_trylock(lock)==EBUSY);
  interrupt_race=3;
 }
 assert(!pthread_mutex_lock(lock));
 if(from_interrupt&&interrupt_race==1){
  interrupt_race=2;
  while(interrupt_race==2)sched_yield();
 }
}
#define portENTER_CRITICAL(p) enter_window(p,false)
#define portEXIT_CRITICAL(p) assert(!pthread_mutex_unlock(p))
#define portENTER_CRITICAL_ISR(p) enter_window(p,true)
#define portEXIT_CRITICAL_ISR portEXIT_CRITICAL
static void (*installed_handler)(void *);
#ifndef LF_COUNTER_INTEROP
static pthread_t edge_task;
static bool race_at_close;
static void *interrupt_at_close(void *arg){
 installed_handler(arg);
 return NULL;
}
#endif
static bool delayed_irq;
static esp_err_t release_init_resources(void);

typedef struct {uint64_t pin_bit_mask;int mode,pull_up_en,pull_down_en,intr_type;}gpio_config_t;
typedef struct {int low_limit,high_limit;struct {bool accum_count;}flags;}pcnt_unit_config_t;
static int counter_limit;
static bool accum_enabled,high_watch;
typedef struct {int max_glitch_ns;}pcnt_glitch_filter_config_t;
typedef struct {int edge_gpio_num,level_gpio_num;}pcnt_chan_config_t;
typedef struct {int speed_mode,duty_resolution,timer_num,freq_hz,clk_cfg;}ledc_timer_config_t;
typedef struct {int gpio_num,speed_mode,channel,intr_type,timer_sel,duty,hpoint;struct{int output_invert;}flags;}ledc_channel_config_t;
#ifndef LF_COUNTER_INTEROP
static unsigned deny_access_at;
static bool rf_frontend_can_access(int id) {
  assert(id == 1);
  if (deny_access_at && --deny_access_at == 0) return false;
  return allowed;
}
static bool rf_frontend_owns_reservation(int id){assert(id==1);return allowed&&reserved;}
static int rf_frontend_claim(int id) {
  assert(id == 1);
  if (shutdown_latched) return ESP_ERR_INVALID_STATE;
  int error = injected("claim");
  if (!error) claims++;
  return error;
}
static void rf_frontend_release(int id){assert(id==1&&claims>releases);releases++;}
static int rf_frontend_get_mode(void) { return claims==releases ? 0 : 1; }
#endif
static unsigned input_pads,level_reads;
static unsigned pending_high,coil_writes,load_writes,output_configs;
#ifndef LF_COUNTER_INTEROP
static unsigned pullups_selected;
#endif
static unsigned pull_downs;
#define GPIO_PULLDOWN_ONLY 2
static int gpio_input_enable(int pin){
 assert(pin==2||pin==11);
 int e=injected(pin==2?"enable_coil_input":"enable_load_input");
 if(!e)input_pads|=1U<<pin;
 return e;
}
static int gpio_get_level(int pin){
 if(pin==GPIO_RFID_LF_CARRIER_PIN||pin==GPIO_RFID_LF_DATA_PIN)return pin==GPIO_RFID_LF_CARRIER_PIN;
 assert(pin==2||pin==11);
 level_reads++;
 // ESP-IDF returns zero on an output-only pad, regardless of the external level.
 return (input_pads&(1U<<pin))&&(static_high==pin||static_high==1);
}
#ifndef LF_COUNTER_INTEROP
int gpio_reset_pin(int pin) {
  assert(pin == 2 || pin == 11);
  ++pullups_selected;
  return ESP_OK;
}
#endif
static int gpio_set_pull_mode(int pin, int mode) {
  assert((pin == 2 || pin == 11) && mode == GPIO_PULLDOWN_ONLY);
  int error = injected(pin == 2 ? "pull_coil" : "pull_load");
  if (!error) pull_downs |= 1U << pin;
  return error;
}
static int gpio_set_direction(int pin,int mode){
 assert((pin==2||pin==11)&&mode==GPIO_MODE_OUTPUT);
 assert(!(pending_high & (1U << pin)));
 int e=injected("direction");
 if(!e) {
  if(route==pin) route=0;
  input_pads&=~(1U<<pin);
 }
 return e;
}
static int gpio_config(const gpio_config_t *cfg){
 assert(cfg);
 int e=injected("gpio_config");
 if(cfg->mode==GPIO_MODE_OUTPUT){
  assert(cfg->pin_bit_mask==((1ULL<<2)|(1ULL<<11))&&cfg->pull_down_en&& !cfg->pull_up_en);
  assert(!(pending_high&cfg->pin_bit_mask));
  output_configs++;
  if(!e)input_pads&=~(unsigned)cfg->pin_bit_mask;
 }
 return e;
}
static int gpio_set_level(int pin,int level){
 assert((pin==2||pin==11)&&level==0);
 if(pin==2)coil_writes++;else load_writes++;
 int e=injected("gpio_level");
 if(!e)pending_high&=~(1U<<pin);
 return e;
}
static int gpio_set_intr_type(int p,int type){(void)p;(void)type;return injected("intr_type");}
static int gpio_intr_enable(int p){int e=injected("intr_enable");if(!e&&p==16)interrupts=true;return e;}
static int gpio_intr_disable(int p){
 int e=injected("intr_disable");
 if(p==16){
  if(delayed_irq&&installed_handler)installed_handler(NULL);
  if(!e)interrupts=false;
 }
 return e;
}
static int gpio_isr_handler_add(int p,void(*cb)(void*),void *ctx){
 assert(p==16&&cb&&ctx==NULL&&!isr_live&&!installed_handler);
#ifndef LF_COUNTER_INTEROP
 if (!isr_ready) return ESP_ERR_INVALID_STATE;
#endif
 int e=injected("isr_add");
 if(!e){isr_live=true;installed_handler=cb;}
 return e;
}
static int gpio_isr_handler_remove(int p){
 assert(p==16&&isr_live&&installed_handler);
 int e=injected("isr_remove");
 if(!e){isr_live=false;installed_handler=NULL;}
 return e;
}
static int pcnt_new_unit(const pcnt_unit_config_t *cfg,void **out){
 assert(cfg&&!unit_live&&cfg->high_limit>0&&cfg->high_limit<=32767);
 int e=injected("unit_new");
 if(!e){
   unit_live=true;*out=(void*)1;
   counter_limit=cfg->high_limit;accum_enabled=cfg->flags.accum_count;high_watch=false;
 }
 return e;
}
static int pcnt_unit_add_watch_point(void *unit,int n){
 assert(unit&&unit_live&&!enabled&&!high_watch&&n==counter_limit);
 int e=injected("high_watch");
 if(!e)high_watch=true;
 return e;
}
static int pcnt_unit_set_glitch_filter(void *unit,const pcnt_glitch_filter_config_t *cfg){assert(unit&&cfg);return injected("filter");}
static int pcnt_new_channel(void *unit,const pcnt_chan_config_t *cfg,void **out){assert(unit&&cfg->edge_gpio_num==15&&!channel_live);int e=injected("channel_new");if(!e){channel_live=true;*out=(void*)2;}return e;}
static int pcnt_channel_set_edge_action(void *channel,int up,int down){assert(channel&&up==1&&down==0);return injected("edge");}
static int pcnt_channel_set_level_action(void *channel,int a,int b){assert(channel&&a==0&&b==0);return injected("level");}
static int pcnt_del_channel(void *channel){assert(channel&&channel_live);int e=injected("channel_delete");if(!e)channel_live=false;return e;}
static int pcnt_del_unit(void *unit){assert(unit&&unit_live&&!channel_live);int e=injected("unit_delete");if(!e)unit_live=false;return e;}
static int ledc_timer_config(const ledc_timer_config_t *cfg){
 assert(cfg->freq_hz==125000&&cfg->clk_cfg==1);
 assert(cfg->speed_mode==0&&cfg->duty_resolution==8&&cfg->timer_num==3);
 int err=injected("timer");
 if(!err)timer_hz=timer_override?*timer_override:(uint32_t)cfg->freq_hz;
 return err;
}
static int ledc_channel_config(const ledc_channel_config_t *cfg) {
  assert(cfg->gpio_num==2 && cfg->duty==0 && !cfg->flags.output_invert);
  assert(cfg->speed_mode==0 && cfg->timer_sel==3 && cfg->channel==7);
  return injected("ledc_channel");
}
static int ledc_set_freq(int mode,int timer,uint32_t hz){
 assert(!output_active&&mode==0&&timer==3);
 assert(route==11?(hz>=306&&hz<=10000):(hz>=62500&&hz<=140000));
 assert((80000000U+hz/2)/hz<=0x3FFFFU);
 int e=injected("frequency");
 if(!e)timer_hz=(route==2&&timer_override)?*timer_override:(hz==123400?123457:hz);
#ifndef LF_COUNTER_INTEROP
 if(!e&&route==11&&load_override)timer_hz=*load_override;
#endif
 return e;
}
static uint32_t ledc_get_freq(int mode,int timer){assert(mode==0&&timer==3);return timer_hz;}
static int ledc_set_pin(int pin,int mode,int channel){assert((pin==2||pin==11)&&mode==0&&channel==7&&!output_active);
 int e=injected("ledc_pin");if(!e)route=pin;return e;}
static int ledc_set_duty(int mode,int channel,unsigned duty){
 assert(!output_active&&mode==0&&channel==7&&duty>0&&duty<256);
 int err=injected("duty");if(!err)timer_ticks=duty;return err;
}
static uint32_t ledc_get_duty(int mode,int channel){
 assert(mode==0&&channel==7&&output_active&&route==2);return timer_ticks;
}
static int ledc_update_duty(int mode,int channel){assert(mode==0&&channel==7);output_active=true;starts++;return injected("update");}
static int ledc_stop(int mode,int channel,int idle){assert(mode==0&&channel==7&&idle==0);int e=injected("stop");if(!e)output_active=false;return e;}
static int pcnt_unit_enable(void *unit) {
  assert(unit && !enabled && interrupts);
  int err=injected("enable");
  if(!err){enabled=true;enables++;}
  return err;
}
static int pcnt_unit_disable(void *unit) {
  assert(unit && enabled && !running);
  int err=injected("disable");
  if(!err){enabled=false;disables++;}
  return err;
}
static int pcnt_unit_clear_count(void *unit) {
  assert(unit && enabled && !running);pulses=0;return injected("clear");
}
static int pcnt_unit_start(void *unit) {
  assert(unit && enabled && !running && rf_frontend_get_mode()==1);
  int err=injected("counter_start");
  running=!err;
  return err;
}
static int pcnt_unit_stop(void *unit) {
  assert(unit && enabled && running);
  int err=injected("counter_stop");
  if(!err)running=false;
  return err;
}
static int pcnt_unit_get_count(void *unit,int *n) {
  assert(unit && enabled && !running);
  *n=accum_enabled&&high_watch?pulses:pulses%counter_limit;
#ifndef LF_COUNTER_INTEROP
  if(negative_count)*n=-1;
#endif
  return injected("get_count");
}
static int64_t esp_timer_get_time(void){return clock_us;}
static void vTaskDelay(unsigned ms);
#include "lf_rfid_output.h"
/* PRODUCTION */
static void vTaskDelay(unsigned ms) {
#ifdef LF_COUNTER_INTEROP
  assert(interrupts&&running&&enabled&&ms==100&&s_field_on==output_active);
  uint32_t edges=0;
  rfid_diagnostic_window(ms,output_active,&pulses,&edges);
  clock_us+=ms*1000;
  assert(installed_handler);
  for(uint32_t i=0;i<edges;i++)installed_handler(NULL);
}
static unsigned previous_starts,previous_enables;
void rfid_diagnostic_inject_high(int pin) {
  assert((pin==0||pin==2||pin==11)&&!output_active&&!enabled&&!running);
  previous_starts=starts;
  previous_enables=enables;
  input_pads=0;
  static_high=pin;
}
void rfid_diagnostic_idle(void) {
  if(static_high)assert(previous_starts==starts&&previous_enables==enables);
  assert(!output_active&&!enabled&&!running&&!interrupts&&!s_needs_stop);
  assert(!s_has_passive_claim&&!s_is_paused&&!s_restore_load_route&&enables==disables);
}
#else
  if (stop_after_delay && --stop_after_delay == 0) shutdown_latched = true;
  if (output_active && high_after_drive) {
    static_high = high_after_drive;
    input_pads = 0;
  }
  if(testing&&!running){
    assert(!interrupts&&!enabled&&output_active);
    assert((route==11&&ms>0&&ms<=100)||(route==2&&(ms==5||ms==3)));
    if (route==11) {
      load_wait_ms += ms;
      ms += delayed_wake_ms;
      delayed_wake_ms = 0;
    }
    clock_us+=ms*1000;
    return;
  }
  assert(interrupts && running && enabled && ms<=100);
  if(!output_active&&high_during_window)static_high=high_during_window;
  ms+=scheduler_delay_ms;
  if(!stalled_clock)clock_us+=ms*1000;
  unsigned rate=testing&&output_active?(unsigned)output_hz:(unsigned)signal_hz;
  pulses=(int)(ms*rate/1000);
  assert(installed_handler);
  installed_handler(NULL);
  if(race_at_close){
    interrupt_race=1;
    assert(!pthread_create(&edge_task,NULL,interrupt_at_close,NULL));
    while(interrupt_race==1)sched_yield();
    assert(interrupt_race==2);
  }else installed_handler(NULL);
}
static void clean(void){fail_at=0;fail_name=NULL;lf_rfid_deinit();assert(!s_initialized&&!unit_live&&!channel_live&&!isr_live&&!s_field_on&&!s_is_paused&&!output_active&&claims==releases);assert(!running&&!enabled&&!interrupts&&enables==disables&&!s_needs_stop&&!s_reset_pending&&!s_restore_load_route&&route==2);calls=0;}
#include "boot_report.h"
/* BOOT MAP */
static unsigned installations;
static int gpio_install_isr_service(int flags) {
  assert(!flags && !s_initialized && !isr_live && !unit_live && !channel_live);
  ++installations;
  isr_ready = install_result == ESP_OK || install_result == ESP_ERR_INVALID_STATE;
  return install_result;
}
static void kernel_lf_stage(void) {
  /* KERNEL LF */
}
static void boot_controls(void) {
  const int outcomes[] = {ESP_OK, ESP_ERR_INVALID_STATE, ESP_FAIL, ESP_OK, ESP_OK};
  const int results[] = {ESP_OK, ESP_OK, ESP_ERR_INVALID_STATE, 99, 99};
  for (size_t i = 0; i < sizeof(outcomes) / sizeof(*outcomes); ++i) {
    boot_report_reset();
    unsigned before = starts, counters = enables, installs = installations;
    pending_high = (1U<<2) | (1U<<11);
    isr_ready = false;
    install_result = outcomes[i];
    if (i == 3) fail_name = "timer";
    if (i == 4) fail_name = "gpio_level";
    kernel_lf_stage();
    int count = 0;
    const boot_stage_t *map = boot_report_stages(&count);
    assert(installations == installs+1 && count == 1 && boot_report_all_required_ok());
    assert(!strcmp(map[0].name, "rfid-lf") && !map[0].required && map[0].result == results[i]);
    assert(!output_active && !lf_rfid_field_is_on() && !lf_rfid_field_is_paused());
    assert(!interrupts && !enabled && !running && starts == before && enables == counters);
    assert(claims == releases && s_reset_pending == (i == 4));
    assert(s_initialized == (results[i] == ESP_OK));
    assert(unit_live == s_initialized && channel_live == s_initialized && isr_live == s_initialized);
    if (i != 4) assert(!pending_high);
    unsigned ops = calls;
    fail_name = NULL;
    isr_ready = true;
    assert(!lf_rfid_init() && !pending_high && !s_reset_pending);
    if (results[i] == ESP_OK) assert(ops == calls);
    assert(starts == before && enables == counters && lf_rfid_field_frequency() == 125000);
    assert(map[0].result == results[i]);
    clean();
  }
}
static void idle_outputs(void){
 lf_rfid_idle_levels_t levels={.is_coil_high=true,.is_load_high=true};
 assert(lf_rfid_check_idle_outputs(NULL)==ESP_ERR_INVALID_ARG);
 assert(lf_rfid_check_idle_outputs(&levels)==ESP_ERR_INVALID_STATE);
 assert(!levels.is_coil_high&&!levels.is_load_high);
 pending_high=(1U<<2)|(1U<<11);
 unsigned configs=output_configs,coil=coil_writes,load=load_writes;
 fail_name="gpio_level";
 assert(lf_rfid_init()==99&&s_reset_pending&&!s_initialized&&!unit_live);
 assert(output_configs==configs&&coil_writes==coil+2&&load_writes==load+2);
 assert(lf_rfid_field_stop_checked()==99&&s_reset_pending);
 assert(lf_rfid_init()==99&&s_reset_pending&&!s_initialized);
 assert(lf_rfid_check_idle_outputs(&levels)==ESP_ERR_INVALID_STATE);
 fail_name="gpio_config";
 assert(lf_rfid_field_stop_checked()==99&&s_reset_pending&&!pending_high);
 fail_name=NULL;
 assert(!lf_rfid_field_stop_checked()&&!s_reset_pending&&!s_initialized&&!pending_high);
 configs=output_configs;coil=coil_writes;load=load_writes;
 assert(!lf_rfid_field_stop_checked());
 assert(output_configs==configs&&coil_writes==coil&&load_writes==load);
 static_high=2;
 assert(lf_rfid_field_stop_checked()==LF_RFID_ERR_OUTPUT_HIGH&&!s_initialized);
 static_high=0;
 fail_name="enable_load_input";
 assert(lf_rfid_field_stop_checked()==99&&!unit_live&&!channel_live&&!isr_live);
 fail_name=NULL;
 assert(!lf_rfid_field_stop_checked()&&!s_initialized&&claims==releases);
 assert(!lf_rfid_init());
 unsigned activation=starts;
 for(unsigned bits=0;bits<4;bits++){
  input_pads=level_reads=0;
  static_high=(int[]){0,2,11,1}[bits];
  assert(lf_rfid_check_idle_outputs(&levels)==(bits?LF_RFID_ERR_OUTPUT_HIGH:ESP_OK));
  assert(level_reads==2&&levels.is_coil_high==!!(bits&1)&&levels.is_load_high==!!(bits&2));
  assert(starts==activation&&claims==releases&&!output_active&&route==2);
  if(!bits)continue;
  assert(lf_rfid_field_stop_checked()==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!s_needs_stop && claims==releases && starts==activation);
  lf_rfid_self_test_t self={.gpio_static_ok=true};
  input_pads=0;
  assert(lf_rfid_self_test(&self)==ESP_ERR_INVALID_RESPONSE&&!self.gpio_static_ok);
  assert(self.is_idle_high);
  assert(!self.field.window_ms&&!self.carrier_present&&claims==releases&&starts==activation);
  lf_rfid_field_report_t sample={.window_ms=123};
  input_pads=0;
  assert(lf_rfid_listen_external(100,&sample)==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!sample.window_ms&&!enabled&&!running&&!interrupts&&claims==releases&&!s_needs_stop);
  input_pads=0;
  assert(lf_rfid_field_start(125000,500)==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!s_field_on&&!s_needs_stop&&claims==releases&&starts==activation);
  input_pads=0;
  sample.window_ms=123;
  assert(lf_rfid_modulation_test(1000,20,&sample)==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!sample.window_ms&&!enabled&&!running&&!s_restore_load_route&&route==2);
  assert(!s_needs_stop&&claims==releases&&starts==activation);
 }
 static_high=0;
 const char *errors[]={"claim","enable_coil_input","enable_load_input"};
 for(unsigned n=0;n<3;n++){
  fail_name=errors[n];
  levels=(lf_rfid_idle_levels_t){.is_coil_high=true,.is_load_high=true};
  level_reads=0;
  assert(lf_rfid_check_idle_outputs(&levels)==99&&!level_reads&&claims==releases);
  if (n) assert(lf_rfid_field_stop_checked()==99 && !level_reads && claims==releases);
  assert(!levels.is_coil_high&&!levels.is_load_high);
  lf_rfid_field_report_t sample;
  assert(lf_rfid_listen_external(100,&sample)==99&&!level_reads&&claims==releases);
  assert(!sample.window_ms&&!enabled&&!s_needs_stop&&starts==activation);
 }
 fail_name=NULL;
 allowed=false;calls=0;
 assert(lf_rfid_check_idle_outputs(&levels)==ESP_ERR_INVALID_STATE&&!calls);
 allowed=true;
 assert(!lf_rfid_field_start(125000,500));
 calls=0;
 assert(lf_rfid_check_idle_outputs(&levels)==ESP_ERR_INVALID_STATE&&!calls&&output_active);
 reserved=true;
 assert(!lf_rfid_field_pause());
 calls=0;
 assert(lf_rfid_check_idle_outputs(&levels)==ESP_ERR_INVALID_STATE&&!calls&&!output_active);
 assert(!lf_rfid_field_resume(125000,500));
 static_high=11;
 assert(lf_rfid_field_pause()==LF_RFID_ERR_OUTPUT_HIGH&&s_needs_stop&&!output_active);
 assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE);
 assert(claims==releases+1&&!lf_rfid_field_stop_checked()&&claims==releases);
 static_high=0;
 assert(!lf_rfid_check_idle_outputs(&levels)&&!levels.is_coil_high&&!levels.is_load_high);
 reserved=false;clean();
}
static void carrier_pause(void) {
  lf_rfid_field_report_t sample;
  assert(!lf_rfid_field_is_paused());
  assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE);
  assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500));
  unsigned owned=claims;
  assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE&&output_active);
  reserved=true;
  assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE&&output_active);
  s_counter_enabled=true;
  assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE&&output_active);
  s_counter_enabled=false;
  allowed=false;
  assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE&&output_active);
  allowed=true;
  assert(!lf_rfid_field_pause()&&!output_active&&!lf_rfid_field_is_on());
  assert(lf_rfid_field_is_paused()&&route==2&&lf_rfid_field_frequency()==125000);
  assert(claims==owned&&releases+1==owned);
  assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_measure(100,&sample)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_listen_external(100,&sample)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_modulation_test(1000,100,&sample)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_field_start(125000,500)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_field_resume(62500,99)==ESP_ERR_INVALID_ARG);
  assert(lf_rfid_field_resume(140001,500)==ESP_ERR_INVALID_ARG);
  allowed=false;
  assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_field_stop_checked()==ESP_ERR_INVALID_STATE&&lf_rfid_field_is_paused());
  allowed=true;
  const unsigned input_checks=2;
  calls=0;assert(!lf_rfid_field_resume(125000,500));
  assert(calls==input_checks+1&&output_active&&lf_rfid_field_is_on()&&!lf_rfid_field_is_paused());
  assert(!lf_rfid_field_pause());calls=0;
  assert(!lf_rfid_field_resume(125000,900)&&calls==input_checks+2&&s_requested_duty==900);
  assert(!lf_rfid_field_pause());calls=0;
  assert(!lf_rfid_field_resume(140000,900)&&calls==input_checks+2&&lf_rfid_field_frequency()==140000);
  assert(!lf_rfid_field_pause());calls=0;
  assert(!lf_rfid_field_resume(62500,100)&&calls==input_checks+3&&lf_rfid_field_frequency()==62500);
  assert(claims==owned&&releases+1==owned&&s_requested_duty==100&&output_active);
  assert(!lf_rfid_field_pause()&&!lf_rfid_field_stop_checked());
  assert(claims==releases&&!lf_rfid_field_is_paused());
  assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE);
  clean();
  for(int pin=2;pin<=11;pin+=9){
    assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
    unsigned before=starts;
    input_pads=level_reads=0;
    static_high=pin;
    assert(lf_rfid_field_resume(140000,900)==LF_RFID_ERR_OUTPUT_HIGH);
    assert(!output_active&&!s_field_on&&!s_is_paused&&claims==releases);
    assert(starts==before&&level_reads==2);
    static_high=0;
    assert(!lf_rfid_field_start(125000,500));
    clean();
  }
  for(unsigned fail=1;fail<=5;fail++){
    assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500));
    calls=0;fail_at=fail;
    assert(lf_rfid_field_pause()==99&&s_needs_stop&&claims==releases+1);
    assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE);
    assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE);
    assert(lf_rfid_field_start(125000,500)==ESP_ERR_INVALID_STATE);
    clean();
    assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
    calls=0;fail_at=fail;
    assert(lf_rfid_field_resume(140000,900)==99);
    assert(!output_active&&!s_field_on&&!s_is_paused&&claims==releases);
    clean();
  }
  assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
  timer_hz=0;
  assert(lf_rfid_field_resume(125000,500)==ESP_FAIL&&!output_active&&claims==releases);
  clean();
  assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
  fail_name="stop";calls=0;fail_at=input_checks+1;
  assert(lf_rfid_field_resume(125000,500)==99&&output_active&&s_field_on);
  assert(!s_is_paused&&s_needs_stop&&claims==releases+1);
  assert(lf_rfid_field_pause()==ESP_ERR_INVALID_STATE);
  clean();
  assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
  fail_name="gpio_level";
  assert(lf_rfid_field_stop_checked()==99&&lf_rfid_field_is_paused());
  assert(s_needs_stop&&!output_active&&claims==releases+1);
  assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_STATE);
  clean();reserved=false;
}
static void final_readback(void) {
  const int stuck[] = {2, 11, 1, 0, 0};
  const char *failures[] = {NULL, NULL, NULL, "enable_coil_input", "enable_load_input"};
  assert(!reserved && !shutdown_latched);
  for (size_t i = 0; i < sizeof(stuck) / sizeof(*stuck); ++i) {
    for (unsigned active = 0; active < 2; ++active) {
      assert(!lf_rfid_init());
      if (active) assert(!lf_rfid_field_start(125000, 500));
      unsigned before = starts;
      input_pads = level_reads = 0;
      shutdown_latched = true;
      static_high = stuck[i];
      fail_name = failures[i];
      int expected = stuck[i] ? LF_RFID_ERR_OUTPUT_HIGH : 99;
      assert(lf_rfid_field_stop_checked() == expected);
      assert(s_needs_stop && !output_active && claims == releases + active);
      assert(level_reads == (stuck[i] ? 2 : 0));
      assert(lf_rfid_field_stop_checked() == expected && claims == releases + active);
      assert(lf_rfid_field_start(125000, 500) == ESP_ERR_INVALID_STATE);
      static_high = 0;
      fail_name = NULL;
      assert(!lf_rfid_field_stop_checked() && !lf_rfid_field_is_on());
      assert(!s_needs_stop && starts == before && claims == releases);
      clean();
      shutdown_latched = false;
    }
  }

  // The optional boot stage may never have reached a working timer.
  fail_name = "gpio_level";
  assert(lf_rfid_init() == 99 && s_reset_pending && !s_initialized);
  shutdown_latched = true;
  assert(lf_rfid_field_stop_checked() == 99 && s_reset_pending);
  fail_name = NULL;
  static_high = 11;
  assert(lf_rfid_field_stop_checked() == LF_RFID_ERR_OUTPUT_HIGH && !s_reset_pending);
  static_high = 0;
  assert(!lf_rfid_field_stop_checked() && !s_initialized && !unit_live);
  unsigned before = calls;
  assert(lf_rfid_init() == ESP_ERR_INVALID_STATE && calls == before);
  assert(!s_initialized && !unit_live && claims == releases);
  shutdown_latched = false;
  clean();

  // The worker can still finish. The unreserved power task checks for a stuck pad.
  assert(!lf_rfid_init());
  reserved = true;
  assert(!lf_rfid_field_start(125000, 500));
  shutdown_latched = true;
  static_high = 2;
  assert(!lf_rfid_field_stop_checked() && !output_active && claims == releases);
  reserved = false;
  assert(lf_rfid_field_stop_checked() == LF_RFID_ERR_OUTPUT_HIGH);
  static_high = 0;
  assert(!lf_rfid_field_stop_checked() && !s_needs_stop);
  shutdown_latched = false;
  clean();
}
static void shutdown_before_update(void) {
  const char *stages[] = {"enable_coil_input", "frequency", "ledc_pin", "duty"};
  for (size_t i = 0; i < sizeof(stages) / sizeof(*stages); ++i) {
    assert(!lf_rfid_init());
    unsigned count = starts;
    latch_shutdown_at = stages[i];
    assert(lf_rfid_field_start(125000, 500) == ESP_ERR_INVALID_STATE);
    assert(!latch_shutdown_at && shutdown_latched && !lf_rfid_field_is_on());
    assert(!output_active && starts == count && claims == releases);
    assert(lf_rfid_field_start(125000, 500) == ESP_ERR_INVALID_STATE);
    clean();
    shutdown_latched = false;
  }
  reserved = true;
  for (unsigned i = 0; i < 3; ++i) {
    assert(!lf_rfid_init() && !lf_rfid_field_start(125000, 500));
    unsigned count = starts;
    if (i == 0) {
      shutdown_latched = true;
      assert(lf_rfid_field_start(125000, 500) == ESP_ERR_INVALID_STATE);
      assert(!lf_rfid_field_pause());
    } else {
      assert(!lf_rfid_field_pause());
      latch_shutdown_at = "duty";
    }
    if (i == 2) fail_name = "stop";
    assert(lf_rfid_field_resume(125000, i ? 400 : 500) == ESP_ERR_INVALID_STATE);
    assert(shutdown_latched && !latch_shutdown_at && !output_active && starts == count);
    assert(claims == releases + (i == 2));
    if (i == 2) {
      assert(s_needs_stop && lf_rfid_field_is_paused());
      fail_name = NULL;
    }
    assert(!lf_rfid_field_stop_checked() && claims == releases);
    clean();
    shutdown_latched = false;
  }
  reserved = false;
  testing = true;
  signal_hz = 125000;
  for (unsigned i = 0; i < 2; ++i) {
    assert(!lf_rfid_init());
    unsigned count = starts;
    latch_shutdown_at = i ? "duty" : "counter_stop";
    lf_rfid_field_report_t report;
    assert(lf_rfid_modulation_test(1000, 20, &report) == ESP_ERR_INVALID_STATE);
    assert(!latch_shutdown_at && shutdown_latched && !output_active && starts == count);
    assert(route == 2 && claims == releases && !s_restore_load_route && !s_needs_stop);
    clean();
    shutdown_latched = false;
  }
  testing = false;
}
static void stop_feedback(void) {
  assert(!lf_rfid_init());
  unsigned errors = driver_errors;
  static_high = 2;
  lf_rfid_field_stop();
  assert(driver_errors == errors + 1 && strstr(driver_message, "stop not confirmed"));
  assert(!s_needs_stop && !s_field_on && claims == releases);
  static_high = 0;
  lf_rfid_field_stop();
  assert(driver_errors == errors + 1 && claims == releases);
  assert(!lf_rfid_field_start(125000, 500));
  fail_name = "enable_load_input";
  lf_rfid_field_stop();
  assert(driver_errors == errors + 2 && strstr(driver_message, "stop not confirmed"));
  assert(!output_active && s_needs_stop && claims == releases + 1);
  fail_name = NULL;
  lf_rfid_field_stop();
  assert(driver_errors == errors + 2 && !s_needs_stop && claims == releases);

  testing = true;
  signal_hz = 0;
  output_hz = 125000;
  high_after_drive = 11;
  lf_rfid_self_test_t report;
  assert(lf_rfid_self_test(&report) == LF_RFID_ERR_OUTPUT_HIGH);
  assert(report.is_idle_high && report.gpio_static_ok && !report.frequency_ok);
  assert(!report.carrier_present && !report.field.window_ms && !report.field.measured_hz);
  assert(driver_errors == errors + 2 && !output_active && claims == releases + 1);
  static_high = high_after_drive = 0;
  lf_rfid_field_stop();
  assert(!s_needs_stop && !s_field_on && claims == releases);
  testing = false;
  signal_hz = 125000;
  clean();
}
static void control_shutdown(void) {
  lf_rfid_field_report_t report;
  lf_rfid_idle_levels_t levels;
  const char *stages[] = {"enable_coil_input", "frequency", "ledc_pin", "duty", "update"};
  for (size_t i = 0; i < sizeof(stages) / sizeof(*stages); ++i) {
    assert(!lf_rfid_init());
    interrupt_control_at = stages[i];
    competing_stop = ESP_OK;
    assert(!lf_rfid_field_start(125000, 500));
    // An output must never come on after the shutdown task reports success.
    assert(!interrupt_control_at && competing_stop == ESP_ERR_INVALID_STATE);
    assert(output_active && lf_rfid_field_is_on() && claims == releases + 1);
    assert(!lf_rfid_field_stop_checked() && !output_active && claims == releases);
    clean();
  }
  deny_access_at = 2;
  assert(lf_rfid_init() == ESP_ERR_INVALID_STATE && !deny_access_at && !unit_live);
  interrupt_control_at = "channel_new";
  assert(!lf_rfid_init() && !interrupt_control_at && competing_stop == ESP_ERR_INVALID_STATE);
  interrupt_control_at = "enable_load_input";
  assert(!lf_rfid_check_idle_outputs(&levels) && !interrupt_control_at);
  assert(competing_stop == ESP_ERR_INVALID_STATE && claims == releases);
  interrupt_control_at = "counter_start";
  assert(!lf_rfid_listen_external(100, &report) && !interrupt_control_at);
  assert(competing_stop == ESP_ERR_INVALID_STATE && claims == releases && !running);
  testing = true;
  signal_hz = 125000;
  interrupt_control_at = "duty";
  assert(!lf_rfid_modulation_test(1000, 20, &report) && !interrupt_control_at);
  assert(competing_stop == ESP_ERR_INVALID_STATE && route == 2 && claims == releases);
  testing = false;
  assert(!lf_rfid_field_start(125000, 500));
  deny_access_at = 2;
  assert(lf_rfid_field_stop_checked() == ESP_ERR_INVALID_STATE && output_active && !deny_access_at);
  interrupt_control_at = "counter_stop";
  assert(!lf_rfid_measure(100, &report) && !interrupt_control_at);
  assert(competing_stop == ESP_ERR_INVALID_STATE && output_active && !running);
  interrupt_control_at = "stop";
  fail_name = "stop";
  assert(lf_rfid_field_stop_checked() == 99 && !interrupt_control_at);
  assert(competing_stop == ESP_ERR_INVALID_STATE && output_active && claims == releases + 1);
  fail_name = NULL;
  assert(!lf_rfid_field_stop_checked() && !output_active && claims == releases);
  interrupt_control_at = "channel_delete";
  clean();
  assert(!interrupt_control_at && competing_stop == ESP_ERR_INVALID_STATE);
}
static void diagnostic_interlock(void) {
  lf_rfid_field_report_t report;
  signal_hz = 125000;
  testing = true;
  assert(!lf_rfid_init());
  pull_downs = 0;
  assert(!lf_rfid_modulation_test(1000, 20, &report) && !pullups_selected);
  assert(pull_downs == ((1U << 2) | (1U << 11)));
  const uint32_t feedback[] = {0, 998, 1002, UINT32_MAX, 999, 1000, 1001};
  for (size_t i = 0; i < sizeof(feedback) / sizeof(*feedback); ++i) {
    unsigned before = starts;
    int expected = !feedback[i] ? ESP_FAIL :
        (feedback[i] < 999 || feedback[i] > 1001) ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
    load_override = &feedback[i];
    assert(lf_rfid_modulation_test(1000, 20, &report) == expected);
    assert(starts == before + (expected == ESP_OK));
    assert(!output_active && !s_needs_stop && !s_restore_load_route && claims == releases);
    assert(route == 2 && lf_rfid_field_frequency() == 125000);
  }
  load_override = NULL;
  const unsigned durations[] = {20, 99, 100, 101, 475, 500, 1999, 2000};
  for (size_t i = 0; i < sizeof(durations) / sizeof(*durations); ++i) {
    load_wait_ms = 0;
    assert(!lf_rfid_modulation_test(1953, durations[i], &report));
    assert(load_wait_ms == durations[i] && !output_active && claims == releases);
  }
  for (unsigned elapsed = 37; elapsed < 300; elapsed += 200) {
    load_wait_ms = 0;
    delayed_wake_ms = elapsed;
    assert(!lf_rfid_modulation_test(1000, 250, &report));
    assert(load_wait_ms == (elapsed == 37 ? 213 : 100));
    assert(!output_active && !s_restore_load_route && !delayed_wake_ms);
  }
  for (unsigned stop = 1; stop <= 3; ++stop) {
    stop_after_delay = stop + 1;
    load_wait_ms = 0;
    assert(lf_rfid_modulation_test(1000, 250, &report) == ESP_ERR_INVALID_STATE);
    assert(!stop_after_delay && shutdown_latched && !output_active && claims == releases);
    assert(load_wait_ms == (stop == 3 ? 250 : stop * 100) && route == 2);
    shutdown_latched = false;
  }
  stop_after_delay = 2;
  fail_name = "pull_load";
  assert(lf_rfid_modulation_test(1000, 2000, &report) == 99);
  assert(shutdown_latched && !output_active && s_restore_load_route && s_needs_stop);
  assert(claims == releases + 1);
  fail_name = NULL;
  assert(!lf_rfid_field_stop_checked() && route == 2 && claims == releases);
  shutdown_latched = false;
  for (unsigned mode = 0; mode < 2; ++mode) {
    if (mode) assert(!lf_rfid_field_start(125000, 500));
    stop_after_delay = 1;
    int64_t before = clock_us;
    int rc = mode ? lf_rfid_measure(1000, &report) : lf_rfid_listen_external(1000, &report);
    assert(rc == ESP_ERR_INVALID_STATE && shutdown_latched && !stop_after_delay);
    assert(!report.window_ms && !report.measured_hz && !report.field_active);
    assert(clock_us - before == 100000 && !running && !enabled && !interrupts);
    if (mode) {
      unsigned count = enables;
      assert(lf_rfid_measure(100, &report) == ESP_ERR_INVALID_STATE && enables == count);
      assert(!lf_rfid_field_stop_checked() && !output_active);
    }
    assert(claims == releases);
    shutdown_latched = false;
  }
  clean();
  testing = false;
}
static void nominal_feedback(void) {
 const uint32_t feedback[]={0,1,124874,125126,UINT32_MAX,124875,125125,125000};
 testing=true;
 signal_hz=125000;
 for(size_t i=0;i<sizeof(feedback)/sizeof(*feedback);i++){
  const uint32_t actual=feedback[i];
  int expected=actual==0?ESP_FAIL:
               (actual<124875||actual>125125)?ESP_ERR_INVALID_RESPONSE:ESP_OK;
  unsigned count=starts;
  timer_override=&actual;
  assert(lf_rfid_init()==expected&&!output_active&&starts==count&&claims==releases);
  if(expected){
   assert(!lf_rfid_field_frequency()&&!s_initialized&&!isr_live&&!unit_live&&!channel_live);
   assert(lf_rfid_field_start(125000,500)==ESP_ERR_INVALID_STATE);
   timer_override=NULL;
   assert(!lf_rfid_init()&&lf_rfid_field_frequency()==125000);
  }else assert(lf_rfid_field_frequency()==actual);
  lf_rfid_field_report_t external;
  timer_override=&actual;
  assert(lf_rfid_modulation_test(1000,20,&external)==expected);
  assert(starts==count+1&&!output_active&&route==2&&!running&&!interrupts&&!enabled);
  if(expected){
   assert(!lf_rfid_field_frequency()&&s_restore_load_route&&s_needs_stop&&claims==releases+1);
   assert(lf_rfid_field_stop_checked()==expected&&s_has_passive_claim&&claims==releases+1);
   assert(lf_rfid_field_start(125000,500)==ESP_ERR_INVALID_STATE);
   timer_override=NULL;
   assert(!lf_rfid_field_stop_checked()&&lf_rfid_field_frequency()==125000);
  }else assert(lf_rfid_field_frequency()==actual);
  assert(starts==count+1&&!s_restore_load_route&&!s_needs_stop&&claims==releases);
  timer_override=NULL;
  clean();
 }
 testing=false;
}
static void timer_limits(void) {
  // P4 LEDC has eight fractional divider bits and this channel has a 256-tick period.
  const uint32_t source=80000000;
  uint32_t actual=0,largest=0;
  assert(!lf_rfid_init());
  reserved=true;
  timer_override=&actual;
  for(uint32_t request=62500;request<=140000;request++){
    uint32_t divider=(source+request/2)/request;
    actual=(source+divider/2)/divider;
    uint32_t delta=actual>request?actual-request:request-actual;
    if(delta>largest)largest=delta;
    if(request==62500)assert(!lf_rfid_field_start(request,500));
    else assert(!lf_rfid_field_resume(request,500));
    assert(lf_rfid_field_frequency()==actual&&output_active);
    assert(!lf_rfid_field_pause()&&!output_active&&claims==releases+1);
  }
  assert(largest==122&&actual==140105);
  assert(!lf_rfid_field_stop_checked()&&claims==releases);
  const uint32_t invalid[]={0,1,124874,125126,UINT32_MAX};
  for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
    unsigned count=starts;
    actual=invalid[i];
    int expected=actual?ESP_ERR_INVALID_RESPONSE:ESP_FAIL;
    assert(lf_rfid_field_start(125000,500)==expected&&!lf_rfid_field_frequency());
    assert(starts==count&&!s_field_on&&!s_is_paused&&!output_active&&claims==releases);
    actual=125000;
    assert(!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
    actual=invalid[i];
    assert(lf_rfid_field_resume(actual<125000?126000:124000,500)==expected);
    assert(!lf_rfid_field_frequency());
    assert(starts==count+1&&!s_field_on&&!s_is_paused&&!output_active&&claims==releases);
  }
  for(int direction=-1;direction<=1;direction+=2){
    actual=125000+direction*125;
    assert(!lf_rfid_field_start(125000,500)&&lf_rfid_field_frequency()==actual);
    assert(!lf_rfid_field_stop_checked()&&!output_active&&claims==releases);
    actual=123400+direction*124;
    assert(!lf_rfid_field_start(123400,500)&&lf_rfid_field_frequency()==actual);
    assert(!lf_rfid_field_stop_checked()&&!output_active&&claims==releases);
  }
  timer_override=NULL;
  assert(!lf_rfid_field_start(125000,500)&&!lf_rfid_field_pause());
  unsigned count=starts;
  timer_hz++;
  fail_name="stop";
  assert(lf_rfid_field_resume(125000,500)==ESP_ERR_INVALID_RESPONSE);
  assert(!lf_rfid_field_frequency());
  assert(starts==count&&!output_active&&s_needs_stop&&claims==releases+1);
  fail_name=NULL;
  assert(!lf_rfid_field_stop_checked()&&claims==releases);
  assert(!lf_rfid_field_start(125000,500)&&output_active);
  reserved=false;clean();
}
static void timer_feedback(void) {
  lf_rfid_field_report_t report;
  // Bound the rounding error independently of the driver's conversion.
  assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,100));
  reserved=true;
  for(unsigned request=100;request<=900;request++){
    if(request!=100)assert(!lf_rfid_field_pause()&&!lf_rfid_field_resume(125000,request));
    int error=(int)(timer_ticks*1000)-(int)(request*256);
    assert(error>-500&&error<=500);
    assert(!lf_rfid_measure(100,&report));
    int difference=(int)(report.carrier_duty_permille*256)-(int)(timer_ticks*1000);
    assert(difference>-128&&difference<=128);
    if(request==456)assert(timer_ticks==117&&report.carrier_duty_permille==457);
    if(request==500)assert(timer_ticks==128&&report.carrier_duty_permille==500);
  }
  reserved=false;clean();
  for(unsigned error=0;error<3;error++){
    assert(!lf_rfid_init()&&!lf_rfid_field_start(125000,500));
    if(error==0)timer_hz++;
    else timer_ticks=error==1?127:UINT32_MAX;
    assert(lf_rfid_measure(100,&report)==ESP_ERR_INVALID_RESPONSE);
    assert(!report.field_active&&!report.measured_hz&&!report.carrier_duty_permille&&s_needs_stop);
    assert(!lf_rfid_field_frequency());
    assert(lf_rfid_measure(100,&report)==ESP_ERR_INVALID_STATE&&claims==releases+1);
    clean();
  }
}
static void interrupt_lifetime(void) {
  lf_rfid_field_report_t report;
  assert(!lf_rfid_init()&&installed_handler);
  void (*old_handler)(void *)=installed_handler;
  delayed_irq=true;
  assert(!lf_rfid_listen_external(100,&report));
  assert(report.data_edges==2&&report.data_edge_rate_hz==20&&!interrupts);
  old_handler(NULL);
  assert(s_capture.data_edges==2);
  assert(!lf_rfid_field_start(125000,500));
  race_at_close=true;
  assert(!lf_rfid_measure(100,&report));
  assert(!pthread_join(edge_task,NULL)&&interrupt_race==3);
  assert(report.data_edges==2&&!s_is_data_armed&&!interrupts);
  race_at_close=false;interrupt_race=0;
  assert(!lf_rfid_measure(200,&report)&&report.data_edges==4);
  old_handler(NULL);
  assert(s_capture.data_edges==4);
  // Reject a borrowed buffer on setup failure without sampling any data.
  lf_rfid_edge_t scratch={0};
  size_t count=9;
  fail_name="intr_enable";
  assert(lf_rfid_capture_edges(1,&scratch,1,&count)==99);
  assert(!count&&!interrupts&&!s_capture.capture&&!s_capture.capture_capacity);
  old_handler(NULL);
  assert(!s_capture.capture_count&&!s_capture.data_edges);
  fail_name="intr_disable";count=9;
  assert(lf_rfid_capture_edges(1,&scratch,1,&count)==99);
  assert(!count&&s_needs_stop&&!s_is_data_armed&&!s_capture.capture);
  old_handler(NULL);
  assert(!s_capture.data_edges&&lf_rfid_capture_edges(1,&scratch,1,&count)==ESP_ERR_INVALID_STATE);
  fail_name=NULL;
  assert(!lf_rfid_field_stop_checked()&&!lf_rfid_field_start(125000,500));
  assert(!lf_rfid_measure(100,&report)&&report.data_edges==2);
  fail_name="intr_disable";
  assert(lf_rfid_field_stop_checked()==99&&claims==releases+1);
  old_handler(NULL);
  assert(s_capture.data_edges==2&&!s_capture.capture);
  fail_name=NULL;
  assert(!lf_rfid_field_stop_checked()&&claims==releases);
  delayed_irq=false;
  clean();
  old_handler(NULL);
  assert(s_capture.data_edges==2&&!installed_handler);
  assert(!lf_rfid_init()&&!lf_rfid_listen_external(100,&report)&&report.data_edges==2);
  clean();
}
static void measurements(void) {
  lf_rfid_field_report_t r;
  for(unsigned active=0;active<2;active++){
    unsigned total=0;
    for(unsigned fail=0;fail<=total;fail++){
      assert(lf_rfid_init()==0);
      if(active){
        assert(lf_rfid_field_start(125000,500)==0);
        assert(lf_rfid_field_start(125000,250)==ESP_ERR_INVALID_STATE);
        assert(lf_rfid_listen_external(100,&r)==ESP_ERR_INVALID_STATE);
      }
      unsigned before=starts;
      calls=0;fail_at=fail;
      int result=active?lf_rfid_measure(200,&r):lf_rfid_listen_external(200,&r);
      assert(starts==before);
      if(!fail){
        total=calls;
        assert(!result&&r.carrier_present&&r.measured_hz==125000&&r.carrier_edges==25000);
        assert(r.window_ms==200&&r.data_edges==4&&r.data_edge_rate_hz==20);
        assert(r.field_active==active&&r.generated_hz==(active?125000U:0U));
        assert(r.carrier_duty_permille==(active?500U:0U));
      }else assert(result==99&&!r.measured_hz);
      assert(output_active==active&&claims==releases+active);
      clean();
    }
  }
  const char *faults[]={"counter_stop","disable","intr_disable","stop","gpio_level"};
  for(unsigned i=0;i<sizeof(faults)/sizeof(*faults);i++){
    assert(!lf_rfid_init());
    fail_name=faults[i];
    assert(lf_rfid_listen_external(100,&r)==99);
    assert(!r.carrier_present&&!output_active&&s_has_passive_claim&&s_needs_stop);
    assert(lf_rfid_field_start(125000,500)==ESP_ERR_INVALID_STATE);
    assert(lf_rfid_listen_external(100,&r)==ESP_ERR_INVALID_STATE);
    assert(lf_rfid_field_stop_checked()==99&&claims>releases);
    clean();
  }
  assert(!lf_rfid_init());
  assert(lf_rfid_listen_external(9,&r)==2&&lf_rfid_listen_external(1001,&r)==2);
  assert(lf_rfid_listen_external(100,NULL)==2);
  assert(lf_rfid_measure(100,&r)==3);
  int rates[]={0,62000,62500,140000,141000};
  for(unsigned i=0;i<5;i++){
    signal_hz=rates[i];
    assert(!lf_rfid_listen_external(100,&r)&&!r.field_active&&!output_active);
    assert(r.measured_hz==(unsigned)signal_hz&&r.carrier_present==(i==2||i==3));
  }
  // A 425 kHz input would alias to 125 kHz after a 30000-count wrap.
  signal_hz=425000;
  assert(!lf_rfid_listen_external(100,&r)&&r.measured_hz==425000&&!r.carrier_present);
  assert(!lf_rfid_external_field_present(r.measured_hz)&&r.carrier_edges==42500);
  signal_hz=200000;scheduler_delay_ms=100;
  assert(!lf_rfid_listen_external(200,&r)&&r.measured_hz==200000&&r.carrier_edges==80000);
  assert(r.data_edges==4&&r.data_edge_rate_hz==10&&lf_rfid_external_field_present(r.measured_hz));
  scheduler_delay_ms=0;signal_hz=125000;
  stalled_clock=true;
  assert(lf_rfid_listen_external(100,&r)==ESP_ERR_INVALID_RESPONSE&&!r.measured_hz);
  stalled_clock=false;negative_count=true;
  assert(lf_rfid_listen_external(100,&r)==ESP_ERR_INVALID_RESPONSE&&!r.measured_hz);
  negative_count=false;
  assert(!lf_rfid_listen_external(100,&r)&&r.measured_hz==125000&&claims==releases);
  clean();
}
static void diagnostic_cleanup(void){
 testing=true;
 output_hz=125000;
 lf_rfid_self_test_t result;
 lf_rfid_field_report_t external;
 assert(lf_rfid_self_test(NULL)==ESP_ERR_INVALID_ARG);
 assert(!lf_rfid_init());
 signal_hz=125000;
 unsigned before=starts;
 assert(lf_rfid_self_test(&result)==ESP_ERR_INVALID_STATE&&starts==before);
 for(int pin=2;pin<=11;pin+=9){
  high_during_window=pin;
  assert(lf_rfid_listen_external(100,&external)==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!external.window_ms&&!external.measured_hz&&!external.carrier_present);
  assert(!s_has_passive_claim&&!running&&!interrupts&&!enabled&&claims==releases);
  static_high=0;
  assert(lf_rfid_modulation_test(1000,20,&external)==LF_RFID_ERR_OUTPUT_HIGH);
  assert(!external.window_ms&&!external.measured_hz&&!external.carrier_present);
  assert(!s_restore_load_route&&route==2&&!s_has_passive_claim&&claims==releases);
  assert(starts==before&&!output_active&&!s_needs_stop&&!running&&!interrupts&&!enabled);
  static_high=0;
 }
 high_during_window=0;
 static_high=1;signal_hz=0;
 assert(lf_rfid_self_test(&result)==ESP_ERR_INVALID_RESPONSE&&starts==before);
 static_high=0;
 assert(lf_rfid_modulation_test(1000,20,&external)==ESP_ERR_NOT_FOUND&&starts==before);
 assert(lf_rfid_modulation_test(0,20,&external)==ESP_ERR_INVALID_ARG);
 assert(lf_rfid_modulation_test(305,20,&external)==ESP_ERR_INVALID_ARG);
 assert(lf_rfid_modulation_test(10001,20,&external)==ESP_ERR_INVALID_ARG);
 assert(lf_rfid_modulation_test(1000,2001,&external)==ESP_ERR_INVALID_ARG);
 assert(lf_rfid_modulation_test(1000,19,&external)==ESP_ERR_INVALID_ARG);
 assert(lf_rfid_modulation_test(1000,20,NULL)==ESP_ERR_INVALID_ARG);
 output_hz=0;assert(lf_rfid_self_test(&result)==ESP_ERR_INVALID_RESPONSE&&!result.frequency_ok);
 output_hz=110000;assert(lf_rfid_self_test(&result)==ESP_ERR_INVALID_RESPONSE&&!result.frequency_ok);
 output_hz=125000;
 clean();
 for(unsigned mode=0;mode<=1;mode++){
  unsigned total=0;
  signal_hz=mode?125000:0;
  for(unsigned fail=0;fail<=total;fail++){
   assert(!lf_rfid_init());calls=0;fail_at=fail;
   int rc=mode?lf_rfid_modulation_test(1000,20,&external):lf_rfid_self_test(&result);
   if(!fail){
    total=calls;
    assert(rc==ESP_OK&&!output_active&&claims==releases&&route==2);
    if(mode)assert(external.carrier_present&&!external.field_active);
    else assert(result.carrier_present&&result.gpio_static_ok&&result.frequency_ok);
   }else{
    assert(rc==99);
    if(output_active||s_restore_load_route){
     assert(claims==releases+1&&s_needs_stop);
     assert(lf_rfid_field_start(125000,500)==ESP_ERR_INVALID_STATE);
    }
   }
   clean();
  }
 }
 signal_hz=125000;
 assert(!lf_rfid_init());
 fail_name="pull_load";
 assert(lf_rfid_modulation_test(1000,20,&external)==99);
 assert(!output_active&&s_restore_load_route&&s_needs_stop&&claims>releases);
 assert(lf_rfid_field_stop_checked()==99);
 assert(lf_rfid_modulation_test(1000,20,&external)==ESP_ERR_INVALID_STATE);
 fail_name=NULL;
 assert(!lf_rfid_field_stop_checked()&&route==2&&!s_restore_load_route&&claims==releases);
 assert(!lf_rfid_field_start(125000,500));
 assert(lf_rfid_modulation_test(1000,20,&external)==ESP_ERR_INVALID_STATE);
 clean();testing=false;
}
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
static unsigned idle_errors,error_logs;
static void led_signal_error(void){idle_errors++;}
#undef ESP_LOGE
#define ESP_LOGE(...) ((void)++error_logs)
static const char *rf_frontend_mode_name(int mode){return mode?"LF":"idle";}
static const char *esp_err_to_name(int code){return code?"SDK_FAILED":"ESP_OK";}
static char console_output[4096];
static int feedback_print(const char *format,...){
 size_t used=strlen(console_output);
 va_list args;
 va_start(args,format);
 int n=vsnprintf(console_output+used,sizeof(console_output)-used,format,args);
 va_end(args);
 assert(n>=0&&(size_t)n<sizeof(console_output)-used);
 return n;
}
#define printf feedback_print
#define puts(text) feedback_print("%s\n",text)
/* CONSOLE */
#undef puts
#undef printf
#define FEEDBACK(...) (console_output[0]=0,lf_feedback_command( \
 (int)(sizeof((char *[]){"rfid",__VA_ARGS__})/sizeof(char *)),(char *[]){"rfid",__VA_ARGS__}))
static void manual_readback(void) {
  const char *actions[] = {"field", "sweep", "selftest", "bench", "modtest"};
  output_hz = 125000;
  testing = true;
  for (int pin = 2; pin <= 11; pin += 9) {
    for (size_t i = 0; i < sizeof(actions) / sizeof(*actions); ++i) {
      unsigned count = starts, events = idle_errors, logs = error_logs;
      signal_hz = i == 4 ? 125000 : 0;
      high_after_drive = pin;
      assert(FEEDBACK((char *)actions[i]) == 1);
      assert(strstr(console_output, "LF output high") && !strstr(console_output, "measured="));
      assert(!strstr(console_output, "result=PASS") && !strstr(console_output, "PASS command"));
      assert(idle_errors == events + 1 && error_logs == logs + 1);
      assert(starts == count + 1 && !output_active && route == 2);
      assert(s_needs_stop && claims == releases + 1);
      unsigned operations = calls;
      assert(FEEDBACK("status") == 1 && strstr(console_output, "field=UNCONFIRMED"));
      assert(strstr(console_output, "Retry rfid off") && !strstr(console_output, "field=OFF"));
      assert(calls == operations && idle_errors == events + 1 && error_logs == logs + 1);
      assert(lf_rfid_field_stop_checked() == LF_RFID_ERR_OUTPUT_HIGH);
      assert(s_needs_stop && claims == releases + 1);
      assert(lf_rfid_field_start(125000, 500) == ESP_ERR_INVALID_STATE);
      high_after_drive = static_high = 0;
      assert(!lf_rfid_field_stop_checked() && !s_needs_stop);
      assert(!s_field_on && !s_is_paused && !s_has_passive_claim && claims == releases);
      const char *after = !strcmp(actions[i], "sweep") ? "field=OFF generated=118000 Hz"
                                                       : "field=OFF generated=125000 Hz";
      assert(!FEEDBACK("status") && strstr(console_output, after));
      clean();
    }
    for (unsigned mode = 0; mode < 2; ++mode) {
      assert(!FEEDBACK("on"));
      unsigned count = starts, events = idle_errors, logs = error_logs;
      static_high = pin;
      assert(FEEDBACK(mode ? "selftest" : "bench") == 1);
      assert(strstr(console_output, "LF output high") && !strstr(console_output, "measured="));
      assert(idle_errors == events + 1 && error_logs == logs + 1);
      assert(starts == count && !output_active && s_needs_stop && claims == releases + 1);
      static_high = 0;
      assert(!lf_rfid_field_stop_checked() && !s_needs_stop && claims == releases);
      clean();
    }
  }
  fail_name = "gpio_level";
  assert(lf_rfid_init() == 99 && s_reset_pending);
  assert(FEEDBACK("status") == 1 && strstr(console_output, "field=UNCONFIRMED"));
  assert(strstr(console_output, "Retry rfid off"));
  fail_name = NULL;
  assert(!lf_rfid_field_stop_checked() && !s_reset_pending);
  assert(!lf_rfid_init() && !lf_rfid_field_start(125000, 500));
  reserved = true;
  assert(!lf_rfid_field_pause());
  assert(!FEEDBACK("status") && strstr(console_output, "field=PAUSED"));
  assert(!s_field_on && s_is_paused && claims == releases + 1);
  assert(!lf_rfid_field_stop_checked() && claims == releases);
  reserved = false;
  clean();
  testing = false;
}
static void bench_console(void){
 testing=true;signal_hz=0;output_hz=125000;
 assert(FEEDBACK("job")==-1&&!calls);
 assert(lf_rfid_get_feedback_levels(NULL)==ESP_ERR_INVALID_ARG);
 assert(FEEDBACK("status","extra")==1&&strstr(console_output,"usage: rfid status"));
 assert(FEEDBACK("modtest","305")==1&&strstr(console_output,"306..10000 Hz"));
 assert(FEEDBACK("modtest","99")==1&&FEEDBACK("modtest","10001")==1);
 assert(FEEDBACK("modtest","306","19")==1&&FEEDBACK("modtest","306","2001")==1);
 assert(FEEDBACK("modtest","306","20ms")==1&&FEEDBACK("modtest","-1","20")==1);
 assert(FEEDBACK("modtest","306","20","extra")==1&&FEEDBACK("modtest","4294967602")==1);
 assert(FEEDBACK("modtest","306Hz")==1&&FEEDBACK("modtest","306","")==1);
 assert(!FEEDBACK("status")&&strstr(console_output,"field=UNCONFIRMED generated=0 Hz"));
 assert(strstr(console_output,"EN(GPIO2)=n/a MOD(GPIO11)=n/a CL=n/a DA=n/a"));
 assert(strstr(console_output,"idle check unavailable")&&!calls&&!s_initialized);
 assert(FEEDBACK("on","-1")==1&&FEEDBACK("on","125000Hz")==1);
 assert(FEEDBACK("on","125000","1")==1&&FEEDBACK("on","4295092296")==1);
 assert(FEEDBACK("sweep","125000","124000")==1);
 assert(FEEDBACK("sweep","62500","140000","0")==1);
 assert(FEEDBACK("sweep","62500","140000","1000","1001")==1);
 assert(FEEDBACK("sweep","62500","140000","-1")==1);
 assert(FEEDBACK("sweep","62500","140000","18446744073709551616")==1);
 assert(FEEDBACK("field","9")==1&&FEEDBACK("field","1001")==1&&FEEDBACK("field","")==1);
 assert(FEEDBACK("listen","9")==1&&FEEDBACK("listen","1001")==1);
 assert(FEEDBACK("listen","100ms")==1&&FEEDBACK("listen","")==1);
 assert(FEEDBACK("listen","-1")==1&&FEEDBACK("listen","100","extra")==1);
 assert(FEEDBACK("listen","4294967396")==1&&FEEDBACK("listen","18446744073709551616")==1);
 assert(FEEDBACK("selftest","extra")==1&&FEEDBACK("bench","extra")==1);
 assert(!calls&&claims==releases&&!output_active);
 unsigned outputs=starts;
 assert(FEEDBACK("listen")==1&&strstr(console_output,"NO CARRIER FEEDBACK"));
 assert(!FEEDBACK("status")&&strstr(console_output,"EN(GPIO2)=0 MOD(GPIO11)=0 CL=1 DA=0"));
 assert(!strstr(console_output,"idle check unavailable")&&claims==releases);
 allowed=false;
 assert(!FEEDBACK("status")&&strstr(console_output,"MOD(GPIO11)=n/a CL=n/a DA=n/a"));
 allowed=true;
 int rates[]={62500,79990,80000,125000,140000,180000,200000,200010,425000};
 for(unsigned i=0;i<sizeof(rates)/sizeof(*rates);++i){
   signal_hz=rates[i];
   bool present=i>=2&&i<=6;
   assert(FEEDBACK("listen")==!present);
   assert(strstr(console_output,present?"PRESENT":"OUT OF BAND"));
   assert(strstr(console_output,"GPIO2 and GPIO11 read low before and after"));
   assert(strstr(console_output,"source=external/passive")&&!strstr(console_output,"LEDC timer"));
   assert(!output_active&&claims==releases&&!enabled&&!running&&starts==outputs);
 }
 signal_hz=180000;
 assert(!FEEDBACK("listen","10")&&strstr(console_output,"CL rises=1800;"));
 assert(!FEEDBACK("listen","1000")&&strstr(console_output,"CL rises=180000;"));
 fail_name="get_count";
 assert(FEEDBACK("listen")==1&&strstr(console_output,"passive listen failed"));
 assert(!strstr(console_output,"read low before")&&!output_active&&claims==releases);
 fail_name=NULL;signal_hz=0;
 assert(FEEDBACK("modtest")==1&&strstr(console_output,"refused")&&!output_active);
 signal_hz=125000;
 assert(!FEEDBACK("modtest","306","20")&&strstr(console_output,"306 Hz for 20 ms"));
 assert(!FEEDBACK("modtest","10000","2000")&&strstr(console_output,"10000 Hz for 2000 ms"));
 assert(!FEEDBACK("modtest")&&strstr(console_output,"1953 Hz for 500 ms"));
 assert(!FEEDBACK("modtest","1000")&&strstr(console_output,"1000 Hz for 500 ms"));
 uint32_t invalid_load = 0;
 load_override = &invalid_load;
 assert(FEEDBACK("modtest")==1 && strstr(console_output,"refused/failed"));
 assert(!strstr(console_output,"PASS") && !output_active && claims==releases && route==2);
 load_override = NULL;
 stop_after_delay = 2;
 assert(FEEDBACK("modtest")==1 && shutdown_latched && !strstr(console_output,"PASS"));
 shutdown_latched = false;
 assert(!output_active&&claims==releases&&route==2);
 signal_hz=0;
 assert(!FEEDBACK("on","0x1e848")&&output_active&&s_requested_hz==125000);
 assert(!FEEDBACK("status")&&strstr(console_output,"field=ON generated=125000 Hz"));
 assert(strstr(console_output,"EN(GPIO2)=n/a MOD(GPIO11)=n/a CL=1 DA=0")&&output_active);
 assert(FEEDBACK("listen")==1&&output_active&&strstr(console_output,"passive listen failed"));
 assert(FEEDBACK("sweep")==1&&output_active&&s_field_on);
 assert(FEEDBACK("field")==1&&output_active&&s_field_on);
 assert(FEEDBACK("sweep","125000","125000")==1&&output_active&&s_field_on);
 assert(FEEDBACK("modtest","306","20")==1&&output_active&&s_field_on);
 clean();
 assert(!FEEDBACK("field","10")&&strstr(console_output,"LOCKED")&&!output_active);
 assert(strstr(console_output,"LEDC timer duty=500 per thousand"));
 assert(!FEEDBACK("field","1000")&&!s_field_on);
 assert(!FEEDBACK("sweep","62500","140000","77500","20"));
 assert(strstr(console_output,"62500,62500,")&&strstr(console_output,"140000,140000,"));
 assert(!FEEDBACK("sweep","62500","140000","4294967295","20"));
 assert(!FEEDBACK("selftest")&&strstr(console_output,"result=PASS"));
 assert(!FEEDBACK("bench")&&strstr(console_output,"result=PASS"));
 signal_hz=125000;
 assert(FEEDBACK("bench")==1&&strstr(console_output,"SKIPPED"));
 signal_hz=180000;
 assert(FEEDBACK("bench")==1&&strstr(console_output,"SKIPPED")&&!output_active);
 assert(strstr(console_output,"PRESENT")&&!strstr(console_output,"NO CARRIER"));
 assert(FEEDBACK("selftest")==1&&!output_active);
 assert(FEEDBACK("on","180000")==1&&!output_active);
 signal_hz=62500;
 assert(FEEDBACK("bench")==1&&strstr(console_output,"SKIPPED"));
 signal_hz=0;
 assert(!idle_errors&&!error_logs);
 for(int pin=2;pin<=11;pin+=9){
  static_high=pin;
  unsigned before=starts,events=idle_errors;
  input_pads=0;
  assert(FEEDBACK("status")==1&&strstr(console_output,"LF output high")&&!output_active);
  assert(strstr(console_output,"field=UNCONFIRMED"));
  assert(strstr(console_output,pin==2?"EN(GPIO2)=1 MOD(GPIO11)=0":"EN(GPIO2)=0 MOD(GPIO11)=1"));
  input_pads=0;
  assert(FEEDBACK("bench")==1&&strstr(console_output,"output high")&&!output_active);
  assert(strstr(console_output,pin==2?"EN(GPIO2)=1 MOD(GPIO11)=0":"EN(GPIO2)=0 MOD(GPIO11)=1"));
  assert(FEEDBACK("listen")==1&&strstr(console_output,"LF output high")&&!output_active);
  assert(FEEDBACK("selftest")==1&&strstr(console_output,"GPIO static=FAIL")&&starts==before);
  assert(strstr(console_output,"LF output high")&&!strstr(console_output,"measured="));
  assert(FEEDBACK("field")==1&&strstr(console_output,"LF output high")&&!output_active);
  assert(FEEDBACK("sweep")==1&&strstr(console_output,"LF output high")&&!output_active);
  assert(FEEDBACK("on")==1&&strstr(console_output,"LF output high")&&!output_active);
  assert(FEEDBACK("modtest")==1&&strstr(console_output,"LF output high")&&!output_active);
  assert(idle_errors==events+8&&error_logs==idle_errors);
  high_during_window=pin;
  const char *commands[]={"selftest","bench","listen","modtest"};
  for(size_t i=0;i<sizeof(commands)/sizeof(*commands);i++){
   static_high=0;
   assert(FEEDBACK((char *)commands[i])==1&&strstr(console_output,"LF output high"));
   assert(!strstr(console_output,"measured=")&&!strstr(console_output,"read low before"));
   assert(idle_errors==events+9+i&&error_logs==idle_errors);
  }
  high_during_window=0;
  assert(starts==before&&claims==releases);
 }
 static_high=0;
 fail_name="enable_load_input";
 assert(FEEDBACK("status")==1&&strstr(console_output,"EN(GPIO2)=n/a MOD(GPIO11)=n/a"));
 assert(strstr(console_output,"idle check unavailable: SDK_FAILED")&&!output_active);
 assert(strstr(console_output,"field=UNCONFIRMED"));
 assert(FEEDBACK("bench")==1&&strstr(console_output,"initial shutdown not confirmed")&&!output_active);
 fail_name="claim";
 assert(FEEDBACK("bench")==1&&strstr(console_output,"cannot read idle outputs")&&!output_active);
 assert(!strstr(console_output,"EN(GPIO2)=")&&claims==releases);
 clean();
 uint32_t invalid=1;
 timer_override=&invalid;
 assert(FEEDBACK("selftest")==1&&strstr(console_output,"GPIO static=FAIL"));
 assert(!strstr(console_output,"LF output high")&&!strstr(console_output,"measured="));
 assert(!s_initialized&&idle_errors==24&&error_logs==24);
 timer_override=NULL;
 clean();
 allowed=false;
 assert(FEEDBACK("selftest")==1&&strstr(console_output,"GPIO static=FAIL"));
 assert(FEEDBACK("field")==1&&FEEDBACK("bench")==1&&!calls);
 assert(FEEDBACK("listen")==1&&!calls);
 allowed=true;
 fail_name="stop";
 assert(FEEDBACK("bench")==1&&strstr(console_output,"initial shutdown not confirmed"));
 assert(!s_field_on&&!output_active);
 clean();
 for(int k=0;k<2;k++){
  fail_name="stop";
  unsigned before=starts;
  assert(FEEDBACK(k?"sweep":"field")==1&&strstr(console_output,"Retry rfid off"));
  assert(!strstr(console_output,"LOCKED")&&output_active&&s_field_on);
  assert(starts==before+1&&s_needs_stop&&claims==releases+1);
  fail_name=NULL;
  assert(!lf_rfid_field_stop_checked()&&!output_active&&claims==releases);
  assert(!FEEDBACK("field")&&!output_active);
  clean();
 }
 fail_name="get_count";
 assert(FEEDBACK("field")==1&&!output_active&&claims==releases);
 clean();testing=false;
}
int main(void){
 boot_controls();
 idle_outputs();
 control_shutdown();
 final_readback();
 shutdown_before_update();
 diagnostic_interlock();
 carrier_pause();
 nominal_feedback();
 timer_limits();
 timer_feedback();
 interrupt_lifetime();
 measurements();
 diagnostic_cleanup();
 bench_console();
 manual_readback();
 stop_feedback();
 assert(lf_rfid_init()==0);unsigned init_calls=calls;clean();
 for(unsigned i=1;i<=init_calls;i++){fail_at=i;assert(lf_rfid_init()==99);assert(!s_initialized&&!unit_live&&!channel_live&&!isr_live&&!output_active);clean();assert(lf_rfid_init()==0);clean();}
 assert(lf_rfid_init()==0);calls=0;assert(lf_rfid_field_start(125000,500)==0);unsigned start_calls=calls;assert(s_field_on&&output_active);assert(lf_rfid_field_start(130000,500)==3);clean();
 for(unsigned i=1;i<=start_calls;i++){assert(lf_rfid_init()==0);calls=0;fail_at=i;assert(lf_rfid_field_start(125000,500)==99);assert(!s_field_on&&!output_active&&claims==releases);clean();}
 assert(lf_rfid_init()==0);assert(lf_rfid_field_start(125000,500)==0);calls=0;assert(lf_rfid_field_stop_checked()==0);unsigned stop_calls=calls;clean();
 for(unsigned i=1;i<=stop_calls;i++){assert(lf_rfid_init()==0);assert(lf_rfid_field_start(125000,500)==0);calls=0;fail_at=i;assert(lf_rfid_field_stop_checked()==99);assert(s_field_on&&claims==releases+1);clean();}
 // Activation may have taken effect even if its acknowledgement failed.
 assert(lf_rfid_init()==0);calls=0;fail_at=start_calls;fail_name="stop";assert(lf_rfid_field_start(125000,500)==99);assert(s_field_on&&output_active&&claims==releases+1);clean();
 const char *retained[]={"isr_remove","channel_delete","unit_delete"};
 for(unsigned i=0;i<3;i++){assert(lf_rfid_init()==0);fail_name=retained[i];lf_rfid_deinit();assert(!s_initialized);assert(lf_rfid_init()==99);assert(lf_rfid_field_stop_checked()==99);clean();}
 allowed=false;calls=0;assert(lf_rfid_init()==3&&lf_rfid_field_start(125000,500)==3&&lf_rfid_field_stop_checked()==3);lf_rfid_deinit();assert(!calls);allowed=true;
 assert(lf_rfid_init()==0);assert(lf_rfid_field_start(0,500)==2&&lf_rfid_field_start(125000,901)==2);clean();
 return 0;
}
#endif
