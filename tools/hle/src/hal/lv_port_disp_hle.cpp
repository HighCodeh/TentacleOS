extern "C" {
#include "esp_lcd_panel_ops.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
}

#include "hle/hle_display.h"
#include <lvgl.h>
#include <display/lv_display_private.h>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

static const char *TAG = "LV_PORT_DISP";

#ifndef HLE_ASSETS_DIR
#define HLE_ASSETS_DIR "/tmp/hle_assets"
#endif


static lv_display_t *s_disp = nullptr;
static bool s_fs_registered = false;

static std::string hle_fs_translate_path(const char *path) {
    if (path == nullptr) {
        return {};
    }

    std::string relative(path);
    if (relative.rfind("assets/", 0) == 0) {
        relative.erase(0, sizeof("assets/") - 1);
    }

    return std::string(HLE_ASSETS_DIR) + "/" + relative;
}

static void *fs_open_cb(lv_fs_drv_t *drv, const char *path, lv_fs_mode_t mode) {
    (void)drv;
    const char *fopen_mode = (mode == LV_FS_MODE_WR) ? "wb" : ((mode & LV_FS_MODE_WR) ? "w+b" : "rb");
    const std::string translated = hle_fs_translate_path(path);
    return fopen(translated.c_str(), fopen_mode);
}

static lv_fs_res_t fs_close_cb(lv_fs_drv_t *drv, void *file_p) {
    (void)drv;
    return fclose(static_cast<FILE *>(file_p)) == 0 ? LV_FS_RES_OK : LV_FS_RES_UNKNOWN;
}

static lv_fs_res_t fs_read_cb(lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br) {
    (void)drv;
    const size_t read = fread(buf, 1, btr, static_cast<FILE *>(file_p));
    if (br != nullptr) {
        *br = static_cast<uint32_t>(read);
    }
    return (read < btr && ferror(static_cast<FILE *>(file_p))) ? LV_FS_RES_UNKNOWN : LV_FS_RES_OK;
}

static lv_fs_res_t fs_seek_cb(lv_fs_drv_t *drv, void *file_p, uint32_t pos, lv_fs_whence_t whence) {
    (void)drv;
    int origin = SEEK_SET;
    if (whence == LV_FS_SEEK_CUR) origin = SEEK_CUR;
    else if (whence == LV_FS_SEEK_END) origin = SEEK_END;
    return fseek(static_cast<FILE *>(file_p), static_cast<long>(pos), origin) == 0 ? LV_FS_RES_OK : LV_FS_RES_UNKNOWN;
}

static lv_fs_res_t fs_tell_cb(lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p) {
    (void)drv;
    const long pos = ftell(static_cast<FILE *>(file_p));
    if (pos < 0 || pos_p == nullptr) {
        return LV_FS_RES_UNKNOWN;
    }
    *pos_p = static_cast<uint32_t>(pos);
    return LV_FS_RES_OK;
}

static void hle_lv_fs_register(void) {
    if (s_fs_registered) {
        return;
    }

    static lv_fs_drv_t s_fs_drv;
    lv_fs_drv_init(&s_fs_drv);
    s_fs_drv.letter = 'A';
    s_fs_drv.open_cb = fs_open_cb;
    s_fs_drv.close_cb = fs_close_cb;
    s_fs_drv.read_cb = fs_read_cb;
    s_fs_drv.seek_cb = fs_seek_cb;
    s_fs_drv.tell_cb = fs_tell_cb;
    lv_fs_drv_register(&s_fs_drv);
    s_fs_registered = true;
}

