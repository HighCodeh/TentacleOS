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
The native GPIO metadata table now uses the same V2.03 numbering. Shared SPI,
I2C, debug USB, console, charger and LF pins cannot be changed through the raw
GPIO driver; SPI CS/control access goes through this driver. GPIO12 remains the
raw GPIO candidate and is also used by the optional GPS diagnostic. GPIO12 now has a token-based lease shared by the native GPIO screen, GPS console
diagnostic and wardrive. An occupied lease rejects entry before changing the
pad; stale tokens cannot release a new owner. GPS UART teardown failure retains
the lease until reboot. Raw GPIO configuration now checks pad, output and PWM return codes. After an I/O
failure it rejects further mutations until checked cleanup succeeds. Hi-Z disables
the pad; closing stops the channel and pauses its timer before releasing the lease.
A cleanup failure retains ownership for a subsequent close attempt. The native UI
reports these failures instead of claiming a successful operation. The Companion adapter exposes checked operations through the WebUI GPIO pin map.

`python3 tools/highboy/tests/test_header_pin_lease.py` compiles the production
lease and checks contention across four threads, failed acquisition and stale
release. This is a host concurrency test, not electrical validation.
`python3 tools/highboy/tests/test_gpio_header_io.py` compiles the actual driver
with GPIO/LEDC mocks and sanitizers, injecting mode/write/timer/channel/duty/cleanup
failures and verifying that a failed cleanup does not release the lease.

`python3 tools/highboy/tests/test_gpio_header_map.py` compiles the production
table and access predicate, checking all 18 positions and shared-pin exclusions.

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

## Validation

Host tests simulate register readback, a disconnected module, TX completion, ACK
failure, timeout and ACK labels. Run:

```sh
cc -std=c11 -Wall -Wextra -Werror -I firmware_p4/components/Service/app_runtime/include tools/app_sdk/nrf24/test.c -o /tmp/nrf24-test
/tmp/nrf24-test
```

`python3 tools/highboy/tests/test_header_spi.py` compiles the production header
driver with host mocks and sanitizers. It covers occupied hardware CS slots,
100 open/transfer/close cycles, bus-acquisition and transfer failures, and retry
of failed removal, pad restoration and power-hold release. Incomplete opening
or closing remains active until a checked close succeeds; it cannot be mistaken
for an available bus. After installing the software-CS change, the user reported
that the NRF24 worked after correcting a loose connection. This is a user
observation, not a measured over-the-air or long-duration validation.

These tests do not prove over-the-air reception; a second configured radio is
required to verify delivery.

## Companion raw GPIO contract

Authenticated P4-local System operations `0x67`–`0x6A` use schematic header numbers,
not ESP GPIO numbers or enclosure orientation. The C5 mirrors these reserved IDs.
Only the native GPIO12 position (header 13) is writable through this adapter;
shared SPI, I2C, console, charger, debug USB and LF pins require their own drivers.

- `0x67 INFO`: one-byte pin 1–18. Returns 98 bytes: version=1, pin,
  signed GPIO (`0xFF` for rails/ground), class, actionable, mode, commanded level,
  live input level, PWM duty, owned flag; then label[16], function[24], owner[48].
  All strings are zero-padded. State bytes use `0xFF` when unavailable or not owned.
  Reading metadata never reserves or reconfigures a pin.
- `0x68 OPEN`: empty payload. Reserves GPIO12 without changing its pad mode.
  Repeating OPEN for the same Companion owner is idempotent; a native/GPS owner
  returns busy without taking over.
- `0x69 SET`: pin, action, value (one byte each). Action 0 selects native mode
  input=0/output=1/Hi-Z=2/PWM=3; action 1 sets output 0/1; action 2 sets PWM 0–100%.
  The native driver validates mode and ownership and reports hardware errors.
- `0x6A CLOSE`: empty payload; returns owned=1 while cleanup still needs retry,
  owned=0 once released. Closing without ownership does not touch another user.

Transport teardown invokes the same cleanup; Companion retirement stays pending
until release succeeds. Responses have a fixed bound and allocate no bulk heap.
`python3 tools/host_link/test_gpio.py` compiles the actual adapter with host mocks,
checking passive metadata, malformed requests, idempotent open, foreign pin
rejection, zero padding and retained ownership after cleanup failure. Browser
visual and hardware validation remain pending. `src/gpio.mjs` supplies bounded
metadata parsing and serialized open/set/close commands. Browser transport tests
cover malformed snapshots, closing during open and retry after a lost cleanup
acknowledgement; they do not prove physical GPIO behavior.

The WebUI GPIO category opens a passive 18-position schematic map. Selecting a
position shows its function and owner. Reserve GPIO is explicit; the user then
applies Input, Output, Hi-Z or 1 kHz PWM. LOW/HIGH and duty controls are enabled
only for their matching modes. Input is unavailable until explicitly configured;
opening a session does not pretend that an untouched pad has a measured level.
Release and Close wait for cleanup, and failed operations require release before
retrying. Disconnect removes browser polling; firmware transport teardown releases
the owned pin. `tests/gpio_dialog.test.mjs` checks these flows with a simulated DOM
and transport; it is not browser rendering or board validation.

## Companion SPI contract

Authenticated P4-local System operations `0x6B`–`0x6F` expose the existing shared
SPI driver. They execute on the same firmware worker used for local app header
calls. The adapter checks driver occupancy before opening, owns partial opens
that need cleanup, and never closes an app-owned device. Only debug header pins
7 and 9 can be CS/control; shared MOSI/MISO/SCLK retain their driver functions.

- `0x6B OPEN`: clock u32 LE, CS pin u8, control pin u8, mode u8. Clock is
  100 kHz–4 MHz, mode 0–3. CS/control must be distinct 7/9. Repeated successful
  opening with identical configuration is idempotent; changing configuration or
  retrying an incompletely initialized session requires Close first.
- `0x6C TRANSFER`: 1–64 TX bytes; successful response has the same number of RX
  bytes. This is an explicit full-duplex transaction; no automatic resend occurs.
- `0x6D CONTROL`: one byte 0/1, applied only to the configured control pin.
  CS cannot be written through this command.
- `0x6E CLOSE`: empty request; one-byte response is 1 while cleanup remains
  pending, 0 after release. Partial closing disables subsequent transfers.
- `0x6F STATUS`: empty request; 9 bytes: version=1, flags (owned=1, ready=2),
  CS, control, mode, clock u32 LE. Configuration bytes are zero when unowned.

Driver state includes device registration, changed pins and the no-sleep hold.
Pin or power-release failures retain ownership for retry. Companion teardown
uses the same close path and keeps its retirement barrier active until cleanup
succeeds. `tools/host_link/test_header_spi.py` compiles the production adapter
with mocked driver calls to verify foreign ownership, partial opens, transfer
bounds, control-pin restrictions and failed-close retry. A failed local app open
also retains its cleanup owner when pins or the power hold could not be restored;
app exit retries release without touching another owner's SPI device.

The embedded WebUI GPIO category includes an SPI workbench. Opening the dialog
is passive. Reserve explicitly selects clock, mode and the 7/9 CS/control pair;
Transfer once sends 1–64 space-separated hexadecimal bytes and displays the RX
bytes. Control LOW/HIGH changes only the auxiliary pin. Closing drains pending
commands and waits for release; failed cleanup leaves Close available for retry.
A failed transfer is never resent automatically. Browser protocol and simulated
DOM tests cover bounds, pending-open cleanup, disconnect and single-shot transfer.
Visual and electrical validation are still pending.
