<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

# P4

The **Storage API** provides a unified, backend-agnostic interface for file system operations in the Highboy project. It abstracts the underlying storage mechanism (LittleFS, SD Card, etc.), allowing developers to perform file and directory operations using a consistent set of functions without worrying about low-level details or mount points.

## Radio snapshot persistence

`tos_config_save_wifi_snapshot()` serializes a bounded, caller-owned Wi-Fi
configuration to the normal SD configuration path through the existing checked
writer. It does not modify `g_config_wifi`; the connection-settings worker
publishes its snapshot only after successful persistence. Strings are checked
for termination before JSON serialization, and allocation/write errors propagate
to the caller. Host tests exercise separate candidate/global values, allocation
failure and a failed write. Hardware SD failure recovery remains separate.

`tos_config_save_ble_snapshot()` provides the same checked persistence for a
caller-owned Bluetooth preset, including name, connection limit, visibility and
the explicit radio preference. It never changes `g_config_ble`. The connection
service validates semantic limits and publishes the saved copy only after the
write succeeds. Host tests cover failed writes, unterminated names and each
serializer allocation failure without changing the active configuration.

## Features

- **Unified Interface**: Same API for internal flash (LittleFS) and external SD cards.
- **Backend Abstraction**: Uses VFS layer underneath, works with any configured backend.
- **Automatic Path Resolution**: Automatically handles mount points - use relative paths.
- **Robustness**: Includes safety checks, recursive directory creation, and error handling.
- **High-Level Helpers**: Easy reading/writing of strings, lines, formatted text, and CSV data.

---

## Architecture

```
Application Code
      ↓
  Storage API  ← You are here (recommended layer)
      ↓
   VFS Core   ← Backend abstraction
      ↓
  SD Card / LittleFS / SPIFFS
```

**Dependencies:**
- Requires `vfs_core` to be initialized
- Backend selection is done in `vfs_config.h`

---

## Initialization

Before performing any operations, the storage system must be initialized.

```c
#include "storage_init.h"

// Initialize the storage system
// This calls vfs_init_auto() internally
esp_err_t ret = storage_init();
if (ret != ESP_OK) {
    // Handle error
}

// Check if mounted
if (storage_is_mounted()) {
    // Ready to use
}

// Deinitialize when done (rarely needed for main application)
storage_deinit();
```

### Battery profile in system config

On P4, `tos_config_system_t.battery_profile` persists an immutable catalog ID in
`config/system.conf`. `battery_capacity_mah` is derived from that profile and is
also saved for legacy readers. Only the terminal exposes profile selection:
`battery profiles`, `battery profile`, and `battery profile <id>`.

`tos_config_set_battery_profile()` rejects unknown IDs, saves through the existing
atomic writer and applies the selection only after success. Every system JSON
field allocation is checked; incomplete serialization cannot be reported as a
successful profile save. A failed save restores the previous in-memory config.
A nonblocking atomic gate covers system load/save and the profile transaction;
overlapping operations return `ESP_ERR_INVALID_STATE` before file access, so a
UI save cannot publish a profile that is still being saved by the console.
The caller can retry after the active transaction completes.
A known profile ID takes precedence over the legacy capacity field. Missing or
invalid IDs load `generic_2000` for exactly 2000 mAh, or `generic_2450` otherwise;
no model is inferred from capacity. The default is `generic_2450`.

The Battery screen displays the profile but cannot edit it. Profile selection
changes no gauge model or charger current/voltage limits. The worker applies
the selected voltage boundary on its next poll: the confirmed 604858 permits
normal charging above 3000 mV, while generic profiles retain 3200 mV.
Overdischarge recovery remains unsupported. See the canonical
[catalog and charge policy](../bq25896/README.md).

### Bluetooth boot preference

