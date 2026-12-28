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

# ui_manager

## Quartermaster app lifecycle

Apps → Quartermaster registers `SCREEN_QUARTERMASTER` and an idempotent stop
hook. It owns its screen and refresh timer, follows the selected theme, leases
portrait orientation and restores the previous geometry on exit. Back requests
save and waits for service cleanup; forced navigation requests the same stop
without blocking LVGL. Allocation failure leaves a usable Back handler. See
the [app contract](../quartermaster/README.md).

The integrated High Boy build uses `-Os` for theme loading and the Home, Menu,
Connect Wi-Fi, NFC presentation and Settings screens to fit the existing P4
application slots. This changes compiler sizing only: no screen or feature is
removed. NFC protocol/driver code, radio processing, audio and game engines keep
their existing optimization settings. Muse/Grok layout retains its previous
localized LTO policy. Physical UI timing still needs acceptance testing.

Wi-Fi > **ESP SCAN** uses the shared header, footer, button skin and selected
theme for starting, scanning and viewing one result at a time. The existing
waves component animates the scan; results show a circular heuristic-percent
indicator, SSID, MAC, OUI, manufacturer and RSSI within the content bounds in
portrait and landscape. Its P4 proxy, session worker and screen use `-Oz`;
both processors use ESP-IDF v6.1. No LVGL callback
performs SPI calls. It now reuses one existing AP scan and ranks BSSID/OUI/RSSI
snapshots locally, with no monitor-mode session or duration selector. The screen
close hook requests local cancellation and removes the refresh timer; the worker
waits for the shared scan to finish before exiting. See the
[current ESP SCAN behavior](../wifi/quick_scan.md).

