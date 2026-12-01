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

# ST7789 Display Driver

This component initializes and manages the ST7789 LCD controller using the ESP-IDF `esp_lcd` component. It handles the SPI interface configuration and the display initialization sequence.

## Overview

- **Location:** `components/Drivers/st7789/`
- **Header:** `include/st7789.h`
- **Dependencies:** `esp_lcd`, `driver/gpio`, `driver/ledc`, `spi`, `led_control`

## Hardware Configuration
- **Resolution:** 240x320 (`LCD_H_RES` 240 / `LCD_V_RES` 320; `LCD_PANEL_W`/`LCD_PANEL_H` match).
- **Color Depth:** 16-bit (RGB565)
- **Interface:** SPI on `SPI3_HOST`, 20 MHz pixel clock (`LCD_PIXEL_CLOCK_HZ`).

## SPI drive-strength hardening
`st7789_init` bumps the SPI3 `SCLK`/`MOSI` pins to `LCD_SPI_DRIVE_CAP`
(`GPIO_DRIVE_CAP_3`, the strongest) via `gpio_set_drive_capability`. The display
FFC is long, capacitive and unterminated: at the IDF default the 20 MHz edges
barely settle, so a radio's EMI corrupts the still-settling edge and garbles long
transfers. Do not lower this - a weaker cap starves the FFC so hard the panel
will not even init.

## Internal Backlight Control
This driver owns its own PWM backlight init (`init_backlight_pwm`) and control
logic using `LEDC_TIMER_0` / `LEDC_CHANNEL_0`, 13-bit resolution at 5 kHz on
`GPIO_ST7789_BL_PIN`.

## API Reference

### `st7789_init`
```c
esp_err_t st7789_init(void);
```
Initializes the display. Returns `ESP_OK`, or the failing `esp_err_t` from the
panel IO / panel create / reset / init step (cleaning up any handles it created).
1.  Creates the SPI panel IO on `SPI3_HOST`.
2.  Hardens the SPI3 `SCLK`/`MOSI` drive strength (see above).
3.  Configures the ST7789 panel (Reset pin, RGB order, etc.).
4.  Resets and initializes the panel.
5.  Inverts colors (standard for many ST7789 IPS panels).
6.  Turns the display ON.
7.  Initializes the backlight PWM and applies the saved brightness/rotation.

### `lcd_apply_brightness`
```c
void lcd_apply_brightness(uint8_t percent);
```
Applies a backlight duty (0-100%) **without persisting**. Use for transient
changes such as the auto-dim fade in `power_policy`, and for the live preview
while the user drags the brightness bar. Uses LEDC Timer 0, Channel 0, 13-bit.
Both PWM calls must succeed before the driver publishes lit/dark status to
`led_set_display_active()`. A nonzero level (including dimmed) suppresses recurring
charge LED pulses; zero permits the screen-off charge cadence. A failed PWM
update leaves the last published state intact and reports an error. The LED
worker owns RGB I2C writes; this path creates no LED timer or extra SPI polling.
See [LED](../led/README.md).

### `lcd_set_brightness`
```c
void lcd_set_brightness(uint8_t percent);
```
Applies the brightness **and persists** it. Kept for callers that want the old
apply+save behaviour in one call; the display settings screen instead saves
through `tos_config` (see below).

### `lcd_get_brightness`
```c
uint8_t lcd_get_brightness(void);
```
Returns the configured runtime brightness from `g_config_screen`, independent of
the temporary PWM level during DIM/sleep.

### `lcd_set_rotation`
```c
void lcd_set_rotation(uint8_t rotation);
```
Sets the panel rotation (index `1`-`4`, clamped). Applies the matching
mirror / swap-xy / gap for the 240x320 panel and persists the value. Rotations
3 and 4 apply a `ROTATION_GAP_OFFSET` (80) to line the visible window up.

### `lcd_get_rotation`
```c
uint8_t lcd_get_rotation(void);
```
Returns the configured runtime rotation index (1-4).

### `lcd_display_sleep`
```c
void lcd_display_sleep(bool sleep);
```
Turns the panel off (`sleep = true`, sleep-in / display-off) or on. Pair with
the backlight: the panel command cuts the pixels, the backlight cuts the light.
`power_policy` calls this once the auto-dim fade reaches zero.

## Config file ownership

`tos_config` owns the screen schema and loads the SD preference before display
initialization, with the existing factory fallback. The driver reads that runtime
configuration; it does not independently reload the flash defaults. Its persistent
brightness/rotation setters update the same runtime state used by the DIM/wake
policy and save the complete schema to `TOS_PATH_CONFIG_SCREEN`. Save failures
are logged with error LED feedback; the user's runtime preference is retained.
The dropdown uses this single setter, without a second save of stale values.
Display settings reports a successful save only after `tos_config_save` succeeds.
Transient `lcd_apply_brightness` calls never mutate or persist the preference.

`tools/highboy/tests/test_display_storage.py` executes the production getter/setter
with mocked storage, checking DIM/wake restoration, preservation of unrelated
screen fields and failure feedback. Hardware persistence still needs validation.

## Global Handles
- `panel_handle`: Handle to the abstract LCD panel.
- `io_handle`: Handle to the underlying IO interface.

## LCD transfer memory

`psram_dma_direct` is explicitly disabled. LVGL uses internal 40-line DMA double
buffers again after the full-frame PSRAM path caused a navigation regression
on hardware (panic during heap inspection). The exact corrupting operation has
not been isolated. The existing 20 MHz clock, drive strength and SPI transaction
limit are unchanged. Large off-screen/image allocations may still use PSRAM;
they are not the LCD DMA buffers.

LVGL waits for color-transfer completion through a blocking semaphore rather
than polling its flush flag. Completion and direct-draw ownership are managed
by the [LVGL service](../lvgl/README.md#spi-completion-and-scheduling).
