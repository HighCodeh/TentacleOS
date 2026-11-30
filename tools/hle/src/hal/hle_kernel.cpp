#include "hle/hle_kernel.h"

#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <cstring>
#include <string>
#include <system_error>
#include <pthread.h>
#include <unordered_set>
#include <mutex>
#include <thread>

#include "hle/spi_bridge_channel.h"

extern "C" {
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_lvgl_port.h"
#include "spi_protocol.h"
#include "vfs_config.h"
#include "vfs_core.h"
}

static const char *TAG = "HLE_SHIM";

// ═══════════════════════════════════════════════════════════════════════════════
// Hardware init stubs (their .c files need deep ESP-IDF integration)
// ═══════════════════════════════════════════════════════════════════════════════

extern "C" {

static bool s_vfs_mounted = false;
bool vfs_sdcard_is_mounted(void) { return s_vfs_mounted; }

static std::string sd_host_path(const char *path) {
    return std::string(hle_get_storage_path()) + path;
}

static vfs_fd_t sd_open(const char *path, int flags, int mode) {
    return open(sd_host_path(path).c_str(), flags, mode);
}
static ssize_t sd_read(vfs_fd_t fd, void *buf, size_t size) { return read(fd, buf, size); }
static ssize_t sd_write(vfs_fd_t fd, const void *buf, size_t size) { return write(fd, buf, size); }
static off_t sd_lseek(vfs_fd_t fd, off_t offset, int whence) { return lseek(fd, offset, whence); }
static esp_err_t sd_close(vfs_fd_t fd) { return close(fd) == 0 ? ESP_OK : ESP_FAIL; }
static esp_err_t sd_fsync(vfs_fd_t fd) { return fsync(fd) == 0 ? ESP_OK : ESP_FAIL; }

static void sd_fill_stat(const struct stat &native, const char *name, vfs_stat_t *st) {
    snprintf(st->name, sizeof(st->name), "%s", name);
    st->type = S_ISDIR(native.st_mode) ? VFS_TYPE_DIR : VFS_TYPE_FILE;
    st->size = static_cast<size_t>(native.st_size);
    st->mtime = native.st_mtime;
    st->ctime = native.st_ctime;
    st->is_hidden = false;
    st->is_readonly = false;
}

static esp_err_t sd_stat(const char *path, vfs_stat_t *st) {
    struct stat native;
    if (stat(sd_host_path(path).c_str(), &native) != 0) return ESP_FAIL;
    const char *name = strrchr(path, '/');
    sd_fill_stat(native, name ? name + 1 : path, st);
    return ESP_OK;
}
static esp_err_t sd_fstat(vfs_fd_t fd, vfs_stat_t *st) {
    struct stat native;
    if (fstat(fd, &native) != 0) return ESP_FAIL;
    sd_fill_stat(native, "", st);
    return ESP_OK;
}
static esp_err_t sd_rename(const char *old_path, const char *new_path) {
    return rename(sd_host_path(old_path).c_str(), sd_host_path(new_path).c_str()) == 0 ? ESP_OK
                                                                                     : ESP_FAIL;
}
static esp_err_t sd_unlink(const char *path) {
    return unlink(sd_host_path(path).c_str()) == 0 ? ESP_OK : ESP_FAIL;
}
static esp_err_t sd_truncate(const char *path, off_t length) {
    return truncate(sd_host_path(path).c_str(), length) == 0 ? ESP_OK : ESP_FAIL;
}
static esp_err_t sd_mkdir(const char *path, int mode) {
    return mkdir(sd_host_path(path).c_str(), static_cast<mode_t>(mode)) == 0 ? ESP_OK : ESP_FAIL;
}
static esp_err_t sd_rmdir(const char *path) {
    return rmdir(sd_host_path(path).c_str()) == 0 ? ESP_OK : ESP_FAIL;
}
static vfs_dir_t sd_opendir(const char *path) {
    return reinterpret_cast<vfs_dir_t>(opendir(sd_host_path(path).c_str()));
}
static esp_err_t sd_readdir(vfs_dir_t dir, vfs_stat_t *entry) {
    struct dirent *ent = readdir(reinterpret_cast<DIR *>(dir));
    if (ent == nullptr) return ESP_ERR_NOT_FOUND;
    snprintf(entry->name, sizeof(entry->name), "%.*s", static_cast<int>(sizeof(entry->name) - 1),
             ent->d_name);
    entry->type = ent->d_type == DT_DIR ? VFS_TYPE_DIR : VFS_TYPE_FILE;
    entry->size = 0;
    return ESP_OK;
}
static esp_err_t sd_closedir(vfs_dir_t dir) {
    return closedir(reinterpret_cast<DIR *>(dir)) == 0 ? ESP_OK : ESP_FAIL;
}
static esp_err_t sd_statvfs(vfs_statvfs_t *out) {
    struct statvfs native;
    if (out == nullptr) return ESP_ERR_INVALID_ARG;
    if (statvfs(sd_host_path(VFS_MOUNT_POINT).c_str(), &native) != 0) return ESP_FAIL;
    *out = {};
    out->block_size = static_cast<uint32_t>(native.f_frsize);
    out->total_blocks = static_cast<uint32_t>(native.f_blocks);
    out->free_blocks = static_cast<uint32_t>(native.f_bavail);
    out->total_bytes = static_cast<uint64_t>(native.f_blocks) * native.f_frsize;
    out->free_bytes = static_cast<uint64_t>(native.f_bavail) * native.f_frsize;
    out->used_bytes = out->total_bytes - out->free_bytes;
    return ESP_OK;
}
static bool sd_is_backend_mounted(void) { return s_vfs_mounted; }

static const vfs_backend_ops_t s_sd_ops = {
    .init = nullptr,
    .deinit = nullptr,
    .is_mounted = sd_is_backend_mounted,
    .open = sd_open,
    .read = sd_read,
    .write = sd_write,
    .lseek = sd_lseek,
    .close = sd_close,
    .fsync = sd_fsync,
    .stat = sd_stat,
    .fstat = sd_fstat,
    .rename = sd_rename,
    .unlink = sd_unlink,
    .truncate = sd_truncate,
    .mkdir = sd_mkdir,
    .rmdir = sd_rmdir,
    .opendir = sd_opendir,
    .readdir = sd_readdir,
    .closedir = sd_closedir,
    .statvfs = sd_statvfs,
};

esp_err_t vfs_register_sd_backend(void) {
    const std::filesystem::path dir =
        std::filesystem::path(hle_get_storage_path()) / "sdcard";
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    if (error) {
        ESP_LOGE(TAG, "Failed to create HLE storage path %s: %s", dir.c_str(),
                 error.message().c_str());
        s_vfs_mounted = false;
        return ESP_FAIL;
    }

    if (!s_vfs_mounted) {
        const vfs_backend_config_t config = {
            .type = VFS_BACKEND_SD_FAT,
            .mount_point = VFS_MOUNT_POINT,
            .ops = &s_sd_ops,
            .private_data = nullptr,
        };
        const esp_err_t err = vfs_register_backend(&config);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to register HLE SD backend: %s", esp_err_to_name(err));
            return err;
        }
    }
    s_vfs_mounted = true;
    ESP_LOGI(TAG, "HLE SD card mounted at %s", dir.c_str());
    return ESP_OK;
}
esp_err_t vfs_unregister_sd_backend(void) {
    if (s_vfs_mounted) vfs_unregister_backend(VFS_MOUNT_POINT);
    s_vfs_mounted = false;
    return ESP_OK;
}
esp_err_t vfs_sdcard_init(void) { return vfs_register_sd_backend(); }
esp_err_t vfs_sdcard_deinit(void) { return vfs_unregister_sd_backend(); }
bool vfs_sdcard_try_acquire(void) { return s_vfs_mounted; }
void vfs_sdcard_release(void) {}
const char *vfs_sdcard_fs_type(void) { return s_vfs_mounted ? "HLE" : ""; }
bool vfs_sdcard_get_name(char *out, size_t n) {
    if (out == nullptr || n == 0 || !s_vfs_mounted) return false;
    snprintf(out, n, "HLE");
    return true;
}
esp_err_t vfs_sdcard_benchmark(float *out_read_mbs, float *out_write_mbs) {
    (void)out_read_mbs; (void)out_write_mbs;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t vfs_sdcard_format_with_progress(bool exfat, bool (*cb)(const char *, uint8_t, void *),
                                          void *ctx) {
    (void)exfat; (void)cb; (void)ctx;
    return ESP_ERR_NOT_SUPPORTED;
}
bool sd_is_mounted(void) { return s_vfs_mounted; }

} // extern "C"