Wi-Fi → Scan & Recon → **Target Observer** uses the live AP browser directly.
OK or a row tap opens passive observed clients. BACK returns to that same list,
retaining the selected BSSID, filter and scroll; another BACK returns to Scan &
Recon. An observer still stopping blocks restart and another selection. Errors
show retry/return controls, and programmatic navigation stops the shared owner.
There is no separate AP results list or screen-owned polling task. See
[AP discovery](../wifi/README.md#progressive-ap-scanning-on-highboy) for client
interpretation and host-test limitations.

Wi-Fi **Hotspot** uses a compact status overview and separate Start/Stop and
USB Ethernet controls. **Captive Portal → Evil Twin / Common Portal** shares a
network/template choice and session view: status, network, AP MAC, connected
count and saved count remain fixed above a bounded, scrollable **Last submit**
preview and Stop session button. UP/DOWN scrolls the preview, while OK/touch or
BACK requests stop and returns to the owning group. Custom-template BACK retains
the previous choice. Both orientations use theme colors and existing fonts;
theme selection follows the existing apply-and-restart lifecycle. The registered
real-LVGL fixture exercises the production builders and input with radio, storage,
task scheduling and status-header telemetry faked. See
[portal behavior and validation](../wifi/README.md#evil-twin-captive-portal-templates).

Hardware acceptance on 2026-12-21 exercised the Evil Twin network browser in the
device's current orientation: live discovery on both bands, all five filters,
pause/resume, BACK from filters and the browser, and repeated entry/exit passed.
No target was selected or portal session started during those navigation checks.

**Authentication → Manage vault** provides password replacement with repeated
entry, named encrypted backup export and explicit whole-vault deletion. It uses
the same worker as the terminal and Companion, with pending/result/error feedback.
BACK cancels deletion confirmation to Manage vault; another BACK returns to
Authentication. Backup results show the SD path; see the
[restore procedure](../authenticator/README.md#manage-vault-password-deletion-and-backup).

**HID → Authentication** uses the shared themed menu/chrome for vault creation,
one-time accounts and USB passkeys. LEFT/RIGHT (or the small touch arrows beside
the account name) select previous/next accounts with wrap; the footer labels them
Codes and there is no Next account action row. Passkeys use a full status card
with one OK/touch USB toggle, red Stopped, green Active and amber pending state.
USB connected and waiting for USB are distinct states. Semantic status hues use
`ui_semantic_on_surface` to retain contrast on light cards. BACK during startup waits
before stopping; active BACK stops, and stopped BACK returns to Authentication.
The screen closes its poll timer and requests
vault cleanup before leaving; a Companion-owned vault is not closed by an observer.
Physical confirmation also works as an owned overlay on the existing Companion
screen. The confirmation dialog sizes itself to its content and rejects allocation
failure without leaving a partially interactive prompt. See the
[authenticator lifecycle and validation](../authenticator/README.md).
Rejected OTP imports show `Invalid URI` and guidance to check the Base32 secret
and parameters, retain BACK and never retry the import automatically. The shared
parser keeps malformed inputs from changing the saved vault.

**Settings → Date & time** owns region, time zone, automatic NTP and manual UTC
editing. Its live clock and saved preferences come from a copied service snapshot.
BACK from region/zone/manual editing returns to the clock menu; BACK then returns
to Settings, or Authentication when entered through its shortcut. The background
clock service continues after the presentation timer is released. See
[system time](../sys_time/README.md).

Step-by-step process for adding a new screen (feature) to TentacleOS using the
`ui_manager` architecture. Source of truth: `ui/ui_manager.c`,
`ui/include/ui_manager.h`, `ui/include/ui_metrics.h`, `ui/include/ui_theme.h`,
and the screens under `ui/screens/`.

**Example** used: a fictional **Bluetooth (BLE)** menu screen.

### 1. Add a screen id
The `ui_manager` identifies every screen by an enum value.

**File:** `ui/include/ui_manager.h`
Add a new identifier to `screen_id_t`:
```c
typedef enum {
    SCREEN_NONE,
    SCREEN_HOME,
    SCREEN_MENU,
    SCREEN_WIFI_MENU,
    // ...
    SCREEN_BLE_MENU, // <--- NEW ID
} screen_id_t;
```

### 2. Register the open function in the dispatch table
Routing is a dispatch table, not a `switch` inside `ui_switch_screen`.
`screen_open_fn(screen_id_t)` maps an id to the function that builds and loads
the screen; `ui_switch_screen` looks the id up there. If it returns `NULL` the
screen is treated as unavailable and the manager stays put.

**File:** `ui/ui_manager.c`
1. Include the screen header (created in Step 4):
```c
#include "ui_ble_menu.h"
```

2. Add a `case` to `screen_open_fn()`:
```c
static ui_open_fn_t screen_open_fn(screen_id_t s) {
  switch (s) {
    // ... other cases ...
    case SCREEN_BLE_MENU:
      return ui_ble_menu_open; // <--- NEW ROUTE
    default:
      return NULL;
  }
}
```

The NFC Classic emulation overlay uses a static card, field rings and status
while listening; packet counters and decorative animations would compete with
NFC response deadlines on the shared display SPI bus. BACK restores the card
picker and its animations. See [Classic transport](../nfc/README.md#classic-emulation-transport).

### 3. If the screen owns hardware or a task, register a stop hook
Screens that start a radio, a worker task, or a media player must register a
stop function in `screen_close_fn()`. `ui_switch_screen` calls it on the
outgoing screen before tearing it down, so the resource is always released on
navigation. Current examples: `SCREEN_SUBGHZ_READ` -> `subghz_receiver_stop`,
`SCREEN_NFC_READ` / `SCREEN_NFC_EMULATE` -> `nfc_manager_stop`,
`SCREEN_WAV_PLAYER` -> `ui_wav_player_stop`, `SCREEN_MP3_PLAYER` ->
`ui_mp3_player_stop`, `SCREEN_IMAGE_VIEWER` -> `ui_image_viewer_stop`,
`SCREEN_USB_STORAGE` -> `ui_usb_storage_stop`.

```c
static ui_close_fn_t screen_close_fn(screen_id_t s) {
  switch (s) {
    // ... other cases ...
    case SCREEN_BLE_READ:
      return ble_scanner_stop; // <--- release the radio/task on leave
    default:
      return NULL;
  }
}
```

This supersedes the old advice of calling `ble_init()` / `ble_deinit()` inside
`ui_switch_screen`. A plain menu that owns no hardware needs no close hook.

Settings groups connectivity, appearance, sound/haptics, power and system actions.
Theme is available only inside Interface. System & Firmware contains P4 update,
P4 restart, C5 update/status/boot/recovery and UART bridge controls.

The Wi-Fi root offers Connect to network, Hotspot, Scan & Recon,
Packet capture and Authorized tests. Recon groups surveys, channel/signal analysis,
client/probe/target observation, deauth detection, port scanning and wardriving.
Authorized tests contains Captive Portal and Deauth & frame tests. Captive Portal
contains Evil Twin and Common Portal. Common Portal asks for the SSID to advertise
and starts the captive portal without cloning a target BSSID.
Handshake capture lives in Packet capture, alongside raw/beacon/EAPOL PCAP modes;
separate section labels distinguish live monitoring from capture to SD.
These are navigation changes only; radio operations retain their existing behavior.
BACK from a tool restores its group and selection, then returns to the Wi-Fi root.

Connect to network keeps one live AP browser: OK opens the selected AP, then
**Connect** stops discovery before using saved credentials or opening the password
keyboard. BACK from details returns to that same list; BACK from the list exits.
Wi-Fi Survey opens continuous dual-band discovery immediately, without snapshot
or duration setup. Its AP dashboard includes authentication/WPS and a Network
details action with scrollable Security, Radio and Access point cards. Both
orientations use the selected theme and the shared control footer.


Opening the Wi-Fi or Bluetooth menu does not enable its radio or save a
preference. Wi-Fi stays off along the menu path to Ethernet sharing; BLE operations
acquire the radio when started and release it through their close hooks.
**Settings → Connections** contains Wi-Fi and Bluetooth submenus alongside
USB Native. Each radio submenu saves edits automatically on BACK and waits for
completion; a failure keeps the draft open for retry. Name/password editing uses
the contextual keyboard. Connect to network is the first Wi-Fi menu action.
That screen reuses saved Wi-Fi credentials and offers password editing after a
failed join. Its synchronized completion timer is closed before navigation, so
a late reply cannot open the keyboard on another screen. See
[Wi-Fi connections](../wifi/README.md#connection--management).
Quick-panel creation initializes both sliders from the loaded runtime configuration,
including brightness, before applying their values. Creating or recreating the panel
must not replace the saved brightness with a widget default or write configuration.

Holding UP opens the quick panel only on Home and the main coverflow menu,
including Wi-Fi and Bluetooth on/off switches backed by the same service.
Submenus and lists retain held-UP navigation without opening the panel.
It opens on brightness; tap UP to select the radio
row, LEFT/RIGHT to choose a shortcut and OK to apply it. Filled icons indicate
the applied preference; pending operations dim both radio controls. Compact spacing
keeps the panel inside the landscape display. Screen close hooks release the
keyboard/timer; a Service-owned worker completes independently after BACK.
Progress and apply/save errors appear on screen. See
[connection settings](../connection_settings/README.md) for fields and lifecycle.
Wi-Fi settings also expose Region: LEFT/RIGHT selects a country, OK applies,
and BACK cancels an unapplied region draft. The footer names the selected country;
progress/errors are shown in the status row. No screen IDs or return routes change.

Wi-Fi → Port Scan opens target/port configuration before starting. It supports
live gateway/subnet discovery, IPv4 ranges, CIDR and custom port lists/ranges, plus
TCP/UDP/Both selection and optional Ping first (off by default). Scan opens a separate execution view showing
current IP, phase, counters, progress and a flat IP:port/banner list. `PING xN`
shows discovery of up to eight addresses and the first IP in that batch.
With Ping first, **1/2 DISCOVERY** completes the entire interval and shows
probed/total IPs plus responders; **2/2 TCP SCAN** or **2/2 UDP SCAN** then scans those hosts one at a
time and shows completed/responding hosts and current ports. The bar measures
each phase separately. Cancelling discovery starts no port work; cancelling ports
keeps the partial port results. Its first BACK
stops in place; the second returns to setup. Themed layout supports both orientations.
UDP results show OPEN, OPEN|FILTERED (silence) or FILTERED (ICMP rejection).
Only OPEN increments the open counter; uncertainty and filtering have separate
counters. Saved rows retain protocol and state, with full labels in details.
Its Service worker publishes progress and saves all collected results to an
SD archive keyed by the scanned interval, keeping a bounded live preview. A new
scan of that interval replaces the old one, retaining the new partial data on
cancellation. Saved scans opens networks/intervals, then unique IPs, then their
ports and banner details. Results opens the current scan's IP list. LEFT/RIGHT
pages directly, without Previous/Next rows. The IP list includes Delete scan with
confirmation and asynchronous deletion; BACK returns one level. Eight entries
are read per page through a cancellable Service worker, including archives from
previous boots. SD errors appear on screen. The close hook also cancels pending reads. Neither SPI nor
file I/O runs in LVGL. See [port scanner](../port_scanner/README.md) for the full workflow.

### 4. Create the screen source
Create the files under `ui/screens/bluetooth/`.

**Header:** `ui/screens/bluetooth/include/ui_ble_menu.h`
```c
#ifndef UI_BLE_MENU_H
#define UI_BLE_MENU_H
void ui_ble_menu_open(void);
#endif
```

**Source:** `ui/screens/bluetooth/ui_ble_menu.c`. The current template:

```c
#include "ui_ble_menu.h"

#include "esp_log.h"

#include "menu_component_ui.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

static const char *TAG = "UI_BLE_MENU";

static lv_obj_t *s_screen = NULL;
static menu_component_t s_menu;

// Event-driven input: one debounced event at a time. The central pump only
// calls this while input is unlocked and no modal overlay is up. UP/DOWN also
// act on REPEAT for held auto-scroll; actions use PRESS only.
static void ble_menu_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);
  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav) menu_component_next(&s_menu);
      break;
    case INPUT_BTN_UP:
      if (nav) menu_component_prev(&s_menu);
      break;
    case INPUT_BTN_BACK:
    case INPUT_BTN_LEFT:
      if (press) ui_switch_screen(SCREEN_MENU);
      break;
    case INPUT_BTN_OK:
    case INPUT_BTN_RIGHT:
      if (press) { /* enter the selected item */ }
      break;
    default:
      break;
  }
}

void ui_ble_menu_open(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }

  s_screen = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

  s_menu = menu_component_create(s_screen, "BLUETOOTH", "/assets/icons/bluetooth.bin");
  // ... add items ...

  ui_input_set_screen_handler(ble_menu_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
}
```

Points that differ from older screens - all required for new screens:

- **Input is event-driven.** Register a handler with
  `ui_input_set_screen_handler(handler, ctx)`; it receives an `input_event_t`
  (`ev->button` in `INPUT_BTN_UP..BACK`, `ev->action` in
  `INPUT_ACTION_PRESS` / `RELEASE` / `LONG_PRESS` / `REPEAT`, both from
  `input_manager.h`). No `LV_EVENT_KEY` callback, no `lv_event_get_key`, no
  manual `main_group` focus, no `s_*_last` edge bookkeeping. The handler is
  cleared for you on the next screen switch. See
  [input-migration.md](input-migration.md) for the full pattern and gotchas.
- **Load the screen owned.** Use `ui_screen_load_owned(&s_screen, scr)` instead
  of raw `lv_screen_load`. When the object is freed on navigation, the slot is
  set back to `NULL`, so the screen never double-frees or dereferences a stale
  pointer. Do not manually `lv_obj_del` the previous screen in the open
  function beyond the guarded self-cleanup shown above.
- **Be rotation-aware.** Never hardcode `LCD_H_RES` / `LCD_V_RES` for layout;
  those are fixed panel constants. Use `ui_screen_w()` / `ui_screen_h()` from
  `ui_metrics.h` (they follow the live rotation). If the screen must reflow
  after a rotation change, call `ui_relayout_current_screen()`. When a component
  polls button levels directly, use `ui_nav_pressed(logical)` so it navigates
  correctly in landscape.
- **Schedule onto the UI thread from workers.** Any worker/radio task that
  needs to touch LVGL must marshal through `ui_async_call()` (the required
  wrapper around `lv_async_call`; it takes the UI lock first). Never call LVGL
  directly from another task.
- **Styling uses the theme.** Pull colors from `current_theme` in
  `ui_theme.h` (`screen_base`, `bg_primary`, `text_main`, `border_accent`,
  ...). For a protocol screen, set the active protocol with
  `ui_theme_set_protocol(PROTOCOL_BLE)` and read the accent with
  `ui_theme_get_accent()`, or use the per-protocol fields directly
  (`current_theme.protocol_ble`, `protocol_nfc`, `protocol_wifi`,
  `protocol_subghz`, `protocol_rfid`, `protocol_ir`, `protocol_lora`). Do not
  hardcode `lv_color_black()` / `lv_color_white()`.

### Independent icon colors

The value `icon_coverflow=original` preserves the built-in artwork byte-for-byte,
including its original shadows and highlights; the default purple palette uses it.
A hexadecimal value instead enables recoloring.
Theme files accept `icon_coverflow` for the main-menu coverflow and its native preview, and `icon_info` for the header's
small informational symbols. Built-in frame tint preserves luminance and alpha, including white/gray pixels.
Home shortcut images and fallback glyphs retain their previous `text_main` tint,
independent of the coverflow color. Explicit custom icon colors are respected.
Custom SD coverflow artwork retains its own colors, as before. Text retains `text_main`; battery and active-status
indicators retain their semantic colors. Both built-in JSON palettes and SD
`theme.conf` (`[colors]`) / `theme.json` (`colors`) accept these fields.

```ini
[colors]
icon_coverflow=original
icon_info=FFFFFF
```

For themes without these fields, each load derives `icon_coverflow` from
`border_accent`. The legacy default purple `834EC6` preserves original artwork.
The default `icon_info` follows the [main text on black](#black-page-backgrounds).
A dark `text_main` that resolves to white therefore gives the clock and SD
indicator the same visible color. Explicit icon colors still take precedence,
including black. No SD file is rewritten. The fallback works with older flash
assets after an application-only update. An assets/full deployment installs
the explicit built-in fields.

Native theme selection and Companion BLE/USB/embedded WebUI use the same P4
loader. Custom files can be uploaded/edited through the existing file protocol,
then selected through SET_THEME (0x004C) and THEME_STATUS (0x0064); no new wire
fields or client-specific parsing is needed. The WebUI's own browser palette is
independent of the selected device theme. `test_theme_icons.py` exercises JSON/CONF
colors, missing/invalid optional JSON fields and blue-to-purple legacy transitions.

The optional `border_selected` color controls focused/pressed borders in shared
list rows, buttons and keyboard controls independently of `border_accent`.
The selected row no longer creates a right-pointing selection chevron or reserves
space for it. The default purple palette uses green `00E676`. Customize the color
in `/sdcard/themes/<name>/theme.conf`:

```ini
[colors]
border_selected=00E676
```

For `theme.json`, use `"border_selected": "00E676"` inside `colors`; built-in
palette JSON accepts it on each theme. Six hexadecimal digits, optionally prefixed
by `0x`, are required; black `000000` is an explicit value. Missing/malformed values
are derived afresh from the loaded palette: legacy purple gets green, other
palettes mix the resolved main text color with the accent. A previous theme's custom
selection color is never retained accidentally. No existing SD theme is rewritten.
The native selector and Companion SET_THEME use the same loader and supported
screen rebuild; editing/uploading custom theme files uses existing Files controls.
An app-only P4 update provides the legacy green fallback; installing the explicit
built-in fields requires the P4 assets/full deployment. The browser's own theme
remains independent. `test_theme_icons.py` covers parsing/defaults/transitions;
`test_menu_allocation_ui.py` exercises row focus, changed colors, absent chevrons
and allocation cleanup with real LVGL.

### 5. Link from the main menu
The main menu (`ui/screens/menu/menu_ui.c`) is a data table: each
`menu_ui_item_t` carries a `target` of type `screen_id_t`. Add (or point) an
entry at the new id:
```c
{"BLUETOOTH",
 { /* icon frames */ },
 BASE_FRAMES, {NULL}, {NULL},
 SCREEN_BLE_MENU}, // <--- target
```
Selecting the item calls `ensure_radio_on(target)` and then
`ui_switch_screen(target)`; you do not write a per-item `case`.

### 6. Build system (CMake)
**File:** `components/Applications/CMakeLists.txt` (this is the `Applications`
component; there is no separate CMakeLists under `ui/`).

Sources are picked up automatically: `file(GLOB_RECURSE UI_SRCS "ui/*.c")`
globs every `.c` under `ui/`, so a new screen source compiles without editing
the SRCS list. Because it is a glob, **adding a new `.c` needs a reconfigure**
(`idf.py reconfigure`, or a clean build) to re-run it.

The only hand-maintained part is `INCLUDE_DIRS`: when you introduce a brand-new
screen *area* (a new folder with its own `include/`), add its include dir:
```cmake
  # --- ui screens ---
  "ui/screens/bluetooth/include" # note: screens/bluetooth/, there is no screens/ble/
```
An existing area (like `bluetooth`) already has its include dir listed, so a
new screen inside it needs nothing here.

---

## Long-running work and the watchdog

Screens run on the UI thread under the LVGL lock (`ui_acquire` / `ui_release`).
Two hard rules keep the device from freezing or rebooting:

1. **Always check `ui_acquire()`.** It uses a finite 1000 ms timeout and returns
   `false` if the lock is held elsewhere. The screen template already guards
   every access with `if (ui_acquire()) { ... ui_release(); }` - keep it that
   way. Never assume the lock was taken.

2. **Never block, sleep or loop while holding the lock, and never run a busy
   loop on the UI thread.** Rendering liveness is supervised by `sys_monitor`: a
   lightweight `lv_timer` bumps a render-progress beat (`ui_render_beat()`), and
   if the beat stalls - a lock held too long, a runaway callback, or a frozen
   LVGL task - the monitor does a controlled restart. Separately, a task that
   spins a core past 5 s trips the idle Task Watchdog and panics
   (`CONFIG_ESP_TASK_WDT_PANIC=y`). Either way the board recovers instead of
   freezing.

**Pattern for scans / captures / anything that takes more than a frame:** run it
in its own FreeRTOS task, not on the UI thread. The SubGhz receiver is the
reference - `subghz_rx_task` blocks on a queue (so it yields the CPU), never
touches the LVGL lock, and the screen (`subghz_read_ui`) only uses `lv_timer`
callbacks to refresh. Push results from the worker task back to the screen with
`lv_async_call` or an `lv_timer`; both run inside the LVGL task, already under
the lock. Create the worker with `xTaskCreatePinnedToCore` using a priority and
core from [`sys_prio.h`](../sys_prio/README.md) (radios / IO on core 0, UI-side
helpers on core 1).

## Input: event-driven handlers

Screens no longer poll the buttons with their own `lv_timer`. Input comes from
[`input_manager`](../input_manager/README.md) as debounced events, dispatched by
a single central pump to the active screen's handler.

To add input to a screen:

1. Write a handler `static void my_input(const input_event_t *ev, void *ctx)`.
   The event carries `ev->button` (`INPUT_BTN_UP..BACK`) and `ev->action`
   (`PRESS` / `RELEASE` / `LONG_PRESS` / `REPEAT`). `PRESS` is the debounced edge,
   so there is no `s_*_last` bookkeeping.
2. Register it at the end of your `*_open()` with
   `ui_input_set_screen_handler(my_input, NULL)`.

That is all: no timer to create or delete, no `ui_input_is_locked()` /
`msgbox_is_open()` guards (the pump handles them), and the handler is cleared for
you on the next screen switch. Use `REPEAT` for held auto-scroll and
`input_is_down(button)` when you need a continuous held state (games).

See `nfc_menu_ui.c` for the reference handler, and
[input-migration.md](input-migration.md) for the full pattern and gotchas. Legacy coverflow menus still use the LVGL keypad; the central guard disables
that path whenever an event handler or modal owns input. Octopet uses the same
event handler contract. Games and the BLE mouse can still poll continuous
controls, but their BACK action belongs to the central handler and their polling
is blocked during modal dialogs and consumed gestures.

### Gesture ownership and BACK

See the [navigation audit](navigation-audit.md) for route coverage, corrected
parent destinations and the remaining lifecycle findings.

Home opens the selected shortcut with OK and the main menu with DOWN. Features
return through their declared
parents. Screen changes do not retain a cross-application history, previews or
keyboard drafts. Settings remembers the selected row separately for its main
Audio & Haptics and System & Firmware lists; Infrared and Interface menus
also retain selection when returning from a child. System & Firmware uses the
shared settings list, with UPDATE OTA as its first entry.

The UI dispatches a short physical BACK as one `PRESS` **on release**, preserving
existing screen handlers and their parent destinations. BACK repeats and the
800 ms long-press event never navigate. Holding BACK for five seconds belongs to
the shutdown policy and does not perform a short BACK afterward.

Handler changes, navigation locks, keyboard transitions and message-box
transitions consume queued input and held buttons through release. Message boxes
also lock input during their closing animation. The LVGL keypad waits for release
instead of generating a click on the previously focused control. The quick panel
stops reading actions while a message box is open.

Run `python3 tools/highboy/tests/test_ui_navigation.py` for host regressions of
the production router (short/held BACK, modal close, queued input, keyboard and
legacy-menu ownership). Hardware validation should include Connections → Settings,
Wi-Fi scan → results/configuration, and cancelling shutdown from each screen.

## Screen power policy (auto-dim / sleep)

Screen wake shows a brief themed `Light sleep: X.Y s` notification for the preceding
screen-off interval, or a diagnostic when no sleep completed (rejection, short timer
gaps, an observed PM lock name, or busy/blocked). Measurement and LED admission feedback are documented in
[Power manager](../power_manager/README.md).

The default screen-off timeout is 120 seconds. Existing saved
`auto_lock_seconds` values are preserved; change Display settings to apply the
new duration to an already configured device.

`components/ui/components/power_policy` owns the always-on display power
behaviour in a single `lv_timer`, started once from `ui_init` under the LVGL
lock. It reads `input_last_activity_ms()` (from `input_manager`) and the
`screen` config (`g_config_screen.auto_lock_seconds`, `auto_dim`):

- After `auto_lock_seconds` of no input it sets the backlight to zero and calls
  `lcd_display_sleep(true)` to cut the panel. When `auto_dim` is set it first
  dims to a low level a few seconds before sleeping. Later inactivity ticks
  cannot reapply dim brightness while asleep: the backlight remains off and
  the [charging LED cadence](../led/README.md#p4-ownership-and-feedback) remains
  eligible until a wake condition occurs.
- The user's configured brightness is restored on the next input, so auto-dim
  never overwrites it. Transient changes use
  `lcd_apply_brightness` (no persist); see [st7789](../st7789/README.md).
- Any input wakes the screen. `power_policy_is_asleep()` gates the central input
  router so the wake press only wakes the display instead of also acting on the
  underlying screen.

Brightness changes in the dropdown update the same runtime configuration used
for DIM/wake and save it once through `tos_config`. A failed display-settings
save reports failure instead of showing a saved confirmation. Brightness preview
also updates that runtime preference immediately, so DIM/wake during editing
restores the preview; persistence still happens on save.

The display settings screen writes `auto_lock_seconds` / `auto_dim` / brightness
through `tos_config`, which is the sole writer of the `screen` config file.

`python3 tools/highboy/tests/test_power_feedback.py` exercises the production
inactivity functions together with backlight publication and LED selection on
the host. It verifies repeated sleep ticks and charge pulses across two periods,
with and without auto-dim, plus brightness restoration and the wake-press guard.

## Execution flow summary
1. User selects **Bluetooth** in the main menu.
2. The menu resolves the item's `target` (`SCREEN_BLE_MENU`), calls
   `ensure_radio_on(target)` (no radio change for the BLE menu), then
   `ui_switch_screen(SCREEN_BLE_MENU)`.
3. `ui_switch_screen`:
  - Looks the id up in `screen_open_fn()`; stays put if it is `NULL`.
  - Calls the outgoing screen's `screen_close_fn()` stop hook, if any.
  - Clears the previous screen (and the old input handler).
  - Calls the resolved open function, `ui_ble_menu_open()`.
4. `ui_ble_menu_open`:
  - Builds the screen objects (theme colors, rotation-aware layout).
  - Registers its input handler with `ui_input_set_screen_handler()`.
  - Loads the screen with `ui_screen_load_owned(&s_screen, scr)`.

**Done: the new screen is integrated, safe and navigable.**

Compact action/settings rows use `ui_list_value_row_create()` and
`ui_list_value_row_focus()`: one symbol, a single-line flexible title, and an
optional bounded value column. Power, C5 status, Bluetooth radio and Octobit
status share this layout and selection behavior. Octobit releases its refresh
timer before navigation, with an idempotent deletion fallback, and keeps navigation
available if refresh allocation fails. Octobit uses native scrolling
with the common scrollbar instead of translating a clipped list. The component
fixture exercises long titles/values and selection at 160, 240 and 320 pixels.
The date/time editor retains its field navigation but uses the shared card surface,
live screen width and theme text colors. Its host fixture checks field changes,
leap dates and content bounds in both orientations with the fallback font.

GPIO uses the common list container, scrollbar and control surface while retaining
its mode and level badges. Labels occupy one bounded line each. Closing the screen
stops polling and restores changed pins before navigation; deletion is an idempotent
fallback. Partial row/timer allocation failure releases the header session and
returns to the menu. The host GPIO fixture mocks the header driver and verifies
long labels, mode indicators, both orientations/themes and repeated release; it does
not validate electrical behavior on hardware.

Files uses the shared header/footer heights in both list and grid layouts. The
path bar retains the current directory, list/grid mode and depth indicators; long
paths and preview metadata stay within their lines. The host Files fixture covers
96-entry pooled selection, empty lists, long names and both orientations/themes.
Directory and preview storage is released on screen close, retaining the selected
filename for return navigation; repeated close preserves that name. Allocation
failure injection and repeated release are covered by the host Files fixture.
Directory and preview storage explicitly uses PSRAM; the unused text-gutter buffer
was removed. Allocation failure returns to the menu instead of scanning with null
buffers. These layout tests do not exercise a physical SD card or external viewers.
The text viewer uses the shared bounded vertical-scroll helper. Its host fixture
checks long wrapped text, theme colors, chrome bounds and replacing content with
empty text without retaining stale byte/line counts in both orientations.

The Connections menu uses the shared screen/menu and checks required resources
before enabling input. Its central close hook detaches widget polling. In UART
mode with no pending switch, the poll timer stops; an in-flight mux request or
active native USB keeps completion/power ownership until it can be released.
The Connections lifecycle fixture mocks USB and verifies these transitions.

## Shared control allocation

`menu_component_create` returns an empty handle if its root, header container,
list or footer cannot be created, deleting the partial menu. Callers must check
required handles and row counts before starting work. Optional breadcrumb text
can be absent when the global header policy hides it. Row/selector/toggle/intensity
creation preserves existing rows and their indices on failure; retrying does not
duplicate rotation callbacks. Toggle and intensity constructors clear their
handles if any required child fails. `test_menu_allocation_ui.py` injects failures
into these actual constructors and verifies cleanup, retained rows and retry.

Action tabs, footer groups and parsed key hints unwind their complete object tree
on allocation failure and return empty handles. `test_control_allocation_ui.py`
injects failure at every direct LVGL object allocation in these constructors and
checks that no child remains attached to the caller.

## Integrated background workers

C5 maintenance keeps the requested operation immutable while its worker runs.
BACK can leave the progress screen; completion updates bridge state but does not
navigate back or open a dialog on another screen. New actions remain blocked until
the pending operation completes, including after reopening the status screen.
The reboot progress screen follows the theme and must be created before starting
its worker. The host lifecycle fixture exercises navigation during completion,
busy input, failed progress/task creation and ROM-mode bridge state with mocked
maintenance calls; it does not perform a hardware reset.


The WAV player uses shared buttons and theme-derived surfaces, with a responsive
content width and bounded filename/queue labels. Its host layout fixture covers
long filenames in both orientations and palettes. Its close hook removes the
refresh timer before stopping playback. The microphone spectrum requests capture
shutdown and removes its render timer before navigation; reopening waits for the
previous task and refuses a second capture while it is still stopping. A missing
render timer prevents capture startup. Recorder closes its status, overlay and
hide timers together. Its overlay uses the shared themed card and progress bar;
all overlay widgets and its refresh timer must exist before a worker starts.
Failed creation deletes the partial overlay and leaves the menu available. A
pending hide timer is cancelled before reuse. The status line reserves space
below the list in both orientations, including menu rotation. An unfinished recording/save remains worker-owned and
prevents reopening until it finishes. Speaker playback also releases its retained
menu screen and timer on navigation. Its title, plot, progress and count use the
chrome content bounds, verified by the host speaker fixture in both orientations.

Packet Lab uses shared chrome and the selected theme for its live plot, labels
and grid. Its six modes keep labels within the content bounds in portrait and
landscape; the host `test_packet_view_ui.py` fixture checks this with long text.
Capture starts only after view allocation succeeds. Navigation requests capture
shutdown before destroying the view; the worker retains responsibility for closing
the radio session and PCAP. These host checks do not validate RF capture on hardware.

The Power screen and P4/C5 console refresh timers stop in `screen_close_fn()` before
navigation, with guarded deletion callbacks as a fallback. Reopening the C5
console does not clear an outstanding link-sync operation or start a duplicate
worker; log history remains independent of the screen. SD Health also cancels
a deferred benchmark on navigation before it starts writing to the card.

Affected screen and boot worker creation sites use `SYS_PRIO_*` and
`SYS_CORE_*` directly. Native RFID cancellation/results are synchronized and
field cleanup remains with the reader task; see the
[RF frontend reference](../rf_frontend/README.md). The native Muse PTT owner and
its recording/control split are documented in [Muse](../muse/README.md).


## Native P4 application update

The P4 Update screen now checks the actual SD image and installed firmware version.
A pinned native worker performs the SD check/update and publishes bounded status;
the UI timer only renders it. The screen has no simulated version, simulated
progress or UI-triggered reboot. Only successful native OTA selects/reboots the
image. Reopen/delete does not leave a worker with LVGL pointers. See the
[OTA behavior and validation](../ota/README.md#native-p4-update-screen-and-failure-handling).

## Black page backgrounds

All built-in pages use black backgrounds, including the shared header and footers, menu
surface, built-in arcade games and IMU canvas. Theme loading normalizes
`screen_base` and `bg_primary` to black after reading flash or SD palettes, so
existing SD themes do not restore the old purple page backgrounds. Cards,
buttons, selection fills, protocol accents and media content keep their colors.

Main and secondary text colors below luminance 96 are replaced with white and
light gray respectively. Owned screens inherit the main text color for labels
without an explicit color. Dark text on filled badges/buttons retains its
explicit style; their contrasting fills remain unchanged. An app-only P4 update
applies this policy without rewriting theme files or rebuilding assets.

Home and the Apps library take their card, text, focus and icon colors from the
active theme. The original mascot and media artwork retain their source colors.
Home uses the event input path. Settings is its permanent first shortcut and
the only default; the remaining shortcuts come from manually pinned main-menu
apps. Hold OK on a main-menu app to pin/unpin it; Settings cannot be unpinned.
LEFT/RIGHT selects shortcuts, including additional pages, and OK opens the
selection. No recent-app history is recorded or displayed. Portrait shows the
date, mascot and shortcuts vertically; landscape places the mascot beside the
date and shortcuts. The mascot animation and 30-second date refresh pause when
the screen dims or sleeps and resume on wake. Both are stopped by the central
close hook and an idempotent screen-deletion callback. No binary font is loaded just for the
Home date. Home leaves the breadcrumb title empty; the redundant HIGH BOY caption is not shown below the status bar.

The shared footer has a bounded hint label. Long hints scroll inside its margins;
normal menu hints stay short. Companion uses the compact `BACK Stop` hint;
the main connection text explains that BACK ends the session. Menu row labels use their remaining flex width;
toggles, selectors and intensity controls occupy layout space instead of covering
the name. Selected long names scroll; unselected names use an ellipsis.

The unused `hb_spectrum` channel-canvas and `error_ui` toast were removed after
checking all source references. The stale spectrum include in Wi-Fi Scan and the
error include directory in Applications CMake were removed with them. Active
Wi-Fi visualizations retain their existing implementations, and user feedback
continues through the shared notification/message-box components.

`ui_scroll` owns scrollbar styling and bounded vertical movement. Its themed
native LVGL indicator follows the actual content geometry and disappears when
there is no overflow. There are no separate track/thumb objects, indicator timers
or position animations to stop during sleep. `menu_component_attach_scroll()`
and `menu_component_scroll_content()` delegate to this component for custom content.
Manual directional scrolling in text, console, chat, signal detail and PC metrics
uses the shared scroll component.

Muse uses shared screen chrome, a themed reply card and the standard cancel-first
confirmation dialog. Its upstream character renderer remains unchanged. Status,
detail and replies stay above the shared footer in portrait and landscape. The
render timer and display hold start only after all required widgets and the PSRAM
avatar buffer exist; failure leaves BACK available without starting a service.
Closing cancels any pending confirmation and removes the render timer/display hold.
`test_muse_layout_ui.py` exercises the production screen with real LVGL and mocked
service/renderer calls, checking geometry, themes, confirmation and allocation
failure. It does not validate audio, networking or pairing on hardware.

Muse replies use `ui_scroll_move()` with bounded offsets. Animated selection
reveal uses `ui_scroll_reveal()`; intentional immediate positioning for incoming
messages or scan rows remains immediate. Console/chat follow state stays owned by
the screen. PC metrics and Muse replies also apply the common vertical style.

IR remote keys and AC settings retain their device-specific arrangement, but
share `control_skin` surfaces, selection and pressed feedback. If the brief
feedback timer cannot be allocated, the normal selection is restored immediately.
AC settings use the common value rows with a responsive width and a larger value
column; selected long manufacturer names scroll within that column. Remote key
labels stay on one line. The IR controls host fixture checks both layouts and
palettes/orientations plus feedback timer failure without sending IR signals.
Navigation cancels the visual and universal-code timers and frees the loaded
IR file; deletion is an idempotent fallback. An AC transmission already in flight
finishes independently, with generation checks suppressing obsolete UI feedback.
IR file storage and rename are shared through `Service/ir/ir_store.c`; screens
retain presentation and input ownership, while Host Link uses the same storage
semantics.

IR Burst also uses the shared card surface and chrome bounds, with a bounded
single-line filename. Its close hook cancels the sequence before navigation;
allocation failure returns to the IR menu without starting transmission. The
signal-wave component cleans up partial widget allocation. The burst host fixture
checks empty/content states, long filenames, orientation/theme, repeated close
and timer allocation failure with transmission mocked.
IR Send uses three pooled file rows and the shared virtual scroll window for all
entries returned by the storage catalog, replacing its former 20-row UI limit.
The picker needs no polling timer. Its transmission card uses the same row, keeping
filenames/protocols bounded in either orientation. Its close hook and deletion fallback cancel both
feedback timers; the sending view and completion timer are created before
transmission starts. IR Learn shows protocol and decoded values in the same shared row, then
closes its capture session and polling timer
on navigation, with deletion fallback and checked initial UI allocation.
Its receive animation shrinks to the available body height in landscape, above
the signal preview and footer. Shared `waves` rings follow their container size;
partial allocation releases the entire indicator. The wave fixture exercises all
animation phases in compact/full sizes and injected allocation failures. The IR
send host fixture covers card bounds, long text, 64-entry pooled selection, empty
lists and timer shutdown; actual IR
transmission remains a hardware check.

GATT navigation cancels its refresh timer immediately, clears queued jobs and
notifies the worker to release its remote client. Screen/timer allocation happens
before starting discovery. A deletion hook covers direct destruction; the host
fixture checks repeated close and deletion with and without a worker, without
claiming Bluetooth hardware validation.

Bluetooth MouseAir uses the same `control_skin` surfaces and focus state for
its pad and action keys, replacing a fixed purple focus color. Button labels are
bounded to one line. Checked screen/control/timer allocation unwinds HID ownership
and returns to the Bluetooth menu on failure. Its host fixture tests both themes
and orientations, long labels and timer-failure cleanup with HID mocked.
The pairing view uses the shared root and responsive wave indicator, with status
below the animation and above the footer. Its timer is allocated before HID starts;
failed initialization stops polling and retains a readable error/Back path. Host
checks include pairing geometry, timer failure before HID and failed HID startup.
LoRa Radio Lab, telemetry, traceroute, Secure DM and MQTT release their UI timers
through explicit close hooks, with guarded deletion as a fallback. Radio Lab also
stops its screen-owned receiver; leaving the other views keeps the existing mesh
and MQTT services running. Radio Lab uses shared cards and a bounded scrolling
body with UP/DOWN navigation, preserving LEFT/RIGHT frequency selection. Its
refresh timer must exist before receiver startup. Host lifecycle fixtures exercise
production close/delete callbacks; radio and mesh behavior require hardware.
Traceroute uses shared list rows for node selection and numbered hops, with node
IDs and roles as details. UP/DOWN scrolls the complete route; the former local
card, index-badge and staggered-entry styles are removed. Real-LVGL fixtures
check 64 picker entries and 32 hops in both orientations/themes.

Secure DM contacts use the shared two-line list with fingerprints as details;
message bubbles use theme backgrounds and text rather than fixed purple/white.
Telemetry uses shared cards for its plots and shared value rows for neighbors,
with semantic warning/error colors and themed unknown values. Both retain their
specialized content and scrolling between the common header/footer. Telemetry
checks control and timer creation and unwinds the screen on failure. Real-LVGL
fixtures cover 32 secure contacts, telemetry neighbors, long names, orientation,
theme and telemetry timer failure; service acquisition is mocked.

The P4 update screen uses theme text/progress colors and chrome-relative bounds
for version, status, progress and image path in either orientation. Its explicit
close hook removes presentation polling without interrupting an OTA worker.
Control allocation failure unwinds before starting a worker; timer failure leaves
an error display with BACK available. Host tests mock OTA and check these UI
contracts, including long version/path/status strings; they never flash a device.

The shared list component also supplies `ui_list_empty_create`: a centered themed
card with a file-type icon and bounded title/detail labels between the common
chrome. NFC saved cards and emulation reuse it instead of separate empty-state
cards. Partial allocation deletes the entire card; host tests cover long labels
and child bounds in portrait/landscape and both theme palettes.

SD Health reuses shared cards and focus styling for its summary, speed tiles and
test action. Summary fields reserve separate widths for card name, filesystem,
capacity and used/free values. Allocation failure unwinds before registering input;
opening remains read-only. LoRa Companion uses the same card surface and fits its
pairing PIN, waves and connection card in both orientations; it starts the app
connection only after the display and polling timer exist. Their host fixtures
mock storage/connection services and exercise both themes/orientations.

The Wi-Fi client map retains its channel-group topology, using shared card
surfaces and focus states. A fixed minimum vertical spacing prevents overlap with
12 clients; common scrolling reveals the selected client. The right column tracks
screen width. Signal colors use the semantic palette. Real-LVGL tests cover one
and twelve channel groups in both orientations/themes; scan acquisition is mocked.

BLE device search uses the shared card and semantic signal colors. Search waves,
empty state and radar fit the chrome content in both orientations; the selected
device reserves a separate RSSI column and truncates long names/vendor labels.
Only an active search owns a status timer, released by the close hook and guarded
delete fallback. The existing bounded scan worker may finish after navigation;
its completion only rebuilds the current scan screen. The host BLE scan fixture
checks actual builders with real LVGL, long labels, both orientations/themes and
idempotent timer cleanup; it does not simulate radio acquisition.

The BLE keyboard likewise fits its pairing indicator and captions inside the body.
Its console uses the shared card and vertical scroll, with height derived from the
chrome bounds; typed text follows the bottom. Screen deletion cancels its timers
and releases HID. UI/timer allocation precedes HID startup, and failed console
creation never enables key input. The keyboard host fixture checks both states,
orientations/themes, long output, timer failure and repeated stop with HID mocked.

`control_skin_card_create()` centralizes checked card allocation, non-scrolling
surfaces and theme styling. Companion success, BLE scan cards and the HID keyboard
console use it instead of separate `lit_panel` implementations. The allocation
fixture includes card creation failure. Companion/PC Monitor QR tests use the
actual 32-pixel footer; compact caption spacing preserves three pixels per QR
module and the quiet zone in landscape.

`button_ui` delegates surfaces and selected/disabled states to `control_skin`.
Its label uses the remaining flex width with a bounded single-line height;
long selected labels scroll without covering icons or status dots. The shared
component fixture checks narrow buttons and state changes as well as file rows.

`ui_list` owns file-row layout, themed surfaces, selection and icon placement.
Rows have separate single-line filename and metadata labels; neither can grow
vertically into the other or cover adjacent rows. `menu_component_add_file()`
uses the same row in menu-backed pickers. The Files explorer retains its grid and
preview modes, while its list uses shared rows and a viewport-sized reusable pool.
`ui_list_window` supplies virtual leading/trailing space so native scrolling
represents every entry, rather than only the instantiated rows. It owns no timer
or data buffer; its two spacer objects are deleted with the content.
File scanning, filtering, actions and storage ownership remain with each caller.
IR library pages use LEFT/RIGHT, without adding Previous/Next pseudo-files to the
list; source switching and per-directory selection restoration remain available.
NFC Saved, Emulate and Write use `nfc_ui_file_row()` to format protocol and complete
UID consistently; operation-specific card details and confirmation remain separate.
The protocol archive also uses pooled shared file rows. It scans filenames for
ordered neighbors and the full scrollbar count without allocating an object for
every file; open/rename/copy/delete results retain their separate detail view.
The Game Boy ROM library uses the same pooled rows and virtual scrollbar beside
or below its cover preview, according to orientation. Its close hook releases the
cover and polling timer before navigation; the controls overlay can be cancelled
without launching the emulator. `test_gb_library_ui.py` verifies navigation,
empty/repeated entry, emulator return and content/footer bounds in both
orientations and themes using mocked storage/emulator boundaries.
The Doom launcher uses the common themed chrome and message card with a wrapped
WAD path. It starts the engine only after the required loading widgets exist;
allocation failure returns to the games menu. The engine's direct-panel rendering
and reboot-on-quit behavior remain unchanged.

Snake and Breakout keep their full-screen playfields but use the shared themed
card for pause/end messages. Their builders check required objects before starting
the game timer, unwind partial screens, and stop timers on central close or guarded
DELETE. The game layout fixture covers both orientations/themes, failed object
creation and timer fallback; gameplay and stored scores are mocked.

The excluded Flappy, Octopet and legacy Motion screens and their headers have
been removed; the active IMU monitor is preserved.
BLE grid/status cards use the common control skin and selection state. Their
status group fits the shared content bounds in both orientations; radio behavior
is unchanged.
The legacy unreferenced footer, spinner, chart, decorative Sub-GHz scope and
`hb_signal` helpers have been removed after checking all source consumers,
along with unreachable RFID mock-emulation/clone views. Native RFID now uses the shared asynchronous service for actual read, emulation
and supported blank-tag programming; see [RFID](../rfid/README.md).

`tools/highboy/tests/test_ui_components.py` exercises the production list,
scrollbar, skin and file icons with real LVGL: long labels, all icon types, empty
and overflowing lists, bounded movement, repeated deletion, two themes and both
orientations. It replaces the old manual-thumb geometry fixture. This is host
evidence, not hardware validation.

Apps descriptions are bounded above the footer in both orientations.
The Apps close hook detaches and releases cover/registry images before leaving;
a delayed DELETE from an earlier screen cannot release a new screen's registry.
The SD application list uses the shared themed screen root and menu, checks each
row before enabling launch input, and also has an explicit close hook. Icon
widgets are removed before dropping cached image descriptors and freeing registry
data. `test_apps_lifecycle_ui.py` checks release order, repeated close and stale
DELETE isolation with actual LVGL objects and a mocked registry.

Snake and Breakout derive their playfield from the logical display size, including
landscape. Their UI overlays use theme text/surface colors; gameplay objects keep
their semantic game colors. Central stop hooks remove their timers synchronously,
and gameplay does not advance while system dialogs or navigation locks own input.

The display draw buffer remains RGB565. Home/Apps cards and shared menu gradients
use an ordered 8x8 dither at final 5/6/5-bit quantization instead of uniform-color
bands. A 32-pixel-wide RGB565 tile is generated once in checked PSRAM (at most
20,480 pixel bytes per object), repeated horizontally and clipped by LVGL to the
card radius. Each object releases its image cache entry and allocation on deletion.
No timer, per-frame generation or internal-RAM fallback is added. Equal colors use
no tile; allocation failure leaves a solid themed background. Menus use opaque
rows so alpha blending does not quantize the dither a second time. Rebuild screens
on theme/orientation changes; this helper is for newly created, fixed-height objects.
Artwork and other custom gradient renderers are not changed by this helper.
`tools/highboy/tests/test_ui_gradient.py` checks dark-ramp average color, endpoints,
height bounds, PSRAM allocation failure, registration failure and deletion ownership.

## Companion connection screens

Companion opens a Bluetooth/WebUI selector. Starting either transport reserves a
single authenticated controller and holds local navigation on a dedicated status
screen. BACK requests asynchronous cleanup and returns only after the transport
and its remote peripheral workers are stopped. A failed startup keeps BACK
available. The browser cannot inject buttons into this exclusive screen.

Bluetooth and PC Monitor show the 64-character PSK QR; WebUI shows a local URL
with the PSK in its fragment, which the browser removes immediately. OK toggles
the QR and readable key. PC Monitor keeps its existing telemetry/navigation
behavior; it is separate from the exclusive Companion lifecycle. See
[authentication and browser deployment](../host_link/README.md#browser-companion).
A confirmed WebUI deep-sleep request closes Companion first. After transport and
resource cleanup, the Companion timer consumes the one-shot service request and
opens the existing deep-sleep screen. Its countdown, USB/radio checks and BACK
cancellation remain unchanged; the service never navigates LVGL directly.

The shared `components/psk_qr` view fits chrome/content bounds. PSK QR uses
version 5 and URL QR version 6, integer scaling and a four-module quiet zone.
URL QR permits a two-pixel module in landscape; a failed encoding/allocation
leaves the complete text key and address available.
The QR is static, with black/white scanner colors centralized in `ui_semantic.h`;
labels and screen surfaces follow the selected theme, including SD themes.
Theme/orientation rebuilds release the old view and generate a fresh one.

QR scratch and 1-bit pixels allocate explicitly in PSRAM. Scratch is released
after encoding; pixel storage belongs to the canvas and is released on view
cleanup/deletion. The screen close hooks clean the view before navigation.
Failure to allocate/render a QR leaves the complete text key available and
reports an error. Missing PSK and timer errors keep BACK usable; radio startup
requires the status timer. No QR or PSK file is written to storage.

Use the host LVGL build prepared by `tools/highboy/tests/test_keyboard_ui.py`.
`tools/highboy/tests/test_psk_qr_ui.py <lvgl-host-build>` renders the production
widget and both screens against host LVGL, checking bounds, centering, quiet
space, text toggling, themes, both orientations, allocation failures and cleanup.
Its PPM captures use a fixed test PSK and can be decoded independently; they are
not evidence of scanning the physical LCD.

## Theme path limits

Selecting a different theme asks for APPLY or CANCEL before changing the stored
theme. BACK/cancel keeps the current configuration and does not reboot. APPLY
checks the save result before restarting; a failed write restores the in-memory
theme name and leaves the selector usable.

SD theme names must fit the persistent 32-byte theme field (31 bytes plus NUL).
The selector skips longer names with a warning instead of saving a shortened
name that could identify another directory. Theme file and asset paths use
checked joins. `ui_theme_load_from_name()` returns `ESP_ERR_INVALID_SIZE` for an
oversized name without reading files, changing colors or unloading assets.
The existing flash fallback for a missing valid SD theme is retained.
Companion theme commands reject oversized names and embedded NUL bytes before
saving or scheduling a reload; an optional final NUL is accepted.

## microSD filesystem and formatting

The card-connected dialog reads the mounted filesystem type from the VFS, just
as Storage and SD Health do; it does not assume FAT32. Under Settings > Storage,
**Format SD: exFAT** explicitly selects exFAT, while **Format SD (auto)** lets
FatFS select the type. Both require confirmation that all files will be erased.

Formatting runs in a background worker. Its overlay displays the current FatFS
stage and a determinate 0–100% bar. Completion is weighted by filesystem stages,
with sector-count progress within exFAT's bitmap/FAT loops; it is not elapsed-time
progress or a full-card erase percentage. 100% requires successful format,
remount and volume labeling. CANCEL (touch, OK or BACK) requests cooperative
cancellation between writes. The current SD command must finish/timeout first;
the worker is never killed and the card/context remain owned until cleanup.
The overlay says "Cancelling..." until that finishes and reports cancellation
separately from failure/success. An interrupted format may leave the SD unreadable.
Other storage actions remain blocked while the worker owns it. Overlay deletion
and screen recreation do not leave worker references to LVGL objects. The close
hook removes the UI polling timer and detaches the view without aborting a format.
Reopening resumes progress polling or presents the completed result. Storage
actions use the shared button surface and selection, with a warning marker on
format actions. The host format fixture checks close/reopen while the worker is
active, completed results and timer-allocation failure.

The built-in games menu no longer includes the experimental 3D scene. Its
renderer, embedded mesh/texture, host service and startup hooks are removed.
Game Boy, Doom and external app discovery retain their existing behavior.

## Coverflow navigation timing

The main coverflow and its independent preview show the selected category name
between the navigation arrows, without pagination dots below it. The former
BadUSB category is **HID**. Its only child is **BadUSB**, containing the existing
functions. BACK follows functions → HID → coverflow; BadUSB's internal pages
still return to its function list, and the USB mouse returns to BadUSB.
The coverflow selection survives the round trip. HID reuses the former category's
screen ID so existing Home favorites continue to open the category; BadUSB uses
an appended screen ID, leaving other IDs unchanged.

The native HID entry uses the shared themed menu and is passive: opening it does
not start a script, scan files, or acquire USB/BLE resources. Button and touch
activation require the current screen; allocation failure keeps BACK available.
The WebUI mirrors HID → BadUSB with an explicit return to HID. The Host Link
BadUSB category/opcodes remain unchanged for HTTP, BLE and USB clients.

Main menu, theme selection and IR remote selection use `ui_carousel_slot` and
shared five-slot poses. Main menu/preview retain the larger profile, while theme
and IR share the compact profile; IR glyph scaling remains specific to its art.
The component owns circular selection, depth and pose data, without tasks,
timers or allocations. `test_carousel_geometry_ui.py` verifies wraparound,
unique visible slots, invalid/empty collections and extreme index bounds.

The main carousel transitions in 160 ms; the theme carousel uses 180 ms. The
main menu waits until its card animations finish before accepting another
directional event, opening an app or changing a favorite. Events received during movement are discarded,
not queued; the guard checks active LVGL animations instead of a fixed delay.
BACK remains available during movement and preload. Shared content fades use
120 ms. The 80 ms native-entry guard consumes the initiating held gesture until
release. Worker shutdown can
still take longer than the visual transition. The input regression suite is
`tools/highboy/tests/test_ui_transitions.py`.
`test_menu_preload.py` also verifies the animation guard, BACK during movement,
and idle navigation while preserving decoder deduplication, preloading and cleanup.

On opening the menu, the visible images load first and navigation is immediately
available. A 20 ms UI timer preloads one remaining item/frame pair per idle tick;
it pauses during item animations to avoid competing with rendering. Preloading
never resets the selected item or its pose. All distinct icon and base frames
are decoded and pinned in the LVGL image cache for the menu's lifetime, including
the side views. Decoder handles live in PSRAM; shared bases and repeated glyphs
are pinned only once. The central close hook cancels pending preload and releases every
handle before navigation; a guarded DELETE callback is an idempotent fallback.
This permits cache eviction without letting an old root release a new preload. Allocation or decoding failure releases the pins
and retains on-demand loading. Rapid navigation to a not-yet-preloaded image can
still require a synchronous load. Display DMA buffers and the separate coverflow
preview decoder ownership are unaffected.

Built-in Coverflow icons (including side views and previews) follow
`icon_coverflow`; shared bases retain `border_accent`. The theme palette adapter
leaves icon pixels untouched in `original` mode; otherwise it tints ARGB8888
pixels, including neutral white/gray, preserving intensity
and alpha. Bases retain their neutral highlights and shadows. It uses the
existing PSRAM draw buffer once when decoded, without another
persistent image copy or work on each animation tick. Theme changes invalidate
the decoded cache only after `lv_init()` has created it (boot loads the theme
before LVGL initialization), and switching back to a built-in theme clears SD overrides.
Custom frames resolved from `/sdcard/themes/<theme>/frames/` retain their original
colors. Use the packaged BIN filenames (`wifi_frame_0.bin`, side frames
`wifi_frame_1.bin` and `wifi_frame_2.bin`, etc.); missing overrides fall back
individually to themed built-in frames. This existing theme asset override is
not an arbitrary-format icon picker: images must use the supported LVGL BIN
format and suitable dimensions.

Larger packaged frames use lossless LZ4 BIN encoding. The asset manager decodes
these with LVGL's bundled LZ4 library into the same ARGB8888 cache buffers; raw
flash/SD images remain supported. A checked PSRAM scratch buffer exists only
during decompression. Invalid lengths, unsupported compression and allocation
failures reject the image without retaining that buffer. See
[asset generation and deployment](../storage_assets/README.md#v203-p4-assets-build-and-flash).
`test_assets_compression.py <native-lvgl-build-directory>`, run with the image
converter's Python environment, compares all generated frame pixels, exercises
malformed files, SD preloads, cache eviction and allocation failure with real LVGL.

### Octobit empty state

The shared Octobit component used by Sub-GHz Saved/Send empty states loads
`/assets/img/octobit_portrait.bin`, generated from the existing 41x42 portrait.
Its scale and pivot match that image; there is no packaged `img/octobit.bin`.
The portrait is already used by About and Octobit Status. An application-only
update fixes this reference when the installed assets contain the portrait;
otherwise the matching assets image must also be installed.

### USB Storage with an unavailable SD

USB exit no longer depends on successfully mounting the card. After USB I/O has
stopped, the backend attempts one bounded CMD12 recovery if the first mount
fails. A persistent failure displays `USB stopped; SD unavailable`; BACK returns
to Home without launching another exit worker. The card remains quarantined and
Storage cannot re-expose it until restart. Normal host eject confirmation and
successful return to Files are unchanged.

## Live battery display

Header, dropdown, Battery and Power consume the battery service. A qualified
gauge supplies percent when available; otherwise valid voltage supplies the
shared filtered estimate, displayed as `~NN%`. Unavailable telemetry shows `--`.
The header and its static snapshots show only the battery icon and its power-state
symbol, without percentage or voltage text. Percentage and voltage remain in the
battery details and quick panel.
The four header battery levels represent 0–24%, 25–49%, 50–74% and 75–100%.
During actual charging, an object-owned LVGL animation cycles those frames at
approximately 350 ms per frame.
Pausing, finishing charge or losing telemetry restores a static icon. The header
and its snapshots retain the last valid battery level for at most five seconds
during unavailable telemetry, without a charging/USB symbol or animation. The
grace period is measured from the last successful read, never extended by failed
reads. Persistent failure shows the gray icon and `?`; a valid absent-battery
report clears the cache immediately. This presentation-only cache is not used
by charge control, shutdown or sleep decisions. Lightning
means actual charging, and USB means external power. Static overlays use the
same renderer without rebinding or animating the live header. Header replacement
cancels the old animation; object deletion also releases it. The dropdown's
continuous fill remains tied to the reported percentage.

**Settings → Power** is the single Power & Battery dashboard. The themed hero
shows the estimated percentage, voltage, source and charging state; the shared
scrolling action list contains Charging, Charge limit, Net current, Battery saver,
Deep sleep, Supply & charge info, I2C Scan, Registers and Power Off. The info dialog
retains the service's blocked reason, USB input limit and estimate qualification.
LEFT/RIGHT on Charge limit selects and persists 300, 500, 600, 700 or 900 mA;
OK also advances the selection. Existing source/profile/fault guards and charger
rounding remain unchanged. Failed saves preserve the previous limit. The former
Battery route delegates to this same implementation for existing shortcuts.
The screen consumes cached service snapshots; entering it does not initialize the
charger or perform ADC conversions in LVGL. Deep sleep returns to Power.
Its **Battery saver** row persists the power-saving preference (enabled by
default). On P4 it allows guarded light sleep on a dark idle Home/main
menu, and deep sleep after 10 eligible idle minutes (BACK wakes to a fresh boot).
Disabling it pins maximum frequency and disables automatic CPU sleep. On C5,
active operations veto sleep and display-off selects a longer idle window.
The [power manager](../power_manager/README.md) owns this policy and the bridge
worker applies it outside LVGL, including storage and deep-sleep preparation. A failed save retains the previous setting and
is shown on screen. Its explicit
Registers/I2C Scan diagnostics remain user-triggered. V2.03 low-cell alerts and
shutdown still use voltage thresholds while the percentage is estimated.

The battery refresh timer is stopped by the central close hook; a DELETE
fallback checks the owning root so deletion of an old screen cannot cancel the
new screen's timer. Screen refresh timers are released on close. USB presence alone does not imply
full charge. The service's hardware guards remain active for every UI request.
While the backlight is lit, normal charging is indicated on screen without a
continuous charging LED. Screen-off charging uses a 200 ms red pulse every
10 seconds; charge completion permits one green pulse of at most one second.
Application events and activity patterns take priority throughout their cadence.
See [LED](../led/README.md) for brightness caps and alerts, and
[battery service](../bq25896/README.md) for qualification and charge limits.


## IMU motion monitor

The monitor is in `Applications/ui/screens/imu`. It consumes snapshots and
requests from `Service/imu`; sensor transactions and calibration belong to the
service and `Drivers/qmi8658a`. The sampling worker never touches LVGL.

The entry is Settings → Audio & Haptics → Motion / IMU. OK recenters, UP
recalibrates, RIGHT toggles raw data/3D, and BACK exits. After the service exhausts
automatic recovery and stops, UP retries startup. The layout uses `ui_metrics`
for 240×320 and 320×240. Canvas dimensions and projection
scale follow the available content area, leaving header, values and footer visible.
Warm-up, calibration, stale samples, automatic recovery and failures have explicit
status text. Canvas background, axes and labels use the selected theme; the mesh
retains its material colors.

`screen_close_fn()` registers `ui_imu_monitor_stop()` before navigation teardown.
The delete event is an idempotent fallback and frees the screen-owned PSRAM model,
pixel and depth buffers. The refresh timer is created before starting the worker;
failed allocations/model loads/timer creation/start leave an error page with BACK
available, without a display hold or a newly started sensor worker.
Only a screen that started the service requests its stop, so the delete fallback
does not report the same shutdown twice. A worker that stops after a sensor error
also releases the screen's display hold. Error notifications are deduplicated;
an actual shutdown timeout leaves cleanup with the service, not the UI.

The model is `/assets/models/highboy_imu.bin`, loaded into PSRAM. Deploy the asset
with the P4 app; an app-only update does not install assets. Its format and source
mesh are verified by `python3 tools/highboy/build_imu_mesh.py --check`.

Run `python3 tools/highboy/test_imu_motion_ui.py --output /tmp/imu-ui` for actual
LVGL renders in portrait/landscape with simulated samples, controls, repeat
entry/exit, missing/corrupt models, injected allocation/start failures, retry and
display-hold release. These checks do not establish physical sensor accuracy or
on-device rendering speed.

## Responsive activity layouts

Device selection grids retain the selected item and scroll it fully into view.
Card titles keep one line: inactive long names use an ellipsis and the selected
name scrolls. Compact directional glyphs keep activity footer hints readable
within the portrait width.
IR controller keypads, Power actions, C5 actions and BLE Radio use the shared
native themed scrollbar; About and SD Health allow UP/DOWN content scrolling.
Wi-Fi Hotspot uses the shared menu and explicit Start/Stop control. Opening it
does not enable the AP. Status reports applying, online, offline or failure;
its close hook requests stop on BACK and programmatic exits. A guarded DELETE
fallback releases its refresh timer. LoRa Telemetry uses LEFT/RIGHT
for the page and UP/DOWN for neighboring nodes, automatically revealing the
selected node. LoRa Position fits its fields/status in both orientations.
Landscape IR Raw separates its trace/carrier controls from statistics; LED
signals places its preview beside its controls. BLE/USB mouse panels, the BLE
scan radar and WAV spectrum derive their available height from live metrics.
MP4 metadata uses two columns in landscape and explicitly reports unavailable
playback instead of suggesting an unimplemented codec path.

`ui_chrome_screen_create()` shares the identical opaque root setup used by
activity screens. It removes duplicated setup code without changing screen
ownership. Presentation sources use size optimization to retain the existing
OTA partition layout; codecs and peripheral services keep their prior flags.
The read-only `uistate` console command snapshots bounded object/label geometry
under the UI lock, then prints after releasing it. It does not execute actions.
Its flags describe scrollability, visibility and hidden state; clipped children
inside scrollable content are not automatically layout defects.

## Physical-button text editor

The shared editor uses a button matrix with lower-case and upper-case QWERTY
pages: `QWERTYUIOP`, `ASDFGHJKL`, `ZXCVBNM`, then the punctuation row. Number
and symbol pages use eight columns; hex fields use a four-column 0–F map.
It covers printable ASCII; existing UTF-8 text is retained and counted by character.
Arrows move selection, OK activates a key, the arrow keys drawn on screen move
the text cursor, backspace erases, the checkmark confirms, and physical BACK
cancels without invoking the submit callback. The same controls fit 240x320 and
320x240. The screen shows a field-specific title, current count and limit.

`keyboard_open_config()` takes a copied configuration: title, initial text,
character limits and text/password/hex/number mode. Names, drafts and editable
settings are prefilled; passwords are masked. Too-short input or incomplete hex
bytes stay open with feedback. Submission detaches the old editor before calling
client code, using a checked PSRAM text copy so navigation and a callback opening
another editor cannot invalidate the submitted text or close the new editor.
BACK never saves. The stock LVGL keyboard widget is disabled in the P4 profile;
this editor uses buttonmatrix and textarea, including its own compact maps.

Run `python3 tools/highboy/tests/test_keyboard_ui.py /tmp/highboy-keyboard` to
compile the production editor against the pinned, local LVGL source. The host
suite checks both layouts, printable characters, cursor/delete, limits, masked
text, UTF-8 drafts, allocation failure, cancellation and reentrant submission.
It does not replace device button/render checks. Hotspot worker error/exit
ordering is exercised by `test_hotspot_ui.py` with mocked Wi-Fi operations.

IR Raw displays an empty-state instruction until a capture exists. Its trace now
projects the first 64 actual RMT symbols, using their durations and levels, rather
than a decorative waveform. The title identifies it as the signal start. The
projection and bounds are checked by `test_ir_raw_ui.py`; physical replay still
requires a fixture. Direct entry into an audio/video viewer without a path asks
for a file instead of reporting a corrupt file. Offline LoRa pages name the
protocol setup step; diagnostics consume the service percentage, with voltage
as a fallback when no percentage is available.

## P4 UI memory policy

`Service/lvgl/lvgl_memory.c` implements the custom LVGL allocator selected by
`CONFIG_LV_USE_CUSTOM_MALLOC`. On the PSRAM-equipped P4, all LVGL allocations,
including small objects, styles and strings, use PSRAM with no internal-memory
fallback. Display DMA buffers and radio/crypto allocations retain their explicit
capabilities. This keeps navigation and keyboard activity from consuming the
internal DMA heap needed for mesh encryption and SPI transfers. Realloc failure
preserves the original pointer. The allocator has no private pool statistics;
`lv_mem_test_core` checks the backing heap integrity. Test its policy with
`python3 tools/highboy/tests/test_ui_memory.py` and repeat simultaneous UI/radio
acceptance after changing this configuration.

On 16 November 2026, unit 0201891B passed eight chat entries with repeated
portrait/landscape changes, three console-queued MeshCore transmissions and one
transmission submitted through the actual keyboard UI. Internal free heap ended
at 61,543 bytes after the rotation sequence; no SPI/crypto allocation failure or
reset appeared in that run. The prior allocator reproduced a crypto allocation
failure during the same sequence. This is single-unit acceptance, not proof of
peer reception or long-term stability. Existing redundant standby-transition
and haptic-playback warnings remain separate from this memory fix.

## LoRa chat

The mesh home opens Chat directly. Its implementation and delivery semantics
are documented in [LoRa / Chat UI](../LoRa/README.md#chat-ui-uiscreenslora).
Message rows use theme colors and live display metrics; radio samples come from
the session snapshot, never from LVGL-side hardware access. Rendered history is
bounded to 24 entries and preserves the scroll position when new messages arrive.
The close hook and delete fallback release UI timers; leaving the screen does
not stop the mesh session. The keyboard accepts a retained draft and reflows in
landscape. Immediate queue failures retain that draft for retry.

Sub-GHz > Radio Config selects complete AM270/AM650/FM238/FM476 profiles, plus
AM812/FM952. Selecting a preset populates Mode, BW, Rate, Dev, LNA and DVGA.
The first settings item is a large inline frequency dial, with a central value,
MHz/AUTO caption, left/right arrows and a tick ruler. Preset, Mode, BW, Rate, Dev,
LNA and DVGA remain the existing compact rows beneath it. UP/DOWN moves between
fields; LEFT/RIGHT changes the selected dial immediately across 52 fixed carriers
and Hop bands. OK is inert on the dial; BACK returns to Sub-GHz with settings
retained. No picker page or confirmation step is involved. The dial is part of
the shared scroll container, so other fields remain reachable in both display
orientations. Theme colors come from `current_theme`; labels/ruler are owned by
the config screen, with no task, timer or radio ownership. The ruler is a discrete
selection indicator rather than an RSSI trace or linear frequency scale.
LEFT/RIGHT or OK edits bandwidth, rate, FSK deviation and gain limits individually;
Mode follows the preset and OOK deviation shows N/A. A `*` marks a customized
profile. `Reset preset` restores defaults while preserving frequency; selecting a
different preset reloads all modem fields. LNA/DVGA hints explain their AGC limits.
Settings update immediately in RAM; BACK returns without an extra Apply step,
and re-entry reflects current values. The screen uses the shared themed menu and
live display metrics. Read passes a copied configuration to the receiver, which
applies it after acquiring the radio; the screen performs no hardware access.
For a decoded result, Read shows the protocol, width, key and the codec's
protocol fields; Save details retains those fields for Send. Capture again and
Discard retain their usual destinations. A future framing-only result still
shows Format only in the list/details and cannot be sent. RIGHT opens Info, OK
saves and BACK restores the selection.
Saved ignores OK when no captures exist and invalidates pending delete/rebuild
callbacks when its screen closes. Brute Force counts only completed transmissions;
errors preserve the partial count. Its scope/readout use theme colors and fit both
orientations. The screen close hook cancels its worker and timers before navigation;
`test_subghz_brute_ui.py` exercises layout, partial/error results and cleanup.
Frequency Analyzer has its own [discovery service](../frequency_analyzer/README.md),
with Auto, Radio Config carrier selection, preset groups/full search, threshold, RSSI history, pause and Read RAW handoff.
The Waterfall action opens a separate spectrum/history screen with center, span,
RX bandwidth, cursor, max hold and pause controls. Center is selected on entry and
uses the same Radio Config catalog, including jumps across RF gaps. Each complete
row measures 40 frequencies to reduce sweep work; a narrower span increases detail.
Its bounded PSRAM history is
freed by the screen close hook; theme changes rebuild it.
RAW opens only after analyzer cleanup and preserves Radio Config modulation at
the detected frequency. Read and Read RAW explicitly select their respective modes. File replay uses its saved preset and
custom values. Read's Send action, Saved's Send action and the Send picker open a
shared transmit detail screen without emitting a signal on entry. It displays the
filename, frequency, protocol, key or RAW pulse count and transmission status.
Pressing OK immediately starts PTT and repeats while held, with at most one burst
outstanding; no LONG_PRESS delay is required. Repeats are scheduled by the radio
worker with the same waveform/configuration, rather than by UI refresh.
Decoded bursts include the checked file/default frame repeats; each RAW repeat
plays the complete loaded waveform.
Releasing OK stops TX for both short taps and long holds. BACK stops and leaves the detail
screen (returns to the picker, or to Sub-GHz for direct entry). Native transmission
pulses the status LED using its configured info color and brightness.
The sender checks required list/detail objects before accepting input; a failed
construction releases prepared replay data and returns to the Sub-GHz menu.
`tools/highboy/tests/test_subghz_send_ui.py` exercises the complete screen with real
LVGL in both orientations and light/dark themes, including long names, unsupported
protocols and cleanup. `tools/subghz_api/test_subghz_api.py` checks tap/hold/release,
no queued backlog, worker errors and configured spectrum API with host fakes.
`tools/frequency_analyzer/test_ui.py` covers the analyzer in both orientations and
themes, pending starts, RAW handoff, errors and cleanup.
`tools/highboy/tests/test_subghz_presets_ui.py`, included in `test_ui.command`,
checks preset reload, independent overrides, reset, OOK/FSK behavior, wraparound,
frequency preservation and screen re-entry
with the real menu/LVGL at 240x320 and 320x240 using light/dark theme fixtures.
It does not validate RF reception on hardware.
Read now displays Listening → Receiving → Analyzing → result. Its themed graph is
measured RSSI history (64 samples at 50 ms), replacing the decorative sine/bit
animations. Frequency, live dBm, elapsed time, pulse count and RMT block count are
visible while collecting; hopping pauses on the captured frequency. The graph
uses remaining chrome/content height in portrait and landscape. Protocol/key
identification appears only after collection. The result retains Send, Save/name,
Capture again and Back; limits are explicitly titled “Capture limit reached”.
Read RAW opens a preview with frequency, preset and RSSI threshold controls.
OK starts recording; the next OK finishes without a total pulse/block/time cap. BACK cancels, and Save remains an explicit action.
A failed write does not expose a false saved filename. The receiver owns all
sampling/collection/analysis and publishes snapshots; the screen only renders.
`test_subghz_read_ui.py` checks RAW controls, RSSI projection, result actions,
startup errors and release in both orientations/themes. **Read continuous** is a
separate screen with bounded capture history, duplicate counts, detail/save views
and return from Send to the retained list. The original Read stays single-result.
New screen IDs are appended to preserve persisted shortcut IDs.

Home can render file wallpapers through the shared
`ui/components/wallpaper` adapter; decoding runs in `Service/wallpaper`.
Home dim/sleep closes wallpaper files, timers and workers before power management
can sleep. Wake recreates the view beneath the chrome without saving configuration.
See [wallpaper](../wallpaper/README.md) for formats and resource limits.

Read, Send and saved-signal replay monitor worker results: “Signal sent” requires
RMT completion and confirmed radio IDLE, rather than an animation timer. Radio
failures stop the scan/spectrum animation and show an error with BACK available.
Their close hooks cancel owned operations and remove UI timers before navigation,
with idempotent deletion callbacks as a fallback;
Workers retain radio/buffer
ownership until hardware teardown succeeds, even after the screen closes.

The Bluetooth connection picker uses the shared chrome and menu rows for scan,
empty, failure and device results. It builds its required rows before starting
a scan worker; allocation failure returns to Connection Settings. Opening the
picker builds the scanning view once instead of rebuilding it immediately.
Its close hook removes UI polling and invalidates the operation generation.
Bounded workers publish results before releasing their atomic busy flag; the UI
consumes them on its refresh timer. Reentry waits for the prior worker and rejects
its obsolete completion. It does not disconnect an existing BLE connection or
free the shared scanner's buffer while scanning is still active. Device/result
arrays live in PSRAM. `test_connect_bt_lifecycle_ui.py` runs the actual screen
lifecycle with LVGL and mocked radio/menu services, including failed root/timer/task
creation, repeated entry, deletion, stale results and scan timeout; it does not
validate physical radio behavior.

The MQTT settings screen checks all required selectors and the refresh timer
before accepting edits/actions. Its status polling pauses while a modal keyboard
is active and resumes on return; only the close hook or deletion releases the
timer. Leaving the screen preserves the background MQTT service. The LoRa
lifecycle host test covers the keyboard round trip as well as close/delete.

The image viewer shares the themed screen root, header and key footer. Its
single-line filename sits above an image area fitted between the shared chrome
bounds in either orientation. Decode/loading errors remain visible, failed timer
creation does not leave an endless loading state, and close/delete removes image
widgets before dropping raw-descriptor cache entries and releasing PSRAM data.
A stale screen deletion cannot clear a newly opened viewer.
`test_image_viewer_ui.py` exercises actual builders/cleanup with LVGL, both themes
and orientations, long names, image fitting, invalid input and timer failure;
its file-read mock does not qualify real SD throughput or GIF playback.

Shared chrome constructors check root/header/title/footer allocations. Footer
updates construct the replacement before deleting the previous controls, preserving
the usable hint if allocation fails. `test_chrome_allocation_ui.py` injects these
failures with real LVGL objects and mocked status-header/hint builders.

Wardrive uses shared chrome, card surfaces and scrolling for the detailed status
panel. The landscape dashboard keeps all four AP rows, GPS/SD status and counters
inside the content bounds. It still enters landscape on open and restores the
previous orientation once on close, including allocation failure. The selected
band is visible beside the session status; UP changes it from the dashboard,
LEFT/RIGHT toggles details, and UP/DOWN scrolls the detailed diagnostics. Capture,
pause and save/exit services retain their existing behavior. Required objects and
the timer must exist before input can start capture. `test_wardrive_layout_ui.py`
checks the production layout/input/close functions with real LVGL and mocked
radio/GPS state, including orientation restoration, timer failure and long details.
It does not validate GPS acquisition or SD writes on hardware.

The BLE Flood operation view uses a centered flex column instead of fixed
vertical offsets; its live rate label remains above the footer in landscape.
`test_ble_operation_layout_ui.py` checks those bounds with long target text and
both themes/orientations. Radio operations are mocked and unchanged.

USB Storage uses the shared themed root, header/footer and responsive card.
Status and safe-eject hints fit between the chrome in both orientations. Its
refresh timer is stopped explicitly on screen close; the storage service retains
USB/SD ownership until the existing eject/exit workflow completes. Required UI
objects and the timer are checked before starting the USB entry worker. The
`test_usb_storage_layout_ui.py` host fixture checks real LVGL layout, allocation
failure and presentation cleanup, while `test_usb_storage_input.py` covers the
existing confirmation/retry input flow with a mocked USB service.

Bluetooth Radio, Sniffer and Flood cards use `control_skin_card_create` instead
of local `lit_card` style implementations. Radio-specific behavior is unchanged.
The Sniffer data panel uses the same shared surface and vertical scroll. UP/DOWN
scrolls wrapped frame text, keeping all seven retained rows reachable in landscape.
`test_ble_sniffer_layout_ui.py` checks those bounds and directional scrolling with
real LVGL in both orientations/themes and mocked radio operations. Its refresh
timer and required widgets are created before registering the observer or starting
the radio; close/delete release the session once, including a failed start.

Bluetooth tracker/skimmer result views reuse the shared list rows and card skin;
their old duplicated `lit_card` implementations are removed. UP/DOWN scrolls the
content between the header and footer, including in landscape. Existing detection
logic and the three-result presentation limit are unchanged. The warning banners
use centralized semantic colors. `test_ble_detector_layout_ui.py` exercises both
production result builders and input handlers with real LVGL, long device names,
three mocked records, both orientations and light/dark themes; it is not a radio
or detector validation.

The APDU workbench uses the shared themed card and chrome. Required widgets and
the refresh timer must exist before starting its NFC session. Allocation failure
keeps BACK usable without starting the radio; close and guarded DELETE stop the
session and dismiss owned editors/dialogs. `test_nfc_apdu_layout_ui.py` checks
production layout/build/close functions with real LVGL, both orientations/themes,
and mocked session/timer failures. NFC command handling and RF behavior are not
covered by that layout fixture.

The NFC writer close hook requests cancellation without waiting on the radio
worker inside LVGL. Source data remains unchanged until the worker releases its
atomic busy state; reentry during shutdown shows a common waiting card and allows
BACK. Source rows, progress controls and polling must be allocated before writing
is enabled. The progress view follows theme colors and wraps its detailed status.
`test_nfc_write_lifecycle_ui.py` checks the actual cancellation/worker completion
paths with mocked NFC I/O and real LVGL timers, including stale deletion and
retained source data; physical writes are not part of this host test.

## Recovery presentation

Safe Mode confirmation, progress and failure messages use the shared header/footer
and responsive content bounds. Message creation is transactional: failure preserves
the previous view, changes input to BACK-to-retry, and prevents the factory-reset
worker from starting. The destructive actions and their confirmation policy remain
unchanged. `test_safe_mode_layout_ui.py` checks the actual message builder with
LVGL in both orientations/themes and injects screen creation failure; it mocks the
reset worker and never erases data.

## Handshake capture feedback

The storage card shows pending/peak queue depth, lost/failed frame counts, and
TX attempt/failure counts. The live card shows the scan status, remaining
listening time and the last AP attempt number; no SSID filter is applied. INFO
indicates driver acceptance of a TX call; warning indicates TX failure. Neither
means a client reconnected or a handshake was saved.
BACK displays “Finishing SD writes...” while the worker drains accepted frames,
then returns to the Wi-Fi menu; UI input/rendering remains asynchronous.

The Wi-Fi handshake screen uses an accent-bordered live-status card, paired RX
and saved-EAPOL counter cards, PAIR and PMKID badges, and a storage information
card. Only the eight recent per-AP capture entries remain a plain-text list.
Cards share `control_skin_card_create()`, with content-driven heights and proportional
widths. All required dashboard objects must exist before the capture worker starts;
allocation failure releases the partial screen and returns to the Wi-Fi menu.
The panel reuses the
shared native scrollbar through `menu_component_attach_scroll()` and its
bounded `menu_component_scroll_content()` API. UP/DOWN stops at the actual content
limits; live updates clamp the offset after layout changes, and a panel with no
overflow hides the scrollbar. BACK exits. No decorative animation implies packet reception.
C5 EAPOL-pair (M1+M2, M2+M3 or M3+M4) and PMKID observations are distinct from successful SD writes. Colors use
the active theme, and the content stays inside header/footer bounds in portrait
and landscape. The worker publishes snapshots without accessing LVGL directly;
generation checks discard updates after navigation. See [Wi-Fi capture](../wifi/README.md#handshake-capture-and-lifecycle)
for persistence and purple INFO LED semantics. Hardware visual/LED acceptance is
still required; host tests cover persistence and worker cancellation.
`test_wifi_capture_layout_ui.py` exercises the actual dashboard builders with
LVGL, long storage text, scrolling, both orientations and light/dark themes.


### Classic read and reader-key extraction

Read Tag offers all blocks for Mini, 1K and 4K. Block navigation uses the actual
card geometry, including large 4K sectors. Progress reports actual sector,
block and key totals. Complete, partial and cancelled reads stay in RAM until an
explicit **Save card and dump**; this is also available through OK in the block
viewer. The name editor cancels without writing a dump. BACK from the viewer or
read error returns to the current card's options. BACK during reading cancels
safely before showing those options, retaining partial data. **View read blocks**
reopens the same result and block position; **Read blocks again** performs RF
acquisition. A new scan or leaving the session discards unsaved data.

Saving runs in a worker and reports failure without losing the RAM result;
repeated Save does not duplicate an already saved dump. Unread bytes remain
unknown in an explicitly saved Flipper profile. Bulk result buffers are static
PSRAM, not the worker stack. The screen stop hook requests cancellation and
waits for worker cleanup, including any pending storage write, before navigation.

Host coverage in `tools/highboy/tests/test_nfc_read_flow_ui.py` executes the
production state transitions and rendering with real LVGL, deferred worker
fixtures and mocked RF/storage. It checks explicit saves, cancellation, retry,
worker teardown and both display orientations; physical NFC/SD behavior still
requires device validation.

After identifying a Classic card, **Extract reader keys** displays capture and
pair counts. Remove the physical card and present High Boy to the reader more
than once. OK stops RF and begins offline MFKey recovery. BACK cancels capture
or recovery. The final screen distinguishes validated keys from keys actually
saved to the dictionary. RIGHT rereads the physical card, OK starts a new
capture. The display updates only when counts/state change during capture.
No card-only nested-recovery action is advertised: the old implementation was
invalid and is disabled. Full Flipper feature parity is not yet established.


The Classic block reader follow-up suppresses field-ring animation and limits
changed progress-label redraws to five per second. NFC and LCD share SPI; the
radio worker retains its independent cancellation callback, and BACK handling
continues on every UI refresh. Physical comparison is recorded with the NFC test
artifacts rather than inferred from the layout change.

The block result keeps block/key totals on a single line. Saved/not-saved status
is inside the block panel beside the sector keys, avoiding the previous wrapped
status overlapping the panel at 240 pixels wide. Success/warning colors use the
central semantic palette.

On-device result layouts were checked at 240x320 with Default (Mini and 4K)
and 320x240 with Cyber Blue (Mini), including the manufacturer block, totals,
saved-state row and footer. The original theme/orientation were restored.

## Battery, vibration and media presentation

Battery status remains visible with an unqualified fuel-gauge model. The main
reading then displays the filtered voltage estimate, marked with `~`, while
measured voltage, source, net current and blocked reason remain independent. The charge action only queues the guarded service request.
Portrait and landscape use content bounds; USB has its own header symbol.

Vibration is limited to accepted LEFT/RIGHT navigation in the main coverflow:
one 70 ms request after the animation guard, respecting enable and intensity.
The close hook cancels pending playback. Other screens and operation results do
not trigger the motor. Vibration settings retain enable and intensity only,
without a test pulse or polling timer. Result cues still use sound and the LED
notification worker. Shared board-service polling remains active for its other
controls. See the canonical AW8623 and LED contracts.

The MP3 player lays out the cover above controls in portrait and beside them in
landscape. It accepts embedded JPEG/PNG covers, stores bulk metadata and PCM in
PSRAM and freezes the path/offset passed to the audio worker. Shared flags are
atomic. Failed audio writes stop playback instead of automatically cycling into
repeated errors; the screen reports the failure. Missing/failed cover allocation
uses the placeholder. Library rows show MP3/WAV, not invented durations.
Audio, RFID, Sub-GHz and BadUSB library empty states use `ui_list_empty_create`,
matching the NFC/file selectors without custom badge cards or absolute label positions.
The shared empty-state caption supports two lines for paths and instructions.

## Capture workflows

The bank-card screen consumes owner-scoped snapshots from the [EMV inspection
service](../nfc_emv/README.md). It checks its refresh timer before acquisition
and its stop hook waits for native RF/power cleanup.

NFC Read uses the approach/return loop derived from the supplied video while the actual NFC manager
searches. The native GIF is 160x148, 12 fps, 48 palette entries, 171,553 bytes; only empty
source margins were cropped. The first 1.5 seconds play forward/backward in a
three-second loop; the success phase belongs to the actual card event. The outside background is transparent; closed dark
details in the device remain opaque. Full-canvas frames and disposal mode 2 clear
the previous silhouette without trails. ARGB8888 preserves alpha while drawing,
at its native 160x148 size (scaled down only if the body is smaller). The asset is loaded once off the LVGL task into
checked PSRAM. The flash-reading task uses an internal stack because flash I/O
disables the cache temporarily. The existing field illustration is a missing/failed-asset
fallback. All GIF timers stop on success, error and exit, before block transactions
on the shared display/NFC SPI bus. A real card-found event alone shows a green
identification check for 700 ms, then the card information for 1,400 ms and actions.
This confirms identification, not that every protected block has been read.
Retry/timeout never produces success. Opening NFC Read starts a new scan.
The GIF and its notice are added to the assets LittleFS partition through a guarded
update that verifies the installed local image and preserves every existing file;
an application-only flash cannot install this asset.

IR capture Save and Sub-GHz capture Save now open the shared filename editor,
with a suggested stem and an explicit extension hint. BACK cancels the name;
Sub-GHz retains pending Read data in PSRAM and Read RAW data in a hidden temporary
SD file until an explicit successful Save.
Name conflicts are reported without replacing an existing destination. Missing
Sub-GHz capture files no longer produce a false Saved confirmation.

Pinning RFID in Coverflow adds the application to Home. Opening that
shortcut opens the RFID menu with the antenna idle, including after a
visit from Files. The same worker checks or creates `/sdcard/rfid` once
on entry after the screen and timer are ready. Failure shows a warning
and leaves navigation available. Back detaches the storage check. A
selection made during the check requires a fresh press after completion.
Under `/sdcard/rfid`, Files sends `.rfid` entries directly to Load and
opens `.raw` entries in the read-only statistics view after analysis and
Continue. Under [`/sdcard/lfrfid`](../rfid/README.md#archive-on-microsd),
Files opens record metadata or RAW statistics. The report focuses the
filename for scrolling and identifies the archive on the next row.
Back from any of these views returns to Files. Other directories keep
their usual handling of `.raw` files. Files decodes the directory, list,
grid and selection labels in the card's code page for both trees. It
keeps the original bytes for opening entries and restoring the selection.
RFID read and manual-entry saves propose an editable filename and persist complete native
records under `/sdcard/rfid`. The shared worker confirms storage completion
before changing the selected filename. The library includes existing
subfolders and accepts mixed-case `.rfid` extensions. The first row in a
subfolder opens the parent. A child starts on page one. Returning restores
the parent's cursor after a successful scan and focuses the child if present.
On a populated record or RAW page, Find in library accepts an exact filename including
its extension or the name of a child folder. A successful search focuses
the matching row without activating it. Previous page can restore an
earlier page by looking up its last name. A failed search keeps the
confirmed list, selection and parent history.
A page that repeats the cursor, lists a hidden `assets` folder or offers
a child beyond the 63-byte folder limit is invalid. A valid file can
still be opened at that limit. Invalid file list returns to the last
confirmed page with the previous selection. A malformed Info result shows No valid
report. Continue or Back returns to the same record. Neither action
automatically requests another page or report.
A successful Load opens Record directly after validating the returned
protocol and length. Returning home clears the library cache, including
cursors from later root pages. A failed load from the library
returns to the list on OK or to Saved files in the RFID menu on Back.
Review, editing and deletion identify the relative path. The deletion
prompt previews up to seven bytes from the open record. The Name style
row selects Token, Date last, Date first, Words last or Words first before
opening the Save editor. Date styles require a synchronized clock. Opening a
record through Files returns there on Back. Files accepts any capitalization
of the `rfid` and `lfrfid` directories on the microSD volume and blocks truncated names
before descending into a folder or opening a record. Load and edit failures distinguish
unsupported files, malformed content, invalid size and missing files.
Parser errors show the original issue and line when available. An edit
with a different protocol shows Protocol mismatch and the Key type line. Left
opens File info for the submitted file. The previously confirmed record
remains unchanged. Manufacturer labels preserve
the canonical protocol names. The first row of Read or Add manually opens
the two-page catalog. Left/Right also cycles protocols directly on that row.
Only Read offers Automatic. On a manual protocol change Keep preserves
entered data. The RFID home menu resets the reader but remembers the last
manual protocol and clears record bytes. Live reading shows the ASK/PSK phase, signal
and pending confirmation. Up, Down and taps on the activity card browse
the last eight events. Advancing past either end restores the summary.
An overwritten entry, a change of stage or a cleanup warning restores normal
status. Stop and Back keep their original actions. Signal and candidate
counts remain visible after a timeout or cancellation. After cleanup a successful read shows the protocol,
display summary, stored length, phase counts and activity totals.
The FDX-A summary includes the animal ID and parity status. The FDX-B
summary keeps the ID on its own line in portrait so the temperature
stays together below it. The number matches Details even when the
`Animal` field there reads `No`. The Record details row scrolls the description when selected. A local
edit regenerates it from the edited record. Retry or Left asks before
starting another read. More, OK or Right opens the record. Back from the
unsaved record restores the summary with the original counts. A locally
changed record is labeled Edited record. Back from the summary asks before
returning to the RFID menu. Keep is the default. A failed admission preserves
the reading. A missing Retry touch button leaves the physical shortcut available.

During Reading, [LED activity](../led/README.md#p4-ownership-and-feedback)
uses a longer pulse on signal and a longer one again on confirmation.
The screen and event history remain usable with brightness set to zero.
Write and Emulate have a separate LED indication from preparation through
confirmed radio close, even after leaving the screen. The screen distinguishes
a busy worker from insufficient memory before admission, including when
opening a record from Files. A result outside the accepted reader selection
cannot replace the editor.
Extra actions offers passive Detect external field and an idle Tune carrier
editor. Explicit Start enables tuning for 15 s. Left/Right or OK/touch edits
the target frequency and duty. Tap step selects direction and precision.
Divider Q8 and High ticks change by one count in fine mode and ten in
coarse mode. Increasing the divider lowers the target frequency. Est. Hz
and Est. duty show the [timer model](../rfid/README.md#reader-phases-and-field-diagnostics)
to four decimal places without changing the active sample. For example,
counts 641 and 129 display 124804.9922 Hz and 50.3906% duty.
Set Hz and Set duty reflect the requested settings of the last sample.
Timer Hz and Timer duty show the quantized LEDC values. Pending stays
visible until a window selected after the latest adjustment shows the
requested pair, including after a quick change back to the previous setting.
If the job finishes or is cancelled before that window, the result card
warns that the last adjustment was not sampled. The Stop row
shows the measured CL frequency. Stop or Back requests shutdown. Holding
Left or Right repeats adjustments. Repeated OK and Back events do not start
or stop jobs. If a measurement is inconsistent, the card shows `No valid report`.
A detached worker retains its reservation until cleanup finishes.
If the idle test detects a high control output, the result card shows
`LF output high` and identifies GPIO2 and GPIO11 for inspection. Continue
or Back returns to the previous menu without starting another measurement.
Extra actions also offers ASK and PSK reads and two-second signal
statistics with optional microSD text output. If a report name is taken,
**Edit name** or OK restores the stem in the keyboard. Confirming a new name
starts a new analysis in the same mode. Back returns to the selected action
without activating the field. Analyze RAW file opens
a browser for existing LF `.raw` files. Select a file and press
Continue after completion for [statistics](../rfid/README.md#raw-file-statistics).
For `.ask.raw` and `.psk.raw` files, both the statistics and File information
screens offer **Analyze ASK + PSK** below the path. Select it with OK or
touch. Progress identifies the file being checked. Continue opens both
summaries. On a format or size error, File info opens the affected part.
Back restores the selected row and leaves the antenna idle.
Extra actions > [Search library](../rfid/README.md#search-library) searches
record and RAW basenames across folders. OK or touch opens File actions
for a result. Inspect the file, reveal it in Saved on microSD or the RAW
browser, or analyze a RAW file. Show in folder highlights the selected
file without opening it. Back from a report restores the selected match.
Extra actions > [Browse archive](../rfid/README.md#archive-on-microsd)
shows the first page of record and RAW filenames under `/sdcard/lfrfid`.
New search filters that directory tree. The archive file menu offers File
information and, for RAW files, Analyze RAW file. Back restores the page.
In either RFID browser, Right or a long press on a file opens File actions.
Select [File information](../rfid/README.md#file-information) and Continue
for the path, format check, byte size and modification time. Scroll to the
record line or RAW header offset on error. A recognized RAW header also
shows its settings and the status of the unchecked body. Back returns
to the actions, then to the same file selection. A format or size error
during Load, Edit or RAW analysis also offers File info by touch or Left.
The report returns to the originating page, including Files when it
launched the job. Extra actions > New folder
and File actions > [Move to folder](../rfid/README.md#organize-files) use
relative paths. Rename file takes a basename including its extension.
Delete file removes the file and its favorite. All three reviews show
the source name and folder and start on Cancel. Back cancels the review.
Use the final confirmation row to submit the change. These file actions
are available for both record and RAW archives without opening them.
Add to favorites opens the ordered [Favorites](../rfid/README.md#favorites)
list with the selected file in focus. Extra actions > Favorites opens its
first page. File actions includes Move up or Move down where available
and Remove favorite. Back restores the selection or returns to Extra actions.
Read EM4305 config starts one
public settings inquiry only when selected. Continue opens the verified
report or returns from an error. Add manually and RFID record offer Memory
plan. This works with an empty hex editor and uses just the protocol.
Details separates the stored bit count and frame length from the calculated
tag layout. Reports scroll within the shared menu and fit the 20-row limit.
The FDX-B country row shows the numeric code, both ISO abbreviations and
the full name. An unassigned code keeps its number and shows Unknown.
The ID row pairs at least three country digits with twelve national digits.
Valid temperature codes appear in Celsius and Fahrenheit together.
If the additional block flag is clear, the summary marks the value with
a trailing `?`. Details shows `Extra data  No` and `Temp code` on adjacent
rows. A parity or reserved-bit error gives `Unavailable`.
Back restores the originating selection. Saved records
support rename and confirmed edits. A saved record shows the scrolling filename
and its protocol. In Record details the saved path and protocol label
replace the protocol heading. OK or a tap on a row opens a popup with the
bytes already in the editor. Closing it preserves the scroll position.
Edit and Delete show the complete relative path and
protocol label, then default to Cancel.
File rows, rename text, confirmations and FDX-B country names support all
128 extended CP437 characters through [RFID font data](../rfid/README.md#validation-and-delivery)
embedded in the P4 application. A long row uses the original text to choose
its font, even if the accent is outside the initially visible portion.
The library can navigate up to 512 pages with a bounded PSRAM history. OK
refreshes an empty library. A cancelled scan keeps the last confirmed page.
The name editor shows the suffix it adds. For characters unsupported by the
FatFS profile the screen suggests ASCII. On a Save or Rename collision,
Edit name reopens the submitted stem. A storage error offers a card check
instead. Returning to manual entry keeps the
bytes and clears the saved filename.
RFID activity shows the detected protocol, file action or
readback result. The screen distinguishes an unsupported target, timeout
and readback mismatch. A submitted or uncertain write warns that the tag may
have changed. A lost ticket, contradictory completion or readback differing
from the editor leaves the original record in place. Only a matching readback
on an inactive, successful ticket counts as verified.
A successful file change or verified write returns automatically
after 1.5 seconds. Back returns immediately. OK allows early review or target
selection. On deletion it opens the library. Only the native screen has this
timer. After Save, Rename, Edit or a verified write of a saved record, the
return to the built-in library looks up the confirmed basename. It focuses the file even if the new order has
moved it to a different page. A folder substituted for the file is rejected.
Errors and unverified results stay visible. Failed page requests preserve confirmed rows and the cursor.
A failed refresh of an empty page marks it unavailable until a successful
retry. The activity card distinguishes the directory scan limit from an
error accessing the microSD library.
The [RFID UI test](../../tools/highboy/tests/test_rfid_native_ui.py) uses the
P4 theme loader, status widgets, clock font and icon assets. In both orientations
it checks the menu, focus, field readings, failure card and timer preview with
two simulated SD themes. It locates an accented filename on the second
page next to a folder, checks the focus border and both label colors and
verifies that the cursor allocation is released on exit. A queued Host Link theme change during passive field
detection checks cancellation and return to the idle screen after a rebuild.
The test simulates status readings, settings storage and navigation.
See [native RFID](../rfid/README.md#native-navigation) for
read/emulate/write flows, copied snapshots, cancellation and file deletion.
NFC identification uses the contextual name editor. Successful NFC/IR saves update
the result card's title to the chosen name. Saved NFC cards open explicit actions
without a timed transition; the emulation picker retains their identity and name.
Opening Emulate directly from the NFC menu also uses the refreshed library names.
Multiple saved aliases for one card remain named, selectable entries; the file
name stays underneath, while the card title and active emulation overlay retain
the selected saved name. Matching still requires the complete UID and protocol
family; an unlinked dump falls back to its file stem.
Deleting a saved NFC card also deletes its associated dumps and Classic companions
on SD, with confirmation, worker progress and checked completion. NFC Files uses
the same action-panel appearance for Open details / Rename / Save a copy / Delete
card + data. Rename retains file contents and synchronizes an unambiguous library
name. BACK during mutation waits for the result before leaving; close hooks release
the owned worker and timers. See the NFC document for SD/error and identity limits.
IR Browse Signals opens named captures directly, with protocol subtitles and
Send/Rename/Delete actions. The shared capture-result panel uses live screen
metrics, scrolls its actions when necessary in landscape, and scrolls long titles.
See [NFC naming and dump selection](../nfc/README.md) and
[IR captured signals](../ir/README.md#captured-signals-and-names) for persistence
and missing-data behavior. No folder chooser is introduced.

Sub-GHz Send displays the codec's own protocol description, including hexadecimal
Key, reversed-bit Yek, serial/button interpretation, TE and guard multiplier when
provided by that protocol. The description refers to the loaded capture; it does
not imply persistent rolling-counter updates. UP/DOWN scrolls the details while
the filename, transmit status and OK press/hold controls remain available. Long
individual lines scroll horizontally. RAW keeps its waveform summary, and a codec
without a usable description falls back to the file's protocol/key summary.

Sub-GHz Read result cards show `Protocol / N bits`, a compact hexadecimal Key
when available, and frequency/pulse count on three separate full-width lines.
Decoded results show their key and metadata on the second/detail lines. A
framing-only result shows `Format only` and indicates partial captures when the
receiver reached a limit. Only zero padding beyond the declared bit width is
removed from the displayed key; stored data is unchanged. Long keys and metadata scroll horizontally within their own line,
so they cannot wrap over the other fields. The standard action list remains
vertically navigable in both orientations.

Sub-GHz Read results remain in PSRAM until Save. Read RAW streams continuously
to a hidden temporary SD file, without a total pulse/block/time cap; OK finishes
and Save names it. Send retains an unsaved file across navigation and streams it
with bounded memory. Back/Discard and Capture again release it; the last owner
removes an unsaved temporary file. SD/overflow failures produce an RX error instead
of a successful truncated result. The Radio Config dial
uses one full-height gradient in portrait and landscape. See the
[Sub-GHz receiver flow](../SubGhz/README.md#receiver-subghz_receiver).

All progress/meter bars are created by `control_skin_progress_create`: a checked,
non-interactive bar with shared theme track/accent, opacity and rounded ends.
Screens retain their domain ranges, dimensions and explicit signal/error colors;
none keeps a separate bar constructor. The shared component fixture checks the
selected-theme colors and value behavior.

LoRa Chat and Secure DM share `control_skin_message_create`: a checked,
non-scrolling message surface in a full-width row, aligned by message direction.
Both use theme-derived fill, border, spacing and rounded corners. Each screen
retains its sender, radio or secure-delivery metadata; wrapped text grows the
row vertically. Partial message allocation removes the entire row.

The P4/C5 console views share `terminal_ui_create`, including the standard scroll
indicator, theme-derived text/surface and hidden non-interactive cursor. Required
screen, terminal and refresh timer allocations are checked before loading the
view. `test_console_layout_ui.py` exercises both production builders and close
hooks with real LVGL, both orientations/themes, and terminal/timer failures;
log producers and C5 transport are mocked.

Developer Scripts uses shared chrome and a bounded status above the common
scrollable output panel. UP/DOWN scrolls; OK stops execution and BACK returns to
the file list. Output allocation happens before execution starts. Its close hook
stops the UI refresh timer while preserving the existing script display handoff.
`test_script_output_ui.py` checks the production output builder/input with real
LVGL and a mocked engine in both orientations/themes, including failed UI startup.
See [script lifecycle and permissions](../scripts/README.md).

Diagnostics uses the shared card surface, theme-derived grid/secondary text,
central warning color, two columns in landscape and a bounded body above the footer;
its timer now has a central close hook and a guarded DELETE fallback. Chip labels
the die temperature explicitly. Offline LoRa telemetry retains the scroll hint.

Run test_keyboard_ui.py, then test_ux_flows.py with the same host build directory:
the latter exercises naming callbacks, actual temporary-file
renames/collisions, and the Diagnostics layout with the pinned LVGL library in both
orientations. Diagnostics timer re-entry, stale-root deletion and injected widget,
chart-series and timer allocation failures are covered. Partial construction
returns to the developer menu without retaining the refresh timer.

Build configuration: the physical editor uses buttonmatrix + textarea. The unused
stock keyboard, calendar, window, dropdown, roller, spinbox and scale widgets are
disabled, as are the bundled LVGL
examples and demos. No first-party application or app-runtime export uses the
removed widgets/examples. Kconfig updates go through the pinned IDF configuration
server; flash partitions, radio configuration and charging limits are unchanged.

Run `test_home_ui.py` and `test_nfc_guidance_ui.py` with the same host
build directory to exercise Home layout/navigation/lifecycle, Settings as the
default shortcut, manual pins across pages, themes, GIF decoding and event-gated
success ordering. The host card event is a fixture, not a physical
RF reading. Device acceptance separately checks visible animation and physical
input navigation. Console `uistate` includes the top layer so modal cards and
status overlays are inspectable as well as the active root.


## Repeatable host regression checks

`test_hid_navigation_ui.py`, registered in `tools/highboy/test_ui.command`, compiles
the production coverflow, independent preview, HID screen, menu and chrome with
real LVGL and ASan/UBSan. It checks both display orientations and built-in theme
palettes, label/row bounds, absence of pagination widgets, button/touch/BACK,
legacy favorite IDs, no empty-list scrolling, allocation failures and repeated
or delayed teardown. The original PNG artwork and production perspective transform
supply render inputs; the hardware status header and service inputs are explicit
fixtures. Renders are written to `<host-build-directory>/hid-navigation/`.
The fixture uses Pillow and NumPy from the aggregate test dependency environment.
It does not prove physical display timing, hardware input, or external Companion
client presentation. WebUI `hid_navigation.test.mjs` covers the matching parent/
child routes and retired responses using the production render/navigation code.

After resolving the pinned P4 dependencies with `bash tools/build.sh p4`, install
`tools/highboy/tests/requirements-ui.txt` and run
`bash tools/highboy/test_ui.command`. This builds the native
LVGL fixture once, then checks the keyboard, capture naming and Diagnostics,
Home layout/navigation/lifecycle and transparent NFC guidance. The P4 CI build
runs the same sequence. Host card events and graphics are fixtures; physical RF
acceptance remains a separate device check.

The default runner removes its temporary compilation directory after completion
or failure. Use `--renders /absolute/new-directory` to retain only the images for
review. An explicit positional host-build directory remains caller-owned and
retained for reuse. See [temporary-file lifecycle](../highboy/README.md#ui-test-temporary-files)
for interruption, export and platform limits.

`bash tools/highboy/test.command` also runs the prototype battery/LED, radio,
NFC, storage and screen-lifecycle regressions. `test_saved_capture_flows.py` checks
IR file round trips and failed writes, full NFC identity and alias selection, and
native LVGL saved-signal actions/layout in both orientations and light/dark themes.
These host tests do not open
serial devices or transmit over radios.

## Ethernet hotspot screen

`SCREEN_WIFI_ETHERNET` owns a refresh timer and the Ethernet-sharing session.
Its screen-close hook requests stop before navigation; deletion is an idempotent
fallback. Theme-based labels use chrome content bounds and wrap in either
orientation. See [state and lifecycle contract](../ethernet_share/README.md).

## Internal RAM placement

Persistent menu widget handles and selector state live in external BSS (PSRAM),
not internal SRAM. They are only accessed by task-context UI code, never by
cache-disabled interrupt handlers. LoRa contact/trace lists and Wi-Fi channel
plot points follow this placement. These small persistent structures stay
reserved in PSRAM; this is placement, not dynamic deallocation.

The Motion/IMU vertex projection arrays allocate explicitly in PSRAM when its
screen opens, alongside the canvas/depth/model buffers, and are freed on screen
deletion or any partial initialization failure. All five allocation failure
paths are covered by `tools/highboy/test_imu_motion_ui.py`, including repeated
entry/exit and both orientations. DMA display buffers remain internal.

Local P4 linker validation of this memory change reduced DIRAM reservations
from 468,934 to 310,470 bytes (158,464 bytes / 154.75 KiB), including
the follow-up CPU-buffer and optional DOOM sound-table placement. This includes code,
data and BSS; it is not a measurement of free heap after boot. The audio driver's
idle resource release provides a separate runtime benefit. The 32 KiB USB MSC
transfer buffer, display DMA buffers, ISR storage and task synchronization
objects retain their required internal placement. Hardware Home stability and
heap recovery still require validation after flashing.

### Deep sleep settings

Settings → Deep sleep uses `Service/power_manager/power_sleep` to request manual
sleep, displaying the pending 30-second window, blocking reason and final error.
The service performs SD/C5 preparation outside LVGL. BACK and the registered
screen-close hook cancel pending entry and delete the refresh timer; OK retries.
The screen uses chrome content bounds, wrapping flex labels and theme colors in
both orientations. See [power policy](../power_manager/README.md#manual-deep-sleep-test).

## Firmware update

Settings → System → Firmware update uses the shared themed card, progress bar,
chrome and scrollbar. LEFT selects Wi-Fi/Ethernet/local SD; RIGHT edits the server;
OK advances through check, download and explicit installation confirmation.
UP/DOWN scroll long content. The screen owns only its timer and cancellation
request, while the OTA service owns network/file/flash resources. See the
[OTA lifecycle and validation contract](../ota/README.md#update-screen-and-network-download).

Firmware update also distinguishes explicit application/data-layout migrations in its
confirmation screen, shows full-backup and verification progress, and reports
restoration after an interrupted attempt. The power and recovery contract is
documented in [OTA migration](../ota_migration/README.md).

### Meshtastic fixed-position feedback

The LoRa position screen initializes from the shared Meshtastic position snapshot.
Enabling/disabling position checks the native persistence result before changing
its broadcast indicator or reporting success. Coordinate-edit failures remain
visible as a save warning. The service contract and Companion editor are described
in [LoRa fixed-position settings](../LoRa/README.md#shared-fixed-position-settings).

### Companion power-off handoff

After a confirmed browser power-off request, the Companion supervisor releases
transport and power ownership before the screen consumes its one-shot request.
`power_policy_shutdown_confirmed()` runs only on the UI task after that handoff,
using the same guarded shutdown as the native Power screen. A failed charger or
bridge request leaves the Power screen usable and shows the native error. USB
power can keep the final shutdown screen alive until the cable is removed.
After an acknowledged power-off, the UI requests [LF shutdown](../rfid/README.md#architecture-and-ownership)
for all clients before closing the application. The existing power timer
handles pending cleanup at one-second intervals and alerts once per new
field-off error. The [storage retry](../power_manager/README.md#v203-shutdown-and-c5-recovery)
runs at most once after a busy unmount.

While LF releases the field or the card, the USB screen asks the user to
keep the cable connected. It reports a retry, missing timer or unconfirmed
microSD unmount separately. The cable removal prompt requires successful
LF shutdown and no pending or failed unmount. On battery power the screen
shows the shutdown reason and the panel turns off after 1.6 s. Failure to
allocate the display timer turns off the panel immediately. Neither screen
claims that pending data was saved. The centered labels use the active
theme. The [RFID LVGL runner](../../tools/highboy/tests/test_rfid_native_ui.py)
checks the six states in both orientations and three palettes, including
a deleted label and screen, label and display timer allocation failures.

### NFC configuration ownership

NFC Config uses the shared [configuration service](../nfc_config/README.md).
Field, regulator, diagnostics and poll timing run on its radio worker; the UI
polls snapshots and displays confirmed results. Required menu/timer allocation
precedes hardware acquisition. `SCREEN_NFC_CONFIG` registers `ui_nfc_config_close`
with a deletion fallback, requesting cancellation without blocking LVGL. The
service retains radio ownership until field-off and cleanup are confirmed.
