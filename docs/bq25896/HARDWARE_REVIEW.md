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

# High Boy V2.03 battery and power review

Reviewed 2026-11-30. Software base: TentacleOS dev `922afdb8f4ab` plus the preserved
RF and wallpaper work. Circuit evidence is the supplied **Highboy V2 Power sheet**,
MainPower.SchDoc, dated 2026-10-19, sheet 1/7. Component population and subsequent
rework must be checked against the physical prototype; a schematic is not a current measurement.

## What is connected

| Block | Circuit and consequence |
| --- | --- |
| U4 BQ25896RTWR | Charger, SYS power path, BATFET disconnect and USB OTG boost. GPIO33 is OTG_IUSB; CE_N is tied low. Charge enable is an I2C policy, not a GPIO33 operation. |
| USB input | FB3 and C18/C21 filter VBUS; R11=390 ohms sets ILIM. Nominal 355 A-ohms / 390 ohms is about 0.91 A, subject to silicon tolerance. The 900 mA firmware input ceiling is shared between system load and cell charging, not 900 mA into the battery. |
| Charger switching | L3=1 uH, C20=47 nF bootstrap, C22=10 uF PMID, C23/C24=10 uF SYS, C25=4.7 uF REGN. Verify inductor saturation/current and effective capacitor capacitance under DC bias before increasing power. Nominal capacitance alone is insufficient. |
| Battery current | R15=0.01 ohm is in the positive battery lead. Mbatt1 is charger/BAT side; Mbatt2 is cell/connector side. U3 SRP/SRN sense across it through R8/R6=100 ohms and C13/C14/C15=2.2 uF. At 400 mA the ideal shunt drop is 4 mV; at 1 A it is 10 mV. Confirm polarity, Kelvin routing and gain/offset against an external meter. |
| U3 BQ27220YZFR | Powered from the battery side; separate voltage/current measurements and a CEDV capacity model. VDD has C19/C16 decoupling. Its presence does not mean the model matches the installed cell. |
| Gauge temperature | VIN is terminated by R3=10k to ground in this sheet. There is no cell thermistor on that input. Depending on configured TEMPS/WRTEMP, the gauge uses the internal die sensor, a nominal resistance-derived value, or host temperature. Do not call any of these a verified cell temperature. |
| Charger temperature | R9=4.7k from REGN to TS; R17=27k and R16 NTC to ground. R16 is annotated near the battery on the PCB underside; earlier BOM evidence identifies NCP18XH103F03RB, 10k/B3380. It senses its own local board temperature, which can differ from the cell. |
| Interrupts | U3 GPOUT is pulled up to Vbat by R108=10k; U4 INT has a pull-up. This sheet does not route either to an MCU input. Polling remains necessary; wake/interrupt-driven control needs an explicit verified route. |
| U1 TPS63020DSJR | VSYS to 3.3 V buck-boost, L1=1.5 uH, feedback R1=1M/R29=180k. PS/SYNC and EN are tied to the input rail. PS/SYNC high forces PWM: low-load power-save mode cannot be selected in software on this wiring. |
| Rail filtering | FB1/FB2 and C3/C1/C2 distribute 3.3V/3.3VF. Their ripple/current behavior matters for NFC/Sub-GHz/LoRa, especially if changing converter mode. |

