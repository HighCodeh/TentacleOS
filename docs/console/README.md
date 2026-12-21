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

# Console Service Component

The Console Service provides an interactive command-line interface (CLI) for the TentacleOS Highboy. It allows users to manage files, configure system settings, and execute Wi-Fi attacks directly via USB Serial or UART.

It is built on top of the ESP-IDF `esp_console` component and uses `linenoise` for line editing and `argtable3` for argument parsing.

## Shared command execution

On P4, SDK REPL and Host Link console calls are linked through
`console_dispatch.c` using `--wrap=esp_console_run`. The SDK parser and argtable
handlers use shared mutable arguments, so one internal atomic guard admits only
one executing command. A concurrent or recursive call returns `ESP_ERR_TIMEOUT`
without parsing or executing it. There is no queue or automatic retry. Host Link
maps this admission failure to BUSY for Web, BLE and USB; UART reports the SDK
execution error. Normal handler return codes and output capture remain intact.

The guard needs no heap allocation and releases after both successful and failed
SDK calls. It covers execution, not concurrent console registration/deinit; the
existing startup/shutdown ownership rules still apply. The wrapper names are
required linker ABI symbols. The SDK parser translation unit (`commands.c`) is compiled without LTO so the
optimizer cannot bypass linker interposition; the SDK sources are not modified.
`python3 tools/console/test_dispatch.py` compiles the production guard with
ASan/UBSan and a competing pthread, verifies argument integrity across 1000 rejected
calls, recursive rejection, error release and reentry. After building, run
`python3 tools/console/verify_dispatch.py firmware_p4/build/TentacleOS_P4.elf`
with the IDF environment active. It checks both actual caller paths, rejects
unguarded direct SDK calls and verifies internal placement of the guard.
Hardware acceptance (2026-12-11): installed P4 image
`1b851808f409756a6c73eb345fa643a0f97a36363d4a1f5d03654d64e08af4bf`
rejected a Web `battery` command while UART executed `c5 linktest 100`.
The Web reply was BUSY with the not-executed diagnostic, no battery profile was
produced, and UART completed its 300 requests successfully. A subsequent Web
`battery` produced 25 lines and device-state querying remained connected.
This is one real UART/Web overlap and recovery check; physical BLE/USB overlap,
concurrent console teardown and arbitrary long-running handlers remain untested.

## Interactive presentation

The P4 prints the Octobit after kernel boot and the OTA post-boot check, before
starting the first REPL prompt. The flash tool's `mascot_lines()` remains the
single artwork source; `tools/console/generate_banner.py` generates a header in
`build/highboy_console` during configuration. No SD asset is required. This is a
boot banner, not a host monitor reconnect banner. Recovery releases the prompt
as well if the console was initialized. Terminal capability probing retains the
SDK fallback: unsupported terminals get plain artwork and plain input.

ANSI mode uses a purple `highboy>` prompt, cyan command text, normal argument
text and gray completion/usage hints. Display colors never enter the command
buffer or change cursor offsets. Up/Down retains session history. Tab cycles
command names and supported subcommands (including `c5 spiclock`, battery charge,
Wi-Fi, hostlink, LED and SD). Unique prefixes show the remaining text in gray;
Tab accepts it. Existing `help [command]` remains the detailed usage reference.

Tab also completes unquoted paths for `ls`, `cd`, `cat` and `apprun`, relative
to the console directory or absolute (including `/sdcard/`). Directory entries
get a trailing slash; `cd` filters files. Completion examines at most 256 entries
and returns at most 32 candidates. Paths containing spaces/quotes must still be
typed using the command's normal quoting. Directory I/O occurs only on Tab,
never for per-keystroke hints; completion performs no writes or radio actions.
Background logs remain enabled and can still interrupt the visual input line.

Validation: `tools/console/test_editor.py` exercises production callbacks under
ASan/UBSan; `test_console.py` exercises the actual patched SDK editor, with ANSI
output isolated from returned input. The P4 build installs the generated art and
editor. Physical terminal rendering and boot timing still need device validation.

## Ethernet sharing diagnostics

`ethernet` reads the P4-local synchronized sharing snapshot: state, stage, error,
IP, transferred bytes and retained power-check detail. It performs no SPI or I2C
operation and works after reconnecting Companion. Errors remain available after
cleanup, until a new sharing session starts. See [Ethernet sharing](../ethernet_share/README.md).

## Retained SPI failure diagnostics

