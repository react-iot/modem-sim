# modem-sim

A cellular modem simulator for bench tests. An ESP32-S3 takes the place of an
mPCIe or M.2 cellular modem. The host under test thinks that it has a modem.
The simulator sends the data through WiFi, so a test needs no SIM, no antenna
and no network coverage. You control the SIM, the signal, the registration
and the faults from a web page or a REST API.

```
 Host under test                Simulator                         Bench
┌───────────────┐         ┌──────────────────────────┐  WiFi  ┌──────────┐
│ gateway/router│  UART   │ ESP32-S3                 │◄─────► │ WiFi AP  │──► Internet
│               │◄──────► │  AT command engine       │        └──────────┘
│               │ RESET#  │  PPP server              │  WiFi  ┌──────────┐
│               │ W_DIS#  │  NAPT to WiFi            │◄─────► │ Web page │
│               │ DTR, RI │  Fault injection         │        │ REST API │
└───────────────┘         └──────────────────────────┘        └──────────┘
```

## Status

| Part | Status |
|---|---|
| AT command engine (`core/`) | Complete for phase 1. 160 unit test checks pass on Linux. |
| ESP32-S3 firmware (`firmware/`) | Compiles with ESP-IDF v5.5. **Not yet tested on hardware.** |
| USB composite device (serial + network) | Phase 2, not started |
| mPCIe card | KiCad schematic complete (ERC clean), BOM generated. PCB layout not started. |
| M.2 card | Design described in `docs/hardware.md`. Schematic not started. |
| QMI / MBIM | Phase 4, not started |

## Repository layout

| Path | Content |
|---|---|
| `core/` | Portable C11 simulation of the modem. No dependency on ESP-IDF. |
| `test/` | Unit tests of the core. |
| `tools/ptysim.c` | Runs the core on a Linux pseudo-terminal. |
| `firmware/` | ESP-IDF project: UART, PPP server, NAPT, slot signals, HTTP control. |
| `docs/` | Specification ([`spec.md`](docs/spec.md)) and hardware design ([`hardware.md`](docs/hardware.md)). |
| `hardware/` | KiCad 9 project of the mPCIe card, JLCPCB BOM, generator scripts. See [`hardware/README.md`](hardware/README.md). |

## Quick start with no hardware

```sh
make test            # unit tests
make && ./build/ptysim bg96
# The tool prints a path, for example /dev/pts/5. In a second terminal:
picocom /dev/pts/5
```

Type control lines in the `ptysim` terminal: `net none`, `sim absent`,
`rssi -105`, `action reset`, `status`.

## Firmware

```sh
cd firmware
idf.py menuconfig    # "Modem simulator": WiFi name, password, pins, profile
idf.py -p PORT flash monitor
```

The log shows the address of the control page when WiFi connects.

### Default connections (ESP32-S3-DevKitC-1)

All signals are 3.3 V logic. Connect the grounds. Change the pins in
`menuconfig`.

| ESP32-S3 pin | Direction | Host signal | Function |
|---|---|---|---|
| GPIO17 | out | Host RXD | AT replies and PPP data |
| GPIO18 | in | Host TXD | AT commands and PPP data |
| GPIO4 | in, pull-up | `PERST#` / `FULL_CARD_POWER_OFF#` | Low = modem off. Release = boot. A second input for M.2 `RESET#` is optional. |
| GPIO5 | in, pull-up | `W_DISABLE#` | Low = radio off |
| GPIO6 | in, pull-up | `DTR` | Change from low to high ends the data session (`AT&D2`) |
| GPIO7 | out | `RI` | 120 ms low pulse for each unsolicited result code |
| GPIO15 | out, open drain | `LED_WWAN#` | Low = registered |

RTS and CTS are off by default.

### Control API

The API has no authentication. Use it only on a bench network.

| Request | Function |
|---|---|
| `GET /` | Control page |
| `GET /api/status` | Status as JSON: modem, link and pin levels |
| `POST /api/set?key=value&...` | Change the scenario. The reply is the new status. |

```sh
curl -X POST 'http://<address>/api/set?net=none'            # coverage loss
curl -X POST 'http://<address>/api/set?sim=absent&action=reset'
curl -X POST 'http://<address>/api/set?delay_ms=3000'       # slow modem
curl -s http://<address>/api/status | jq .modem.apn         # APN that the host set
```

