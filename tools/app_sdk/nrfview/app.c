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

#define WIDTH 240
#define HEIGHT 320
#define CHANNELS 84U
#define WINDOW 8U
#define WATER_ROWS 36U
#define FOCUS_POINTS 56U
#define PACKETS 8U
#define PAYLOAD_MAX 32U
#define ADDRESS_BYTES 5U
#define SPI_HZ 1000000U
#define CE_PIN 7U
#define CS_PIN 9U
#define ABI_MINOR 24U
#define REG_CONFIG 0x00U
#define REG_EN_AA 0x01U
#define REG_EN_RXADDR 0x02U
#define REG_AW 0x03U
#define REG_RETR 0x04U
#define REG_CHANNEL 0x05U
#define REG_SETUP 0x06U
#define REG_STATUS 0x07U
#define REG_RPD 0x09U
#define REG_ADDRESS 0x0AU
#define REG_PAYLOAD 0x11U
#define REG_FIFO 0x17U
#define REG_DYNPD 0x1CU
#define REG_FEATURE 0x1DU
#define CMD_WRITE 0x20U
#define CMD_PAYLOAD 0x61U
#define CMD_FLUSH_TX 0xE1U
#define CMD_FLUSH_RX 0xE2U
#define CONFIG_OFF 0x0CU
#define CONFIG_RX 0x0FU
#define STATUS_CLEAR 0x70U
#define RATE_PLUS_TEST 0x20U
#define STARTUP_MS 100U
#define POWER_UP_MS 5U
#define IDLE_MS 10U
#define FRAME_MS 50U
#define HEARTBEAT_SAMPLES 128U
#define SETTINGS_COUNT 8U
#define ASCII_FIRST 32U
#define ASCII_LAST 126U
#define PERCENT 100U
#define COLOR_BLACK 0x000000U
#define COLOR_WHITE 0xF6F2FFU
#define COLOR_DIM 0xA5A0B5U
#define COLOR_PURPLE 0xBC8CFFU
#define COLOR_PANEL 0x120B22U
#define COLOR_GRID 0x271A3BU
#define COLOR_CYAN 0x4DE4E5U
#define COLOR_AMBER 0xFFC45EU
#define COLOR_RED 0xFF567DU

typedef enum { VIEW_BAND, VIEW_CHANNEL, VIEW_PACKETS, VIEW_COUNT } nrfview_view_t;
typedef struct { int x, y, w, h; } nrfview_rect_t;
typedef struct {
  uint8_t latest[CHANNELS], latest_valid[CHANNELS], history[WINDOW][CHANNELS], sum[CHANNELS], peak[CHANNELS];
  uint8_t water[WATER_ROWS][CHANNELS], focus[FOCUS_POINTS], payload[PACKETS][PAYLOAD_MAX];
  uint8_t history_head, history_count, water_head, water_count, scan_index;
  uint8_t focus_head, focus_count, focus_hits, focus_samples, packet_head, packet_count;
  uint32_t sweeps, samples, packets;
} nrfview_data_t;

static const tos_api_t *s_api;
static nrfview_data_t *s_data;
static uint16_t *s_frame, *s_previous;
static bool s_previous_valid;
static uint32_t s_frames;
static uint32_t s_session, s_since_frame, s_commands;
static bool s_ready, s_paused, s_settings, s_edit_address, s_dirty, s_exit;
static bool s_landscape = true, s_ce_known, s_ce_high;
static uint8_t s_marker = 76, s_rate, s_dwell, s_payload = 1, s_setting, s_nibble, s_packet_offset;
static uint8_t s_address[ADDRESS_BYTES] = {'H','B','O','Y','1'}, s_edit[ADDRESS_BYTES];
static nrfview_view_t s_view;
static esp_err_t s_error;
static uint8_t s_bad_register, s_expected, s_actual;
static const uint8_t RATES[] = {0x00, 0x20, 0x08};
static const char *const RATE_NAMES[] = {"1 Mbps", "250 kbps", "2 Mbps"};
static const uint8_t DWELLS[] = {2, 4, 8, 16};
static const uint8_t PAYLOADS[] = {8, 16, 32};
static const char HEX[] = "0123456789ABCDEF";

void *memcpy(void *dst, const void *src, size_t n) {
  volatile uint8_t *d = dst; const volatile uint8_t *s = src;
  for (size_t i = 0; i < n; i++) d[i] = s[i];
  return dst;
}
void *memset(void *dst, int value, size_t n) {
  volatile uint8_t *d = dst;
  for (size_t i = 0; i < n; i++) d[i] = (uint8_t)value;
  return dst;
}