`c5 diagnostics clear` reads and clears P4-local diagnostic records before a test.
`c5 diagnostics` reads them afterward, over UART or a reconnected Companion,
without sending any SPI command. Each group retains the first failure since clear
and counts subsequent failures: board controls (0), Ethernet (1), other commands
(2). Records contain command ID, local/lock/send/receive/validate/peer phase,
ESP error, P4 uptime in microseconds and elapsed command time. Confirmed peer BUSY
responses and Ethernet STOP cleanup are excluded. Small synchronized control
records remain in internal RAM until clear or reboot; packet data and credentials
are never retained. These diagnostics do not change timeouts, retries or fail-closed
USB routing. A lock timeout is distinguishable from a sent command whose response
was lost. Host tests exercise record retention; hardware reproduction is still
needed to identify the Ethernet failure.

## Accessing the Console

Connect the Highboy to a computer via USB. Use a serial terminal program (e.g., Putty, Screen, minicom) with the following settings:
- **Baud Rate:** 115200 (default)
- **Data Bits:** 8
- **Parity:** None
- **Stop Bits:** 1

The prompt `highboy>` indicates the system is ready.

## Editing UART input

This is an ESP-IDF command console with line editing, history and command
completion. It does not implement Bash/zsh syntax, pipelines or shell scripts.
Use an ANSI/VT100-capable serial terminal with local echo disabled.

Backspace accepts both BS (`0x08`) and DEL (`0x7f`). Repeated Backspace, arrows,
Home/End and Ctrl editing keys follow the editor path even when UART bytes
arrive together. The fast-paste path is reserved for printable bytes inserted
at the end of the line; printable input in the middle uses ordinary insertion.
The existing 512-byte command-line buffer retains its 511-byte text limit.

The pinned P4 SDK's original timing heuristic treated any non-Enter byte read
within 30 ms as pasted text. It could insert repeated Backspace/control bytes
literally and drop text inserted in the middle of a line. P4 CMake now selects
a generated, narrowly patched copy of that one SDK source. The installed SDK
is not modified; its exact original SHA-256 is required before generation,
and only the console component's source entry is replaced. Original third-party
notices are retained. This also applies to the isolated P4 security build;
it does not change security settings or the C5's separate Muse console.

```sh
python3 tools/console/test_console.py --idf "$HIGHBOY_P4_IDF_PATH" \
  --build firmware_p4/build
```

The host test first reproduces the unmodified SDK's rapid-DEL failure, then
runs the actual corrected editor with ASan/UBSan: fast and slow BS/DEL,
deletion past empty/full lines, arrows, middle insertion, Home/End, Ctrl editing
and bounded pastes. Its UART bytes, timing and output are explicit fixtures.
The optional `--build` check also requires the compilation database to select
exactly the generated corrected source. CI runs both checks in the P4 build job.
Physical terminal/adapter behavior and asynchronous log interference still
require device acceptance.

## Available Commands

### System Commands

| Command | Description | Usage |
| :--- | :--- | :--- |
| `help` | Lists all available commands. | `help [command]` |
| `free` | Displays free internal and PSRAM (SPIRAM) memory, current and minimum. | `free` |
| `tasks` | Lists running FreeRTOS tasks (state, priority, stack high-water, num). | `tasks` |
| `stack` | Stack budget report: allocated vs high-water free per task, with reclaim/low flags. | `stack` |
| `date` | Shows the UTC wall-clock (with sync state and source), or sets it. | `date [<YYYY-MM-DD> <HH:MM:SS>]` |
| `ip` | Shows current network interfaces (IP, Mask, GW, MAC) for STA and AP; invalid, mismatched or failed replies show unavailable. | `ip` |
| `reboot` | Reboots the Highboy (P4). | `reboot` |
| `p4 boot` | Restarts P4 into the ROM serial downloader. | `p4 boot` |
| `firstboot` | Clears the first-boot onboarding + screen-tips flags so they run on the next reset. | `firstboot` |
| `capprep` | Skips onboarding (wizard + tips) and restarts clean, for screen capture. | `capprep` |

### Manual deep-sleep test

Settings → **Deep sleep** opens a dedicated status screen and arms the same
request. The screen shows remaining time, the current blocker and any final
entry stage/error without a UART connection. It is eligible for manual sleep
with the display on; automatic sleep remains restricted to Home/main menu.
BACK or programmatic navigation cancels a pending request; OK retries after
failure/expiry. The last failure stays visible until retry/cancellation. No
settings are written. It sleeps as soon as admission permits, not after a fixed
30-second delay.