| Key | Values | Effect |
|---|---|---|
| `profile` | `bg96`, `ec25`, `generic` | Module identity. The modem restarts. |
| `sim` | `ready`, `absent`, `pin`, `puk`, `failure` | SIM state |
| `pin` | digits | Correct PIN (default `1234`) |
| `net` | `home`, `roaming`, `denied`, `none` | Network behaviour |
| `rssi`, `rsrp`, `rsrq`, `sinr` | dBm / dB | Signal values. `rssi` of -113 or less = no signal. |
| `oper`, `plmn`, `imei`, `imsi`, `iccid` | text | Identity values |
| `apn_required` | text | Dial fails if the host set a different APN |
| `boot_ms`, `search_ms` | ms | Time to `RDY`, time in "searching" |
| `delay_ms` | ms | Delay before each AT reply |
| `mute` | `true`, `false` | The modem gives no output (hang) |
| `dial_fail` | `true`, `false` | Each dial gives `NO CARRIER` |
| `rf_kill` | `true`, `false` | Same as `W_DISABLE#` low. The pin has priority if it is connected. |
| `speed` | `unlimited`, `nbiot`, `catm1`, `cat1` | Data rate profile (see the table below) |
| `rate_down_kbps`, `rate_up_kbps` | 0 to 100000 | Data rate limit to the host / from the host. 0 = no limit. |
| `baud` | 9600 to 921600 | UART bit rate now and after each reset. `AT+IPR` also changes the bit rate, until the next reset. |
| `loss_pct` | 0 to 100 | Packet loss, direction to the host |
| `latency_ms` | 0 to 10000 | Packet delay, direction to the host |
| `action` | `reset`, `power_off`, `drop`, `defaults` | `drop` ends the data session with `NO CARRIER` |

### Speed profiles

| `speed` | To host | From host | Necessary UART bit rate |
|---|---|---|---|
| `nbiot` | 26 kbit/s | 62 kbit/s | 115200 |
| `catm1` | 300 kbit/s | 375 kbit/s | 460800 |
| `cat1` | 10 Mbit/s | 5 Mbit/s | More than UART can do. USB is necessary (phase 2). |
| `unlimited` | no limit | no limit | - |

The UART also limits the speed: the maximum is approximately 80% of the bit
rate (92 kbit/s at 115200). The limit from the host works best with RTS/CTS
flow control. With no flow control, the simulator discards bytes and the host
sees packet loss.

## AT commands

| Group | Commands |
|---|---|
| Basic | `AT`, `ATE`, `ATV`, `ATQ`, `ATZ`, `AT&F`, `AT&D`, `AT&C`, `ATI`, `ATH`, `ATS`, `ATD*99#`, `ATD*99***<cid>#` |
| Identity | `+CGMI`, `+CGMM`, `+CGMR`, `+CGSN`, `+GMI`, `+GMM`, `+GMR`, `+GSN` |
| SIM | `+CPIN`, `+CIMI`, `+CCID`, `+ICCID`, `+CNUM` |
| Network | `+CFUN`, `+CSQ`, `+CESQ`, `+CREG`, `+CGREG`, `+CEREG`, `+COPS`, `+CMEE`, `+IPR` |
| Data | `+CGATT`, `+CGDCONT`, `+CGACT`, `+CGPADDR`, `+CGDATA` |
| Quectel profiles | `+QCCID`, `+QCSQ`, `+QNWINFO`, `+QINISTAT`, `+QSIMSTAT`, `+QPOWD`, `+QCFG` (accepted) |

Unsolicited result codes: `RDY`, `+CFUN: 1`, `+CPIN: ...` at boot (Quectel
profiles), `+CREG` / `+CGREG` / `+CEREG` on a registration change,
`NO CARRIER`, `POWERED DOWN`.

A command that is not in the table gives `ERROR`. Add a handler to the
`commands` table in `core/src/modemsim.c`.

## Limits

- The simulator does not simulate RF. Antenna and radio tests need a real modem.
- The firmware is not yet tested on hardware.
- `AT+CMUX` is not available. The reply is `+CME ERROR: 4`.
- The `+++` escape works only when the three characters arrive as one isolated block.
- Packet loss and latency apply only to packets that go to the host.
- Unsolicited result codes that occur in data mode are not sent later.
- SMS, voice, GNSS and the Quectel socket commands (`+QIOPEN`) are not available.
- IPv4 only.

See [`docs/spec.md`](docs/spec.md) for the product specification and the plan.
