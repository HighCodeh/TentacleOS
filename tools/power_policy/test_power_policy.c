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

#include "test_platform.h"
#include "power_manager.c"
esp_err_t esp_pm_light_sleep_register_cbs(esp_pm_sleep_cbs_register_config_t *config) {
 assert(config->enter_cb && config->exit_cb);return ESP_OK;
}
void esp_sleep_set_sleep_context(esp_sleep_context_t *context) {assert(context);}
static unsigned s_test_active_lock;
esp_err_t esp_pm_dump_locks(FILE *stream) {
 fprintf(stream,"Lock stats:\nName Type Arg Active\nrtos0 CPU_FREQ_MAX 0 1\nrtos1 CPU_FREQ_MAX 0 1\nspi_master CPU_FREQ_MAX 0 %u\n",s_test_active_lock);
 return ESP_OK;
}
static unsigned s_pm_holds,s_configures,s_creates;
static bool s_live,s_sleep;
static esp_err_t s_create_error,s_acquire_error,s_release_error,s_delete_error,s_configure_error;
static atomic_bool s_calling,s_config_entered,s_config_release=true;
const char *esp_err_to_name(esp_err_t error) {(void)error;return "fixture";}
esp_err_t esp_pm_lock_create(int type,int arg,const char *name,esp_pm_lock_handle_t *out) {
  assert(type==ESP_PM_CPU_FREQ_MAX && arg==0 && strcmp(name,"active_cpu")==0 && !s_live);
  ++s_creates;if(s_create_error!=ESP_OK)return s_create_error;
  s_live=true;*out=(void *)1;return ESP_OK;
}
esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t handle) {
  assert(s_live && handle==(void *)1 && !atomic_exchange(&s_calling,true));
  esp_err_t error=s_acquire_error;if(error==ESP_OK)++s_pm_holds;s_calling=false;return error;
}
esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t handle) {
  assert(s_live && handle==(void *)1 && s_pm_holds>0 && !atomic_exchange(&s_calling,true));
  esp_err_t error=s_release_error;if(error==ESP_OK)--s_pm_holds;s_calling=false;return error;
}
esp_err_t esp_pm_lock_delete(esp_pm_lock_handle_t handle) {
  assert(s_live && handle==(void *)1 && s_pm_holds==0);
  if (s_delete_error == ESP_OK) {
    s_live = false;
  }
  return s_delete_error;
}
esp_err_t esp_pm_configure(const esp_pm_config_t *cfg) {
  assert(s_live);
  assert(cfg->min_freq_mhz==(cfg->light_sleep_enable ? 100 : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ) && cfg->max_freq_mhz==CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);++s_configures;
  s_config_entered=true;while(!s_config_release) {}
  if (s_configure_error == ESP_OK) {
    s_sleep = true;
  }
  return s_configure_error;
}
#if CONFIG_PM_ENABLE
static void reset(void) {
  s_external_power=s_usb_suspended=s_usb_hold=s_is_initializing=s_is_suspending=false;
  s_no_sleep_lock=s_pending_lock=NULL;s_pending_held=false;s_client_holds=0;
  s_pm_holds=s_configures=s_creates=s_errors=s_warnings=0;s_live=s_sleep=false;
  s_config_entered=false;s_config_release=true;
  s_create_error=s_acquire_error=s_release_error=s_delete_error=s_configure_error=ESP_OK;
}
static void *initialize(void *unused) {(void)unused;power_manager_init();return NULL;}
static void *clients(void *unused) {
  (void)unused;for(unsigned i=0;i<2000;++i){assert(power_manager_no_sleep_acquire()==ESP_OK);assert(power_manager_no_sleep_release()==ESP_OK);}return NULL;
}
static void *usb(void *unused) {
  (void)unused;for(unsigned i=0;i<2000;++i){power_manager_set_external_power(i%2);power_manager_set_usb_suspended(i%3==0);(void)power_manager_external_power();}return NULL;
}
#endif
int main(void) {
  assert(power_manager_companion_state()==SPI_POWER_IDLE);
  power_manager_set_display_asleep(true);
  assert(power_manager_companion_state()==SPI_POWER_SLEEP);
  power_manager_set_saver(false);
  assert(power_manager_companion_state()==SPI_POWER_ACTIVE);
  power_manager_set_display_asleep(false);
  assert(power_manager_companion_state()==SPI_POWER_ACTIVE);
  power_manager_set_saver(true);
  assert(power_manager_companion_state()==SPI_POWER_IDLE);
#if CONFIG_PM_ENABLE
  reset();assert(power_manager_no_sleep_acquire()==ESP_ERR_INVALID_STATE);
  power_manager_set_external_power(true);power_manager_init();
  assert(s_sleep && s_pm_holds==1 && s_usb_hold);
  assert(power_manager_no_sleep_release()==ESP_ERR_INVALID_STATE && s_pm_holds==1);
  assert(power_manager_no_sleep_acquire()==ESP_OK && s_pm_holds==2);
  power_manager_set_usb_suspended(true);assert(s_pm_holds==1 && !s_usb_hold);
  assert(power_manager_no_sleep_release()==ESP_OK && s_pm_holds==0);
  s_acquire_error=ESP_FAIL;power_manager_set_usb_suspended(false);assert(!s_usb_hold && s_pm_holds==0);
  s_acquire_error=ESP_OK;power_manager_set_usb_suspended(false);assert(s_usb_hold && s_pm_holds==1);
  s_release_error=ESP_FAIL;power_manager_set_external_power(false);assert(s_usb_hold && s_pm_holds==1);
  s_release_error=ESP_OK;power_manager_set_external_power(false);assert(!s_usb_hold && s_pm_holds==0);
  power_manager_set_saver(false);assert(s_pm_holds==1);
  power_manager_set_saver(true);assert(s_pm_holds==0);
  unsigned creates=s_creates;power_manager_init();assert(s_creates==creates);
  pthread_t threads[4];
  for(unsigned i=0;i<4;++i)assert(pthread_create(&threads[i],NULL,i<2?clients:usb,NULL)==0);
  for(unsigned i=0;i<4;++i)assert(pthread_join(threads[i],NULL)==0);
  power_manager_set_external_power(false);assert(s_client_holds==0 && s_pm_holds==0);
  s_client_holds=UINT32_MAX;assert(power_manager_no_sleep_acquire()==ESP_ERR_INVALID_STATE);s_client_holds=0;
  reset();s_config_release=false;pthread_t starter;
  assert(pthread_create(&starter,NULL,initialize,NULL)==0);
  while(!s_config_entered) {}
  power_manager_init();power_manager_set_external_power(true);
  assert(s_creates==1 && s_configures==1 && power_manager_no_sleep_acquire()==ESP_ERR_INVALID_STATE);
  s_config_release=true;assert(pthread_join(starter,NULL)==0);
  assert(s_usb_hold && s_pm_holds==1);
  s_acquire_error=ESP_FAIL;assert(power_manager_no_sleep_acquire()==ESP_FAIL && s_client_holds==0 && s_pm_holds==1);
  s_acquire_error=ESP_OK;assert(power_manager_no_sleep_acquire()==ESP_OK);
  s_release_error=ESP_FAIL;assert(power_manager_no_sleep_release()==ESP_FAIL && s_client_holds==1 && s_pm_holds==2);
  s_release_error=ESP_OK;assert(power_manager_no_sleep_release()==ESP_OK && s_client_holds==0);
  reset();s_create_error=ESP_FAIL;power_manager_init();assert(s_configures==0 && !s_live && !s_sleep);
  reset();s_acquire_error=ESP_FAIL;power_manager_init();assert(s_configures==0 && !s_live);
  reset();s_configure_error=ESP_FAIL;power_manager_init();assert(!s_sleep && !s_live && s_no_sleep_lock==NULL);
  reset();s_configure_error=s_release_error=ESP_FAIL;power_manager_init();
  assert(s_pending_lock!=NULL && s_pending_held && s_pm_holds==1 && s_no_sleep_lock==NULL);
  s_configure_error=s_release_error=ESP_OK;power_manager_init();assert(s_sleep && s_pending_lock==NULL && s_pm_holds==0);
  reset();s_configure_error=s_delete_error=ESP_FAIL;power_manager_init();
  assert(s_pending_lock!=NULL && !s_pending_held && s_pm_holds==0);
  s_configure_error=s_delete_error=ESP_OK;power_manager_init();assert(s_sleep && s_pending_lock==NULL);
  reset();s_release_error=ESP_FAIL;power_manager_init();assert(s_sleep && s_usb_hold && s_pm_holds==1);
  s_release_error=ESP_OK;power_manager_set_usb_suspended(true);assert(!s_usb_hold && s_pm_holds==0);
  reset();power_manager_set_saver(true);power_manager_init();
  assert(power_manager_is_idle());
  sleep_enter(500000,NULL);sleep_exit(100,NULL);
  power_manager_sleep_stats_t stats_before=power_manager_get_sleep_stats();
  sleep_enter(100,NULL);sleep_exit(0,NULL);
  assert(power_manager_get_sleep_stats().skipped==stats_before.skipped+1);
  sleep_enter(100,NULL);sleep_exit(10,NULL);
  assert(power_manager_get_sleep_stats().rejected==stats_before.rejected+1);
  assert(power_manager_get_sleep_stats().last_error==POWER_MANAGER_SLEEP_RESULT_UNAVAILABLE);
  power_manager_sample_sleep_locks();
  power_manager_sleep_stats_t before_probe=power_manager_get_sleep_stats();
  s_test_active_lock=1;power_manager_sample_sleep_locks();
  assert(power_manager_get_sleep_stats().lock_samples==before_probe.lock_samples+1);
  assert(power_manager_get_sleep_stats().blocked_samples==before_probe.blocked_samples+1);
  assert(strcmp(power_manager_get_sleep_stats().last_lock,"spi_master")==0);
  s_test_active_lock=0;power_manager_sample_sleep_locks();
  assert(power_manager_get_sleep_stats().blocked_samples==before_probe.blocked_samples+1);
  uint64_t before_sleep=power_manager_light_sleep_us();
  s_sleep_context.sleep_request_result=ESP_OK;sleep_exit(250000,NULL);
  assert(power_manager_light_sleep_us()==before_sleep+250000);
  sleep_enter(500000,NULL);sleep_exit(100,NULL);
  assert(power_manager_light_sleep_us()==before_sleep+250000);
  assert(power_manager_set_light_sleep(true)==ESP_OK);
  assert(power_manager_set_light_sleep(false)==ESP_OK);
  assert(power_manager_set_light_sleep(true)==ESP_OK);
  assert(power_manager_no_sleep_acquire()==ESP_OK);
  assert(!power_manager_is_idle() && power_manager_suspend_begin()==ESP_ERR_INVALID_STATE);
  assert(power_manager_no_sleep_release()==ESP_OK);
  assert(power_manager_suspend_begin()==ESP_OK);
  assert(power_manager_no_sleep_acquire()==ESP_ERR_INVALID_STATE);
  assert(!power_manager_is_idle());
  power_manager_suspend_cancel();assert(power_manager_is_idle());
  power_manager_set_external_power(true);assert(!power_manager_is_idle());
#else
  assert(!power_manager_is_idle());
  assert(power_manager_suspend_begin()==ESP_ERR_NOT_SUPPORTED);
  assert(power_manager_set_light_sleep(true)==ESP_ERR_NOT_SUPPORTED);
  power_manager_init();assert(s_configures==0 && !s_live && s_errors==0);
  power_manager_set_external_power(true);assert(power_manager_external_power());
  power_manager_set_usb_suspended(true);power_manager_set_external_power(false);
  assert(!power_manager_external_power() && s_pm_holds==0);
  assert(power_manager_no_sleep_acquire()==ESP_OK && power_manager_no_sleep_release()==ESP_OK);
#endif
  puts("PASS: power manager, guarded initialization, truthful USB holds/retries, balanced clients, concurrent inputs and PM-disabled policy");
  return 0;
}
