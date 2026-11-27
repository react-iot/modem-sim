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
| 2 | USB composite device: CDC-ACM AT port + CDC-ECM/NCM network port (TinyUSB). pytest fixtures for the REST API. | Not started |
| 3 | PCB: one core board (ESP32-S3 module) and two adapters (mPCIe, M.2 Key B 3042). | Not started |
| 4 | QMI and MBIM for Linux hosts with ModemManager. | Not started |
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
the unit tests, in `ptysim` and in the firmware. A phase 2 USB port needs only
a new transport in the firmware.

## Registration model

| Condition | `+CEREG` stat |
|---|---|
| Not booted, `AT+CFUN=0` or `4`, `W_DISABLE#` low, `AT+COPS=2`, SIM not ready | 0 |
| `net=none` or `rssi` of -113 or less | 2 (searching, with no end) |
| `net=home` | 2 for `search_ms`, then 1 |
| `net=roaming` | 2 for `search_ms`, then 5 |
| `net=denied` | 2 for `search_ms`, then 3 |

A data session ends with `NO CARRIER` when the registration is lost.

## Hardware notes for phase 3

Do a check of these pin numbers against the PCI-SIG specifications and the
Quectel hardware design guide before the PCB layout.

| Item | mPCIe | M.2 Key B (3042) |
|---|---|---|
| USB 2.0 | Pins 36, 38 | Pins 7, 9 |
| Supply | 3.3 V | 3.3 V |
| Reset | `PERST#` pin 22 | `RESET#` pin 67 |
| Radio disable | `W_DISABLE#` pin 20 | `W_DISABLE1#` pin 8 |
| Power off | Not applicable | `FULL_CARD_POWER_OFF#` pin 6 |
| UART | Vendor pins (Quectel) | Not standard |
| Card type | Not applicable | `CONFIG_0..3` must show a WWAN card |

- The ESP32-S3 USB port is full-speed (12 Mbit/s). Real modems are high-speed.
  This is sufficient for Cat-M1, Cat-1 and most Cat-4 tests.
- The original ESP32 has no USB host. An ESP32 gateway uses the UART pins of
  the Quectel mPCIe cards. Thus UART + PPP is the primary mode.
- An ESP32-S3 module is almost as wide as a 30 mm card. The antenna must
  extend past the card outline.

## Open items

1. Test phase 1 on an ESP32-S3 DevKit with a Linux `pppd` host and with an
   `esp_modem` host.
2. Measure the PPP throughput at 115200 bit/s and at 921600 bit/s.
3. Decide if WiFi settings stay in `menuconfig` or move to a setup page.
