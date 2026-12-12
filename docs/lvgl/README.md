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

# LVGL Service Documentation

This component integrates the **LVGL v9** graphics library with the Highboy
hardware: the ST7789 display (via ESP-LCD) and the GPIO buttons. It is the
single home for all LVGL setup on the P4.

## Overview

- **Location:** `components/Service/lvgl/`
- **Main headers:**
    - `include/lvgl_glue.h` (core + display + lock)
    - `include/lv_port_indev.h` (input device)
- **Dependencies:** `lvgl`, `esp_lvgl_port`, `esp_lcd`, `st7789`, `buttons_gpio`

The service has two parts:
1. **Core + display (`lvgl_glue`):** brings LVGL up over Espressif's
   `esp_lvgl_port` and registers the ST7789 display.
2. **Input (`lv_port_indev`):** maps the physical GPIO buttons to LVGL logical
   keys (Keypad) for UI navigation.

> **Note:** the old hand-written display port (`lv_port_disp`) was removed. The
> display is now driven through `esp_lvgl_port` via `lvgl_glue`, so there is a
> single display path. `esp_lvgl_port` owns the LVGL task, the tick source and
> the thread-safety lock; we no longer manage those by hand.

> **Scheduling:** the LVGL render task runs at `SYS_PRIO_RENDER` (6) pinned to
> `SYS_CORE_UI` (core 1), set in `lvgl_glue_init` from
> [`sys_prio.h`](../sys_prio/README.md). Radios and services live on core 0 so
> they cannot stall rendering.

### Bring-up order

```c
st7789_init();        // creates the esp_lcd panel handles (io_handle/panel_handle)
lvgl_glue_init();     // lv_init + LVGL task + tick + display registration
lv_port_indev_init(); // keypad indev + navigation group (under the glue lock)
ui_init();            // build the UI (all LVGL access goes through the glue lock)
```

---

## Core + Display (`lvgl_glue`)

Thin wrapper over `esp_lvgl_port`. It configures the port for this board and
exposes a small API the rest of the firmware uses.

### `lvgl_glue_init`
```c
esp_err_t lvgl_glue_init(void);
```
1. **Requires `st7789_init()` first** - it reads the panel handles (`io_handle`,
   `panel_handle`) the driver publishes; returns `ESP_ERR_INVALID_STATE` if they
   are not ready.
2. **`lvgl_port_init`:** starts the managed LVGL task (calls `lv_init`
   internally), the periodic tick, and a recursive mutex (the lock).
3. **`lvgl_port_add_disp`:** two 40-line RGB565 draw buffers in internal
   DMA-capable RAM (19,200 bytes each at 240 pixels wide). LVGL uses partial
   rendering and transfers dirty areas in strips.
4. **Other draw/image buffers:** allocations above 48 KiB require PSRAM, without an
   internal-heap fallback on allocation failure. Alignment overflow is rejected.
   These are separate from the LCD transfer buffers.
   The malloc assertion is disabled so checked allocation failures can unwind
   instead of halting the renderer; other assertions retain their configuration.

Full-frame PSRAM DMA was reverted after navigation on hardware produced a
`Load access fault` while the heap monitor walked TLSF metadata, with LVGL
waiting for a flush on the other core. This establishes a runtime regression,
not the exact source of the invalid memory access. LCD DMA buffers are internal
again and the SPI panel explicitly disables `psram_dma_direct`. The restored
transfer configuration still requires an on-device retest.
At 20 MHz a full RGB565 screen requires at least 61.44 ms of SPI transmission;
this path does not provide atomic panel page-flipping or TE synchronization.

### SPI completion and scheduling

The LVGL flush wait callback blocks the render task on an internal FreeRTOS
binary semaphore instead of spinning on `display->flushing`. The LCD completion
ISR releases the SPI bus lease and signals that semaphore; LVGL clears its own
flush state on the render task after completion. The ISR does not access the
LVGL display object, which may live in PSRAM. An early completion remains pending
until consumed, and a new strip cannot reuse the previous strip's completion.
Direct-draw apps have a separate completion semaphore, including when they take
over with an LVGL transfer still pending.

Both completion semaphores must exist before display registration. Registration
and callback installation run under the port lock before rendering can start;
allocation, lock or callback failure unwinds the acquired resources. A missing
completion never fakes DMA success or permits buffer reuse: the task stays
blocked and the existing render-progress monitor can report the stall.

`python3 tools/highboy/tests/test_lvgl_flush.py` exercises the production glue
with pthread-backed semaphore/ISR scheduling, early and delayed completion,
direct takeover and initialization failures under AddressSanitizer/UBSan.
This is host synchronization coverage, not a hardware diagnosis. During the
2026-11-20 investigation, the preserved `cb9ed41db` firmware faulted on core 0 at
several valid internal-RAM addresses while core 1 was in LVGL's busy flush wait.
The semaphore change removes that busy wait; whether it resolves the observed
access faults still requires a matching on-device run.

### Thread safety
```c
bool lvgl_glue_lock(int timeout_ms); // -1 = wait forever
void lvgl_glue_unlock(void);
```
Any task that touches LVGL (UI, screen capture, etc.) must hold this lock. It is
the `esp_lvgl_port` recursive mutex; `ui_manager`'s `ui_acquire`/`ui_release`
wrap it.

