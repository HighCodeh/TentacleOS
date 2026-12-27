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


#include "tos_api.h"
#include "rtl_device.h"
#include "rtl_fft.h"
#define SDR_ABI_MINOR 27U
#define UI_PAD 4
#define UI_TITLE_Y 6
#define UI_INFO_Y 28
#define UI_STATUS_Y 70
#define UI_GRAPH_Y 72
#define UI_GRAPH_BOTTOM 24
#define UI_FOOTER_H 20
#define UI_MAX_WIDTH 320
#define UI_MAX_GRAPH_H 320
#define UI_MIN_GRAPH_H 80
#define UI_STREAM_STATUS_Y 48
#define UI_DETAIL_HEIGHT 40
#define UI_BADGE_WIDTH 48
#define UI_AXIS_HEIGHT 12
#define UI_GRID_DIVISIONS 4
#define UI_GLYPH_WIDTH 3
#define UI_GLYPH_HEIGHT 5
#define UI_GLYPH_STEP 4
#define UI_IMAGE_HEADER 8U
#define UI_IMAGE_MAGIC_RGB565 0x1219U
#define UI_LOOP_MS 50U
#define UI_FLOOR_DEFAULT (-80)
#define UI_FLOOR_MIN (-100)
#define UI_FLOOR_MAX (-30)
#define UI_FLOOR_STEP 5
#define RGB_MAX 255
#define HEX_DIGITS 8U
/* Freestanding compiler-generated structure copies use these local helpers. */
void *memcpy(void *destination, const void *source, size_t length) {
  uint8_t *out = destination; const uint8_t *in = source;
  for (size_t i = 0; i < length; ++i) out[i] = in[i];
  return destination;
}
void *memset(void *destination, int value, size_t length) {
  uint8_t *out = destination;
  for (size_t i = 0; i < length; ++i) out[i] = (uint8_t)value;
  return destination;
}
static const tos_api_t *s_api;
static int32_t s_width, s_height, s_plot_height;
static uint16_t *s_pixels;
static int32_t s_floor = UI_FLOOR_DEFAULT;
static bool s_paused;
static uint32_t s_session, s_device;
static bool s_back;
static const char *s_stage;
#define USB_POLL_MS 2U
#define USB_CURRENT_MA 1400U
#define USB_JOB_TIMEOUT_MS 1500U
#define USB_CONFIG_BYTES 1024U
#define USB_IQ_BYTES 16384U
#define USB_IQ_JOBS 4U
#define UI_REFRESH_LOOPS 25U
#define USB_ADDRESS_COUNT 128U
#define USB_DEVICE_DESCRIPTOR_BYTES 18U
#define USB_ID_HEX_DIGITS 4U
#define RTL_USB_VID 0x0bdaU
#define RTL_USB_PID 0x2832U
#define RTL_USB_PID_ALT 0x2838U
#define RTL_USB_INVALID_RESPONSE 0x108
#define RTL_BULK_ENDPOINT 0x81U

