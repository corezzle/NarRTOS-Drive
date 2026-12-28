# NarRTOS-Drive

**English** | [Türkçe](README.tr.md)

> 📖 **Before you start:** installation, build, flashing, configuration, report contents, positioning, OTA and
> troubleshooting are covered step by step in the **[NarRTOS Drive Wiki](https://www.corezzle.com/document-content/narrtos-drive-9)**.
> If you are using the project for the first time, follow it from there; this README is only a short summary.
> The documentation is in Turkish, with English pages under `docs/panel-content/en/`.

> ⚠️ **Engineering samples.** The hardware described here is at engineering-sample stage. Series
> production will use a new hardware revision; pin assignments and power settings may change.

Embedded operating system for a vehicle tracking device without a screen (ESP32-S3).

The second product of the NarRTOS family. The first one is
[NarRTOS-Wear](https://github.com/corezzle/NarRTOS-Wear): a wearable device with a touch screen.
Drive shares the same kernel discipline but is a different product: there is no display, LVGL or app
layer; instead it has CAN, GNSS and cellular connectivity.

<p align="center">
  <img src="docs/panel-content/images/en/data-flow.png" alt="Data flow: vehicle, NarRTOS-Drive device, server" width="800">
</p>

## Where to buy · Website

Boards and kits for NarRTOS are available at the **[Corezzle Shop](https://shop.corezzle.com)**.
For more about Corezzle and our products, visit **[corezzle.com](https://www.corezzle.com/en)**.

## Documentation

The wiki's source files are in the repository: `docs/panel-content/` (TR), `docs/panel-content/en/` (EN),
single-file version `docs/NarRTOS-Drive-Wiki.html` and `.pdf`.

## What it does

It is installed in the vehicle and periodically reports position and vehicle data:

- **CAN (TWAI)**: captures raw frames from the vehicle bus
- **GNSS**: position over UART NMEA
- **Indoor positioning**: when satellites are lost, dead reckoning (CAN speed + gyroscope);
  the list of nearby Wi-Fi networks is added to the report and the server resolves the position
- **Cellular**: MQTT over a 4G modem
- **USB configuration**: field setup with text commands over the serial port
- **Store & forward**: keeps reports while out of coverage and sends them when the connection returns
- **Power management**: when the ignition goes off, flushes the buffer and enters deep sleep;
  wakes on ignition or on the park report timer (off by default)
- **OTA**: over-the-air updates with A/B partitions

### The device does not decode CAN

Raw frames are sent to the server in the form `"0xID,b0,b1,...,b7"`; decoding is done by the fleet
backend (with a J1939 DBC). There is no DBC on the device: the 5.7 MB file would not fit anyway, and
signal definitions must be updatable on the server.

## Hardware

The `esp32s3_drive_nar` build runs on the same ESP32-S3 SiP board as NarRTOS-Wear, without a display.
The other environments (`esp32s3_drive`, `esp32s3_drive_lcd128`) are for generic development kits; their
pins in `src/core/os_config.h` are placeholders.

### Pin map (`esp32s3_drive_nar`)

| GPIO | Connected to |
|---|---|
| 4 | CAN TX → TXD of an external CAN transceiver (for example SN65HVD230). The ESP32-S3 must not be wired to the bus directly |
| 5 | CAN RX ← RXD of the transceiver |
| 10 | Ignition input: active high, internal pull-down, wakes the device from deep sleep. The vehicle line needs an external divider. On this board GPIO10 is also the side-button line |
| 14 / 15 | I2C SCL / SDA: PMIC (`0x34`) and ICM-42670-P motion sensor (`0x68`) |
| 19 / 20 | USB D− / D+ (USB Serial/JTAG: console and flashing) |
| 43 / 44, 47 / 48 | On-board cellular modem UART and power; not used by this firmware |
| 33–37 | Used by the octal PSRAM; not available |

The status LED is not fitted on this board (`PIN_STATUS_LED=-1`).

### Power (PMIC)

The board uses an **X-Powers AXP2101** power management chip on I2C (address `0x34`, SDA GPIO15,
SCL GPIO14). Engineering samples carry the linear-charger version of the chip (Chip ID `0x47`): its LDO
outputs start switched off and its registers lose their values when power is removed, so the firmware
writes the settings it needs on every boot.

| Output | Feeds | Set by this firmware |
|---|---|---|
| DCDC1 | VCC3V3: ESP32-S3, flash and PSRAM | Left as the PMIC starts |
| ALDO1 | A3V3: touch controller, RTC and the I2C pull-up resistors | 3.3 V |
| ALDO2 | Brought out to a board pin (display power on the watch) | Left as the PMIC starts |
| ALDO3 | Vibration motor | Left as the PMIC starts |
| ALDO4 | Motion sensor I/O supply (VDDIO) | 3.3 V, switched on before ALDO1 |
| DCDC2, DCDC3, DCDC4, BLDO1, BLDO2, DLDO1, DLDO2 | Not connected | — |
| DCDC5 | Not used: its output is tied to the VSYS node, keep it off | — |

This firmware only switches on the motion sensor supply (`src/drivers/tilt/tilt_sensor.cpp`); it does not
change the other outputs or the charger settings. If the PMIC does not answer, the driver switches the LDOs
on with a bit-banged write and tries again.

- The PMIC's PWROK output drives the ESP32-S3 reset line (CHIP_PU). The PMIC interrupt line is not
  connected; the firmware polls the chip.
- The TS pin has a 10 kΩ thermistor.

## Build

```bash
pio run -e esp32s3_drive
pio run -e esp32s3_drive -t upload
pio device monitor
```

## Configuration

The device has no screen and no buttons; all settings are made over the serial port. Type `help` to
see the command list.

```
set imei 351234567890123        device identity (the server keys devices by IMEI)
set mqtt host broker.ornek.com
set mqtt port 1883
set apn internet
set power sleep 1                recommended in the field: deep sleep while parked
set wifi ssid Atolye Agi         workshop connection (until the modem is fitted)
set wifi pass ...
get config
```

While MQTT is connected, the same commands can also be given on the `<prefix>/<imei>/cmd` topic;
replies come back on `<prefix>/<imei>/cmd/reply`.

### Running without hardware

There is no CAN transceiver, modem or GNSS at hand. The pipeline is driven end to end with commands:

```
can inject 0x18FEE500,01,02,...  inject a raw frame
gnss inject $GPRMC,...*HH        inject an NMEA sentence (position + time)
wifi inject AA:BB:CC:DD:EE:FF -60  add a network to the Wi-Fi list (indoor positioning)
pos status                       position source: satellite or estimate
telemetry ignition 1             turn the ignition on; a report is produced at once
telemetry now                    produce a report now
sf peek                          show the record DECODED (the same JSON that is sent)
net offline 1                    simulate loss of coverage
sf stats                         buffer occupancy and remaining time
net offline 0                    coverage is back, the buffer drains
```

## Telemetry

The report is written to the buffer as a **binary record**; the telemetry JSON is produced at send time.
The reason is the timestamp: the device has no RTC, and the time may be unknown when the record is
written (a vehicle running in an underground car park). The binary record stores the monotonic clock,
and the timestamp is calculated backwards once the time is learned. Side benefit: the same buffer holds
~30 hours of coverage loss instead of ~10 hours.

The document fields are documented in `src/services/telemetry_codec.h` and were read from the fleet
backend; `vehicleStatus`, `idleDuration` and `ignitionDuration` are calculated on the server and not
sent by the device.

**Without a known time, the report is not sent; it waits in the buffer.** A wrong timestamp breaks the
route, the speed report and the ignition report at the same time; waiting is cheaper.
Check it with `time status`.

## Position and time

GNSS (NMEA 0183) fills the `latitude`, `longitude`, `speed`, `direction` and `satelliteCount` fields.
It is also the **second time source**: a vehicle without a cellular network can still produce a correct
timestamp from a GNSS fix.

Two rules:

**A sentence with a bad checksum is dropped entirely.** A single corrupted byte on the UART can shift
the coordinate by kilometres, and the server has no chance of filtering it out.

**A stale fix is worse than no fix.** A position older than 10 seconds is treated as invalid and 0,0 goes
into the report. Sending an old point as "the current position" for a moving vehicle produces a vehicle
that looks parked on the map but is actually driving; the server happily accepts it with a
`latitude: {$ne: 0}` filter.

When satellites are lost (tunnel, indoors), the position is not dropped: it continues as a dead-reckoning
estimate and is marked in the report with `positionSource:"dr"` plus an error radius
(`positionAccuracy`). If the estimate exceeds 500 m of uncertainty or 10 minutes, the position becomes
"none". Details in the [Positioning section of the wiki](https://www.corezzle.com/document-content/narrtos-drive-9).

## OTA: protected by rollback

The mechanism is the same as Wear (HTTP manifest → `esp_https_ota` → A/B partitions), the policy is
different. The difference comes from a single fact: **this device cannot be reached physically.**

**Rollback is enabled** (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). If the new firmware does not mark
itself "valid", the bootloader returns to the old version at the next boot. The validation criterion,
whichever comes first:

- a telemetry publish received a PUBACK (the pipeline works end to end), or
- the firmware ran for 5 minutes without crashing (no boot loop)

With only the first, a device updated while the broker is under maintenance would enter an update
loop; with only the second, firmware that boots but does nothing useful would be accepted as valid.

**Install window: while the vehicle is parked.** Restarting in the middle of the road leaves live
tracking blind for ~30 seconds. The ignition signal provides this window; the `forced` flag in the
manifest skips it (critical patch).

**Pending reports are not affected by the update:** the `buffer` partition is outside app0/app1.

The manifest address is set with `set ota url <address>`; if left empty, OTA is disabled.
⚠ The address must be **separate** from Wear's, otherwise Drive firmware is downloaded to the Wear device.

## Status LED

There is no screen, button or speaker. There is the serial console while the cable is connected and the
MQTT command topic while connected; but the installer under the vehicle, before the device has joined
the network, can use neither. This LED is the only local indicator.

Rule: **the more light, the worse.**

| Pattern | Meaning |
|---|---|
| steady on | the device cannot do its job (buffer could not be set up) |
| fast blinking | missing setting (IMEI or network) |
| single long flash / 2 s | alive but no connection |
| double short flash / 2 s | network available, cannot connect to the broker |
| very short blink / 3 s | everything is fine |
| never lights | no power or the device is dead |

Because the LED blinks regularly even when healthy, "never lights" alone means a fault. `led status`
shows the state; `led test` keeps the LED on so you can find it during installation. If
`PIN_STATUS_LED -1` is set, the service does not start at all.

## Tests

Without hardware, by compiling the real `src/` files:

```bash
tools/host-test/run.sh
```

Tests `can_service`'s ID table, `store_forward`'s flash ring, the telemetry document produced by
`telemetry_codec`, and `nmea_parser`. The flash fake enforces NOR semantics (writing to an unerased area
counts as a violation) and power loss can be simulated; the codec test compares the document with a
golden output.

## Status

| Stage | Scope | Status |
|---|---|---|
| M0 | Project skeleton, partition table, `os_config.h` | ✅ |
| M1 | NVS settings store, USB command interface | ✅ |
| M2 | TWAI driver + `can_service` | ✅ |
| M3 | `net_service` + MQTT + store & forward | ✅ |
| M4 | Telemetry payload (server format) + wall clock | ✅ |
| M5 | GNSS (NMEA) + status LED | ✅ |
| M6 | OTA (protected by rollback) | ✅ |
| M7 | Modem backend (AT + PPP) | ✅ code / ⏳ hardware |
| M8 | Indoor positioning: dead reckoning (CAN speed + gyroscope) | ✅ code / ⏳ hardware |
| M9 | Wi-Fi scan (record v2, `wifi` field in the report) | ✅ code / ⏳ bench test |
| M10 | Power management: deep sleep when the ignition goes off | ✅ code / ⏳ bench test |

**Drive does not have its own hardware yet.** The pin map in `os_config.h` is temporary; it will be
corrected in a single file when the real board arrives.

M1-M4 were verified end to end on a borrowed ESP32-S3 board: USB configuration, NVS persistence,
Wi-Fi, SNTP, MQTT (QoS1 + PUBACK), store & forward and the timestamp fix-up. The document published
by the device was passed through the vehicle tracking server's own DBC decoder and expanded into 30 signals.

**The CAN bus has NOT been tested:** there is no transceiver. `can inject` bypasses the TWAI driver,
so "capturing frames from the bus" is not verified.

**The MQTT contract is not known yet:** broker address, topic scheme and authentication are guesses.
All guesses are in `src/services/mqtt_contract.h`; when the real contract is known, only that file will change.

## Third-party components

- [ESP-IDF](https://github.com/espressif/esp-idf) (Apache-2.0)

## License

Apache License 2.0. See the `LICENSE` and `NOTICE` files for details.

---

Corezzle Electronics