Run `p4 light-sleep` from Home/main menu to turn the display off immediately
and evaluate the normal light-sleep guards. The UI timer consumes the request;
the console never touches LVGL. Battery saver, USB, radio and resource checks
still apply. Unplugging USB after this command allows admission once guards clear.
Any button wakes the display. Saved brightness and inactivity settings are unchanged,
even when automatic screen-off is disabled. This does not arm manual deep sleep;
the normal automatic deep-sleep policy remains active. Requests from other screens,
with a dialog/display hold or held buttons are refused.

Run `p4 sleep` at the P4 console. It arms a one-shot request for 30 seconds,
with a minimum two-second delay for console output. Enable Battery saver, return to Home/main menu,
stop radios and apps, then unplug USB power. Once the existing idle/resource
checks permit it, the board-service worker uses the normal SD/C5 sleep sequence
without waiting for display-off or the ten-minute idle timer. It does not write
settings or force-close active work. `p4 sleep-cancel` cancels a pending request.
A timeout or failed entry consumes the request and reports a warning; issue the
command again to retry. BACK remains the wake source. This command does not
change the automatic sleep timeout or BACK hold behavior.

### P4 download mode (`p4 boot`)

Run `p4 boot` at the `highboy>` prompt to request ROM download mode without
holding LEFT or unplugging the cable. This command requires a running P4
application; it does not recover an unresponsive firmware. Close the serial
monitor after the restart so the programmer can open the same P4 UART port.
For manual esptool access, select `--before no-reset` to preserve the mode
already selected by the command. Existing [update and partition checks](../highboy/APP_UPDATE.md)
still apply; entering ROM mode does not authorize a full flash or migrate assets.

