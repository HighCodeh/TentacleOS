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
#include <stdlib.h>
#include <stdio.h>
#define memcpy sdr_test_memcpy
#define memset sdr_test_memset
#include "../app_sdk/rtlsdr/app.c"
#undef memcpy
#undef memset
static esp_err_t update(tos_ui_obj_t handle, const uint16_t *pixels, uint32_t count) {
  (void)handle;
  assert(pixels == s_pixels);
  assert(count == (uint32_t)(s_width * s_height));
  return ESP_OK;
}
static int startup_events, startup_polls, startup_stops, startup_closes;
static esp_err_t open_screen(void) { return ESP_OK; }
static void close_screen(void) { ++startup_closes; }
static void metrics(int32_t *w, int32_t *h) { *w=240; *h=320; }
static tos_ui_obj_t make_label(tos_ui_obj_t p,int32_t x,int32_t y,const char *t) { (void)p;(void)x;(void)y;(void)t;return 1; }
static tos_ui_obj_t make_rect(tos_ui_obj_t p,int32_t x,int32_t y,int32_t w,int32_t h) { (void)p;(void)x;(void)y;(void)w;(void)h;return 2; }
static esp_err_t size_obj(tos_ui_obj_t o,int32_t w,int32_t h) { (void)o;(void)w;(void)h;return ESP_OK; }
static esp_err_t pos_obj(tos_ui_obj_t o,int32_t x,int32_t y) { (void)o;(void)x;(void)y;return ESP_OK; }
static esp_err_t hidden_obj(tos_ui_obj_t o,bool hidden) { (void)o;(void)hidden;return ESP_OK; }
static esp_err_t text_obj(tos_ui_obj_t o,const char *t) { (void)o;assert(t);return ESP_OK; }
static esp_err_t color_obj(tos_ui_obj_t o,tos_rgb_t c) { (void)o;(void)c;return ESP_OK; }
static esp_err_t palette(tos_ui_palette_t *p) { *p=(tos_ui_palette_t){0};return ESP_OK; }
static esp_err_t batch(tos_ui_batch_cb cb,void *arg) { cb(arg);return ESP_OK; }
static int event(tos_ui_event_t *e) {
  ++startup_events;
  if(startup_events==2 || startup_events>3)return 0;
  e->action=TOS_KEY_PRESS;e->key=startup_events==1?TOS_KEY_UP:TOS_KEY_BACK;return 1;
}
static int should_stop(void) { return 0; }
static void delay(uint32_t ms) { (void)ms; }
static esp_err_t start(const tos_usb_config_t *config,uint32_t *session) { assert(config->current_ma==1400);*session=1;return ESP_OK; }
static esp_err_t snapshot(uint32_t session,tos_usb_snapshot_t *f) { assert(session==1);++startup_polls;*f=(tos_usb_snapshot_t){.state=TOS_USB_WAITING};return ESP_OK; }
static esp_err_t stop(uint32_t session) { assert(session==1);++startup_stops;return ESP_OK; }
static esp_err_t diagnostics(uint32_t session,char *out,uint32_t size) { assert(session==1 && size>1);out[0]='W';out[1]=0;return ESP_OK; }
static void test_empty_startup(void) {
  tos_ui_api_t ui={.screen_open=open_screen,.screen_close=close_screen,.metrics=metrics,
    .label=make_label,.rect=make_rect,.set_size=size_obj,.set_pos=pos_obj,.set_hidden=hidden_obj,.set_text=text_obj,
    .set_text_color=color_obj,.set_bg_color=color_obj,.palette=palette,.batch=batch,.poll_event=event};
  tos_usb_host_api_t usb={.start=start,.snapshot=snapshot,.stop=stop,.diagnostics=diagnostics};
  tos_api_t api={.abi_major=TOS_ABI_VERSION_MAJOR,.abi_minor=28,.ui=&ui,.usb_host=&usb,
    .should_stop=should_stop,.delay_ms=delay};
  /* Allocation/image hooks intentionally absent: waiting must never call them. */
  for(int attempt=0;attempt<3;++attempt) {
    startup_events=startup_polls=startup_stops=startup_closes=0;
    assert(app_main(&api,0,NULL)==0);
    assert(startup_polls==1 && startup_stops==1 && startup_closes==1 && s_pixels==NULL);
  }
}
int main(void) {
  tos_ui_api_t ui = {.image_update = update};
  tos_api_t api = {.ui = &ui};
  s_api = &api;
  s_colors = (tos_ui_palette_t){.background=0x101010,.text=0xffffff,.accent=0xaabbcc,.grid=0x333333};
  for (int orientation=0; orientation<2; ++orientation) {
    s_width=(orientation?320:240)-2*UI_PAD;s_height=(orientation?240:320)-UI_GRAPH_Y-UI_GRAPH_BOTTOM;s_plot_height=s_height/3;
    s_pixels=calloc((size_t)(s_width*s_height),sizeof(*s_pixels));assert(s_pixels);
    tos_sdr_frame_t frame={0};
    for(unsigned i=0;i<TOS_SDR_BINS;++i)frame.dbfs[i]=(int8_t)(-(i%101));
    for(s_floor=UI_FLOOR_MIN;s_floor<=UI_FLOOR_MAX;s_floor+=UI_FLOOR_STEP) {
      for(int row=0;row<s_height+1;++row)draw(&frame,true);
      draw(&frame,false);
      assert(heat(s_floor)==0);
      assert(heat(0)==0xf800);
    }
    free(s_pixels);
  }
  test_empty_startup();
  puts("PASS: empty startup/UP/BACK/reentry without image allocation; portrait/landscape rendering, full history and intensity bounds");
}
