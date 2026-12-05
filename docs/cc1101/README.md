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

# CC1101 Sub-GHz Radio Driver

This local dev-based candidate retains prototype 02018913's branch mapping:
315 MHz → RF1, 433 MHz → RF2, 868 MHz → RF4, and 915 MHz → RF2. The
last branch differs from dev's RF3. It preserves the installed prototype's
configuration; it is not a new range or RF performance measurement.


This component provides a full driver for the Texas Instruments CC1101 low-power sub-GHz RF transceiver. It handles SPI communication, frequency configuration, modulation presets, and TX/RX operations.

## Overview

- **Location:** `components/Drivers/cc1101/`
- **Header:** `include/cc1101.h`
- **Dependencies:** `spi`, `pin_def`, `driver/gpio`, `freertos`
- **Interface:** SPI (via `spi` component, device `SPI_DEVICE_CC1101`)
- **Crystal:** 26 MHz (used for frequency calculations)

## Supported Frequency Bands

| Band       | Range (MHz)   | PA Table |
|------------|---------------|----------|
| 315 MHz    | 300 - 348     | `PA_TABLE_315` |
| 433 MHz    | 387 - 464     | `PA_TABLE_433` |
| 868 MHz    | 779 - <900    | `PA_TABLE_868` |
| 915 MHz    | 900 - 928     | `PA_TABLE_915` |

### High Boy V2.03 matching network

GPIO17 and GPIO18 are configured as `GPIO_MODE_INPUT_OUTPUT`: outputs retain
normal levels while `gpio_get_level` observes their actual pads. An output-only
GPIO returns zero when its input is disabled, so the former console 00 readback
was not evidence of a stuck RF switch. Pad agreement does not measure RF path
continuity or matching performance.

GPIO17 drives PE613050 V1 and GPIO18 drives V2. U10 selects a shunt matching
branch on the common antenna feed; these are not four separate antennas.

| Branch | Matching inductor | V1 / GPIO17 | V2 / GPIO18 |
| --- | --- | --- | --- |
| RF1 | L16, 51 nH | 0 | 0 |
| RF2 | L17, 16 nH | 0 | 1 |
| RF3 | L18, 1.8 nH | 1 | 0 |
| RF4 | L19, 1.5 nH | 1 | 1 |