// ═══════════════════════════════════════════════════════════════════════════════
// Recursive mutex — FreeRTOS recursive semaphore emulation via pthread
// ═══════════════════════════════════════════════════════════════════════════════

static std::mutex s_rmutex_set_mtx;
static std::unordered_set<pthread_mutex_t *> s_rmutex_set;

static pthread_mutex_t *hle_rmutex_create(void) {
    auto *m = new pthread_mutex_t;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(m, &attr);
    pthread_mutexattr_destroy(&attr);
    {
        std::lock_guard<std::mutex> lock(s_rmutex_set_mtx);
        s_rmutex_set.insert(m);
    }
    return m;
}
static bool hle_rmutex_lock(pthread_mutex_t *m) { return pthread_mutex_lock(m) == 0; }
static bool hle_rmutex_unlock(pthread_mutex_t *m) { return pthread_mutex_unlock(m) == 0; }

extern "C" {

SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) {
    return (SemaphoreHandle_t)hle_rmutex_create();
}
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t m, TickType_t timeout) {
    (void)timeout;
    return hle_rmutex_lock((pthread_mutex_t *)m) ? pdTRUE : pdFALSE;
}
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t m) {
    return hle_rmutex_unlock((pthread_mutex_t *)m) ? pdTRUE : pdFALSE;
}