The command drains UART output, calls the [P4 board boot control](../pins/README.md#p4-software-download),
then uses `esp_restart()` so registered shutdown handlers still run (including
disabling bridge recovery and unmounting storage). A UART timeout, disabled
download eFuse or failed register readback aborts the command with an error.
It does not change eFuses, firmware, partitions or the C5 boot mode.

`--after no-reset` intentionally leaves the chip in the downloader after flashing.
The forced-download flag is retained hardware state; do not assume every warm
reset clears it. A full power cycle can clear it if the programmer leaves the
device in ROM. Entry and return-to-app behavior on the board still require
physical acceptance; host tests cover argument rejection, error paths and
the drain/arm/restart sequence.

### External UART GPS (`gps`)

Receive-only GY-GPS6MV2/NEO-6 NMEA test on UART1, GPIO12 (schematic header
pin 13). This deliberately leaves UART0/CP2105 and the console usable.
See [GPS wiring and commands](../gps/README.md).

| Command | Result |
| --- | --- |
| `gps --geo` | Wait up to 15 seconds for a fresh GGA fix; print decimal latitude/longitude |
| `gps --info` | Print the next valid GGA status, UTC, satellites, HDOP and altitude; report no fix explicitly |
| `gps --raw --timeout 10` | Print received NMEA lines for 10 seconds, including lines with bad checksums for diagnosis |
| `gps --geo --baud 9600 --timeout 120` | Select baud and acquisition timeout (1-120 seconds) |

### File System Commands

| Command | Description | Usage |
| :--- | :--- | :--- |
| `ls` | Lists directory contents. | `ls [-j] [path]`<br>`-j`: Output as JSON |
| `cd` | Changes current working directory. | `cd <path>` |
| `pwd` | Prints current working directory. | `pwd` |
| `cat` | Prints file content to console. | `cat <file>` |

### Wi-Fi Commands (`wifi`)

The `wifi` command is a wrapper for all wireless functions.

| Subcommand | Description | Arguments | Example |
| :--- | :--- | :--- | :--- |
| `region` | Reads or applies the SDK country, persisted on C5. | None, `list`, or uppercase country code | `wifi region BR` |
| `scan` | Scans for Wi-Fi networks. | None | `wifi scan` |
| `connect` | Connects to an Access Point. | `-s <ssid>`: Target SSID<br>`-p <pass>`: Password (optional) | `wifi connect -s "MyWifi" -p "1234"` |
| `ap` | Configures the Highboy Hotspot. | `-s <ssid>`: New SSID<br>`-p <pass>`: New Password | `wifi ap -s "FreeWiFi"` |
| `config` | Advanced Wi-Fi settings. | `-e <0/1>`: Enable/Disable<br>`-i <ip>`: Set Static IP<br>`-m <max>`: Max clients | `wifi config -e 1 -m 8` |
| `spam` | Starts Beacon Spam attack. | `-r`: Random SSIDs<br>`-l`: Use `beacon_list.json`<br>`-s`: Stop attack | `wifi spam -r` |
| `deauth` | Starts Deauthentication attack. | `-t <mac>`: Target BSSID<br>`-c <ch>`: Channel<br>`-s`: Stop attack | `wifi deauth -t AA:BB:CC... -c 6` |
| `sniff` | Starts Packet Sniffer. | `-t <type>`: beacon, probe, pwn, raw<br>`-c <ch>`: Channel (0=Hop)<br>`-f <file>`: Save to SD<br>`-v`: Verbose (print)<br>`-s`: Stop | `wifi sniff -t beacon -v` |
| `probe` | Monitors Probe Requests. | `start` / `-s` (Stop) | `wifi probe start` |
| `clients` | Scans connected clients (sniffer). | `start` / `-s` (Stop) | `wifi clients start` |
| `target` | Monitors specific target activity. | `-t <mac>`: Target MAC<br>`-c <ch>`: Channel<br>`-s`: Stop | `wifi target -t AA:BB... -c 6` |
| `evil` | Starts Evil Twin (Captive Portal). | `-s <ssid>`: Fake AP Name<br>`-s`: Stop (use --stop flag) | `wifi evil -s "Google Free"` |
| `portscan`| Scans TCP/UDP ports on target. | `-i <ip>`: Target IP<br>`-min`: Start Port<br>`-max`: End Port | `wifi portscan -i 192.168.1.1` |
| `status` | Shows service/application state and the current STA/AP MACs; failed or malformed MAC replies show unavailable. | None | `wifi status` |

`wifi region` prints the confirmed country, policy, 2.4 GHz range and 5 GHz
bitmap. `wifi region list` lists the supported SDK countries. `wifi region BR`
applies Brazil and returns success only after confirmed readback; malformed
codes, busy radio ownership and uncertain replies return nonzero. Stop active
operations/disconnect the station before changing region. DFS/operation limits
remain; see [region settings](../connection_settings/README.md#wi-fi-region).

`wifi status` and `ip` decode the C5 data payload after the bridge has removed
the response status byte. MAC replies contain exactly six bytes; IP replies
contain the packed 19-byte interface/MAC/IPv4 record. The registered
`tools/console/test_wifi_status.py` exercises both production handlers with
ASan/UBSan, including truncated/oversized replies, transport errors and a wrong
interface identifier. The native and Companion wire formats are unchanged.
UART acceptance on 2026-12-21 returned the full STA/AP MACs and AP address
`172.0.0.1` from the final paired firmware; the read-only C5 link test passed
30 requests without failures.

### BadUSB Commands (`badusb`)

HID injection via DuckyScript. Hint: `badusb <run|type|layout|stop|status> ...`.

| Subcommand | Description | Arguments | Example |
| :--- | :--- | :--- | :--- |
| `run` | Runs a DuckyScript. | `-a <name>`: internal asset (under `bad_usb_scripts/`)<br>`-f <path>`: script from SD card<br>`-b`: send over Bluetooth HID instead of USB (waits for a host to pair) | `badusb run -a rickroll.txt`<br>`badusb run -f /sdcard/p.txt -b` |
| `type` | Types a literal string over HID. | `<text...>` | `badusb type hello world` |
| `layout` | Sets the keyboard layout. | `<us\|abnt2>` | `badusb layout abnt2` |
| `stop` | Aborts the running script (stops at the next line). | None | `badusb stop` |
| `status` | Shows whether the USB host has mounted the device. | None | `badusb status` |

### Authentication (`auth`)

The P4 terminal uses the shared asynchronous authenticator worker, including when
console execution is enabled through Host Link. `auth help` and Tab completion
cover these subcommands:

| Command | Behavior |
| --- | --- |
| `auth vault` | Check mounted-card file/transaction presence; this does not validate the password or integrity. |
| `auth status` | Show owner, phase, ticket, revision, pending operation, error, account/code and USB/time state. Renew only a console-owned lease. |
| `auth create "PASSWORD" --confirm` | Create only when no vault exists; admission is not completion. |
| `auth unlock "PASSWORD"` | Open the existing vault without replacing it. |
| `auth lock` | Request cancellation/cleanup; poll until locked. Does not stop another owner's session. |
| `auth next [ID]` / `auth previous [ID]` | Traverse OTP records with an exclusive cursor; omitted/zero selects first/last. |
| `auth add "otpauth://..."` | Import one bounded setup URI through the native parser. |
| `auth code ID` / `auth hotp ID` | Read TOTP / explicitly advance and persist HOTP once. |
| `auth delete ID --confirm` | Remove one OTP account. |
| `auth passkey start` / `auth passkey stop` | Control the exclusive FIDO USB profile; USB Companion start is unsupported. |
| `auth password "NEW_PASSWORD" --confirm` | Replace the unlocked vault password while retaining its records. |
| `auth backup NAME` | Save encrypted `/sdcard/authentication.backups/NAME.bin`; never overwrite a backup. |
| `auth erase --confirm` | Delete the entire unlocked vault, including passkeys/PIN, and release the session. |

Poll status within 30 seconds while controlling a vault. A command accepted with
pending=1 is not a completed save. Do not resend mutations after a lost response;
check the operation/revision/error first. The UART input line is bounded to 511
bytes and Host Link console commands to 255 bytes, including command syntax;
use native UI or the dedicated Companion importer for longer URIs (up to 1024
bytes). Passwords follow ESP-IDF console quoting; `auth help` explains the
asynchronous contract. Creating a passkey still starts in the website/FIDO2
client and requires a fresh physical OK on Highboy; no terminal approval command
exists. See [vault maintenance and restore](../authenticator/README.md#manage-vault-password-deletion-and-backup).
Production command handlers are exercised with the real service/Host Link worker
in `test_authenticator_runtime.py`; peripheral/RTOS/storage calls are explicit
fixtures. This does not establish physical UART/USB operation of a new build.

### Host Link Commands (`hostlink`)

Companion (BLE) host-link pairing and status.

| Subcommand | Description | Arguments | Example |
| :--- | :--- | :--- | :--- |
| `psk` | Shows the pairing PSK to provision the companion app. | None | `hostlink psk` |
| `regen` | Generates a new PSK (invalidates existing pairings), then prints it. | None | `hostlink regen` |
| `ble` | Turns companion BLE advertising on/off. | `<on\|off>` | `hostlink ble on` |
| `status` | Shows the companion session (authenticated) and BLE connection state. | None | `hostlink status` |

### C5 Co-processor Commands (`c5`)

Manages the C5 radio co-processor over the SPI bridge (and UART for recovery).

| Subcommand | Description | Example |
| :--- | :--- | :--- |
| `ota <spi\|uart>` | Pushes the C5 image; control on SPI, image bytes over SPI (default) or UART. | `c5 ota spi` |
| `ping` | Pings the running C5 over the SPI bridge. | `c5 ping` |
| `info` | Reads the C5 chip info over the SPI bridge. | `c5 info` |
| `sync` | Re-probes and reconnects the bridge (e.g. after a C5 reboot). | `c5 sync` |
| `reboot` | Reboots the running C5 over the SPI bridge (deferred ack; run `c5 sync` after). | `c5 reboot` |
| `download` | Asks the running C5 to enter ROM download mode (over SPI). | `c5 download` |
| `rom` | Serial-flashes a C5 already in download mode (recovery). | `c5 rom` |
| `passthrough` | Bridges host `esptool` to the C5 (never returns; reboot/BACK exits). | `c5 passthrough` |
| `release` | Tri-states the C5 UART lines for an external programmer. | `c5 release` |

### Infrared Commands (`ir`)

RMT-backed IR receive/transmit. The `rx`/`send` channels are brought up on demand and released after each operation; `flash` stays on until turned off.

| Subcommand | Description | Arguments | Example |
| :--- | :--- | :--- | :--- |
| `rx` | Waits for one IR frame and decodes it. | `[timeout_ms]` (default 5000) | `ir rx 10000` |
| `send` | Transmits a code (address/command accept `0x` hex). | `<proto> <addr> <cmd> [repeat]` | `ir send NEC 0x00 0x45` |
| `flash` | Drives the IR emitter at full power (torch) / off. | `<on\|off>` | `ir flash on` |

### Hardware / Diagnostics

| Command | Description | Usage |
| :--- | :--- | :--- |
| `battery` | Charger telemetry and active battery profile. `profiles` lists the catalog; `profile [ID]` shows or persistently selects it. UI profile selection is unavailable; charge guards remain active. See [battery profiles](../bq25896/README.md). | `battery profile knlypow_604858` |
| `i2cscan` | Scans the I2C bus (`0x08`-`0x77`) and lists responding addresses. | `i2cscan` |

### UI / Screen Commands

Debug/capture helpers registered as top-level commands (from the screen command group). Used for automated screenshotting and UI navigation.

| Command | Description | Usage |
| :--- | :--- | :--- |
| `goto` | Switches the UI to a screen by enum id. | `goto <id>` (1..`SCREEN_COUNT`-1) |
| `key` | Injects a simulated button press. | `key <idx> [-t <ms>]`<br>idx: 0=UP 1=DOWN 2=LEFT 3=RIGHT 4=OK 5=BACK; hold default 120 ms |
| `screenshot` | Captures one complete refresh as base64 RGB565 strips or RLE. | `screenshot [id] [-r]` (optionally switch to `id` first) |

Navigation (`goto` and the optional capture screen ID) queues a checked callback
on the graphics task. Screen changes can render recent-view previews, so they
must not run on the smaller console stack. A queue failure leaves the current
view unchanged and returns an error.

Capture also queues a callback on the graphics task (16 KiB stack), not the console
task (8 KiB). The callback invalidates and synchronously refreshes under the UI lock,
then detaches the strip sink before releasing that lock. Timer-driven partial
redraws cannot overwrite parts of the collected frame between refresh and
teardown. Every row must have full-width coverage before an image is emitted.
Encoding and serial transfer happen on the console after releasing the UI lock.
The bounded RLE/base64 scratch buffers live in PSRAM, are freed on completion or
encoding failure, and never fall back to internal RAM. Host tests enforce a
1 KiB command frame budget and exercise queue/allocation failures, wide RLE rows,
delta ownership and UART restoration. Device qualification also checks stack
headroom during repeated navigation and capture.
A timed-out queued callback is cancelled under the lock before its PSRAM frame
is freed; failure to reacquire the lock retains ownership for later cleanup.

## Developing New Commands

To add a new command to the console, follow these steps:

1.  **Create a source file:** Create `commands/cmd_mycommand.c`.
2.  **Define Arguments:** Use `argtable3` structs to define parameters.
3.  **Implement Handler:** Create a static function `int cmd_mycommand(int argc, char **argv)`.
4.  **Register:** Create a public registration function and call `esp_console_cmd_register`.
5.  **Hook:** Call your registration function in `console_service.c`.

### Example Template

```c
#include "console_service.h"
#include "esp_console.h"
#include "argtable3/argtable3.h"

static struct {
    struct arg_str *message;
    struct arg_end *end;
} echo_args;

static int cmd_echo(int argc, char **argv) {
    int nerrors = arg_parse(argc, argv, (void **)&echo_args);
    if (nerrors != 0) {
        arg_print_errors(stderr, echo_args.end, "echo");
        return 1;
    }
    printf("Echo: %s\n", echo_args.message->sval[0]);
    return 0;
}

void register_echo_command(void) {
    echo_args.message = arg_str1(NULL, NULL, "<msg>", "Message to print");
    echo_args.end = arg_end(1);

    const esp_console_cmd_t echo_cmd = {
        .command = "echo",
        .help = "Print a message",
        .func = &cmd_echo,
        .argtable = &echo_args
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&echo_cmd));
}
```


## File path limits

`cd`, `ls` and `cat` reject resolved paths longer than 511 bytes with a nonzero
command result before accessing the filesystem. Relative paths include the
current directory and separator in this limit. Failed `cd` leaves the current
directory unchanged; `/`, `.`, `..` and `ls` without an argument remain supported.
Listing also fails cleanly if an entry path cannot fit or its metadata cannot
be read, rather than reporting uninitialized metadata.

`badusb run -a` rejects an oversized asset path before USB/BLE initialization.
The 128-byte asset buffer accepts at most 127 path bytes including its prefix.
Host regression: `python3 tools/console/test_paths.py` (managed cJSON required).

## SD reformatting

`sd status` reports the mounted card and its filesystem. `sd toexfat` prints the
formatting warning without changing data. `sd toexfat --yes` reformats the mounted
card as exFAT and erases all files, including when it is already exFAT. Leave USB
Storage and stop applications using the card before formatting. An unmounted card
is rejected. This command does not diagnose or fix USB transport failures.
