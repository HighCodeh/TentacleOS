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

#include "qm_ui.h"
#include <cassert>
#include <cstring>
#include <cstdio>
static unsigned actions;
static void action(qm_action_t) { actions++; }
static bool visible_text(lv_obj_t *object,const char *value) {
  if (lv_obj_has_flag(object,LV_OBJ_FLAG_HIDDEN)) return false;
  if (lv_obj_check_type(object,&lv_label_class) && !strcmp(lv_label_get_text(object),value)) return true;
  for (uint32_t i=0;i<lv_obj_get_child_count(object);i++)
    if (visible_text(lv_obj_get_child(object,i),value)) return true;
  return false;
}
static void dump(lv_obj_t *object) {
  if (lv_obj_check_type(object,&lv_label_class)) fprintf(stderr,"label [%s] hidden=%d\n",lv_label_get_text(object),lv_obj_has_flag(object,LV_OBJ_FLAG_HIDDEN));
  for (uint32_t i=0;i<lv_obj_get_child_count(object);i++) dump(lv_obj_get_child(object,i));
}
static void expect(const char *value) { lv_obj_update_layout(lv_screen_active()); if (!visible_text(lv_screen_active(),value)) { fprintf(stderr,"Missing visible label: %s\n",value); dump(lv_screen_active()); assert(false); } }
int main() {
  lv_init(); lv_display_create(240,320); qm_ui_init(action,true);
  qm_ui_key(QM_KEY_OK);
  qm_snapshot_t view={}; view.running=view.storage_ok=view.radio_ok=view.ble_ok=true;
  view.started_ms=100; view.quiet=true; view.quiet_until_ms=601000;
  view.wifi_unique=2048; view.ble_unique=2048;
  qm_ui_update(&view,1000); expect("Quiet 10:00"); expect("2048");
  qm_ui_key(QM_KEY_RIGHT); qm_ui_key(QM_KEY_RIGHT);
  view.alerts_count=2;
  for (unsigned i=0;i<2;i++) {
    auto &a=view.alerts[i]; a.id=42-i; a.match.category=2; a.match.confidence=2;
    a.observation.received_ms=500; a.observation.rssi=-55; a.observation.source=QM_BLE;
    strcpy(a.observation.name,i ? "Older selected device" : "Latest device");
    strcpy(a.match.reason,"Manufacturer and service evidence; received identity remains unverified.");
  }
  qm_ui_update(&view,1000); qm_ui_key(QM_KEY_DOWN); qm_ui_update(&view,1000);
  expect("Older selected device"); expect("Quiet 10:00");
  view.alerts[2]=view.alerts[1]; view.alerts[1]=view.alerts[0]; view.alerts[0].id=43;
  strcpy(view.alerts[0].observation.name,"New arrival"); view.alerts_count=3;
  qm_ui_update(&view,2000); expect("Older selected device"); expect("3 / 3 recent alerts");
  view.started_ms=3000; view.alerts_count=0;
  qm_ui_update(&view,3000); expect("No alerts yet");
  assert(!visible_text(lv_screen_active(),"Older selected device"));
  assert(!visible_text(lv_screen_active(),"No GPS fix at observation"));
  qm_ui_key(QM_KEY_BACK); view.paused=true; qm_ui_update(&view,3000);
  expect("Drive paused"); expect("Recording and alerts paused");
  view.paused=false; view.ble_ok=false; qm_ui_update(&view,3000); expect("Bluetooth unavailable");
  view.finishing=true; qm_ui_update(&view,3000); expect("Saving your drive");
  unsigned before=actions; qm_ui_key(QM_KEY_OK); qm_ui_key(QM_KEY_UP); assert(actions==before);
  view.finishing=false; qm_ui_update(&view,3000); qm_ui_key(QM_KEY_OK);
  qm_ui_update(&view,3000); expect("Stop and save this drive?");
  view.running=false; view.storage_ok=false; strcpy(view.message,"Write failed");
  qm_ui_update(&view,3000); expect("Storage needs attention");
  assert(!visible_text(lv_screen_active(),"Stop and save this drive?"));
  puts("PASS: visible Quiet timer, stable alert history, clean new session, pause/radio/storage states, saving input guard");
}
