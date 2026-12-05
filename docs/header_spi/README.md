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

# External header SPI

ABI 1.24 app capability `TOS_CAP_HEADER` (0x100) exposes bounded full-duplex
SPI transfers and one control GPIO through `api->header`. The NRF24 driver lives
in the app, not in the firmware.

The SPI3 bus remains owned by the firmware. Each transaction uses its shared
lock (100 ms timeout); an internal worker handles app calls from PSRAM stacks.
CS is driven by GPIO rather than consuming a hardware CS slot (already shared
by the display, CC1101 and NFC). Each transfer acquires the SDK bus before
asserting CS, completes synchronously, then deasserts CS even on transfer error
before releasing the bus. The SDK can report exhausted CS slots as
`ESP_ERR_NO_MEM`; this is not necessarily a heap allocation failure.
Two 64-byte internal DMA staging arrays bound the internal-memory cost. Only
one app session may open the header. Stale or foreign sessions are rejected.
Back, normal exit and forced app cleanup close the session, lower the control
pin and release the sleep hold. No automatic RF transmission occurs on open.

## V2.03 wiring

Use the documented schematic header numbering in [Pins](../pins/README.md).
This is not the legacy GPIO-header table.

| nRF24L01+ | Highboy header | GPIO / supply |
| --- | --- | --- |
| GND (1) | 8 | GND |
| VCC (2) | 10 | 3.3 V |
| CE (3) | 7 | GPIO24 |
| CSN (4) | 9 | GPIO25 |
| SCK (5) | 14 | GPIO21 |
| MOSI (6) | 17 | GPIO22 |
| MISO (7) | 16 | GPIO23 |
| IRQ (8) | unused | polling |

Pins 7/9 are debug USB pads: GPIO use disables that debug PHY until reset.
The main USB port is separate. Do not attach debug USB while using these pins.
Only pins 7/9 may serve as CS/control; clocks are restricted to 100 kHz–4 MHz,
SPI modes 0–3, transfers 1–64 bytes. CS cannot be changed through GPIO write.

## NRF24 example

Build with `tools/app_sdk/nrf24/build.sh` after sourcing ESP-IDF 6.1.
Install `NRF24.hb` in `/sdcard/apps/NRF24.hb`, then open Apps or run
`apprun NRF24 grant`. Requires updated P4 firmware; C5 is unchanged.

The app reads back configuration and address before enabling Send. A register
mismatch shows the register, received byte and expected byte on screen, with the
SPI return code in the terminal. `ESP_ERR_NOT_FOUND` is a readback mismatch, not
a bus-open failure; a successful SPI transaction alone does not prove a radio is
connected. Defaults:
channel 76 (2476 MHz), 1 Mbps, -6 dBm, 2-byte CRC, five address bytes `HBOY1`,
fixed 16-byte payload. OK sends one packet, UP retries initialization,
LEFT/RIGHT select channel 0–83, DOWN toggles ACK, BACK powers down and exits.
ACK off confirms local TX completion only; ACK on requires a matching receiver
and reports timeout if no acknowledgement arrives. It does not discover peers.