The branch wiring follows the supplied **High Boy_V2_03 Schematic
2026-10-19.PDF**, page 3, and **P4679_HighBoy Prototype2_measurement
report_summary.pdf**, pages 10–12 (Radientum, 10 September 2026). The
[PE613050 specification, table 4](https://psemi.com/wp-content/uploads/pdf/datasheets/pe613050ds.pdf)
lists its columns as **V2, V1**; the GPIO columns above deliberately use V1, V2.
The report's nominal band assignments are RF1/315, RF2/433, RF4/868 and RF3/915 MHz;
they are distinct from the current prototype selection below. The report notes
high measurement uncertainty at 315/433 MHz.
These supplied hardware documents are reference inputs, not packaged firmware assets.

The local integration preserves unit 02018913's selected paths, as recorded by
its 29 November 2026 Battery/RF installation. The installation retained RF2 above
900 MHz; the repaired-board RF3 default was not imported. This is the prototype's
software policy, separate from the board report's nominal assignments:

| Supported tuning range | Selected branch | V1 / GPIO17 | V2 / GPIO18 |
| --- | --- | --- | --- |
| 300–348 MHz (315 band) | RF1 | 0 | 0 |
| 387–464 MHz (433 band) | RF2 | 0 | 1 |
| 779–<900 MHz (868 band) | RF4 | 1 | 1 |
| 900–928 MHz (915 band) | RF2 | 0 | 1 |

The 20 November measurements selected RF2 at 433 MHz and RF4 at 868 MHz;
315/915 MHz transmission was not tested in that session. Retaining RF2 at
915 MHz does not establish that it is optimal, or qualify another assembly.
The host fixture therefore asserts the integrated prototype policy at
900/915/928 MHz while separately covering the four-branch GPIO truth table.
A different board policy needs its own explicit selection and RF qualification;
register/GPIO tests cannot establish range.

This selection applies independently of `CONFIG_HIGHBOY_BOARD_V203`. The PA
tables remain frequency-specific, with their existing 900 MHz boundary between
868/915 tables; that boundary also switches RF4 to RF2 in this integration. Invalid frequencies
are rejected before touching the GPIOs or radio.
Changes to either switch pin require a confirmed IDLE state, followed by the
switch's 5 us maximum settling interval before tuning.

The upper-band PA tables now align their entries with the driver's nominal
-30/-20/-15/-10/0/5/7/10 dBm selector (adapted from lab/rf `9c84ed6e`).
For example, the 868/915 MHz 0 dBm entries are 0x50/0x8E and the 10 dBm entries
are 0xC5/0xC3. These are register selections, not measured antenna output power.
The user-selected power remains unchanged.

## Modulation Presets (`cc1101_preset_t`)

BSCFG is explicitly set per profile: 0x6C for the four standard AM/FM presets,
0x1C for the existing High Boy extensions/legacy FSK. Profile application no
longer overwrites standard bit synchronization with a shared legacy constant.
The custom bandwidth/rate/deviation/gain controls remain available.


| UI name | Preset | Mode | RX bandwidth | Nominal modem rate | FSK deviation |
| --- | --- | --- | --- | --- | --- |
| — | `CC1101_PRESET_IDLE` | Idle | — | — | — |
| AM270 | `CC1101_PRESET_OOK_270KHZ` | ASK/OOK | 270.83 kHz | 3.794 kBaud | — |
| AM650 | `CC1101_PRESET_OOK_650KHZ` | ASK/OOK | 650 kHz | 3.794 kBaud | — |
| FM238 | `CC1101_PRESET_2FSK_2KHZ` | 2-FSK | 270.83 kHz | 4.798 kBaud | 2.38 kHz |
| FM476 | `CC1101_PRESET_2FSK_47KHZ` | 2-FSK | 270.83 kHz | 4.798 kBaud | 47.61 kHz |
| AM812 | `CC1101_PRESET_OOK_800KHZ` | ASK/OOK | 812.5 kHz | 4.798 kBaud | — |
| FM952 | `CC1101_PRESET_2FSK_95KHZ` | 2-FSK | 541.67 kHz | 4.798 kBaud | 95.21 kHz |

AM270, AM650, FM238 and FM476 use the modem register values from
[Flipper Zero/Momentum's CC1101 profiles](https://github.com/Next-Flip/Momentum-Firmware/blob/d3f89dfe2ef6b01839201598e9be1590cba80322/lib/subghz/devices/cc1101_configs.c)
(GPL-3.0). These are adapted register data, not an imported driver. Changing a
preset resets the chip and restores modulation, rate, bandwidth, deviation,
channel spacing, packet mode, FIFO/ADC retention, frequency compensation, AGC,
front-end and WOR controls before calibration. In particular, AM270 uses
AGCCTRL2/1/0 `03/00/40`, while AM650 uses `07/00/91`; they are not merely two
bandwidth settings. FM238 now uses the reference 270.83 kHz bandwidth instead of
the previous High Boy 58 kHz filter. The FM reference uses carrier-sense gating
without sync-word qualification (`MDMCFG2=04`). AM812 and FM952 retain the existing
High Boy profiles, and serialized numeric preset IDs remain unchanged.

High Boy retains its own GDO2 high-impedance setting, fixed channel zero,
calibration sequence, selected carrier frequency, four-branch policy and requested
PA level/band-specific table. Flipper's fixed PA table is not imported. Async
RMT pulse durations remain those of the received/saved signal; the modem rate is
a receiver configuration, not a resampling rate for captured timings.

## API Reference

Initialization, tuning, preset/mode changes, register writes and FIFO transmission
return `esp_err_t`. Native workers check these results before enabling dependent
hardware; the first failure is also retained by the app-worker lease. Legacy
byte-returning reads and ancillary void setters retain the lease error latch.

### Initialization

#### `cc1101_init`
```c
esp_err_t cc1101_init(void);
```
Adds the CC1101 to SPI3 at 1 MHz, checks RF-switch GPIO initialization, resets the
radio, verifies PARTNUM/VERSION, and tunes to **433.92 MHz**. Initialization is
reported complete only after successful calibration and PA configuration.
`cc1101_is_initialized()` reflects that completed initialization, not merely an
allocated SPI handle. Failed initialization can be retried; `cc1101_recover()`
performs the same checked initialization again and returns its error.

### Frequency & Calibration

#### `cc1101_set_frequency`
```c
esp_err_t cc1101_set_frequency(uint32_t freq_hz);
```
Sets the carrier frequency after a bounded IDLE check and selects the matching
branch above. Calculates `FREQ = floor(frequency_hz * 65536 / 26000000)` using a
64-bit intermediate, calibrates, and reapplies the active PA request using the
target band's table. Frequency and band selection use integer Hz, including
899,999,999 Hz, without a floating-point gap below 900 MHz. The operation leaves
the radio in IDLE; callers explicitly resume RX/TX.

#### `cc1101_calibrate`
```c
esp_err_t cc1101_calibrate(void);
```
Performs frequency synthesizer calibration with band-specific TEST0/FSCAL2.
When manual high-VCO selection is required, FSCAL2 is set **before** SCAL.
The driver waits for MARCSTATE to return to IDLE instead of assuming a fixed
delay is sufficient. State polling has a 100 ms deadline; SPI bus-lock waits
are separately bounded. A tuning failure prevents subsequent RX/TX strobes
until tuning succeeds. Failed mode entry attempts to return to IDLE.
FSCTRL0 remains zero: the unmeasured linear frequency-offset calculation was removed.
Any future crystal correction requires a measured reference, recorded per board.

### Preset Management

#### `cc1101_set_preset`
```c
esp_err_t cc1101_set_preset(cc1101_preset_t preset, uint32_t freq_hz);
```
Resets and configures the complete modem profile in IDLE, selects
the matching branch, calibrates, applies the PA table, and then enters RX.
Calibration results are not overwritten by later profile writes. Invalid preset
IDs are rejected; the active preset is published only after RX entry succeeds.
The idle preset stops the radio without requiring a carrier frequency.

TEST2/TEST1 follow the effective MDMCFG4 filter width using the 26 MHz crystal:
widths strictly above 325 kHz use `0x88/0x31`; 325 kHz and below use `0x81/0x35`,
as specified in [TI DN022 (SWRA215E), page 5](https://www.ti.com/lit/an/swra215e/swra215e.pdf).
The pair is written in IDLE before calibration. OOK270 and FSK2/47 retain
`0x81/0x35`; OOK650, OOK800 and FSK95 (541.667 kHz filter width) use `0x88/0x31`.
This selection changes no AGC, FIFOTHR, PA or timing settings.

#### Editable radio configuration

`cc1101_config_from_preset()` copies the base preset's MDMCFG4/3, DEVIATN and
AGCCTRL2 into `cc1101_radio_config_t`. The common profile table and integer modem
math live in `cc1101_config.c`; UI code does not duplicate register formulas.
`cc1101_config_value()`, `cc1101_config_step()`, `cc1101_config_is_custom()` and
`cc1101_config_is_fsk()` are pure helpers and require no hardware ownership.
Steps preserve unrelated fields and choose representable bandwidths/rates rather
than merely changing a label. Validation rejects idle/unknown presets, reserved
deviation bits and rates outside 600–600000 baud. Modulation and the remaining
AGC/FIFO/front-end registers continue to follow the base preset.

LNA controls the maximum allowed gain relative to the chip's maximum: 0, −2.6,
−6.1, −7.4, −9.2, −11.5, −14.6 or −17.1 dB. DVGA allows all gain steps or excludes
the highest one, two or three. These are AGC limits, not fixed gain settings or
TX power. AGCCTRL2's magnitude target is preserved when either limit changes.
See [TI's CC1101 datasheet, AGCCTRL2](https://www.ti.com/lit/ds/symlink/cc1101.pdf).

`cc1101_set_radio_config(config, frequency)` validates, restores the complete base
profile with those four overrides, calibrates and enters RX under the existing
radio lease. `cc1101_get_radio_config(out)` reads the active register values under
that lease; it rejects an untuned/idle radio and publishes output only on complete
success. RX startup and TX/replay workers apply copied configurations, so later
menu edits cannot change a queued capture/transmission.
The TEST2/TEST1 pair derives from the overridden MDMCFG4, rather than the preset ID.
The current editable configuration exposes no explicit TEST-register override.
Defaults are applied before the profile register table, so any explicit register
entry there retains precedence; direct register writes remain effective until
the next profile or bandwidth configuration.

#### `cc1101_get_active_preset_id`
```c
uint8_t cc1101_get_active_preset_id(void);
```
Returns the ID of the currently active preset.

### Operating Modes

#### `cc1101_enable_async_mode`
```c
esp_err_t cc1101_enable_async_mode(uint32_t freq_hz);
```
Configures **ASK/OOK async serial output** on GDO0 for RMT capture, with infinite
packet length, no sync-word qualification, and approximately 812 kHz RX bandwidth.
Retains the existing AGCCTRL2/1/0 profile `C7/00/91`; this is not a maximum-gain
claim. OOK disables frequency-offset compensation (`FOC_LIMIT=0`), as required
by the CC1101 datasheet. The current PA request is retained across presets.

#### `cc1101_enable_fsk_mode`
```c
esp_err_t cc1101_enable_fsk_mode(uint32_t freq_hz);
```
Configures **2-FSK async serial output** on GDO0, with no sync-word qualification.
Uses the same checked configuration sequence and preserves FSK frequency-offset
compensation.

#### `cc1101_enter_rx_mode` / `cc1101_enter_tx_mode`
```c
esp_err_t cc1101_enter_rx_mode(void);
esp_err_t cc1101_enter_tx_mode(void);
```
Transitions the radio to RX or TX state (via IDLE first).

### Data Transmission

#### `cc1101_send_data`
```c
esp_err_t cc1101_send_data(const uint8_t *data, size_t len);
```
Sends 1–61 bytes through the TX FIFO. Requires normal FIFO mode with variable
packet length; async serial and fixed-length profiles return `ESP_ERR_NOT_SUPPORTED`.
Invalid/oversized payloads are rejected rather than truncated. Flushes the FIFO,
writes the length and payload, and checks both TXBYTES and MARCSTATE. An initial
IDLE sample with queued bytes is not completion. Underflow is an error; polling
yields and times out after 2 seconds. Every started attempt finishes with checked
IDLE/flush cleanup. The original transfer error takes precedence over cleanup
errors. This helper is separate from native RMT transmission.

### Modem Tuning

#### `cc1101_set_rx_bandwidth`
```c
esp_err_t cc1101_set_rx_bandwidth(float khz);
```
Chooses the closest of the 16 representable RX filter bandwidths using
`BW = 26 MHz / (8 * (4 + M) * 2^E)`, preserving MDMCFG4's data-rate exponent.
It also updates TEST2/TEST1 for that effective width and propagates errors from
each register operation. Other registers and calibration/timing behavior remain
unchanged.

#### `cc1101_set_data_rate`
```c
esp_err_t cc1101_set_data_rate(float baud);
```
Accepts **baud**, not kBaud. Chooses the closest exponent/mantissa using
`rate = (256 + M) * 2^E * 26 MHz / 2^28`, preserving the bandwidth fields.
Rounding across a mantissa boundary advances the exponent instead of wrapping
the mantissa and halving the requested rate.

#### `cc1101_set_deviation`
```c
esp_err_t cc1101_set_deviation(float dev);
```
Chooses the nearest representable FSK deviation using
`deviation = (8 + M) * 2^E * 26 MHz / 2^17` (API input in kHz).

#### `cc1101_set_modulation`
```c
esp_err_t cc1101_set_modulation(uint8_t modulation);
```
Sets the modulation format: `0` = 2-FSK, `1` = GFSK, `2` = ASK/OOK, `3` = 4-FSK, `4` = MSK. Automatically adjusts FREND0 and reapplies PA settings.

#### `cc1101_set_pa`
```c
esp_err_t cc1101_set_pa(int dbm);
```
Sets the output power in dBm. Automatically selects the correct PA table for the current frequency band. Handles ASK/OOK PATABLE indexing (index 0 = 0x00, index 1 = power).

#### `cc1101_set_channel`
```c
void cc1101_set_channel(uint8_t channel);
```
Sets the channel number (CHANNR register).

#### `cc1101_set_chsp`
```c
esp_err_t cc1101_set_chsp(float khz);
```
Chooses the nearest channel spacing using
`spacing = (256 + M) * 2^E * 26 MHz / 2^18` (API input in kHz), preserving
the other MDMCFG1 fields. All four numeric setters reject non-finite/non-positive
inputs and saturate positive out-of-range requests to register limits. Register
representability alone does not establish a valid RF profile for every modulation;
the device's modulation-specific operating limits still apply.

#### `cc1101_set_sync_mode`
```c
void cc1101_set_sync_mode(uint8_t mode);
```
Configures sync word detection mode (0-7). See CC1101 datasheet for mode descriptions.

#### `cc1101_set_fec`
```c
void cc1101_set_fec(bool enable);
```
Enables or disables Forward Error Correction.

#### `cc1101_set_preamble`
```c
void cc1101_set_preamble(uint8_t preamble_bytes);
```
Sets the number of preamble bytes (2-24, mapped to register encoding).

#### `cc1101_set_dc_filter_off` / `cc1101_set_manchester`
```c
void cc1101_set_dc_filter_off(bool disable);
void cc1101_set_manchester(bool enable);
```
Toggles DC blocking filter and Manchester encoding respectively.

### Utilities

#### `cc1101_convert_rssi`
```c
float cc1101_convert_rssi(uint8_t rssi_raw);
```
Converts a raw RSSI register value to dBm.

### Low-Level SPI Access

```c
esp_err_t cc1101_strobe(uint8_t cmd);
esp_err_t cc1101_write_reg(uint8_t reg, uint8_t val);
esp_err_t cc1101_get_register(uint8_t reg, uint8_t *out_value);
uint8_t cc1101_read_reg(uint8_t reg);
esp_err_t cc1101_write_burst(uint8_t reg, const uint8_t *buf, uint8_t len);
void cc1101_read_burst(uint8_t reg, uint8_t *buf, uint8_t len);
```
Direct SPI register access: single read/write, burst read/write, and strobe commands.
Use `cc1101_get_register` when a caller must distinguish a valid zero from a read
failure; it preserves the output on failure. The legacy byte-returning read remains
available for existing lease-based consumers.

## Persistent app-worker lease

Bounded app RX/TX uses a task-owned lease and a non-preempting SYSTEM grant on
`RES_SUBGHZ`. Existing native RX, TX and spectrum grants prevent acquisition.
All hardware/state-facing public CC1101 functions check that lease; foreign
callers cannot initialize, recover, read, retune or transmit while it is held.
In-flight native calls also prevent acquisition. Pure RSSI conversion remains
available. Rejected burst reads zero their caller's output.

SPI errors during a leased operation are latched so legacy void setters cannot
turn a failed configuration into a successful app call. Failed RMT/SPI/power
cleanup retains buffers, handles and the grant on the persistent worker. Its
access scope is then paused: even unrelated companion commands on that same
worker cannot use the retained lease. A later bounded app operation reopens the
scope and retries cleanup before touching a new capture/transmission.

This lease is internal, not an app-visible raw driver API. See
[Sub-GHz ABI](../app_sdk/README.md#bounded-sub-ghz-api-abi-113) for bounds and
[Sub-GHz](../SubGhz/README.md) for native worker shutdown.

## References and validation

Register equations, OOK compensation requirements and calibration states follow
the [TI CC1101 datasheet](https://www.ti.com/lit/ds/symlink/cc1101.pdf).
The supplied driver checkouts were consulted for comparison:

- [SmartRC-CC1101-Driver-Lib](https://github.com/LSatan/SmartRC-CC1101-Driver-Lib/tree/de6757ef633b3e626dae5c7835cdb66ab53f9a1d): band-specific TEST0 and PA handling.
- [esp-idf-cc1101](https://github.com/nopnop2002/esp-idf-cc1101/tree/1a8f0c7842828acb82b3e20127b60756ad03910f): ESP-IDF register configuration.
- [Momentum](https://github.com/next-flip/momentum-firmware/tree/d3f89dfe2ef6b01839201598e9be1590cba80322): bounded calibration/state sequencing. Its board's RF-switch GPIO mapping is not used on High Boy.

`python3 tools/subghz_api/test_subghz_api.py` compiles the production driver with
explicit SPI/GPIO/clock fakes and address/undefined-behavior sanitizers. It checks
band boundaries and gaps, switch levels and IDLE ordering, carrier quantization,
PA indexing, reference profile settings, all 36 preset transitions (including
overwritten manual settings), modem rounding, initialization/recovery, FIFO
completion/timeout/underflow, checked RSSI reads, all 256 RSSI conversions,
and injected SPI/GPIO/allocation/timeouts. The existing ownership, RX/TX and spectrum tests
remain part of that suite. These are host checks, not RF measurements; physical
RX sensitivity, TX output, antenna matching and repeated band changes must still
be verified on the assembled board.

`python3 tools/subghz_api/test_filter_bandwidth.py` runs the focused driver checks
against the same SPI/GPIO fakes for both board configurations. It covers register
readback, all six active presets (including FSK95), all 16 representable filter
widths with every data-rate exponent, the exact 325 kHz boundary, settings present
before SCAL, unchanged unrelated registers and injected SPI failures. The runner
defaults to address/undefined sanitizers; `SUBGHZ_TEST_SANITIZERS=undefined` selects
UBSan alone where the host ASan runtime cannot initialize.

## Carrier-discovery sampling

`cc1101_scan_rssi()` validates the RF range, tunes/calibrates, enters RX, waits
2 ms and reads RSSI. It holds one shared SPI reservation per point and uses polling
transactions only in the owning task, avoiding display DMA interleaving at every
register. All error paths release the reservation and retain the first lease error;
the output is written only on success. Other radio operations keep their existing
transaction path. Calibration/RX state waits remain bounded; physical display
responsiveness and sweep latency require testing on the board. See the
[frequency analyzer](../frequency_analyzer/README.md).

## Diagnostic branch override and PA check

`cc1101_diag_select_rf_path(0..4)` is a lease-checked diagnostic helper. Zero
selects the production automatic branch for the current frequency; 1..4 selects
that physical branch. It confirms IDLE, writes V1/V2, settles 5 us and rejects
pad readback mismatch. It leaves the radio in IDLE and changes neither frequency,
PA preference/PATABLE nor modem/AGC registers. The ABI 1.27 diagnostic RX owner
resumes RX and restores the automatic branch before releasing ownership, with
retry on restoration failure. Ordinary tuning policy remains unchanged.

`cc1101 pacheck` exercises a temporary nominal -30 dBm PATABLE entry in IDLE,
keeps the previous requested PA preference, then recovers and verifies the
restored table. It does not transmit and does not measure RF output power.
The temporary register exercise must not be interpreted as a calibrated power
measurement; the effective table and requested preference are separate values.