extern "C" {

static constexpr int LVGL_PORT_DEFAULT_MAX_SLEEP_MS = 500;
static constexpr int LVGL_PORT_DEFAULT_TIMER_PERIOD_MS = 5;

static std::recursive_timed_mutex s_lvgl_mutex;
static std::atomic<bool> s_lvgl_task_running{false};
static std::thread s_lvgl_task;
static int s_lvgl_task_max_sleep_ms = LVGL_PORT_DEFAULT_MAX_SLEEP_MS;
static int s_lvgl_timer_period_ms = LVGL_PORT_DEFAULT_TIMER_PERIOD_MS;

static void lvgl_port_task(void) {
    while (s_lvgl_task_running.load()) {
        uint32_t sleep_ms = static_cast<uint32_t>(s_lvgl_task_max_sleep_ms);
        if (lvgl_port_lock(0)) {
            sleep_ms = lv_timer_handler();
            lvgl_port_unlock();
        }
        if (sleep_ms > static_cast<uint32_t>(s_lvgl_task_max_sleep_ms)) {
            sleep_ms = static_cast<uint32_t>(s_lvgl_task_max_sleep_ms);
        }
        if (sleep_ms < static_cast<uint32_t>(s_lvgl_timer_period_ms)) {
            sleep_ms = static_cast<uint32_t>(s_lvgl_timer_period_ms);
        }
        vTaskDelay(pdMS_TO_TICKS(sleep_ms));
    }
}

static void lvgl_port_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    auto *panel = static_cast<esp_lcd_panel_handle_t>(lv_display_get_user_data(disp));
    const int32_t width = lv_area_get_width(area);
    const int32_t height = lv_area_get_height(area);
    const uint32_t stride = lv_draw_buf_width_to_stride(width, lv_display_get_color_format(disp));
    const size_t row_bytes = static_cast<size_t>(width) * sizeof(uint16_t);
    const uint8_t *pixels = px_map;
    std::vector<uint8_t> packed;
    if (stride != row_bytes) {
        packed.resize(row_bytes * static_cast<size_t>(height));
        for (int32_t row = 0; row < height; ++row) {
            memcpy(packed.data() + row * row_bytes, px_map + row * stride, row_bytes);
        }
        pixels = packed.data();
    }
    esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, pixels);
    if (disp->flush_wait_cb == nullptr) {
        lv_display_flush_ready(disp);
    }
}

esp_err_t lvgl_port_init(const lvgl_port_cfg_t *cfg) {
    if (cfg == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_lvgl_task_running.exchange(true)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (cfg->task_max_sleep_ms > 0) {
        s_lvgl_task_max_sleep_ms = cfg->task_max_sleep_ms;
    }
    if (cfg->timer_period_ms > 0) {
        s_lvgl_timer_period_ms = cfg->timer_period_ms;
    }
    hle_lv_fs_register();
    s_lvgl_task = std::thread(lvgl_port_task);
    return ESP_OK;
}

esp_err_t lvgl_port_deinit(void) {
    s_lvgl_task_running = false;
    if (s_lvgl_task.joinable()) {
        s_lvgl_task.join();
    }
    return ESP_OK;
}

bool lvgl_port_lock(uint32_t timeout_ms) {
    if (timeout_ms == 0) {
        s_lvgl_mutex.lock();
        return true;
    }
    return s_lvgl_mutex.try_lock_for(std::chrono::milliseconds(timeout_ms));
}

void lvgl_port_unlock(void) { s_lvgl_mutex.unlock(); }

lv_display_t *lvgl_port_add_disp(const lvgl_port_display_cfg_t *disp_cfg) {
    if (disp_cfg == nullptr || disp_cfg->panel_handle == nullptr || disp_cfg->buffer_size == 0) {
        return nullptr;
    }
    lv_display_t *disp = lv_display_create(static_cast<int32_t>(disp_cfg->hres),
                                           static_cast<int32_t>(disp_cfg->vres));
    if (disp == nullptr) {
        return nullptr;
    }
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_user_data(disp, disp_cfg->panel_handle);
    lv_display_set_flush_cb(disp, lvgl_port_flush_cb);

    const uint32_t buf_size = disp_cfg->buffer_size * sizeof(uint16_t);
    void *buf1 = malloc(buf_size);
    void *buf2 = disp_cfg->double_buffer ? malloc(buf_size) : nullptr;
    if (buf1 == nullptr || (disp_cfg->double_buffer && buf2 == nullptr)) {
        free(buf1);
        free(buf2);
        lv_display_delete(disp);
        return nullptr;
    }
    lv_display_set_buffers(disp, buf1, buf2, buf_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    s_disp = disp;
    ESP_LOGI(TAG, "HLE display initialized (%" PRIu32 "x%" PRIu32 ")", disp_cfg->hres, disp_cfg->vres);
    return disp;
}

esp_err_t lvgl_port_remove_disp(lv_display_t *disp) {
    if (disp == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (disp == s_disp) {
        s_disp = nullptr;
    }
    lv_display_delete(disp);
    return ESP_OK;
}

} // extern "C"