> **Do not pass `-1` from application code.** `ui_acquire()` uses a finite
> 1000 ms timeout on purpose: a task that grabs the lock and never returns can no
> longer freeze every other UI caller forever. `ui_acquire()` returns `false` on
> timeout (and logs a warning); **every callsite must check the return** and skip
> its work when it is `false`.

> **Never hold the lock across long or blocking work, and never run a busy loop
> on the UI thread.** A held lock stops the LVGL task from rendering, which
> stalls the render-progress beat (`ui_render_beat()`) that `sys_monitor` polls;
> a stalled beat triggers a controlled restart. A busy loop that spins a core
> past 5 s also trips the Task Watchdog panic (`CONFIG_ESP_TASK_WDT_PANIC=y`).
> Offload long work to its own task (the SubGhz receiver is the reference) and
> push results back to the screen with an `lv_timer` or `lv_async_call`, which
> run inside the LVGL task already under the lock. See
> [ui: long-running work](../ui/README.md#long-running-work-and-the-watchdog).

### Direct draw (panel takeover)
```c
void lvgl_glue_direct_begin(void);
void lvgl_glue_direct_end(void);
void lvgl_glue_wait_flush(uint32_t timeout_ms);
```
For a full-screen app (e.g. the Game Boy emulator) that holds the LVGL lock and
drives the ST7789 itself with raw `esp_lcd_panel_draw_bitmap()` calls. The panel
SPI is async - `draw_bitmap` queues the transfer and returns - so reusing one
blit buffer for the next strip while the previous DMA is still reading it
corrupts the image. Between `_begin()` and `_end()` the shared
color-transfer-done ISR signals the separate direct-draw semaphore;
the app calls `lvgl_glue_wait_flush()` after each draw to block until that
strip's DMA finished, making single-buffer reuse safe. Call `_begin()` right
after taking the lock and `_end()` before releasing it; outside this window the
ISR signals the LVGL completion semaphore consumed by its flush wait callback.

### Screenshot capture

Companion screen sharing renders snapshots on the UI core with a bounded 16 KiB
internal stack, matching the main LVGL renderer. The render path enters image
decoders and filesystem reads; the JPEG metadata decoder alone reserves 4,288
bytes in the pinned P4 build, so the former 8 KiB capture stack was insufficient.
The framebuffer is allocated explicitly in PSRAM without internal fallback and
is released on stop, allocation/init failure and disconnect. A stopped task must
finish cleanup before reentry; both portrait and landscape are bounded to 320
pixels per dimension. `tools/host_link/test_screen_share.py` exercises these
lifecycles with the production source and injected failures. The stop log reports
minimum free stack for hardware validation; static frame analysis does not prove
every possible user image/object tree fits.
```c
typedef void (*lvgl_glue_strip_cb_t)(
    int32_t x1, int32_t y1, int32_t x2, int32_t y2, const uint8_t *data, int32_t stride);
void lvgl_glue_capture_begin(lvgl_glue_strip_cb_t cb);
void lvgl_glue_capture_end(void);
```
Tees each rendered strip to `cb` from the LVGL flush path, handing over the
strip's area plus the active buffer in native RGB565 (pre byte-swap).
`_capture_begin(cb)` starts the tee (pass `NULL` to disable); `_capture_end()`
stops it.

### Rotation
```c
bool lvgl_glue_toggle_rotation(void); // returns true if now landscape
bool lvgl_glue_is_landscape(void);
```
Toggles between portrait (0deg) and landscape (270deg) and invalidates the
active screen. The input port reads `lvgl_glue_is_landscape()` to remap the
arrow keys accordingly.

### Status
```c
bool lvgl_glue_is_ready(void); // true once lvgl_glue_init succeeded
```

---

## Input (`lv_port_indev`)

Integrates the physical buttons as an LVGL "Keypad" input device, enabling
navigation through groups and widgets.

### `lv_port_indev_init`
```c
void lv_port_indev_init(void);
```
1. Acquires the LVGL lock via `lvgl_glue_lock` (so it is safe to call after
   `lvgl_glue_init`).
2. Creates the default navigation group (`main_group`) and sets it as default.
3. Creates an `LV_INDEV_TYPE_KEYPAD` device with `keypad_read` as its read
   callback, bound to `main_group`.

### Global variables
- `indev_keypad`: the created input device.
- `main_group`: the main navigation group. Widgets added to it are button-driven.

### Key mapping

Physical button states (from `buttons_gpio.h`) map to LVGL logical keys. In
landscape the up/down/left/right are remapped to match the rotated screen.

| Physical Button | LVGL Key | Function |
| :--- | :--- | :--- |
| **Up** | `LV_KEY_PREV` | Focus previous item |
| **Down** | `LV_KEY_NEXT` | Focus next item |
| **OK** | `LV_KEY_ENTER` | Click/Select |
| **Back** | `LV_KEY_ESC` | Back/Close |
| **Left** | `LV_KEY_LEFT` | Decrease value / move left |
| **Right** | `LV_KEY_RIGHT` | Increase value / move right |

### Internal logic
`keypad_read` is polled periodically by the LVGL task. It reads the hardware
buttons and updates `data->state`/`data->key`, remembering the last pressed key
until all keys are released.

### Shared SPI admission

The flush-start hook uses `spi_bus_lock_take_display()` so a pending peripheral
request gets a chance to acquire SPI before the higher-priority render task
starts another strip. The completion ISR and blocking flush-wait callback retain
their DMA ownership and buffer-lifetime contract. See [SPI](../spi/README.md#shared-displayperipheral-admission).
