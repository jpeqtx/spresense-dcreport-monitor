# SPRESENSE DC Report Monitor

Firmware for a standalone SPRESENSE main board that receives QZSS (Michibiki) L1S disaster and crisis management reports (DC Report) and displays them as plain Japanese text. It is used over a USB serial connection, on a PC serial monitor or a smartphone serial-monitor app.

**Target hardware: Sony SPRESENSE main board CXD5602PWBMAIN1**

- MT43 (DC Report): all 12 categories of JMA disaster prevention information
- MT44 (DC Report Extended / DCX): J-ALERT, L-ALERT, municipality messages and messages from organizations outside Japan

> An integrated version that pairs the SPRESENSE with a XIAO ESP32S3 and transmits by LoRa (Meshtastic-compatible) is published in a separate repository:
> [spresense-dcreport-Meshtastic](https://github.com/jpeqtx/spresense-dcreport-Meshtastic)

Japanese version: [README.md](README.md)

## Features

- Runs on a SPRESENSE main board alone. Its built-in chip antenna can receive L1S (verified indoors by a window)
- Decodes received reports on the spot and displays them as plain Japanese text
- Display items can be toggled to suit the purpose (26 display items plus 2 format items). Common combinations are provided as modes (recommended, disaster, gnss, jalert, eew, full, min — 7 modes)
- Filtering by category, by report class (Rc), and by DCX classification
- Satellite status and own-position display, and RTC correction from GNSS (UTC → JST)

## What you need

- SPRESENSE main board (CXD5602PWBMAIN1)
- A PC for display, or a smartphone / tablet with USB OTG and a serial monitor app (e.g. Serial USB Terminal)

## Software

- Arduino SPRESENSE board package (verified with 3.4.7)
- Additional library: QZSSDCX 1.0.0 (for MT44 (DCX) decoding; install from the Library Manager; used through its API only)
- The QZQSM library is vendored, with a local patch, into the `DcReportMonitorAll` folder (see `PATCH-NOTES.md` there). No library-manager installation is needed for it

## Usage

1. Flash `DcReportMonitorAll` to the SPRESENSE
2. Connect it to a PC or smartphone over USB and open the serial monitor at 115200 bps
3. Received reports are displayed as plain Japanese text

Reception and duplicate suppression always cover everything. The commands only switch **what is printed**. Changing an item or a filter after applying a mode turns the mode into "custom".

### Basic commands

- `help`: list commands
- `show`: list the current mode and all item values
- `status`: print the satellite / position block once, on demand
- `satellites period`: show the periodic block interval. `satellites period 300` sets it to 300 s; `satellites period off` stops the periodic block
- `<item>`: show one item's current value (e.g. `dcx.target`)

### Modes

`mode <name>` applies a preset combination. Short aliases work too.

| Mode | Alias | Contents |
|---|---|---|
| recommended | rec | The recommended general set; the power-on default. MT43 in full, DCX as summary, satellite block every 600 s |
| disaster | dis | Reports first. DCX target areas are shown, satellite output is counts only, quiet. Period 600 s |
| gnss | gnss | Satellite / position diagnostics. Full satellite list and all position items, period 60 s |
| jalert | jal | DCX only (J-ALERT and L-ALERT). No MT43 |
| eew | eew | Earthquake Early Warning only (category 1) |
| full | full | Everything on, complete output |
| min | min | Minimal: report first lines plus DCX summary |

### Individual display items

`set <item> on` / `set <item> off` switches one display item at a time.

| Item | Meaning |
|---|---|
| header | Report header line |
| raw | Raw hex dump (MT44, other MT) |
| qzqsm | $QZQSM sentence |
| dcx.empty | Print empty DCX messages |
| dcx.emptycount | DCX empty count (periodic) |
| dcx.library | DCX A9-A11 guidance |
| dcx.area | DCX A12-A16, Ex3-Ex7 area |
| dcx.target | DCX Ex1, Ex8/Ex9 targets |
| dcx.settings | DCX A17/A18, Ex2 |
| dcx.meta | DCX class, SD, Vn, raw A1-A8 |
| satellites.count | Visible / used satellite count |
| satellites.systems | Per-system counts |
| satellites.list | Per-satellite lines |
| satellites.elevation | Elevation in the list |
| satellites.azimuth | Azimuth in the list |
| satellites.signal | C/N in the list |
| position.time | Time (JST, periodic block) |
| position.fix | Fix mode and type |
| position.used | Satellites used |
| position.latitude | Latitude |
| position.longitude | Longitude |
| position.altitude | Altitude |
| position.velocity | Velocity |
| position.direction | Direction |
| position.dop | DOP values |
| position.data | Position data exists |

Format items take a value instead of on/off:

- `set report.format full` / `first` / `off`: MT43 format (full text / first line only / not printed)
- `set dcx.format summary` / `full` / `off`: MT44 (DCX) format (summary / all fields / not printed)

### Filters (categories, report class, DCX class)

All three take the forms `all`, `only`, `add` and `remove`.

- `categories`: MT43 categories. 1 = Earthquake Early Warning, 2 = Hypocenter, 3 = Seismic Intensity, 4 = Nankai Trough, 5 = Tsunami, 6 = NW Pacific Tsunami, 8 = Volcano, 9 = Ash Fall, 10 = Weather, 11 = Flood, 12 = Typhoon, 14 = Maritime (7 and 13 are unused)
  - Examples: `categories only 1,5`, `categories add 5`, `categories remove 12`
- `priority`: MT43 report classifications. `maximum`, `priority`, `regular`, `training`; the numbers 1, 2, 3, 7 work too
  - Examples: `priority only regular`, `priority remove training`
- `dcxclass`: DCX classes. `lalert` (L-ALERT), `jalert` (J-ALERT), `local` (municipality messages), `outside` (organizations outside Japan)
  - Examples: `dcxclass only jalert`, `dcxclass add lalert`

### Recipes

- Earthquake Early Warning only: `mode eew`
- J-ALERT and L-ALERT only: `mode jalert`
- Everything, in full: `mode full`
- Recommended set, narrowed to tsunami: `mode recommended`, then `categories only 5,6`
- No training/test reports: `priority remove training`

## Note

The SPRESENSE UART (Serial2, JP1 pins 2 and 3) is a **1.8 V** interface. This firmware is used over USB serial, so no conversion is needed; but if you connect an external device to Serial2 and that device is 3.3 V logic, you must insert a level converter. Overvoltage can destroy the chipset. A proven conversion circuit is in the integrated-version repository (spresense-dcreport-Meshtastic).

## Specifications and references

- IS-QZSS-DCR-017 — DC Report specification (MT43)
- IS-QZSS-DCX-004 — DC Report Extended specification (MT44 and CAMF)
- IS-QZSS-L1S-009 — L1S signal specification

All are published on the official QZSS website (Cabinet Office, Japan) on the Performance Standard / Interface Specification download page.

DC Report is transmitted on the L1S signal (250 bps). Every 4 seconds, either one MT43 or one MT44 message is delivered. When there is no information to deliver, a null message (MT63) or an empty DCX message is transmitted instead.

## License

The firmware itself is released under the MIT License (see [LICENSE](LICENSE)).

The QZQSM library is under the BSD 3-Clause License (Copyright (c) 2019, baggio63446333) and is vendored in the `DcReportMonitorAll` folder. The QZSSDCX library is under the MIT License (Copyright (c) 2024 Switch Science) and is used through its API only. See [NOTICE.md](NOTICE.md) for details.
