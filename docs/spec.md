# Product specification

## Purpose

Bench test of hardware and firmware that use an mPCIe or M.2 cellular modem.
The first target is the ReactIoT LTE Gateway (Ethernet > ESP32 > mPCIe slot,
Quectel BG96 / BG95).

A real modem makes tests slow and not repeatable. You cannot easily remove the
SIM, deny the registration or stop the coverage on command. The simulator
makes each of these conditions available in less than one second.

## Phases

| Phase | Content | Status |
|---|---|---|
| 1 | AT engine, UART, PPP server, NAPT, fault injection, web page, REST API. ESP32-S3 DevKit with jumper wires. | Code complete. Hardware test is open. |
| 2 | USB composite device with the Quectel layout (DM, NMEA, AT, modem). GNSS from gpsd or the API. | Code complete. Hardware test is open. |
| 3 | PCB: an mPCIe card and an M.2 Key B 3042 card from one schematic, made by JLCPCB. See `hardware.md`. | Design input and BOM written |
| 4 | QMI and MBIM. Needs a chip with more USB endpoints (for example ESP32-P4), or fewer serial ports. | Not started |
| Optional | Programmable current load on the 3.3 V rail (real modems use peaks of about 2 A). | Idea |

## Architecture

```
            ┌──────────────────────── firmware ────────────────────────┐
 UART ────► │ link.c ──► command mode ──► core (AT engine, state)      │
            │        └─► data mode    ──► lwIP PPP server ──► NAPT ──► │ ──► WiFi
 pins ────► │ board.c ─► reset, W_DISABLE#, DTR ──► core               │
            │ control.c ◄── HTTP (web page, REST) ──► core + link      │ ◄── WiFi
            └──────────────────────────────────────────────────────────┘
```

The core is portable C with no operating system calls. The same code runs in
the unit tests, in `ptysim` and in the firmware. The core has three AT ports
(UART, USB AT, USB modem) that share one modem state.

## Registration model

| Condition | `+CEREG` stat |
|---|---|
| Not booted, `AT+CFUN=0` or `4`, `W_DISABLE#` low, `AT+COPS=2`, SIM not ready | 0 |
| `net=none` or `rssi` of -113 or less | 2 (searching, with no end) |
| `net=home` | 2 for `search_ms`, then 1 |
| `net=roaming` | 2 for `search_ms`, then 5 |
| `net=denied` | 2 for `search_ms`, then 3 |

A data session ends with `NO CARRIER` when the registration is lost.

## Hardware

See [`hardware.md`](hardware.md).

## Open items

1. Test phase 1 on an ESP32-S3 DevKit with a Linux `pppd` host and with an
   `esp_modem` host.
2. Test the USB device with a Linux host: `option` driver, ModemManager, PPP
   on `ttyUSB3`, NMEA on `ttyUSB1`.
3. Test the gpsd client with a real gpsd server.
4. Measure the PPP throughput at 115200 bit/s and at 921600 bit/s.
5. Decide if WiFi settings stay in `menuconfig` or move to a setup page.