#define SDR_STAGE_CAPACITY 48U
static tos_ui_palette_t s_colors;
static tos_ui_obj_t s_background, s_title, s_info, s_status, s_footer, s_image, s_badge, s_rule;
static uint16_t rgb565(tos_rgb_t color) {
  return (uint16_t)(((color >> 8) & 0xf800U) | ((color >> 5) & 0x07e0U) | ((color >> 3) & 0x001fU));
}
/* Fixed spectral palette encodes intensity; UI chrome uses the active theme. */
static uint16_t heat(int32_t db) {
  int32_t value = (db - s_floor) * 5 * RGB_MAX / -s_floor;
  if (value < 0) value = 0;
  if (value > 5 * RGB_MAX) value = 5 * RGB_MAX;
  uint32_t r = 0, g = 0, b = 0;
  if (value < RGB_MAX) b = value;
  else if (value < 2 * RGB_MAX) { b = RGB_MAX; g = value - RGB_MAX; }
  else if (value < 3 * RGB_MAX) { g = RGB_MAX; b = 3 * RGB_MAX - value; }
  else if (value < 4 * RGB_MAX) { r = value - 3 * RGB_MAX; g = RGB_MAX; }
  else { r = RGB_MAX; g = 5 * RGB_MAX - value; }
  return rgb565((r << 16) | (g << 8) | b);
}
static void apply_palette(void) {
  tos_ui_palette_t colors;
  if (s_api->ui->palette(&colors) != ESP_OK) return;
  s_colors = colors;
  s_api->ui->set_bg_color(s_background, colors.background);
  s_api->ui->set_text_color(s_title, colors.accent);
  s_api->ui->set_text_color(s_info, colors.text);
  s_api->ui->set_text_color(s_status, colors.text);
  s_api->ui->set_text_color(s_footer, colors.text);
  s_api->ui->set_text_color(s_badge, colors.accent);
  s_api->ui->set_bg_color(s_rule, colors.grid);
}
static void axis_text(int32_t x, int32_t y, const char *text) {
  static const uint16_t digits[] = {0x7b6f,0x2492,0x73e7,0x73cf,0x5bc9,
                                   0x79cf,0x79ef,0x7249,0x7bef,0x7bcf};
  while (*text) {
    uint16_t bits = *text >= '0' && *text <= '9' ? digits[*text-'0'] :
                    *text == '.' ? 2U : *text == '-' ? 0x1c0U : 0U;
    for (int32_t row=0;row<UI_GLYPH_HEIGHT;++row)
      for (int32_t col=0;col<UI_GLYPH_WIDTH;++col)
        if ((bits & (1U << (UI_GLYPH_WIDTH*UI_GLYPH_HEIGHT-1-row*UI_GLYPH_WIDTH-col))) &&
            x+col>=0 && x+col<s_width && y+row>=0 && y+row<s_height)
          s_pixels[(y+row)*s_width+x+col]=rgb565(s_colors.text);
    x+=UI_GLYPH_STEP;
    ++text;
  }
}
static void draw(const tos_sdr_frame_t *frame, bool advance) {
  if (advance) {
    for (int32_t y = s_height - 1; y > s_plot_height+UI_AXIS_HEIGHT; --y)
      for (int32_t x = 0; x < s_width; ++x)
        s_pixels[y * s_width + x] = s_pixels[(y - 1) * s_width + x];
    for (int32_t x = 0; x < s_width; ++x)
      s_pixels[(s_plot_height+UI_AXIS_HEIGHT) * s_width + x] = heat(frame->dbfs[x * TOS_SDR_BINS / s_width]);
  }
  uint16_t bg = rgb565(s_colors.background), grid = rgb565(s_colors.grid);
  for (int32_t y = 0; y < s_plot_height+UI_AXIS_HEIGHT; ++y)
    for (int32_t x = 0; x < s_width; ++x)
      s_pixels[y * s_width + x] = (y<s_plot_height && (y % (s_plot_height / UI_GRID_DIVISIONS) == 0 ||
          x % (s_width / UI_GRID_DIVISIONS) == 0)) ? grid : bg;
  int32_t previous = s_plot_height - 1;
  for (int32_t x = 0; x < s_width; ++x) {
    int32_t db = frame->dbfs[x * TOS_SDR_BINS / s_width];
    int32_t y = -db * (s_plot_height - 1) / -s_floor;
    if (y < 0) y = 0;
    if (y >= s_plot_height) y = s_plot_height - 1;
    if (x == 0) previous = y;
    int32_t low = y < previous ? y : previous, high = y > previous ? y : previous;
    for (int32_t row = low; row <= high; ++row)
      s_pixels[row * s_width + x] = rgb565(s_colors.accent);
    previous = y;
  }
  for(int32_t y=0;y<s_plot_height;y+=UI_GRID_DIVISIONS)
    s_pixels[y*s_width+s_width/2]=rgb565(s_colors.accent);
  axis_text(2,s_plot_height+3,"433.408");
  axis_text(s_width/2-14,s_plot_height+3,"433.920");
  axis_text(s_width-30,s_plot_height+3,"434.432");
  axis_text(2,2,"0");
  char floor_text[]="-000";
  uint32_t magnitude=(uint32_t)-s_floor;
  floor_text[1]='0'+magnitude/100;floor_text[2]='0'+(magnitude/10)%10;floor_text[3]='0'+magnitude%10;
  axis_text(2,s_plot_height-UI_GLYPH_HEIGHT-2,floor_text);
  s_api->ui->image_update(s_image, s_pixels, (uint32_t)(s_width * s_height));
}
static void show_error(esp_err_t error) {
  if(s_image)s_api->ui->set_hidden(s_image,true);
  s_api->ui->set_text(s_info,s_stage);
  s_api->ui->set_size(s_info,s_width,UI_DETAIL_HEIGHT);
  s_api->ui->set_pos(s_status,UI_PAD,UI_STATUS_Y);
  s_api->ui->set_text(s_badge,"ERROR");
  char text[]="Error: 0x00000000";
  if(error==ESP_ERR_TIMEOUT) {
    s_api->ui->set_text(s_status,"USB timeout (0x0107)");
    s_api->log(TOS_LOG_ERROR,"RTLSDR","%s: timeout",s_stage);
    return;
  }
  uint32_t value=(uint32_t)error;
  const char hex[]="0123456789ABCDEF";
  for(uint32_t i=0;i<HEX_DIGITS;++i){text[sizeof(text)-2-i]=hex[value&15U];value>>=4;}
  s_api->ui->set_text(s_status,text);
  s_api->log(TOS_LOG_ERROR,"RTLSDR","%s: 0x%x",s_stage,(unsigned)error);
}
static tos_ui_obj_t label(int32_t y, int32_t width, const char *text) {
  tos_ui_obj_t object = s_api->ui->label(TOS_UI_NONE, UI_PAD, y, text);
  if (object != TOS_UI_NONE) s_api->ui->set_size(object, width - 2 * UI_PAD, UI_FOOTER_H);
  return object;
}
typedef struct {
  int32_t width, height;
  bool is_ready;
} rtlsdr_ui_t;
static void palette_batch(void *unused) {
  (void)unused;
  apply_palette();
}
static void create_ui(void *user) {
  rtlsdr_ui_t *ui = user;
  s_background = s_api->ui->rect(TOS_UI_NONE, 0, 0, ui->width, ui->height);
  s_title = label(UI_TITLE_Y, ui->width, "433.920 MHz");
  s_api->ui->set_size(s_title,ui->width-UI_BADGE_WIDTH-2*UI_PAD,UI_FOOTER_H);
  s_badge = s_api->ui->label(TOS_UI_NONE,ui->width-UI_BADGE_WIDTH-UI_PAD,UI_TITLE_Y,"SDR");
  if(s_badge)s_api->ui->set_size(s_badge,UI_BADGE_WIDTH,UI_FOOTER_H);
  s_rule = s_api->ui->rect(TOS_UI_NONE,UI_PAD,UI_GRAPH_Y-3,s_width,1);
  s_info = label(UI_INFO_Y, ui->width, "RTL-SDR / connecting");
  s_api->ui->set_size(s_info,s_width,UI_DETAIL_HEIGHT);
  s_status = label(UI_STATUS_Y, ui->width, "Starting...");
  s_footer = label(ui->height - UI_FOOTER_H, ui->width, "OK pause  UP/DN  BACK");
  ui->is_ready = s_background && s_title && s_info && s_status && s_footer && s_badge && s_rule;
  if (ui->is_ready) apply_palette();
}
static void set_stage(const char *name) {
  if(s_stage==name)return;
  s_stage=name;
  s_api->ui->set_text(s_info,name);
}
static bool pump(void) {
  tos_ui_event_t event;
  while(s_api->ui->poll_event(&event)) {
    if(event.action!=TOS_KEY_PRESS)continue;
    if(event.key==TOS_KEY_BACK){s_back=true;return false;}
    if(event.key==TOS_KEY_OK)s_paused=!s_paused;
    int32_t old=s_floor;
    if(event.key==TOS_KEY_UP && s_floor<UI_FLOOR_MAX)s_floor+=UI_FLOOR_STEP;
    if(event.key==TOS_KEY_DOWN && s_floor>UI_FLOOR_MIN)s_floor-=UI_FLOOR_STEP;
    if(old!=s_floor && s_pixels)memset(s_pixels,0,(size_t)s_width*s_height*sizeof(*s_pixels));
  }
  return !s_back && !s_api->should_stop();
}
static esp_err_t job(tos_usb_request_t *request,const void *out,uint32_t out_length,
                     void *in,uint32_t capacity,tos_usb_result_t *result) {
  uint32_t ticket=0;
  if(!pump())return ESP_ERR_INVALID_STATE;
  esp_err_t error=s_api->usb_host->submit(s_session,request,out,out_length,&ticket);
  if(error!=ESP_OK)return error;
  while(pump()) {
    error=s_api->usb_host->collect(s_session,ticket,result,in,capacity);
    if(error!=ESP_ERR_TIMEOUT)return error==ESP_OK?result->error:error;
    s_api->delay_ms(USB_POLL_MS);
  }
  /* Session stop owns cancellation and DMA drain, including unfinished EP0. */
  return ESP_ERR_INVALID_STATE;
}
static int control(void *context,uint8_t type,uint16_t value,uint16_t index,uint8_t *data,uint16_t length) {
  rtl_device_t *radio=context;
  set_stage(radio->stage);
  tos_usb_request_t req={.operation=TOS_USB_TRANSFER,.device=s_device,
    .transfer_type=TOS_USB_CONTROL,.length=length,.timeout_ms=USB_JOB_TIMEOUT_MS,
    .setup={type,0,(uint8_t)value,(uint8_t)(value>>8),(uint8_t)index,(uint8_t)(index>>8),(uint8_t)length,(uint8_t)(length>>8)}};
  tos_usb_result_t result={0};
  bool input=(type&0x80U)!=0;
  esp_err_t error=job(&req,input?NULL:data,input?0:length,input?data:NULL,input?length:0,&result);
  if(error!=ESP_OK)return -error;
  if(result.status!=TOS_USB_COMPLETED || result.actual_length!=length)return -RTL_USB_INVALID_RESPONSE;
  return length;
}
static uint16_t le16(const uint8_t *p){return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static esp_err_t open_radio(uint8_t address,uint8_t *scratch) {
  set_stage("Opening USB device");
  tos_usb_request_t req={.operation=TOS_USB_OPEN,.address=address};tos_usb_result_t result={0};
  esp_err_t error=job(&req,NULL,0,NULL,0,&result);if(error!=ESP_OK)return error;
  s_device=result.device;
  set_stage("Reading device descriptor");
  req=(tos_usb_request_t){.operation=TOS_USB_DEVICE_DESCRIPTOR,.device=s_device};
  error=job(&req,NULL,0,scratch,USB_CONFIG_BYTES,&result);if(error!=ESP_OK)return error;
  if(result.actual_length<USB_DEVICE_DESCRIPTOR_BYTES)return RTL_USB_INVALID_RESPONSE;
  uint16_t vid=le16(scratch+8),pid=le16(scratch+10);
  s_api->log(TOS_LOG_INFO,"RTLSDR","USB address %u: VID=%04x PID=%04x",address,vid,pid);
  if(vid!=RTL_USB_VID || (pid!=RTL_USB_PID && pid!=RTL_USB_PID_ALT)) {
    req.operation=TOS_USB_CLOSE;
    error=job(&req,NULL,0,NULL,0,&result);
    if(error!=ESP_OK)return error;
    s_device=0;
    return ESP_ERR_NOT_FOUND;
  }
  char identity[]="Detected 0000:0000";
  const char hex[]="0123456789ABCDEF";
  for(uint32_t i=0;i<USB_ID_HEX_DIGITS;++i) {
    identity[12-i]=hex[(vid>>(i*USB_ID_HEX_DIGITS))&15U];
    identity[17-i]=hex[(pid>>(i*USB_ID_HEX_DIGITS))&15U];
  }
  s_api->ui->set_text(s_status,identity);
  set_stage("Reading configuration");
  req.operation=TOS_USB_CONFIG_DESCRIPTOR;
  error=job(&req,NULL,0,scratch,USB_CONFIG_BYTES,&result);if(error!=ESP_OK)return error;
  bool found=false, interface_zero=false;
  for(uint32_t offset=0;offset+2<=result.actual_length;) {
    uint8_t length=scratch[offset],type=scratch[offset+1];
    if(length<2 || length>result.actual_length-offset)return RTL_USB_INVALID_RESPONSE;
    if(type==4){if(length<9)return RTL_USB_INVALID_RESPONSE;interface_zero=scratch[offset+2]==0 && scratch[offset+3]==0;}
    if(type==5 && interface_zero){
      if(length<7)return RTL_USB_INVALID_RESPONSE;
      if(scratch[offset+2]==RTL_BULK_ENDPOINT && (scratch[offset+3]&3U)==2U) {
        uint16_t mps=le16(scratch+offset+4)&0x7ffU;
        if(mps==0 || USB_IQ_BYTES%mps!=0)return ESP_ERR_NOT_SUPPORTED;
        found=true;
      }
    }
    offset+=length;
  }
  if(!found)return ESP_ERR_NOT_SUPPORTED;
  set_stage("Claiming SDR interface");
  req=(tos_usb_request_t){.operation=TOS_USB_CLAIM,.device=s_device,.interface_number=0,.alternate_setting=0};
  return job(&req,NULL,0,NULL,0,&result);
}
static esp_err_t submit_iq(uint32_t *ticket) {
  tos_usb_request_t req={.operation=TOS_USB_TRANSFER,.device=s_device,.endpoint=RTL_BULK_ENDPOINT,
    .transfer_type=TOS_USB_BULK,.length=USB_IQ_BYTES,.timeout_ms=USB_JOB_TIMEOUT_MS};
  return s_api->usb_host->submit(s_session,&req,NULL,0,ticket);
}
int app_main(const tos_api_t *api,int argc,char **argv) {
  (void)argc;(void)argv;
  if(!api || api->abi_major!=TOS_ABI_VERSION_MAJOR || api->abi_minor<SDR_ABI_MINOR || !api->usb_host || !api->ui)return 1;
  s_api=api;s_session=0;s_device=0;s_pixels=NULL;s_image=0;s_back=false;s_paused=false;s_floor=UI_FLOOR_DEFAULT;s_stage="Screen";
  uint8_t *image=NULL,*scratch=NULL,*iq=NULL;float *workspace=NULL;
  esp_err_t error=ESP_OK;int result=1;
  bool examined[USB_ADDRESS_COUNT]={0};
  if(api->ui->screen_open()!=ESP_OK)return result;
  int32_t width,height;api->ui->metrics(&width,&height);
  s_width=width-2*UI_PAD;if(s_width>UI_MAX_WIDTH)s_width=UI_MAX_WIDTH;s_width&=~3;
  s_height=height-UI_GRAPH_Y-UI_GRAPH_BOTTOM;if(s_height>UI_MAX_GRAPH_H)s_height=UI_MAX_GRAPH_H;
  if(s_width<=0 || s_height<UI_MIN_GRAPH_H)goto cleanup;
  s_plot_height=s_height/3;
  rtlsdr_ui_t ui={.width=width,.height=height};
  if(api->ui->batch(create_ui,&ui)!=ESP_OK || !ui.is_ready)goto cleanup;
  set_stage("Starting USB session");
  tos_usb_config_t cfg={.current_ma=USB_CURRENT_MA};
  error=api->usb_host->start(&cfg,&s_session);if(error!=ESP_OK)goto failed;
  for(;;) {
    if(!pump()){result=0;goto cleanup;}
    tos_usb_snapshot_t snap={0};
    error=api->usb_host->snapshot(s_session,&snap);
    if(error==ESP_ERR_TIMEOUT) {
      set_stage("USB session busy / retrying");
      api->ui->set_text(s_status,"Waiting / BACK cancels");
      api->delay_ms(UI_LOOP_MS);
      continue;
    }
    if(error!=ESP_OK){set_stage("Reading USB session status");goto failed;}
    if(snap.state==TOS_USB_ERROR){
      static char diagnostic[SDR_STAGE_CAPACITY];
      set_stage("USB session failed");
      esp_err_t diagnostic_error;
      do {
        diagnostic_error=api->usb_host->diagnostics(s_session,diagnostic,sizeof(diagnostic));
        if(diagnostic_error==ESP_ERR_TIMEOUT) {
          if(!pump()){result=0;goto cleanup;}
          api->delay_ms(UI_LOOP_MS);
        }
      } while(diagnostic_error==ESP_ERR_TIMEOUT);
      if(diagnostic_error==ESP_OK && diagnostic[0])set_stage(diagnostic);
      error=snap.error;goto failed;
    }
    set_stage(snap.state==TOS_USB_UNPLUG?"Waiting for Mac disconnect":"Power / USB enumeration");
    api->ui->set_text(s_status,snap.state==TOS_USB_UNPLUG?"Unplug Mac; attach SDR":"Waiting for USB device");
    for(uint32_t address=1;address<USB_ADDRESS_COUNT;++address) {
      bool present=false;
      for(uint32_t i=0;i<snap.device_count && i<TOS_USB_MAX_DEVICES;++i)
        if(snap.addresses[i]==address)present=true;
      if(!present)examined[address]=false;
    }
    if(snap.state==TOS_USB_READY && snap.device_count) {
      if(snap.max_transfer_bytes<USB_IQ_BYTES || snap.max_jobs<USB_IQ_JOBS){error=ESP_ERR_NOT_SUPPORTED;goto failed;}
      if(!scratch){scratch=api->mem_alloc(USB_IQ_BYTES);if(!scratch){error=ESP_ERR_NO_MEM;goto failed;}}
      if(snap.device_count>TOS_USB_MAX_DEVICES){error=RTL_USB_INVALID_RESPONSE;goto failed;}
      for(uint32_t i=0;i<snap.device_count;++i) {
        uint8_t address=snap.addresses[i];
        if(address==0 || address>=USB_ADDRESS_COUNT){error=RTL_USB_INVALID_RESPONSE;goto failed;}
        if(examined[address])continue;
        examined[address]=true;
        error=open_radio(address,scratch);
        if(error==ESP_ERR_NOT_FOUND){error=ESP_OK;continue;}
        if(error!=ESP_OK)goto failed;
        break;
      }
      if(s_device)break;
      set_stage("No compatible RTL-SDR found");
    }
    api->ui->batch(palette_batch,NULL);api->delay_ms(UI_LOOP_MS);
  }
  rtl_device_t radio={.control=control};radio.context=&radio;
  int init=rtl_device_initialize(&radio);
  if(init){error=init==RTL_DEVICE_UNSUPPORTED?ESP_ERR_NOT_SUPPORTED:(esp_err_t)-init;goto failed;}
  set_stage("Receiving SDR IQ samples");
  api->ui->set_text(s_info,"1.024 MHz / Bias-T OFF");
  api->ui->set_size(s_info,s_width,UI_FOOTER_H);
  api->ui->set_pos(s_status,UI_PAD,UI_STREAM_STATUS_Y);
  set_stage("Allocating FFT / IQ buffers");
  workspace=api->mem_alloc(RTL_FFT_SIZE*2*sizeof(float));
  iq=api->mem_alloc(RTL_FFT_SIZE*4);
  if(!workspace || !iq){error=ESP_ERR_NO_MEM;goto failed;}
  set_stage("Queuing USB IQ transfers");
  uint32_t tickets[USB_IQ_JOBS]={0};
  for(uint32_t i=0;i<USB_IQ_JOBS;++i){error=submit_iq(&tickets[i]);if(error!=ESP_OK)goto failed;}
  uint32_t fill=0,loops=0;bool fresh=false;
  tos_sdr_frame_t frame={0};
  while(pump()) {
    s_stage="Receiving SDR IQ samples";
    /* Collect/requeue in submission order to preserve I/Q byte alignment. */
    uint32_t next=loops%USB_IQ_JOBS;
    tos_usb_result_t completion={0};
    error=api->usb_host->collect(s_session,tickets[next],&completion,scratch,USB_IQ_BYTES);
    if(error==ESP_OK) {
      tickets[next]=0;
      if(completion.error!=ESP_OK){error=completion.error;goto failed;}
      if(completion.status!=TOS_USB_COMPLETED || completion.actual_length>USB_IQ_BYTES){error=ESP_FAIL;goto failed;}
      for(uint32_t i=0;i<completion.actual_length;++i) {
        iq[fill++]=scratch[i];
        if(fill==RTL_FFT_SIZE*2){memcpy(iq+RTL_FFT_SIZE*2,iq,RTL_FFT_SIZE*2);fill=0;fresh=true;}
      }
      error=submit_iq(&tickets[next]);if(error!=ESP_OK)goto failed;
      ++loops;
    } else if(error!=ESP_ERR_TIMEOUT)goto failed;
    if(fresh && loops%UI_REFRESH_LOOPS==0) {
      if(!image) {
        set_stage("Allocating waterfall pixels");
        uint32_t length=UI_IMAGE_HEADER+s_width*s_height*sizeof(uint16_t);
        image=api->mem_alloc(length);if(!image){error=ESP_ERR_NO_MEM;goto failed;}
        memset(image,0,length);image[0]=UI_IMAGE_MAGIC_RGB565&255;image[1]=UI_IMAGE_MAGIC_RGB565>>8;
        image[4]=s_width&255;image[5]=s_width>>8;image[6]=s_height&255;image[7]=s_height>>8;
        s_pixels=(uint16_t *)(image+UI_IMAGE_HEADER);
        set_stage("Creating waterfall image");
        s_image=api->ui->image(TOS_UI_NONE,(width-s_width)/2,UI_GRAPH_Y,image,length);
        if(!s_image){error=ESP_FAIL;goto failed;}
        api->ui->set_text(s_info,"1.024 MHz / Bias-T OFF");
      }
      api->ui->batch(palette_batch,NULL);
      api->ui->set_text(s_status,"FC0013 / relative dBFS");
      api->ui->set_text(s_badge,s_paused?"HOLD":"LIVE");
      if(!s_paused){rtl_fft_compute(iq+RTL_FFT_SIZE*2,workspace,frame.dbfs);draw(&frame,true);}
      fresh=false;
    }
    api->delay_ms(USB_POLL_MS);
  }
  result=0;goto cleanup;
failed:
  if(s_back || api->should_stop()){result=0;goto cleanup;}
  show_error(error);
  /* Stop transfers immediately, keeping the error screen until BACK. */
  if(s_session){while(api->usb_host->stop(s_session)==ESP_ERR_TIMEOUT && !api->should_stop())api->delay_ms(UI_LOOP_MS);s_session=0;}
  while(pump())api->delay_ms(UI_LOOP_MS);
cleanup:
  if(s_session){api->ui->set_text(s_status,"Stopping USB...");while(api->usb_host->stop(s_session)==ESP_ERR_TIMEOUT && !api->should_stop())api->delay_ms(UI_LOOP_MS);}
  api->ui->screen_close();
  if(image)api->mem_free(image);
  if(scratch)api->mem_free(scratch);
  if(iq)api->mem_free(iq);
  if(workspace)api->mem_free(workspace);
  return result;
}