P4 `config/ble.conf` persists `name`, `max_conn` (1–3), `advertising`, `enabled`
and `enabled_by_user: true`. Missing advertising defaults to true; missing or
invalid max_conn defaults to the configured three-client limit. The legacy
factory `ssid` field supplies the name when canonical `name` is absent.
Missing or false `enabled_by_user` loads Bluetooth as disabled, even when a
legacy file contains `enabled: true`: earlier menu navigation could save that
value automatically. An explicit settings save establishes the new preference.
Opening a BLE menu or using an application does not save it. The UI saves after
the radio transition succeeds and reports a failed write separately. See
[Bluetooth](../bluetooth/README.md#boot-and-user-preference) for lifecycle and
migration behavior. The [connection settings service](../connection_settings/README.md)
saves Wi-Fi/BLE only after radio application; Wi-Fi accepts both nested AP fields
and the flat factory config.

### First-boot existence checks

Before deciding that the setup marker, a default configuration, theme or seeded
asset is absent, startup performs at most three `stat` calls separated by 300 ms.
A successful read preserves the existing file immediately. Only three ENOENT
results permit creating a missing file. If any attempt reports another error
and no later attempt succeeds, startup preserves the path and reports failure;
I/O or permission errors are never treated as absence. A configuration's `.tmp`
is checked too, leaving atomic-write recovery to the loader instead of creating
a default over recoverable data. Marker read errors stop setup before writes.
Directory/config failures prevent marking setup complete, and successful-default
messages require a checked save. This does not make corrupt files valid or save
unsaved UI edits before deep sleep. `test_first_boot_retry.py` exercises transient
errors, mixed EIO/ENOENT results, persistent faults, temp files and save failures.

### Default Directory Structure

On a normal boot with mounted storage, `tos_first_boot_setup()` reconciles
the SD directory tree even when the setup marker already exists.
`test_first_boot_retry.py` exercises the production directory list with
simulated storage. It checks the order of `/sdcard/rfid` and its `assets`
directory and injects failures at each path. The [RFID application](../rfid/README.md#persistent-files)
can also recreate its root on a card mounted later. The optional
[LF archive](../rfid/README.md#archive-on-microsd) in `/sdcard/lfrfid`
is user-supplied. Setup leaves it alone.

```
<mount_point>/
├── config/            - Modular .conf files (screen, wifi, ble, lora, system)
├── nfc/assets/        - NFC card data + protocol databases
├── rfid/              - RFID records and signal reports
│   └── assets/        - Reserved for protocol resources
├── subghz/assets/     - Sub-GHz captures + frequency lists
├── ir/assets/         - IR remote files + universal remotes DB
├── wifi/
│   ├── assets/        - OUI DB, wordlists
│   ├── loot/          - handshakes/, pcaps/, deauth_logs/, captive_portal/subs.json
│   └── captive_portal/ - Template folders and portal data
├── ble/
│   ├── assets/        - Company ID DB
│   └── loot/          - Scan results
├── lora/
│   ├── assets/        - Frequency plans
│   ├── loot/          - Device scans
│   └── messages/      - LoRa messages
├── badusb/assets/     - DuckyScript payloads + keyboard layouts
├── themes/            - Custom themes (*/theme.conf)
├── ringtones/         - Custom sounds
├── apps/              - External apps (.hb)
├── apps_data/         - App persistence
├── scripts/           - User scripts
├── logs/              - System logs
├── backup/            - Backups
├── cache/             - Temporary cache
└── update/            - Firmware update via SD
```

All paths are defined in `tos_storage_paths.h` and accessed via `TOS_PATH_*` macros:

```c
#include "tos_storage_paths.h"

// Macros automatically include VFS_MOUNT_POINT
storage_write_string(TOS_PATH_CONFIG_SCREEN, json_data);
storage_append_formatted(TOS_PATH_LOGS "/system.log", "[%lu] Event\n", timestamp);
storage_file_copy(TOS_PATH_WIFI_LOOT_HS "/capture.hccapx", TOS_PATH_BACKUP "/capture.hccapx");
```

---

## File Operations

Header: `storage_impl.h`

### Basic Management

| Function | Description |
|----------|-------------|
| `bool storage_file_exists(const char *path)` | Checks if a file exists. |
| `esp_err_t storage_file_delete(const char *path)` | Deletes a file. |
| `esp_err_t storage_file_rename(const char *old, const char *new)` | Renames or moves a file. |
| `esp_err_t storage_file_copy(const char *src, const char *dst)` | Copies a file. |
| `esp_err_t storage_file_move(const char *src, const char *dst)` | Moves a file (same as rename). |
| `esp_err_t storage_file_clear(const char *path)` | Clears file content (truncates to 0). |
| `esp_err_t storage_file_truncate(const char *path, size_t size)` | Truncates file to specified size. |
| `esp_err_t storage_file_compare(const char *p1, const char *p2, bool *equal)` | Compares two files for equality. |

### Information

```c
// File information structure
typedef struct {
    char path[256];           // Full path to file
    size_t size;              // File size in bytes
    time_t modified_time;     // Last modification time (Unix timestamp)
    time_t created_time;      // Creation time (Unix timestamp)
    bool is_directory;        // True if this is a directory
    bool is_hidden;           // True if hidden file
    bool is_readonly;         // True if read-only
} storage_file_info_t;
```

| Function | Description |
|----------|-------------|
| `esp_err_t storage_file_get_size(const char *path, size_t *size)` | Gets file size in bytes. |
| `esp_err_t storage_file_is_empty(const char *path, bool *empty)` | Checks if a file is empty. |
| `esp_err_t storage_file_get_info(const char *path, storage_file_info_t *info)` | Gets detailed info (size, times, attributes). |
| `esp_err_t storage_file_get_extension(const char *path, char *ext, size_t size)` | Extracts file extension. |

---

## Reading Data

Header: `storage_read.h`

The API provides various ways to read data depending on your needs.

### Strings & Binary

```c
// Read entire file into a string buffer (null-terminated)
char buffer[128];
storage_read_string("/config/settings.txt", buffer, sizeof(buffer));

// Read binary data
uint8_t data[64];
size_t bytes_read;
storage_read_binary("/data/image.bin", data, sizeof(data), &bytes_read);

// Read chunk from specific offset
storage_read_chunk("/data/large.bin", 1024, data, sizeof(data), &bytes_read);
```

### Line-by-Line

```c
// Read specific line (1-based index)
char line[64];
storage_read_line("/logs/system.log", line, sizeof(line), 5);

// Read first/last line helpers
storage_read_first_line("/logs/system.log", line, sizeof(line));
storage_read_last_line("/logs/system.log", line, sizeof(line));

// Iterate over all lines using a callback
void my_line_callback(const char *line, void *user_data) {
    printf("Read line: %s\n", line);
}
storage_read_lines("/data/list.txt", my_line_callback, NULL);

// Count lines in file
uint32_t count;
storage_count_lines("/data/list.txt", &count);
```

### Typed Data

```c
int32_t count;
storage_read_int("/config/boot_count", &count);

float temperature;
storage_read_float("/config/temp_threshold", &temperature);

uint8_t byte;
storage_read_byte("/data/flag", &byte);

uint8_t bytes[16];
size_t num_bytes;
storage_read_bytes("/data/raw", bytes, sizeof(bytes), &num_bytes);
```

### Search Operations

```c
// Check if file contains a string
bool found;
storage_file_contains("/logs/events.log", "ERROR", &found);

// Count occurrences of a string
uint32_t count;
storage_count_occurrences("/logs/events.log", "WARNING", &count);
```

---

## Writing Data

Header: `storage_write.h`

All write functions automatically create parent directories if they don't exist (recursive mkdir).

### Strings & Binary

```c
// Write (overwrite) a string to a file
storage_write_string("/data/status.txt", "System Ready");

// Append to a file
storage_append_string("/logs/app.log", "Event occurred");

// Write binary data
uint8_t raw_data[] = {0x01, 0x02, 0x03};
storage_write_binary("/data/blob.bin", raw_data, sizeof(raw_data));

// Append binary data
storage_append_binary("/data/stream.bin", raw_data, sizeof(raw_data));
```

### Line-Based Writing

```c
// Write single line with newline
storage_write_line("/data/entry.txt", "First entry");

// Append line with newline
storage_append_line("/logs/events.log", "Event occurred at 12:00");
```

### Formatted Output

Similar to `printf`, useful for logs or human-readable data.

```c
storage_write_formatted("/logs/info.txt", "Boot count: %d\nTime: %u", count, timestamp);
storage_append_formatted("/logs/events.log", "[INFO] Sensor %s: %.2f\n", sensor_name, value);
```

### Typed Data

```c
// Write integer
storage_write_int("/config/counter", 42);

// Write float
storage_write_float("/config/threshold", 3.14159);

// Write single byte
storage_write_byte("/data/flag", 0xFF);

// Write byte array
uint8_t data[] = {0xDE, 0xAD, 0xBE, 0xEF};
storage_write_bytes("/data/magic", data, sizeof(data));
```

### CSV Support

Helper for writing structured data.

```c
const char *header[] = {"Timestamp", "Value", "Unit"};
storage_write_csv_row("/data/sensors.csv", header, 3);
// Writes: Timestamp,Value,Unit\n

const char *row[] = {"1234567890", "23.5", "°C"};
storage_append_csv_row("/data/sensors.csv", row, 3);
// Appends: 1234567890,23.5,°C\n
```

---

## Atomic Writes

Header: `storage_atomic.h`

For config files where a crash mid-write must never leave a half-written file,
use the atomic replace. It writes to `<path>.tmp`, flushes and fsyncs it, then
renames it over the destination. On FAT (where rename cannot replace an existing
target) it unlinks the target first and retries. The original file is untouched
on any failure before the rename, and if power is lost between the unlink and the
rename the complete `<path>.tmp` survives for the loader to recover. Works on both
FAT (SD) and LittleFS (flash) mounts.

```c
#include "storage_atomic.h"

esp_err_t storage_write_atomic(const char *path, const void *data, size_t len);
```

| Return | Meaning |
|--------|---------|
| `ESP_OK` | File replaced atomically |
| `ESP_ERR_INVALID_ARG` | Bad arguments (`path` NULL, or `data` NULL with non-zero `len`) |
| `ESP_ERR_INVALID_SIZE` | The temp path does not fit |
| `ESP_FAIL` | I/O failure (destination preserved unless recovery applies) |

```c
// Replace a config file so a crash never leaves it half-written
storage_write_atomic(TOS_PATH_CONFIG_SYSTEM, json, strlen(json));
```

---

## Stream I/O

Header: `storage_stream.h`

For high-throughput scenarios where the file must stay open across multiple writes (e.g., SPI bridge callbacks, packet capture, continuous logging).

```c
#include "storage_stream.h"

// Open a stream (file stays open until explicitly closed)
storage_stream_t stream = storage_stream_open(TOS_PATH_WIFI_LOOT_PCAPS "/capture.pcap", "wb");

// Write chunks as they arrive (e.g., inside a SPI stream callback)
storage_stream_write(stream, packet_data, packet_len);

// Periodic flush to prevent data loss on crash
storage_stream_flush(stream);

// Check state
if (storage_stream_is_open(stream)) {
    size_t total = storage_stream_bytes_written(stream);
}

// Read mode works too
storage_stream_t reader = storage_stream_open(TOS_PATH_LOGS "/system.log", "r");
char buf[256];
size_t read;
storage_stream_read(reader, buf, sizeof(buf), &read);
storage_stream_close(reader);

// Close and free resources
storage_stream_close(stream);
```

| Function | Description |
|----------|-------------|
| `storage_stream_open(path, mode)` | Opens file, returns opaque handle |
| `storage_stream_write(stream, data, size)` | Writes chunk without closing |
| `storage_stream_read(stream, buf, size, *read)` | Reads chunk without closing |
| `storage_stream_flush(stream)` | Forces write to SD |
| `storage_stream_close(stream)` | Closes file and frees handle |
| `storage_stream_is_open(stream)` | Checks if handle is valid |
| `storage_stream_bytes_written(stream)` | Total bytes written in session |

---

## Directory Operations

Header: `storage_impl.h`

| Function | Description |
|----------|-------------|
| `esp_err_t storage_dir_create(const char *path)` | Creates a directory. |
| `esp_err_t storage_dir_remove(const char *path)` | Removes an empty directory. |
| `esp_err_t storage_dir_remove_recursive(const char *path)` | Removes a directory and all contents. |
| `bool storage_dir_exists(const char *path)` | Checks if directory exists. |
| `esp_err_t storage_dir_is_empty(const char *path, bool *empty)` | Checks if directory is empty. |
| `esp_err_t storage_dir_list(const char *path, storage_dir_callback_t cb, void *user_data)` | Lists directory contents via callback. |
| `esp_err_t storage_dir_count(const char *path, uint32_t *file_count, uint32_t *dir_count)` | Counts files and subdirectories. |

**Note**: `storage_dir_copy_recursive()` and `storage_dir_get_size()` return `ESP_ERR_NOT_SUPPORTED` (not yet implemented).

### Directory Listing Example

```c
void list_callback(const char *name, bool is_dir, void *user_data) {
    printf("%s %s\n", is_dir ? "[DIR]" : "[FILE]", name);
}

storage_dir_list("/data", list_callback, NULL);
```

---

## Storage Information

Header: `storage_impl.h`

Monitor storage usage and health.

```c
// Print detailed usage report to log
storage_print_info_detailed();

// Get complete storage information
storage_info_t info;
storage_get_info(&info);
printf("Backend: %s\n", info.backend_name);
printf("Mount: %s\n", info.mount_point);
printf("Total: %llu bytes\n", info.total_bytes);

// Get individual values
uint64_t total, free, used;
storage_get_total_space(&total);
storage_get_free_space(&free);
storage_get_used_space(&used);

// Get usage percentage
float percent;
storage_get_usage_percent(&percent);

// Get backend information
const char *backend = storage_get_backend_type();
const char *mount = storage_get_mount_point_str();
```

---

## Helper Functions

Header: `storage_mkdir.h`

```c
// Create directory path recursively (used internally by write functions)
esp_err_t storage_mkdir_recursive(const char *path);
```

This function creates all parent directories as needed. It's automatically called by write operations, but can be used directly when needed.

---

## Example Usage

```c
#include "storage_init.h"
#include "storage_impl.h"
#include "storage_read.h"
#include "storage_write.h"
#include "storage_stream.h"
#include "tos_storage_paths.h"

void app_main() {
    if (storage_init() != ESP_OK) {
        printf("Storage init failed!\n");
        return;
    }

    // Read config
    char config[1024];
    storage_read_string(TOS_PATH_CONFIG_SCREEN, config, sizeof(config));

    // Log startup
    storage_append_formatted(TOS_PATH_LOGS "/boot.log",
                            "System started at %lu\n", xTaskGetTickCount());

    // Stream write (for high-throughput capture)
    storage_stream_t stream = storage_stream_open(TOS_PATH_WIFI_LOOT_PCAPS "/capture.pcap", "wb");
    storage_stream_write(stream, some_data, data_len);
    storage_stream_close(stream);

    // Check storage health
    float usage;
    storage_get_usage_percent(&usage);
    printf("Storage usage: %.1f%%\n", usage);
}
```

---

## Best Practices

1. **Use `TOS_PATH_*` macros** - Never hardcode `"/sdcard/"` or mount points
2. **Check return values** - All functions return `esp_err_t` for error handling
3. **Use stream for high-throughput** - SPI callbacks, packet capture, continuous logging
4. **Monitor storage** - Use `storage_get_usage_percent()` to prevent full disk
5. **Use appropriate read functions** - Line-by-line for logs, binary for images
6. **Automatic directory creation** - Write functions create parent directories automatically
7. **Close streams** - Always call `storage_stream_close()` to prevent FAT32 corruption

---

## Configuration fallback

First-boot configuration creation includes `screen`, `wifi`, `ble`, `lora`,
`system` and `led`. Existing files and recoverable `.tmp` files are preserved;
creation still requires three missing-file checks spaced 300 ms apart.
The config reader checks existence before opening optional SD/temporary files,
so their absence does not produce FatFS open errors. Other stat failures remain
visible as warnings. Older cards without `config/led.conf` continue to load LED
settings from `/assets/config/led/led.conf`; saving LED settings creates the SD
configuration atomically. Startup does not overwrite an older card's settings
or write flash fallback values back to it.

## Error Handling

All functions return `esp_err_t` values. Common return codes:

- `ESP_OK` - Operation successful
- `ESP_ERR_INVALID_ARG` - Invalid argument (NULL pointer, invalid size)
- `ESP_ERR_INVALID_STATE` - Storage not mounted
- `ESP_FAIL` - General failure (file not found, I/O error, etc.)
- `ESP_ERR_NOT_FOUND` - Item not found (used by some search functions)
- `ESP_ERR_NOT_SUPPORTED` - Feature not implemented

Always check return values:

```c
esp_err_t ret = storage_write_string("/config/test.txt", "data");
if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Write failed: %s", esp_err_to_name(ret));
}
```

## Factory reset (`tos_factory_reset.h`)

System-wide reset used by safe mode (see [recovery](../recovery/README.md)).
Both functions delete only **file contents** and leave the directory skeleton
intact, because `write_string_to_file` does not create parent directories: a
config save right after a reset must still find its folder.

```c
esp_err_t tos_factory_reset_config(void); // config only
esp_err_t tos_factory_reset_all(void);    // config + user data + NVS
```

- **`tos_factory_reset_config`** - deletes every file under the config
  directories on both storages (`/assets/config` and `/sdcard/config`) and
  removes the first-boot marker so `tos_first_boot_setup` re-seeds defaults on
  the next boot. NVS, captures/loot and shipped assets are untouched.
- **`tos_factory_reset_all`** - runs the config reset, then deletes user
  captures/loot/themes/scripts on both storages and erases NVS
  (`nvs_flash_erase`). It **never** formats the `assets` partition (shipped
  icons/html/fonts survive) and **never** touches the on-SD C5 firmware image
  (`/sdcard/c5`), so the device and its C5-recovery path stay bootable.

Reset is an explicit destructive action. If SD is unmounted, these APIs try to
mount it on request; safe-mode boot itself skips SD startup. Missing assets, SD
mount errors, inaccessible paths, failed deletes and NVS erase/re-init errors
propagate. A failure may follow partial deletion. Recovery shows a retryable
error and reboots only after success. Shipped assets are never formatted.

---

# C5

The **Storage API** provides a unified, backend-agnostic interface for file system operations in the Highboy project. It abstracts the underlying storage mechanism (LittleFS, SD Card, etc.), allowing developers to perform file and directory operations using a consistent set of functions without worrying about low-level details or mount points.

## Features

- **Unified Interface**: Same API for internal flash (LittleFS) and external SD cards.
- **Backend Abstraction**: Uses VFS layer underneath, works with any configured backend.
- **Automatic Path Resolution**: Automatically handles mount points - use relative paths.
- **Robustness**: Includes safety checks, recursive directory creation, and error handling.
- **High-Level Helpers**: Easy reading/writing of strings, lines, formatted text, and CSV data.

---

## Architecture

```
Application Code
      ↓
  Storage API  ← You are here (recommended layer)
      ↓
   VFS Core   ← Backend abstraction
      ↓
  SD Card / LittleFS / SPIFFS
```

**Dependencies:**
- Requires `vfs_core` to be initialized
- Backend selection is done in `vfs_config.h`

---

## Initialization

Before performing any operations, the storage system must be initialized.

```c
#include "storage_init.h"

// Initialize the storage system
// This calls vfs_init_auto() internally
esp_err_t ret = storage_init();
if (ret != ESP_OK) {
    // Handle error
}

// Check if mounted
if (storage_is_mounted()) {
    // Ready to use
}

// Deinitialize when done (rarely needed for main application)
storage_deinit();
```

### Default Directory Structure

The storage system automatically creates a standard directory tree on initialization:

```
<mount_point>/  (e.g., /sdcard or /littlefs)
├── config/     - Configuration files
├── data/       - Application data
├── logs/       - Log files
├── cache/      - Temporary cache
├── temp/       - Temporary files
├── backup/     - Backup files
├── certs/      - SSL/TLS certificates
├── scripts/    - Script files
└── captive_portal/ - Captive portal files and template folders
```

These directories are defined in `storage_dirs.h` and can be accessed via macros:

```c
#include "storage_dirs.h"

// Macros automatically include the mount point
// Example: STORAGE_DIR_CONFIG expands to "/sdcard/config" or "/littlefs/config"

// Write to config directory
storage_write_string(STORAGE_DIR_CONFIG "/settings.json", json_data);

// Append to logs
storage_append_formatted(STORAGE_DIR_LOGS "/system.log", "[%lu] Event\n", timestamp);

// Save backup
storage_file_copy(STORAGE_DIR_DATA "/important.dat", STORAGE_DIR_BACKUP "/important.dat");
```

**Path Handling:**
- All Storage API functions accept **relative paths** (e.g., `/config/file.txt`)
- Mount point is automatically prepended internally
- You can use either `"/config/file.txt"` or `STORAGE_DIR_CONFIG "/file.txt"`
- Paths starting with `/` are treated as relative to mount point
- Paths already containing the mount point are used as-is

**Note**: Directory creation is non-critical. If any directory fails to create, initialization continues successfully, and you can create directories manually later as needed.

---

## File Operations

Header: `storage_impl.h`

### Basic Management

| Function | Description |
|----------|-------------|
| `bool storage_file_exists(const char *path)` | Checks if a file exists. |
| `esp_err_t storage_file_delete(const char *path)` | Deletes a file. |
| `esp_err_t storage_file_rename(const char *old, const char *new)` | Renames or moves a file. |
| `esp_err_t storage_file_copy(const char *src, const char *dst)` | Copies a file. |
| `esp_err_t storage_file_move(const char *src, const char *dst)` | Moves a file (same as rename). |
| `esp_err_t storage_file_clear(const char *path)` | Clears file content (truncates to 0). |
| `esp_err_t storage_file_truncate(const char *path, size_t size)` | Truncates file to specified size. |
| `esp_err_t storage_file_compare(const char *p1, const char *p2, bool *equal)` | Compares two files for equality. |

### Information

```c
// File information structure
typedef struct {
    char path[256];           // Full path to file
    size_t size;              // File size in bytes
    time_t modified_time;     // Last modification time (Unix timestamp)
    time_t created_time;      // Creation time (Unix timestamp)
    bool is_directory;        // True if this is a directory
    bool is_hidden;           // True if hidden file
    bool is_readonly;         // True if read-only
} storage_file_info_t;
```

| Function | Description |
|----------|-------------|
| `esp_err_t storage_file_get_size(const char *path, size_t *size)` | Gets file size in bytes. |
| `esp_err_t storage_file_is_empty(const char *path, bool *empty)` | Checks if a file is empty. |
| `esp_err_t storage_file_get_info(const char *path, storage_file_info_t *info)` | Gets detailed info (size, times, attributes). |
| `esp_err_t storage_file_get_extension(const char *path, char *ext, size_t size)` | Extracts file extension. |

---

## Reading Data

Header: `storage_read.h`

The API provides various ways to read data depending on your needs.

### Strings & Binary

```c
// Read entire file into a string buffer (null-terminated)
char buffer[128];
storage_read_string("/config/settings.txt", buffer, sizeof(buffer));

// Read binary data
uint8_t data[64];
size_t bytes_read;
storage_read_binary("/data/image.bin", data, sizeof(data), &bytes_read);

// Read chunk from specific offset
storage_read_chunk("/data/large.bin", 1024, data, sizeof(data), &bytes_read);
```

### Line-by-Line

```c
// Read specific line (1-based index)
char line[64];
storage_read_line("/logs/system.log", line, sizeof(line), 5);

// Read first/last line helpers
storage_read_first_line("/logs/system.log", line, sizeof(line));
storage_read_last_line("/logs/system.log", line, sizeof(line));

// Iterate over all lines using a callback
void my_line_callback(const char *line, void *user_data) {
    printf("Read line: %s\n", line);
}
storage_read_lines("/data/list.txt", my_line_callback, NULL);

// Count lines in file
uint32_t count;
storage_count_lines("/data/list.txt", &count);
```

### Typed Data

```c
int32_t count;
storage_read_int("/config/boot_count", &count);

float temperature;
storage_read_float("/config/temp_threshold", &temperature);

uint8_t byte;
storage_read_byte("/data/flag", &byte);

uint8_t bytes[16];
size_t num_bytes;
storage_read_bytes("/data/raw", bytes, sizeof(bytes), &num_bytes);
```

### Search Operations

```c
// Check if file contains a string
bool found;
storage_file_contains("/logs/events.log", "ERROR", &found);

// Count occurrences of a string
uint32_t count;
storage_count_occurrences("/logs/events.log", "WARNING", &count);
```

---

## Writing Data

Header: `storage_write.h`

All write functions automatically create parent directories if they don't exist (recursive mkdir).

### Strings & Binary

```c
// Write (overwrite) a string to a file
storage_write_string("/data/status.txt", "System Ready");

// Append to a file
storage_append_string("/logs/app.log", "Event occurred");

// Write binary data
uint8_t raw_data[] = {0x01, 0x02, 0x03};
storage_write_binary("/data/blob.bin", raw_data, sizeof(raw_data));

// Append binary data
storage_append_binary("/data/stream.bin", raw_data, sizeof(raw_data));
```

### Line-Based Writing

```c
// Write single line with newline
storage_write_line("/data/entry.txt", "First entry");

// Append line with newline
storage_append_line("/logs/events.log", "Event occurred at 12:00");
```

### Formatted Output

Similar to `printf`, useful for logs or human-readable data.

```c
storage_write_formatted("/logs/info.txt", "Boot count: %d\nTime: %u", count, timestamp);
storage_append_formatted("/logs/events.log", "[INFO] Sensor %s: %.2f\n", sensor_name, value);
```

### Typed Data

```c
// Write integer
storage_write_int("/config/counter", 42);

// Write float
storage_write_float("/config/threshold", 3.14159);

// Write single byte
storage_write_byte("/data/flag", 0xFF);

// Write byte array
uint8_t data[] = {0xDE, 0xAD, 0xBE, 0xEF};
storage_write_bytes("/data/magic", data, sizeof(data));
```

### CSV Support

Helper for writing structured data.

```c
const char *header[] = {"Timestamp", "Value", "Unit"};
storage_write_csv_row("/data/sensors.csv", header, 3);
// Writes: Timestamp,Value,Unit\n

const char *row[] = {"1234567890", "23.5", "°C"};
storage_append_csv_row("/data/sensors.csv", row, 3);
// Appends: 1234567890,23.5,°C\n
```

---

## Directory Operations

Header: `storage_impl.h`

| Function | Description |
|----------|-------------|
| `esp_err_t storage_dir_create(const char *path)` | Creates a directory. |
| `esp_err_t storage_dir_remove(const char *path)` | Removes an empty directory. |
| `esp_err_t storage_dir_remove_recursive(const char *path)` | Removes a directory and all contents. |
| `bool storage_dir_exists(const char *path)` | Checks if directory exists. |
| `esp_err_t storage_dir_is_empty(const char *path, bool *empty)` | Checks if directory is empty. |
| `esp_err_t storage_dir_list(const char *path, storage_dir_callback_t cb, void *user_data)` | Lists directory contents via callback. |
| `esp_err_t storage_dir_count(const char *path, uint32_t *file_count, uint32_t *dir_count)` | Counts files and subdirectories. |

**Note**: `storage_dir_copy_recursive()` and `storage_dir_get_size()` return `ESP_ERR_NOT_SUPPORTED` (not yet implemented).

### Directory Listing Example

```c
void list_callback(const char *name, bool is_dir, void *user_data) {
    printf("%s %s\n", is_dir ? "[DIR]" : "[FILE]", name);
}

storage_dir_list("/data", list_callback, NULL);
```

---

## Storage Information

Header: `storage_impl.h`

Monitor storage usage and health.

```c
// Print detailed usage report to log
storage_print_info_detailed();

// Get complete storage information
storage_info_t info;
storage_get_info(&info);
printf("Backend: %s\n", info.backend_name);
printf("Mount: %s\n", info.mount_point);
printf("Total: %llu bytes\n", info.total_bytes);

// Get individual values
uint64_t total, free, used;
storage_get_total_space(&total);
storage_get_free_space(&free);
storage_get_used_space(&used);

// Get usage percentage
float percent;
storage_get_usage_percent(&percent);

// Get backend information
const char *backend = storage_get_backend_type();
const char *mount = storage_get_mount_point_str();
```

---

## Helper Functions

Header: `storage_mkdir.h`

```c
// Create directory path recursively (used internally by write functions)
esp_err_t storage_mkdir_recursive(const char *path);
```

This function creates all parent directories as needed. It's automatically called by write operations, but can be used directly when needed.

---

## Example Usage

```c
#include "storage_init.h"
#include "storage_impl.h"
#include "storage_read.h"
#include "storage_write.h"
#include "storage_dirs.h"

void app_main() {
    // Initialize storage (calls vfs_init_auto internally)
    if (storage_init() != ESP_OK) {
        printf("Storage init failed!\n");
        return;
    }

    // Check for config file
    if (storage_file_exists(STORAGE_DIR_CONFIG "/settings.json")) {
        char config[1024];
        storage_read_string(STORAGE_DIR_CONFIG "/settings.json", config, sizeof(config));
        // Process config...
    } else {
        // Create default config
        storage_write_string(STORAGE_DIR_CONFIG "/settings.json", "{ \"defaults\": true }");
    }

    // Log startup event with timestamp
    storage_append_formatted(STORAGE_DIR_LOGS "/boot.log", 
                            "System started at %lu\n", xTaskGetTickCount());
    
    // Write sensor data to CSV
    const char *header[] = {"Time", "Temp", "Humidity"};
    storage_write_csv_row(STORAGE_DIR_DATA "/sensors.csv", header, 3);
    
    const char *data[] = {"12:00", "23.5", "65"};
    storage_append_csv_row(STORAGE_DIR_DATA "/sensors.csv", data, 3);
    
    // Check storage health
    float usage;
    storage_get_usage_percent(&usage);
    printf("Storage usage: %.1f%%\n", usage);
    
    // List directory contents
    uint32_t files, dirs;
    storage_dir_count(STORAGE_DIR_DATA, &files, &dirs);
    printf("Data directory: %lu files, %lu subdirectories\n", files, dirs);
}
```

---

## Best Practices

1. **Always use relative paths** - Let the API handle mount points
2. **Use directory macros** - `STORAGE_DIR_CONFIG` instead of hardcoded `"/config"`
3. **Check return values** - All functions return `esp_err_t` for error handling
4. **Monitor storage** - Use `storage_get_usage_percent()` to prevent full disk
5. **Use appropriate read functions** - Line-by-line for logs, binary for images
6. **Automatic directory creation** - Write functions create parent directories automatically
7. **Path flexibility** - Relative paths (`/config/file.txt`) or full mount paths both work

---

## Error Handling

All functions return `esp_err_t` values. Common return codes:

- `ESP_OK` - Operation successful
- `ESP_ERR_INVALID_ARG` - Invalid argument (NULL pointer, invalid size)
- `ESP_ERR_INVALID_STATE` - Storage not mounted
- `ESP_FAIL` - General failure (file not found, I/O error, etc.)
- `ESP_ERR_NOT_FOUND` - Item not found (used by some search functions)
- `ESP_ERR_NOT_SUPPORTED` - Feature not implemented

Always check return values:

```c
esp_err_t ret = storage_write_string("/config/test.txt", "data");
if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Write failed: %s", esp_err_to_name(ret));
}
```
## Checked path construction

`tos_path_join(base, name, out_path, capacity)` joins with one separator when
needed and returns `ESP_ERR_INVALID_SIZE` if the complete path plus NUL cannot
fit. Writable output is empty on failure. Inputs must be NUL-terminated strings
and must not overlap the output. It does not resolve `..`, enforce a filesystem
root, or treat an absolute `name` as a replacement for `base`; callers choose
an empty base when resolving absolute paths.

The microSD filesystem override is generated from a verified SDK patch; see
[FatFS](../fatfs/README.md) for the source and validation process.

The health probe opens the reserved `/sdcard/.health_check` with create/truncate,
writes `OK`, checks the write length, fsync and close, then reopens and compares
the exact bytes and length. Read-close and removal must also succeed. After a
failure, it attempts to remove only this diagnostic file and recreate it once;
if removal fails, no retry occurs. Successful recreation is logged as a warning,
not as a repaired filesystem. Persistent failures return an error.

The monitor shows an SD read/write warning with LED feedback once per failure
streak, explaining that settings may not be saved and recommending backup/card
verification. A successful check or observed unmounted card resets the alert;
busy/USB/format exclusion does not. No automatic format or remount occurs, so
active files remain mounted. The backend logs errno and the FatFS layer logs
its original result for diagnosis. File recreation cannot repair damaged FAT,
allocation metadata or physical media. `test_storage_health.py` injects write,
sync, close, content, delete and persistent-open failures; `test_display_storage.py`
checks alert suppression and rearming. These are host tests, not media validation.

SD health probes acquire the storage backend lifecycle guard for the entire
write/read/remove operation. `ESP_ERR_INVALID_STATE` means unavailable or busy
(e.g. formatting or USB handoff); the system monitor skips that result rather
than requesting a destructive remount while another operation owns the card.

Periodic SD health checks are deferred while a fresh UI snapshot reports the
display asleep. They resume at the next monitor cadence after wake, preserving
the failure-alert state. User file operations retain their normal guards.