Protocol reference: [Nordic nRF24L01+ specification](https://docs-be.nordicsemi.com/bundle/nRF24L01P_PS_v1.0/raw/resource/enus/nRF24L01P_PS_v1.0.pdf).

## NRFView reception analyzer

`tools/app_sdk/nrfview` is a standalone signed `.hb` application for ABI 1.24.
Build with `SYSTEM_PYTHON=python3 bash tools/app_sdk/nrfview/build.sh` with the
ESP-IDF RISC-V compiler on PATH. Copy `NRFView.hb` to `/sdcard/apps/NRFView.hb`
and run `apprun NRFView grant`, or select it in Apps. Capabilities are UI,
external header SPI and app console (`0x1a0`). A firmware already exposing ABI
1.24 needs no reflash. Source and bundle are separate from the NRF24 TX example.

Three views share the black/purple canvas UI:

- **BAND:** 84 receive channels, 2400–2483 MHz, recent activity, peak hold and
  36-row color waterfall. Each row is one sweep; newest is at the bottom.
  The percentage counts positive RPD observations over the last 8 observations per channel.
  Alternating scan direction reduces fixed scan-order bias; it does not sample
  all channels simultaneously. Bins update as each channel is sampled; the
  waterfall commits one row per completed sweep. The marker is a display
  selection during sweeps.
- **CHANNEL:** selected-channel activity, averaged over 8 observations, with
  a rolling 56-point history. Changing channel clears this history.
- **PACKETS:** fixed-size Nordic packet reception, five-byte configurable
  address, CRC16, and an eight-packet byte history. The transmitter must match
  channel, rate, address byte order, CRC and fixed payload length. The displayed
  address is the sequence of bytes written to RX_ADDR_P0 (first byte first).
  This does not decode arbitrary Wi-Fi/Bluetooth traffic.

RPD is a one-bit energy detector above nominal **−64 dBm**, not a calibrated
RSSI or a measured spectrum in dBm. Activity percentage is the fraction of
observation windows with a detection, not exact RF duty cycle. Sampling dwell
is 2/4/8/16 ms through the current SDK delay API, longer than the required
RX settling time. Two-Mbps observations span more than one 1-MHz channel;
neighboring bins are not independent narrowband power measurements.

Controls:

| Context | Buttons |
| --- | --- |
| Main views | UP next view; DOWN setup; OK pause/resume; BACK exit |
| BAND / CHANNEL | LEFT/RIGHT move the channel marker |
| PACKETS | LEFT older packet; RIGHT newer packet |
| Setup | UP/DOWN select; LEFT/RIGHT adjust; OK edit/action; BACK apply/return |
| Address editor | LEFT/RIGHT select digit; UP/DOWN change; OK apply; BACK cancel |
| Module error | OK retry; BACK exit |

Setup offers 250 kbps / 1 Mbps / 2 Mbps, dwell, fixed payload sizes 8/16/32,
RX channel, address, clear history, CSV export through USB console, and display
orientation. It pauses
CE while editing. Default packet configuration is 2476 MHz, 1 Mbps, `HBOY1`
(`48:42:4F:59:31`) and 16 bytes. No TX payload, continuous carrier or auto-ACK
is enabled. The data-rate setting changes receive bandwidth and packet mode;
it is not a transmit-power control.

Console commands while the app is running:

```text
nrfview status
nrfview export
nrfview frame
appstop NRFView
```

CSV exports actual per-channel counts and observations. `frame` exports the
rendered 240x320 framebuffer as RGB565 RLE hex for inspection; each `ROW` run is
one byte count plus two-byte color in hexadecimal. Serial exports temporarily
interrupt the sampling loop, so they must not be used as timing measurements.
The SDK does not expose SD writes or theme tokens to this app: export is to
USB, not an on-card Save action. The SDK canvas remains physical 240x320, while NRFView maps its own
320x240 landscape layout into that framebuffer. Landscape is the default,
with the buttons on the right; Setup → Display switches to portrait. Direction
buttons follow the displayed orientation. Rotation is manual inside the app,
not driven by the gyroscope. Native theme changes are not exposed by this SDK;
the fixed black/purple/magenta palette is centralized in the app. No battery reading is invented for the header.

Buffers use the supervised PSRAM allocation arena; initialization failures,
BACK, app stop, native navigation/display preemption and transfer failures
disable CE and release the header session. Normal BACK also powers down CONFIG;
on forced app stop, the SDK may reject register writes, but its close operation
still forces CE low and releases the sleep hold. Failure screens retain
only the UI needed to show the error and retry. Register readback checks reject
missing radios; packet reads verify CONFIG before accepting payload bytes.

Inter raster glyphs derive from the Google Fonts Inter variable font and keep
its SIL Open Font License in `tools/app_sdk/nrfview/OFL.txt`. The generator
`make_font.py` requires Pillow and recreates `font.h` from bundled `Inter.ttf`;
normal builds use the generated header without downloading anything.

References: [Nordic nRF24L01+ specification](https://docs-be.nordicsemi.com/bundle/nRF24L01P_PS_v1.0/raw/resource/enus/nRF24L01P_PS_v1.0.pdf),
[RF24 API](https://nrf24.github.io/RF24/classRF24.html), and the
[RF24 scanner example](https://github.com/nRF24/RF24/blob/master/examples/scanner/scanner.ino).

## Validation

NRFView host tests exercise actual production acquisition/rendering code with
mocked hardware: RPD dwell and rolling-window math, pause, channel changes,
packet history bounds, address cancel/apply, missing radio, transfer failure,
allocation failure, display preemption/failed blits, both layouts, rotated
controls and framebuffer reconstruction after partial updates. Render fixtures are
synthetic layout checks, not measured RF results. Run:

```sh
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -I firmware_p4/components/Service/app_runtime/include tools/app_sdk/nrfview/test.c -o /tmp/nrfview-test
/tmp/nrfview-test
```

Pass an existing output directory to generate fourteen PPM layout fixtures
(seven views in each orientation). A second checked PSRAM framebuffer holds the
previous image and doubles as the packed dirty-rectangle staging area. Unchanged
frames do not transmit to the panel; modified rectangles preserve all pixels
outside their bounds. The RX dwell yields the CPU; there is no additional
per-channel scheduler sleep.
Over-the-air packet decoding still requires a second matching nRF24 transmitter.

Hardware validation (2026-11-30, USB serial 02018913): signed `.hb` installed
and verified through SD, register initialization succeeded, three views and both
orientations were exercised, pause froze the observation counter, and native
navigation released the header with `ce=0 power=0 close=0`. C5 ping remained
`ESP_OK`. In one short fixed-dwell run, the previous build processed about
240 observations/s (2.86 sweeps/s); the revised build processed about 266/s
(3.17 sweeps/s) while sending about 10.36 changed display rectangles/s. These
are on-device timing observations, not RF sensitivity/range or sustained-load
claims. Packet reception has only host-mock coverage without a paired transmitter.



Host tests simulate register readback, a disconnected module, TX completion, ACK
failure, timeout and ACK labels. Run:

```sh
cc -std=c11 -Wall -Wextra -Werror -I firmware_p4/components/Service/app_runtime/include tools/app_sdk/nrf24/test.c -o /tmp/nrf24-test
/tmp/nrf24-test
```

`python3 tools/highboy/tests/test_header_spi.py` compiles the production header
driver with host mocks and sanitizers. It covers occupied hardware CS slots,
100 open/transfer/close cycles, bus-acquisition and transfer failures, and retry
of failed removal. After installing the software-CS change, the user reported
that the NRF24 worked after correcting a loose connection. This is a user
observation, not a measured over-the-air or long-duration validation.

These tests do not prove over-the-air reception; a second configured radio is
required to verify delivery.