static bool equal(const char *a, const char *b) {
  while (*a && *a == *b) { a++; b++; }
  return *a == *b;
}
static char *text_add(char *out, const char *src) {
  while (*src) *out++ = *src++;
  *out = 0; return out;
}
static char *number_add(char *out, uint32_t value) {
  char digits[10]; unsigned count = 0;
  do { digits[count++] = '0' + value % 10; value /= 10; } while (value);
  while (count) *out++ = digits[--count];
  *out = 0; return out;
}
static void address_text(char *out, const uint8_t *address) {
  for (unsigned i = 0; i < ADDRESS_BYTES; i++) {
    *out++ = HEX[address[i] >> 4]; *out++ = HEX[address[i] & 15];
    if (i + 1 < ADDRESS_BYTES) *out++ = ':';
  }
  *out = 0;
}

static esp_err_t command(uint8_t cmd, const uint8_t *data, uint8_t *out, size_t n) {
  uint8_t tx[PAYLOAD_MAX + 1], rx[PAYLOAD_MAX + 1];
  if (n > PAYLOAD_MAX) return ESP_ERR_INVALID_SIZE;
  tx[0] = cmd;
  for (size_t i = 0; i < n; i++) tx[i + 1] = data ? data[i] : 0xFF;
  esp_err_t error = s_api->header->spi_transfer(s_session, tx, rx, n + 1);
  if (error == ESP_OK && (rx[0] & 0x80)) error = ESP_ERR_NOT_FOUND;
  if (error == ESP_OK && out) memcpy(out, rx + 1, n);
  return error;
}
static esp_err_t read_reg(uint8_t reg, uint8_t *out) { return command(reg, NULL, out, 1); }
static esp_err_t write_reg(uint8_t reg, uint8_t value) { return command(CMD_WRITE | reg, &value, NULL, 1); }
static esp_err_t ce(bool high) {
  if (s_ce_known && s_ce_high == high) return ESP_OK;
  esp_err_t error = s_api->header->gpio_write(s_session, CE_PIN, high);
  if (error == ESP_OK) { s_ce_known = true; s_ce_high = high; }
  else s_ce_known = false;
  return error;
}
static esp_err_t verify(uint8_t reg, uint8_t expected) {
  uint8_t actual = 0;
  esp_err_t error = read_reg(reg, &actual);
  if (error == ESP_OK && actual != expected) error = ESP_ERR_NOT_FOUND;
  if (error != ESP_OK) { s_bad_register = reg; s_expected = expected; s_actual = actual; }
  return error;
}
static esp_err_t checked(uint8_t reg, uint8_t value) {
  esp_err_t error = write_reg(reg, value);
  return error == ESP_OK ? verify(reg, value) : error;
}
static void fail(esp_err_t error) {
  s_error = error; s_ready = false; s_dirty = true; s_settings = s_edit_address = false;
  if (s_session) {
    ce(false); write_reg(REG_CONFIG, CONFIG_OFF);
    esp_err_t closed = s_api->header->close(s_session);
    if (closed == ESP_OK) { s_session = 0; s_ce_known = false; }
    else s_api->log(TOS_LOG_ERROR,"NRFView","NRFVIEW release failed=%d\n",closed);
  }
  s_api->log(TOS_LOG_ERROR, "NRFView", "NRFVIEW error=%d reg=%02X expected=%02X actual=%02X\n",
             error, s_bad_register, s_expected, s_actual);
  s_api->led_set(70, 0, 10);
}
static esp_err_t configure(void) {
  esp_err_t error = ce(false);
  const uint8_t settings[][2] = {{REG_CONFIG,CONFIG_RX},{REG_EN_AA,0},
    {REG_EN_RXADDR,s_view == VIEW_PACKETS ? 1 : 0},{REG_SETUP,RATES[s_rate]},
    {REG_CHANNEL,s_marker},{REG_PAYLOAD,PAYLOADS[s_payload]}};
  for (size_t i = 0; error == ESP_OK && i < sizeof(settings) / sizeof(settings[0]); i++)
    error = checked(settings[i][0], settings[i][1]);
  if (error == ESP_OK) error = command(CMD_WRITE | REG_ADDRESS, s_address, NULL, ADDRESS_BYTES);
  uint8_t readback[ADDRESS_BYTES];
  if (error == ESP_OK) error = command(REG_ADDRESS, NULL, readback, ADDRESS_BYTES);
  if (error == ESP_OK) for (unsigned i = 0; i < ADDRESS_BYTES; i++)
    if (readback[i] != s_address[i]) error = ESP_ERR_NOT_FOUND;
  if (error == ESP_OK) error = command(CMD_FLUSH_RX, NULL, NULL, 0);
  if (error == ESP_OK) error = write_reg(REG_STATUS, STATUS_CLEAR);
  if (error == ESP_OK) s_api->delay_ms(POWER_UP_MS);
  if (error == ESP_OK && s_view == VIEW_PACKETS && !s_paused && !s_settings) error = ce(true);
  return error;
}
static esp_err_t initialize(void) {
  s_error = ESP_OK; s_bad_register = s_expected = s_actual = 0; s_ce_known = false;
  const tos_header_spi_config_t cfg = {.clock_hz=SPI_HZ,.cs_pin=CS_PIN,.control_pin=CE_PIN,.mode=0};
  esp_err_t error = s_session ? ESP_OK : s_api->header->spi_open(&cfg, &s_session);
  if (error == ESP_OK) error = ce(false);
  if (error == ESP_OK) s_api->delay_ms(STARTUP_MS);
  if (error == ESP_OK) error = checked(REG_CONFIG,CONFIG_OFF);
  if (error == ESP_OK) error = checked(REG_SETUP,RATE_PLUS_TEST);
  const uint8_t settings[][2] = {{REG_AW,3},{REG_RETR,0},{REG_DYNPD,0},{REG_FEATURE,0}};
  for (size_t i = 0; error == ESP_OK && i < sizeof(settings) / sizeof(settings[0]); i++)
    error = checked(settings[i][0],settings[i][1]);
  if (error == ESP_OK) error = command(CMD_FLUSH_TX,NULL,NULL,0);
  if (error == ESP_OK) error = configure();
  s_ready = error == ESP_OK;
  if (s_ready) {
    s_api->led_set(28,0,55);
    s_api->log(TOS_LOG_INFO,"NRFView","NRFVIEW ready SPI=1000000 CE=24 CSN=25 RX_ONLY ACK=OFF\n");
  }
  return error;
}
static void clear_data(void) {
  memset(s_data,0,sizeof(*s_data)); s_packet_offset = 0; s_since_frame = 0; s_dirty = true;
}
static unsigned observations(unsigned ch) {
  return s_data->history_count + (s_data->latest_valid[ch] && s_data->history_count < WINDOW ? 1U : 0U);
}
static unsigned hits(unsigned ch) {
  unsigned value=s_data->sum[ch];
  if(s_data->latest_valid[ch]) {
    if(s_data->history_count==WINDOW)value-=s_data->history[s_data->history_head][ch];
    value+=s_data->latest[ch];
  }
  return value;
}
static unsigned activity(unsigned ch) {
  unsigned count=observations(ch);
  return count ? PERCENT * hits(ch) / count : 0;
}
static void finish_sweep(void) {
  unsigned row = s_data->history_head;
  for (unsigned ch = 0; ch < CHANNELS; ch++) {
    s_data->sum[ch] -= s_data->history[row][ch];
    s_data->history[row][ch] = s_data->latest[ch];
    s_data->sum[ch] += s_data->latest[ch];
    s_data->latest_valid[ch] = 0;
  }
  if (s_data->history_count < WINDOW) s_data->history_count++;
  s_data->history_head = (row + 1) % WINDOW;
  for (unsigned ch = 0; ch < CHANNELS; ch++) {
    unsigned value = activity(ch);
    s_data->water[s_data->water_head][ch] = value;
    if (value > s_data->peak[ch]) s_data->peak[ch] = value;
  }
  s_data->water_head = (s_data->water_head + 1) % WATER_ROWS;
  if (s_data->water_count < WATER_ROWS) s_data->water_count++;
  s_data->sweeps++; s_dirty = true;
}
static esp_err_t sample(void) {
  uint8_t ch = s_view == VIEW_BAND ? (s_data->sweeps & 1 ? CHANNELS - 1 - s_data->scan_index : s_data->scan_index) : s_marker;
  esp_err_t error = ce(false);
  if (error == ESP_OK) error = write_reg(REG_CHANNEL,ch);
  if (error == ESP_OK) error = ce(true);
  if (error != ESP_OK) return error;
  s_api->delay_ms(DWELLS[s_dwell]);
  s_since_frame += DWELLS[s_dwell];
  error = ce(false);
  uint8_t rpd = 0;
  if (error == ESP_OK) error = read_reg(REG_RPD,&rpd);
  if (error == ESP_OK && rpd > 1) error = ESP_ERR_NOT_FOUND;
  if (error != ESP_OK) return error;
  s_data->samples++;
  if (s_view == VIEW_BAND) {
    s_data->latest[ch] = rpd; s_data->latest_valid[ch] = 1;
    if (s_since_frame >= FRAME_MS) s_dirty = true;
    if (++s_data->scan_index == CHANNELS) { s_data->scan_index = 0; finish_sweep(); }
  } else {
    s_data->focus_hits += rpd;
    if (++s_data->focus_samples == WINDOW) {
      s_data->focus[s_data->focus_head] = PERCENT * s_data->focus_hits / WINDOW;
      s_data->focus_head = (s_data->focus_head + 1) % FOCUS_POINTS;
      if (s_data->focus_count < FOCUS_POINTS) s_data->focus_count++;
      s_data->focus_samples = s_data->focus_hits = 0;
      if (s_since_frame >= FRAME_MS) s_dirty = true;
    }
  }
  if (s_data->samples % HEARTBEAT_SAMPLES == 0) {
    error = verify(REG_CONFIG,CONFIG_RX);
    if (error == ESP_OK) error = verify(REG_EN_AA,0);
    if (error == ESP_OK) error = verify(REG_SETUP,RATES[s_rate]);
  }
  return error;
}
static esp_err_t receive(void) {
  uint8_t fifo = 0;
  esp_err_t error = read_reg(REG_FIFO,&fifo);
  if (error != ESP_OK || (fifo & 1)) return error;
  error = verify(REG_CONFIG,CONFIG_RX);
  if (error != ESP_OK) return error;
  error = command(CMD_PAYLOAD,NULL,s_data->payload[s_data->packet_head],PAYLOADS[s_payload]);
  if (error == ESP_OK) error = write_reg(REG_STATUS,STATUS_CLEAR);
  if (error != ESP_OK) return error;
  s_data->packet_head = (s_data->packet_head + 1) % PACKETS;
  if (s_data->packet_count < PACKETS) s_data->packet_count++;
  s_data->packets++; s_packet_offset = 0; s_dirty = true;
  return ESP_OK;
}