void uxTaskGetSystemState(void *tasks, uint32_t count, uint32_t *run_time) {
    (void)tasks; (void)count;
    if (run_time) *run_time = 0;
}
UBaseType_t uxTaskGetNumberOfTasks(void) { return 1; }

} // extern "C"

// Override vSemaphoreDelete to handle recursive mutexes as well
extern "C" void _hle_vSemaphoreDelete(void *sem);
void _hle_vSemaphoreDelete(void *sem) {
    if (!sem) return;
    {
        std::lock_guard<std::mutex> lock(s_rmutex_set_mtx);
        auto it = s_rmutex_set.find((pthread_mutex_t *)sem);
        if (it != s_rmutex_set.end()) {
            pthread_mutex_destroy(*it);
            delete *it;
            s_rmutex_set.erase(it);
            return;
        }
    }
    vSemaphoreDelete(sem);
}

// ═══════════════════════════════════════════════════════════════════════════════
// C5 Bridge Worker (simulates C5 co-processor SPI responses)
// ═══════════════════════════════════════════════════════════════════════════════

extern "C" {

#include "ota_version.h"

static std::thread s_bridge_worker;

static void c5_bridge_worker(hle::SPIBridgeChannel *channel) {
    ESP_LOGI(TAG, "C5 bridge worker started");
    while (!channel->is_closed()) {
        uint16_t cmd_id;
        uint8_t payload[256];
        uint8_t payload_len;
        if (!channel->slave_wait_command(cmd_id, payload, payload_len)) {
            break;
        }

        switch (cmd_id) {
        case SPI_ID_SYSTEM_PING:
            channel->slave_send_response(cmd_id, SPI_STATUS_OK, nullptr, 0);
            break;
        case SPI_ID_SYSTEM_STATUS: {
            uint8_t status[] = {1, 0, 1, 0};
            channel->slave_send_response(cmd_id, SPI_STATUS_OK, status, sizeof(status));
            break;
        }
        case SPI_ID_SYSTEM_VERSION:
            channel->slave_send_response(cmd_id, SPI_STATUS_OK,
                                         reinterpret_cast<const uint8_t *>(FIRMWARE_VERSION),
                                         static_cast<uint8_t>(strlen(FIRMWARE_VERSION)));
            break;
        default:
            channel->slave_send_response(cmd_id, SPI_STATUS_UNSUPPORTED, nullptr, 0);
            break;
        }
        channel->slave_notify_irq();
    }
    ESP_LOGI(TAG, "C5 bridge worker exiting");
}

} // extern "C"

// ═══════════════════════════════════════════════════════════════════════════════
// Public API: boots the REAL firmware kernel + UI
// ═══════════════════════════════════════════════════════════════════════════════

extern "C" {

extern void kernel_init(void);

static constexpr uint32_t HLE_MAIN_TASK_STACK_SIZE = 32 * 1024;
static constexpr UBaseType_t HLE_MAIN_TASK_PRIORITY = 1;

static void hle_app_main_task(void *arg) {
    (void)arg;
    ESP_LOGI("MAIN", "Booting TentacleOS firmware...");
    kernel_init();
    ESP_LOGI("MAIN", "Firmware booted");
    vTaskDelete(nullptr);
}

void hle_kernel_init(void) {
    auto *channel = hle_get_bridge_channel();
    if (channel != nullptr && !s_bridge_worker.joinable()) {
        s_bridge_worker = std::thread(c5_bridge_worker, channel);
        ESP_LOGI(TAG, "Bridge worker started");
    } else if (channel == nullptr) {
        ESP_LOGI(TAG, "No bridge channel, worker not started");
    } else {
        ESP_LOGW(TAG, "Bridge worker already running");
    }

    if (xTaskCreatePinnedToCore(hle_app_main_task, "main", HLE_MAIN_TASK_STACK_SIZE, nullptr,
                                HLE_MAIN_TASK_PRIORITY, nullptr, 0) != pdPASS) {
        ESP_LOGE(TAG, "Failed to start firmware main task");
    }
}

void hle_kernel_shutdown(void) {
    lvgl_port_deinit();
    auto *channel = hle_get_bridge_channel();
    if (channel != nullptr) {
        channel->close();
    }
    if (s_bridge_worker.joinable()) {
        s_bridge_worker.join();
    }
    hle_set_bridge_channel(nullptr);
}

} // extern "C"