References: [BQ25896 datasheet, sections 9.2.4, 9.2.8 and 9.2.10](https://www.ti.com/lit/ds/symlink/bq25896.pdf),
[BQ27220 datasheet](https://www.ti.com/lit/ds/symlink/bq27220.pdf),
[BQ27220 technical reference manual](https://www.ti.com/lit/ug/sluubd4/sluubd4.pdf),
[TPS63020 datasheet, section 7.4.4](https://www.ti.com/lit/ds/symlink/tps63020.pdf).

## Comparison with implementations using the same ICs

### Official Flipper Zero

Inspected revision `be4fb60ebd1a37e6c7217093f7038694196e1723`.
The [power HAL](https://github.com/flipperdevices/flipperzero-firmware/blob/be4fb60ebd1a37e6c7217093f7038694196e1723/targets/f7/furi_hal/furi_hal_power.c)
initializes charger and gauge separately, checks gauge state, uses the gauge for
percentage and coordinates sleep with resource ownership. Its STM32WB STOP-mode
implementation cannot be transplanted to ESP32-P4/C5.

The [gauge profile](https://github.com/flipperdevices/flipperzero-firmware/blob/be4fb60ebd1a37e6c7217093f7038694196e1723/targets/f7/furi_hal/furi_hal_power_config.c)
is a complete 2100 mAh profile: CEDV coefficients, voltage-vs-depth-of-discharge
points, EDV thresholds, deadband and sleep-current settings. It is not merely a
capacity constant. These parameters are inappropriate to copy into an unidentified
2475 mAh replacement cell. The [gauge driver](https://github.com/flipperdevices/flipperzero-firmware/blob/be4fb60ebd1a37e6c7217093f7038694196e1723/lib/drivers/bq27220.c)
checks/configures the stored model, rather than blindly trusting a factory/default one.

The [charger driver](https://github.com/flipperdevices/flipperzero-firmware/blob/be4fb60ebd1a37e6c7217093f7038694196e1723/lib/drivers/bq25896.c)
resets retained state, enables continuous ADC, disables the charger watchdog and
configures OTG. Copying a reset sequence, charge limits or boost-current setting
without checking the High Boy circuit and cell is not an improvement. Our guarded
normal-charge path intentionally retains separate voltage/current/temperature checks.

### Meshtastic and Espressif

Meshtastic [Power.cpp, revision 6d41e279f1f51bd59f687b9d441c1bf47b1594fc](https://github.com/meshtastic/firmware/blob/6d41e279f1f51bd59f687b9d441c1bf47b1594fc/src/Power.cpp)
contains a BQ25896/BQ27220 adapter. Its percentage method explicitly returns
unknown because the gauge is not calibrated. It still reads gauge voltage.
This supports separating useful electrical readings from unqualified percentage.
Its board-specific 4288 mV/1024 mA configuration must not be applied to this
4.2 V cell.

[Espressif BQ27220 v0.2.0](https://components.espressif.com/components/espressif/bq27220/versions/0.2.0/readme)
provides CEDV configuration and a sampling tool for TI parameter generation.
The example's 650 mAh coefficients are examples, not a High Boy profile. The useful
practice is collecting cell data and validating a complete profile, with readback
and bounded initialization; no unseal/configuration writes were added in this change.

## Concrete issues and changes

1. **False missing battery near the lower voltage range.** TI specifies that
   battery-only ADC operates only above SYS_MIN. Live prototype telemetry showed
   SYS_MIN=3500 mV. A 2304 mV minimum ADC code is therefore not proof that a pack
   is disconnected. The service now prefers the separate gauge electrical voltage,
   with charger ADC fallback and explicit source metadata. Capacity-model failure
   no longer automatically discards valid voltage/current.
2. **Conversion unavailable versus I2C failure.** A failed ADC start/completion can
   still yield freshly read digital charger source/fault bits with adc_valid=false.
   This permits safe display/discharge monitoring from the gauge; charge enable
   still requires the original fresh charger ADC and guards. Bus/read failures
   are not disguised as a successful ADC measurement.
3. **Stale observations.** Cached battery and charge snapshots expire after five
   seconds. Distinct acquisition IDs prevent repeated UI polling of one low
   sample from satisfying the shutdown debounce.
4. **Discharge threshold below the generic charging floor.** Dev requested shutdown
   at 3.0 V, but generic normal charging requires at least 3.2 V. The local policy
   now warns at 3.4 V and requests shutdown after three fresh readings at or below
   3.3 V, on battery only. Invalid reads reset the count. Pack protection remains
   essential; software shutdown is not a substitute for an independent protector.
5. **Temperature math copied from another circuit.** The Flipper linear fit was
   not derived for R9/R17/R16. The diagnostic now inverts the divider and applies
   the nominal B3380 model, clearly labeled board temperature. At TS=49.365%,
   that yields about 41.5 C, not evidence of a cold cell or a defective charger.
   TS=50–65% corresponds nominally to about 40.6–18.5 C for this circuit. The
   existing charging window stays unchanged pending physical thermal validation.
6. **Diagnostic capture.** `battery sample` is a read-only, cached, timestamped
   machine-readable record. It separates voltage source, net current, percentage
   qualification, USB state, charging, board temperature and faults. It cannot
   write charge settings or the gauge model.

The percentage remains explicitly approximate (`~`). No claim of calibrated SoC,
remaining runtime or battery health is made. Input current remains 500/900 mA
according to the dev USB-C policy; cell charge remains at most 384 mA/4176 mV.
No increase in charge current, TS-range widening or hardware protection bypass
was performed. Full-charge indication remains based on charger completion.

## Runtime and hardware priorities

- Preserve the dev C5 negotiated idle sleep and its active-radio vetoes. An active
  Wi-Fi AP, BLE session, mesh reception, USB forwarding or amplifier can legitimately
  prevent sleep. A CPU sleep request is not proof of a current reduction.
- Preserve wallpaper pause when the display sleeps, backlight dim/off, and sparse
  charging-LED pulses. Verify navigation releases RF owners; never stop a receiving
  mesh session merely because the user changed screens.
- P4 CPU sleep remains disabled in the dev integrated profile. Enabling it requires
  validating UART/USB wake, LCD/DMA, SPI bridge and radio timing; changing a flag
  without that validation risks dropped packets or a device that cannot wake.
- For the next board, consider making TPS63020 PS/SYNC controllable, with a defined
  reset state. Measure ripple, NFC/Sub-GHz sensitivity and sleep current in both
  modes before selecting a policy. The current hardwired-high mode is a hardware
  constraint; firmware cannot turn it into pulse-skipping power save.
- Provide a thermistor thermally coupled to the cell, correct charger divider for
  its curve and clear gauge temperature configuration. Include a protected cell
  or independent protection circuit; verify which part actually provides cutoff.
- Review Kelvin routing/offset of the 10 mOhm shunt, effective capacitor values,
  converter inductor saturation and USB input budget before increasing output load.
  SYS_MIN regulates the system rail on external power; it is not the software
  battery discharge cutoff.

## Calibration and acceptance still required

1. Record the actual cell part number, protection circuit, charge/discharge limits,
   chemistry and capacity; the conversation's 2475 mAh rating alone is insufficient.
   Verify physical R16, R15, R9/R17, R11 and board revision/rework.
2. Compare selected voltage and signed gauge current to calibrated instruments at
   idle, display on/off, RF RX/TX and USB Host. Check zero offset and shunt gain;
   log actual cell temperature with an independent probe.
3. Use manufacturer-approved controlled loads, charging and temperature limits to
   collect TI's required CEDV characterization data. Do not rely on an arbitrary
   full-to-empty device run. Generate/validate the High Boy cell profile, then
   implement bounded readback-verified RAM configuration with failure fallback.
4. Verify low-voltage shutdown, VBUS reconnect, data storage integrity and recovery
   from telemetry/bridge failures using a current-limited battery simulator and
   external measurement. Do not deliberately deeply discharge the Li-ion pack.
5. Measure pack current for home static, wallpaper animated, screen asleep, RF RX,
   RF TX and USB Host. Publish measured lifetime only after accounting for the actual
   usable capacity/load; no lifetime figure is inferred from firmware settings.

## Validation scope

Host tests execute the real gauge driver, TS inversion, charge driver, battery
service and UI discharge policy. They cover signed current, invalid model/status,
I2C failures/output preservation, ADC failure, source fallback, stale data,
duplicate samples and absolute-voltage protection. These are logic tests, not
physical thermal/current calibration. See the deployment output for build, flash
verification and live telemetry; a recorded charging state is not a complete
charge/discharge-cycle qualification.

### Prototype validation, 2026-11-30

Unit `02018913` booted the new P4 application (`922afdb-dirty`, ELF SHA starting
`0e47885eff26`) and the unchanged-dev C5 application (ELF SHA starting
`8830dd25b885`). Both programmed application images passed full digest verification.
P4-to-C5 ping returned `ESP_OK`; the existing FAT32 microSD and wallpaper settings
were preserved. Native captures confirmed Home/GIF wallpaper, Battery, Power,
Sub-GHz Read/listening animation, BACK navigation, RAW preview and waterfall.
These reception/UI checks do not establish RF range or transmit performance.

Ten successive cached battery records were valid and used the gauge voltage source:
3560–3681 mV, net current 0–392 mA, no reported charger fault, and a stable **~36%**
voltage estimate. The unqualified gauge still reports a 3000 mAh model. The TS input
alternated between **49.830% and 50.295% REGN**, crossing the unchanged software
lower bound of 50%, so charging repeatedly paused and resumed. The divider model
estimates about 40.2–40.8 C at the board NTC; this is not a measured cell temperature.
The gauge and charger update independently, so a recent positive gauge current
can coexist with a paused charger snapshot during these transitions.

**Continuous charging is not qualified by this run.** Measure TS/REGN and actual
cell/NTC temperature before changing the temperature window. Once the sensing and
cell limits are established, validate restart hysteresis as well as hard stop
thresholds to avoid repeated transitions near an ADC boundary. No thermal window
was widened and no charge guard was bypassed. The firmware/source manifest,
programming logs, live records and native captures are in the dated deployment
output `HighBoy-Dev-RF-Wallpaper-20261130` outside the source tree.