#include "view.h"

static void export_data(void) {
  s_api->log(TOS_LOG_INFO,"NRFView","NRFVIEW CSV_BEGIN rate=%u dwell_ms=%u sweeps=%lu window=%u\n",
             s_rate,DWELLS[s_dwell],(unsigned long)s_data->sweeps,s_data->history_count);
  s_api->log(TOS_LOG_INFO,"NRFView","mhz,activity_pct,peak_pct,hits,observations\n");
  for (unsigned ch = 0; ch < CHANNELS && !s_api->should_stop() && !s_api->resource_lost(); ch++) {
    s_api->log(TOS_LOG_INFO,"NRFView","%u,%u,%u,%u,%u\n",2400+ch,activity(ch),s_data->peak[ch],hits(ch),observations(ch));
    if (ch % WINDOW == 0) s_api->yield();
  }
  s_api->log(TOS_LOG_INFO,"NRFView","NRFVIEW CSV_END\n");
}
static void status(void) {
  s_api->log(TOS_LOG_INFO,"NRFView","NRFVIEW status ready=%u paused=%u settings=%u view=%u channel=%u rate=%u dwell_ms=%u sweeps=%lu samples=%lu packets=%lu error=%d landscape=%u frames=%lu\n",
    s_ready,s_paused,s_settings,s_view,s_marker,s_rate,DWELLS[s_dwell],(unsigned long)s_data->sweeps,
    (unsigned long)s_data->samples,(unsigned long)s_data->packets,s_error,s_landscape,(unsigned long)s_frames);
}
static void export_frame(void) {
  s_api->log(TOS_LOG_INFO,"NRFView","NRFVIEW FRAME_BEGIN 240 320 RGB565_RLE_HEX\n");
  for (unsigned y = 0; y < HEIGHT && !s_api->should_stop() && !s_api->resource_lost(); y++) {
    char row[WIDTH * 6 + 1], *out = row;
    for (unsigned x = 0; x < WIDTH;) {
      uint16_t color = s_frame[y * WIDTH + x]; unsigned count = 1;
      while (x + count < WIDTH && count < 255 && s_frame[y * WIDTH + x + count] == color) count++;
      *out++ = HEX[count >> 4]; *out++ = HEX[count & 15];
      for (int shift = 12; shift >= 0; shift -= 4) *out++ = HEX[(color >> shift) & 15];
      x += count;
    }
    *out = 0; s_api->log(TOS_LOG_INFO,"NRFView","ROW %u %s\n",y,row);
    s_api->yield();
  }
  s_api->log(TOS_LOG_INFO,"NRFView","NRFVIEW FRAME_END\n");
}
static int console(int argc, char **argv) {
  uint32_t request = 0;
  if (argc == 1 || (argc == 2 && equal(argv[1],"status"))) request = 1;
  else if (argc == 2 && equal(argv[1],"export")) request = 2;
  else if (argc == 2 && equal(argv[1],"frame")) request = 4;
  else return 1;
  __atomic_fetch_or(&s_commands,request,__ATOMIC_RELAXED); return 0;
}
static void apply(void) {
  if (s_ready) { esp_err_t error = configure(); if (error != ESP_OK) fail(error); }
  s_dirty = true;
}
static void change_marker(int step) {
  int value = (int)s_marker + step;
  if (value < 0 || value >= (int)CHANNELS) return;
  s_marker = value;
  if (s_view == VIEW_CHANNEL) {
    s_data->focus_count = s_data->focus_head = s_data->focus_hits = s_data->focus_samples = 0;
    apply();
  }
  s_dirty = true;
}
static void input(const tos_ui_event_t *event) {
  bool press = event->action == TOS_KEY_PRESS;
  if (!press && event->action != TOS_KEY_REPEAT) return;
  uint8_t key = event->key;
  if (s_landscape) {
    if (key == TOS_KEY_UP) key = TOS_KEY_LEFT;
    else if (key == TOS_KEY_RIGHT) key = TOS_KEY_UP;
    else if (key == TOS_KEY_DOWN) key = TOS_KEY_RIGHT;
    else if (key == TOS_KEY_LEFT) key = TOS_KEY_DOWN;
  }
  if (s_edit_address) {
    if (key == TOS_KEY_LEFT && s_nibble) s_nibble--;
    if (key == TOS_KEY_RIGHT && s_nibble + 1U < ADDRESS_BYTES * 2) s_nibble++;
    if (key == TOS_KEY_UP || key == TOS_KEY_DOWN) {
      unsigned byte = s_nibble / 2, shift = (s_nibble % 2) ? 0 : 4;
      uint8_t value = ((s_edit[byte] >> shift) + (key == TOS_KEY_UP ? 1 : 15)) & 15;
      s_edit[byte] = (s_edit[byte] & ~(15U << shift)) | (value << shift);
    }
    if (press && key == TOS_KEY_OK) { memcpy(s_address,s_edit,sizeof(s_address)); clear_data(); s_edit_address = false; }
    if (press && key == TOS_KEY_BACK) s_edit_address = false;
  } else if (s_settings) {
    if (key == TOS_KEY_UP && s_setting) s_setting--;
    if (key == TOS_KEY_DOWN && s_setting + 1U < SETTINGS_COUNT) s_setting++;
    if (press && key == TOS_KEY_BACK) { s_settings = false; apply(); }
    int step = key == TOS_KEY_LEFT ? -1 : key == TOS_KEY_RIGHT || (press && key == TOS_KEY_OK) ? 1 : 0;
    if (step) {
      if (s_setting == 0) { s_rate = (s_rate + 3 + step) % 3; clear_data(); }
      if (s_setting == 1) { s_dwell = (s_dwell + 4 + step) % 4; clear_data(); }
      if (s_setting == 7) s_landscape = !s_landscape;
      if (s_setting == 2) { s_payload = (s_payload + 3 + step) % 3; clear_data(); }
      if (s_setting == 3) { change_marker(step); clear_data(); }
      if (press && key == TOS_KEY_OK && s_setting == 4) { memcpy(s_edit,s_address,sizeof(s_edit));s_nibble=0;s_edit_address=true; }
      if (press && key == TOS_KEY_OK && s_setting == 5) clear_data();
      if (press && key == TOS_KEY_OK && s_setting == 6) export_data();
    }
  } else if (press && key == TOS_KEY_BACK) s_exit = true;
  else if (!s_ready) {
    if (press && key == TOS_KEY_OK) { esp_err_t error=initialize(); if(error!=ESP_OK)fail(error); }
  } else {
    if (press && key == TOS_KEY_UP) {
      s_view = (s_view + 1) % VIEW_COUNT;
      s_data->scan_index = 0;
      memset(s_data->latest_valid,0,sizeof(s_data->latest_valid));
      s_data->focus_count = s_data->focus_head = s_data->focus_samples = s_data->focus_hits = 0;
      apply();
    }
    if (press && key == TOS_KEY_DOWN) { s_settings=true;s_setting=0;ce(false); }
    if (press && key == TOS_KEY_OK) { s_paused=!s_paused; apply(); }
    if (key == TOS_KEY_LEFT || key == TOS_KEY_RIGHT) {
      if (s_view != VIEW_PACKETS) change_marker(key == TOS_KEY_LEFT ? -1 : 1);
      else if (key == TOS_KEY_LEFT && s_packet_offset + 1 < s_data->packet_count) s_packet_offset++;
      else if (key == TOS_KEY_RIGHT && s_packet_offset) s_packet_offset--;
    }
  }
  s_dirty = true;
}
int app_main(const tos_api_t *api, int argc, char **argv) {
  (void)argc; (void)argv;
  if (!api || api->abi_major != TOS_ABI_VERSION_MAJOR || api->abi_minor < ABI_MINOR || !api->header || !api->ui) return 1;
  s_api=api; int result=1; bool canvas=false, registered=false;
  s_data=api->mem_alloc(sizeof(*s_data)); s_frame=api->mem_alloc(WIDTH*HEIGHT*sizeof(*s_frame));
  s_previous=api->mem_alloc(WIDTH*HEIGHT*sizeof(*s_previous)); s_previous_valid=false;s_frames=0;
  if (!s_data || !s_frame || !s_previous) goto cleanup;
  clear_data();
  int32_t width=0,height=0;
  if (api->ui->canvas_begin(&width,&height)!=ESP_OK) goto cleanup;
  canvas=true;
  if(width!=WIDTH || height!=HEIGHT) goto cleanup;
  if(api->console_register("nrfview","NRFView: status | export | frame",console)!=ESP_OK)goto cleanup;
  registered=true;
  esp_err_t error=initialize(); if(error!=ESP_OK)fail(error);
  s_dirty=true;
  while(!s_exit && !api->should_stop() && !api->resource_lost()) {
    tos_ui_event_t event;
    while(api->ui->poll_event(&event)) input(&event);
    if(s_exit || api->should_stop() || api->resource_lost())break;
    uint32_t requests=__atomic_exchange_n(&s_commands,0,__ATOMIC_RELAXED);
    if(requests&1)status();
    if(requests&2)export_data();
    if(requests&4)export_frame();
    if(api->should_stop() || api->resource_lost())break;
    if(s_ready && !s_paused && !s_settings) {
      error=s_view==VIEW_PACKETS ? receive() : sample();
      if(error!=ESP_OK) {
        if(api->should_stop() || api->resource_lost())break;
        fail(error);
      }
    }
    if(s_dirty) {
      render();
      error=present();
      if(error!=ESP_OK)goto cleanup;
      s_dirty=false;s_since_frame=0;
    }
    if(s_paused || s_settings || !s_ready || s_view==VIEW_PACKETS)api->delay_ms(IDLE_MS);
    /* The RX dwell already yields every sample; no extra scheduler tick. */
  }
  result=0;
cleanup:
  if(registered)api->console_unregister("nrfview");
  if(s_session) {
    esp_err_t off=ce(false), power=write_reg(REG_CONFIG,CONFIG_OFF), closed=api->header->close(s_session);
    api->log(TOS_LOG_INFO,"NRFView","NRFVIEW STOP ce=%d power=%d close=%d\n",off,power,closed);
    if(closed!=ESP_OK || (!api->should_stop() && !api->resource_lost() && (off!=ESP_OK || power!=ESP_OK)))result=1;
  }
  api->led_set(0,0,0);
  if(canvas)api->ui->canvas_end();
  if(s_previous)api->mem_free(s_previous);
  if(s_frame)api->mem_free(s_frame);
  if(s_data)api->mem_free(s_data);
  return result;
}
