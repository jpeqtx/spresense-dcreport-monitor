# SPRESENSE DC Report Monitor

Firmware for a standalone SPRESENSE main board that receives QZSS (Michibiki) L1S disaster and crisis management reports (DC Report) and displays them as plain Japanese text. It is used over a USB serial connection, on a PC serial monitor or a smartphone serial-monitor app.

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

Display settings are changed with commands over USB serial:

- `help`: list commands
- `show`: show the current display settings
- `set <item> on` / `set <item> off`: toggle a display item
- `mode <name>`: switch mode (recommended, disaster, gnss, jalert, eew, full, min)
- `categories` / `priority` / `dcxclass`: show and change the category, report-class and DCX-classification filters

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
