# modem-sim

A cellular modem simulator for bench tests. An ESP32-S3 takes the place of an
mPCIe or M.2 cellular modem. The host under test thinks that it has a modem.
The simulator sends the data through WiFi, so a test needs no SIM, no antenna
and no network coverage. You control the SIM, the signal, the registration
and the faults from a web page or a REST API.

The host connects through UART, or through USB. The USB device has the same
four serial interfaces as a Quectel modem. A GPS position comes from a gpsd
server on the network, or you push it through the API.

```
 Host under test                Simulator                         Bench
┌───────────────┐  UART   ┌──────────────────────────┐  WiFi  ┌──────────┐
│ gateway/router│◄──────► │ ESP32-S3                 │◄─────► │ WiFi AP  │──► Internet
│               │  USB    │  AT command engine       │        ├──────────┤
│               │◄──────► │  PPP server, NAPT        │◄─────► │ gpsd     │
│               │ RESET#  │  GNSS (AT and NMEA)      │        ├──────────┤
│               │ W_DIS#  │  Fault injection         │◄─────► │ Web page │
│               │ DTR, RI │                          │        │ REST API │
└───────────────┘         └──────────────────────────┘        └──────────┘
```

## Status

| Part | Status |
|---|---|
| AT command engine (`core/`) | 228 unit test checks pass on Linux. |
| ESP32-S3 firmware (`firmware/`): UART, PPP, control API | Compiles with ESP-IDF v6.1 (needs v6.0 or later). **Not yet tested on hardware.** |
| USB composite device (Quectel layout) | Compiles. **Not yet tested on hardware or with a Linux host.** |
| GNSS: gpsd client, API push, `AT+QGPS...`, NMEA port | Compiles. The AT part has unit tests. The gpsd client is not tested. |
| QMI / MBIM | Not started. Not possible together with four serial ports (see USB). |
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
| `hardware/` | KiCad 10 project of the mPCIe card, JLCPCB BOM, generator scripts. See [`hardware/README.md`](hardware/README.md). |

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

The build downloads the `espressif/esp_tinyusb` component from the Espressif
component registry. The console and the log are on UART0 (the "UART"
connector of a DevKit), because the native USB port is the modem.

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

### USB device

Connect the native USB port of the ESP32-S3 (GPIO19, GPIO20) to the host under
test. On a DevKit this is the connector with the label "USB", not "UART".

| Interface | Function | Linux device (Quectel profile) |
|---|---|---|
| 0 | DM (diagnostics). Accepts and discards data. | `ttyUSB0` |
| 1 | NMEA output, one time each second while GNSS is on | `ttyUSB1` |
| 2 | AT commands | `ttyUSB2` |
| 3 | Modem: AT commands and PPP | `ttyUSB3` |

| Profile | USB ID | Linux |
|---|---|---|
| `ec25` | 2c7c:0125 | The `option` driver binds automatically. |
| `bg96` | 2c7c:0296 | The `option` driver binds automatically. |
| `generic` | cafe:4d53 (not a registered ID) | Bind manually: write `cafe 4d53` to `/sys/bus/usb-serial/drivers/option1/new_id`. |

- The Quectel IDs make the host think that this is a Quectel modem. Use them
  only on the bench.
- The device goes off the USB bus when the modem is off or in reset, and comes
  back when the boot is complete, as a real modem does.
- A change of profile restarts the modem, and the host sees the new USB ID.
- The AT ports work at the same time. A data session on interface 3 does not
  stop commands on interface 2 or on the UART.
- Only one data session at a time is possible (UART or USB).
- The ESP32-S3 has four IN endpoints, and the four serial interfaces use them.
  Thus this layout has no network interface (QMI, MBIM, ECM). Data is PPP.
- USB speed is full-speed (12 Mbit/s).

### GPS

The simulated GNSS receiver is off after a reset, as on a Quectel module. The
host starts it with `AT+QGPS=1`. Set `gps_auto=true` to start it at boot.

| Source | How |
|---|---|
| gpsd server | `curl -X POST 'http://<address>/api/set?gpsd_host=192.168.1.20'` (port 2947, or set `gpsd_port`). The simulator reads the TPV and SKY reports. |
| API push | `curl -X POST 'http://<address>/api/set?gps_fix=true&gps_lat=-31.9523&gps_lon=115.8613&gps_alt=12.5&gps_speed=40'` |

While a gpsd server is connected, its reports replace the pushed values. If the
gpsd connection stops, the fix is lost. Set `gpsd_host` to empty to use pushed
values only. The start value of `gpsd_host` is in `menuconfig`.

The host gets the position from `AT+QGPSLOC` (modes 0, 1, 2),
`AT+QGPSGNMEA="GGA"` or `"RMC"`, or as `$GPGGA` and `$GPRMC` sentences on the
USB NMEA interface.

### Control API

The API has no authentication. Use it only on a bench network.

| Request | Function |
|---|---|
| `GET /` | Control page |
| `GET /api/status` | Status as JSON: modem, link, pin levels, USB and GNSS |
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
| `gpsd_host`, `gpsd_port` | name or address, port | gpsd server. Empty host = not used. |
| `gps_fix` | `true`, `false` | Position fix available |
| `gps_lat`, `gps_lon` | degrees, decimal | Position. South and west are negative. |
| `gps_alt`, `gps_speed`, `gps_course` | m, km/h, degrees | Altitude, speed, course |
| `gps_hdop`, `gps_sats` | number | Quality values |
| `gps_time` | Unix seconds | UTC of the receiver. The clock then runs. |
| `gps_auto` | `true`, `false` | GNSS is on after each reset |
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
| Quectel GNSS | `+QGPS`, `+QGPSEND`, `+QGPSLOC`, `+QGPSGNMEA`, `+QGPSCFG` (accepted) |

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
- SMS, voice and the Quectel socket commands (`+QIOPEN`) are not available.
- GNSS gives only GGA and RMC sentences, and only on USB (not on the UART).
- Settings that you change through the API are lost at a restart of the ESP32.
- IPv4 only.

See [`docs/spec.md`](docs/spec.md) for the product specification and the plan.
