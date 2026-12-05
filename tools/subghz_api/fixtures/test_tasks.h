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

#ifndef SUBGHZ_API_TEST_TASKS_H
#define SUBGHZ_API_TEST_TASKS_H
static pthread_t s_thread, s_decode_thread;
static pthread_mutex_t s_notify_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_notify_condition=PTHREAD_COND_INITIALIZER;
static unsigned s_notifications[2];
static bool s_fail_task, s_decode_created;
static void (*s_decode_entry)(void *);
static void *run_session_thread(void *unused) {
  (void)unused;s_task=3;session_task(NULL);return NULL;
}
static void *run_decode_thread(void *unused) {
  (void)unused;s_task=5;s_decode_entry(NULL);return NULL;
}
BaseType_t xTaskCreatePinnedToCore(void (*task)(void *),const char *name,uint32_t stack,void *arg,
                                   int priority,TaskHandle_t *out,int core) {
  assert(arg==NULL&&priority==SYS_PRIO_SERVICE_LO&&core==SYS_CORE_RADIO);
  if(s_fail_task)return 0;
  if(!strcmp(name,"subghz_decode")) {
    assert(stack==8192&&!s_decode_created);s_decode_entry=task;s_decode_created=true;
    assert(pthread_create(&s_decode_thread,NULL,run_decode_thread,NULL)==0);*out=(void *)5;
  } else {
    assert(task==session_task&&!strcmp(name,"subghz_app")&&stack==4096);
    assert(pthread_create(&s_thread,NULL,run_session_thread,NULL)==0);*out=(void *)3;
  }
  return pdPASS;
}
static void unlock_notification(void *mutex) {assert(pthread_mutex_unlock(mutex)==0);}
uint32_t ulTaskNotifyTake(BaseType_t clear,TickType_t timeout) {
  assert((s_task==3||s_task==5)&&clear==pdTRUE&&timeout==portMAX_DELAY);
  unsigned index=s_task==5;
  assert(pthread_mutex_lock(&s_notify_lock)==0);
  unsigned count=0;
  pthread_cleanup_push(unlock_notification,&s_notify_lock);
  while(s_notifications[index]==0)assert(pthread_cond_wait(&s_notify_condition,&s_notify_lock)==0);
  count=s_notifications[index];s_notifications[index]=0;
  pthread_cleanup_pop(1);
  return count;
}
void xTaskNotifyGive(TaskHandle_t task) {
  assert(task==(void *)3||task==(void *)5);assert(pthread_mutex_lock(&s_notify_lock)==0);
  ++s_notifications[task==(void *)5];assert(pthread_cond_broadcast(&s_notify_condition)==0);
  assert(pthread_mutex_unlock(&s_notify_lock)==0);
}

#endif // SUBGHZ_API_TEST_TASKS_H
