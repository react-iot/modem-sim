# Hardware design, revision A (draft)

This document describes the design. The KiCad schematic of the mPCIe card is
in `hardware/mpcie/`. The PCB has a generated placement proposal (`hardware/gen/gen_pcb.py`) and is not routed. The part numbers and the connector pins were checked against the
sources in the last section on 2026-11-27.

## Boards

Make two cards from one schematic. Some parts are only on the M.2 card.

| Item | mPCIe card | M.2 card |
|---|---|---|
| Form factor | Full-size Mini PCIe, 30.0 x 50.95 mm | M.2 3042, Key B, 30 x 42 mm |
| PCB thickness | 1.0 mm (Mini Card spec rev 1.2: "The PCB for this application is expected to be 1.0 mm thick") | 0.8 mm |
| Host data interface | UART (Quectel pins) and USB 2.0 | USB 2.0 only |
| Firmware today | Works with UART | Needs the phase 2 USB firmware |
| Signal levels | 3.3 V | 3.3 V and 1.8 V (level buffers are necessary) |

Make the mPCIe card first. It is the card that the ReactIoT LTE Gateway needs,
and the firmware for it is ready.

## Block diagram

```
                      ┌──────────────────────────────────────────────┐
 Slot edge connector  │                                              │
  3.3 V ──► Q1 switch ─┬─► 3V3_SYS ──► U1 ESP32-S3-MINI-1 ──► antenna │
                       │                 │  │  │                     │
  USB D+/D- ─► U4 ESD ─┼─────────────────┘  │  │ UART0 via U8        │
  UART, PERST#, ... ───┼────────────────────┘  │                     │
                       │                       ▼                     │
 USB-C debug port      │                 U2 CP2102  ◄─► U5 ESD ◄─► J2  │
  VBUS ─► D1 ─► U3 LDO ┘                 (program, log)               │
                      └──────────────────────────────────────────────┘
```

## Why the debug port needs a USB-UART bridge

The ESP32-S3 has one internal USB PHY. The USB device function and the
USB-Serial-JTAG debug function share it, and only one can operate at a time.
The slot USB must use this PHY (phase 2). Thus the second USB-C port uses a
CP2102 bridge on UART0, with the usual two-transistor circuit for automatic
download mode.

## Debug port bridge

U2 is a CP2102-GMR (QFN-28, not the CP2102N), bus-powered as in the owner's
earlier EasyEDA design: REGIN and VBUS on USB VBUS, so the bridge runs only
while the debug cable is in. VDD is the internal 3.3 V regulator output with
4.7 uF and 100 nF (CP2102/9 data sheet rev 1.8, section 10, figure 6). VBUS
needs no divider on the CP2102: its absolute maximum is 5.8 V (table 2). RST
and the unused modem inputs are open (table 9 allows it).

UART0 goes to the CP2102 through U8, a second SN74LVC3G34 (the same part as
U6, so no new JLCPCB loading fee) supplied from the bridge's own 3.3 V. With
the debug cable out, U8 has no supply and Ioff keeps both lines off. Without
it, the ESP32 TX (high when idle) and the RXD0 pull-up would feed the pins of
the unpowered CP2102. The data sheet gives the CP2102 pins 5.8 V maximum
independent of VDD (table 2), but does not say what they do without supply.
A half-powered bridge can drive DTR and RTS into the automatic download
transistors and reset the ESP32 or hold it in download mode.

J2 is the SH-U262-161N-4BVC11 (LCSC C22383468), chosen for its through-hole
shell: the four plated shell slots make the connector rigid and tie GND through
all layers. Its footprint is made by `gen_footprint.py` from the KiCad HRO
TYPE-C-31-M-12 footprint and changed to LCSC's land pattern: outer signal pads
at 6.40 and 4.80 mm centres (HRO 6.50 and 4.90), signal pads 1.3 mm long (HRO
1.45), shell slots 0.7 mm wide in 1.2 mm pads about 0.18 mm further forward, and
Ø0.7 mm locating pegs 0.2 mm further forward.

## No current into a host that is off

The card can run from the USB-C port while the host is off. It must then not
feed the host through the slot pins.

- Power: Q1 is off while VBUS is present, and its body diode conducts only
  from the slot to the card.
- Outputs to the host (TX, RTS, RI, WAKE#, LED_WWAN#) go through U6 and U7,
  supplied from the slot 3.3 V. Their Ioff (partial power down) keeps the
  outputs off without supply. WAKE# and LED_WWAN# are open drain (U7).
- Inputs from the host go to the ESP32 through 1k. Their pull-ups (R7, R8, R9)
  go to the slot 3.3 V, so a host that is off reads as PERST# low (modem off).
  The firmware turns off the internal pull-ups on these pins
  (`CONFIG_MSIM_SLOT_PULLUPS_EXTERNAL`, set in `sdkconfig.board-mpcie`).
- Slot USB: the USB device connects only after the modem boot, which needs
  PERST# high.

## Power

| Condition | Source of 3V3_SYS | Q1 |
|---|---|---|
| Card in slot, USB-C not connected | Slot 3.3 V | On (gate low through R10) |
| USB-C connected, card not in slot | VBUS, D1, U3 | Off |
| The two connected | U3 | Off. The debug port does not supply the host slot. |

- Q1 is a P-channel MOSFET: drain to the slot 3.3 V, source to 3V3_SYS, gate
  to VBUS on the connector side of D1.
- The ESP32-S3 uses a maximum of approximately 0.5 A during WiFi transmission.
- A real modem can use 2.7 A peaks. This card does not simulate that load. A
  programmable load is a possible addition in a later revision.

## ESP32-S3 pin assignment

| GPIO | Function | mPCIe pin | M.2 pin | Notes |
|---|---|---|---|---|
| 19 / 20 | USB D- / D+ | 36 / 38 | 9 / 7 | Through U4 and the 0R links R22, R23 |
| 43 / 44 | UART0 TX / RX | - | - | To CP2102 (debug port) through U8 |
| 48 | Modem UART TX (out) | 13 `UART_TX` | header | Through U6, 22R in series, R26 pull-up |
| 47 | Modem UART RX (in) | 11 `UART_RX` | header | 1k in series |
| 34 | Modem UART RTS (out) | 25 `UART_RTS` | - | Through U6, 22R in series, R27 pull-up |
| 39 | Modem UART CTS (in) | 23 `UART_CTS` | - | 1k in series |
| 33 | RI (out) | 17 `RI` | - | Through U6, 22R in series, R28 pull-up |
| 41 | DTR (in) | 31 `DTR` | - | 10k pull-up |
| 38 | Modem power (in) | 22 `PERST#` | 6 `FULL_CARD_POWER_OFF#` | M.2: through U6, 100k pull-down |
| 10 | Reset (in) | - | 67 `RESET#` | M.2: through U7 (1.8 V signal) |
| 37 | Radio disable (in) | 20 `W_DISABLE#` | 8 `W_DISABLE1#` | M.2: through U8 |
| 42 | WWAN LED (open drain out) | 42 `LED_WWAN#` | 10 `LED_1#` | Through U7, R24 pull-up. Also drives LED2 |
| 40 | Wake (open drain out) | 1 `WAKE#` | - | Through U7, R25 pull-up. Reserved. No firmware function yet. |
| 0 | BOOT button, automatic download | - | - | Strapping pin |
| EN | RESET button, automatic download | - | - | 10k pull-up, 1 uF |

GPIO numbers are those of the mPCIe card (`firmware/sdkconfig.board-mpcie`). The
M.2 card is not designed yet; its pins are in `firmware/sdkconfig.board-m2`.

The slot signals use the module pads that face the slot parts, in the same
order, so the traces do not cross. Pins chosen with care:

- Do not use GPIO3, GPIO45 and GPIO46. They are strapping pins. GPIO45 high
  selects 1.8 V flash, and the module does not start.
- GPIO1-GPIO18 make a 60 us low pulse at power-up (ESP32-S3 datasheet v2.2,
  table 2-2). An active-low output to the host on one of them gives a false
  RI or WAKE. No buffered slot output uses them (the spare-pin jumpers are
  covered below).
- GPIO33-GPIO48 have no internal pull at reset. The buffer inputs have 10k
  pull-ups (R24-R28) so the outputs to the host stay off while the ESP32 starts.
- GPIO33-GPIO37 are free on the N8 module (quad flash, no PSRAM). A module
  with octal PSRAM (R8) uses them, and would need other pins.
- GPIO39-GPIO42 are the pad JTAG pins. JTAG uses USB (default eFuses).

The pin names on the Quectel cards are from the point of view of the modem.
`UART_RX` (pin 11) is an input to the card.

## Other connector pins

| Pins | mPCIe | M.2 Key B |
|---|---|---|
| 3.3 V supply | 2, 39, 41, 52 | 2, 4, 70, 72, 74 |
| Ground | 4, 9, 15, 18, 21, 26, 27, 29, 34, 35, 37, 40, 43, 50 | 3, 5, 11, 27, 33, 39, 45, 51, 57, 71, 73 |
| SIM (not connected, add test pads) | 8, 10, 12, 14 | 30, 32, 34, 36, 66 |
| Card type | - | `CONFIG_0` pin 21 = GND, `CONFIG_1` pin 69 = GND, `CONFIG_2` pin 75 and `CONFIG_3` pin 1 = not connected (same as the Quectel EM06) |
| All other pins | Not connected (the spare pins below go to open solder jumpers) | Not connected |

Do not connect mPCIe pin 24. The standard gives it 3.3 V, but the Quectel
cards mark it as reserved.

## Spare slot pins (solder jumpers)

The spare slot pins go to spare ESP32 GPIOs through solder jumpers on the
bottom side, under the module pads they connect to: JP1-JP9 are pins the
Quectel EC25 Mini PCIe uses and this card does not simulate yet, JP10-JP18
reserved and SIM pins. GPIOs on the module's top edge feed the right-hand slot
pins and those on its left edge the left-hand ones, so no trace crosses. This lets the card serve as a general ESP32 card on a carrier board.

Each jumper is an unfitted 0402 0R footprint (DNP, C17168). Close it with a
solder bridge or a 0R. For a carrier-board build, clear DNP on the jumpers you
need and JLCPCB fits a 0R (Basic part). The jumpers are open as delivered: nothing connects to
the host until one is closed. Pin names are from the EC25 Mini PCIe hardware
design v2.3, table 4.

| Jumper | mPCIe pin | EC25 name | Direction (modem view) | GPIO | EC25 level |
|---|---|---|---|---|---|
| JP1 | 3 | `COEX_UART_RX` | In | 12 | 3.3 V |
| JP2 | 5 | `COEX_UART_TX` | Out | 13 | 3.3 V |
| JP3 | 44 | `USIM_PRESENCE` | In | 7 | 3.3 V |
| JP4 | 30 | `I2C_SCL` | Out | 10 | 1.8 V |
| JP5 | 32 | `I2C_SDA` | In/out | 9 | 1.8 V |
| JP6 | 45 | `PCM_CLK` | In/out | 6 | 1.8 V |
| JP7 | 47 | `PCM_DOUT` | Out | 4 | 1.8 V |
| JP8 | 49 | `PCM_DIN` | In | 2 | 1.8 V |
| JP9 | 51 | `PCM_SYNC` | In/out | 1 | 1.8 V |
| JP10 | 7 | `CLKREQ#` (EC25: reserved) | - | 14 | - |
| JP11 | 8 | `UIM_PWR` (EC25: `USIM_VDD`) | - | 15 | SIM |
| JP12 | 10 | `UIM_DATA` | - | 16 | SIM |
| JP13 | 12 | `UIM_CLK` | - | 17 | SIM |
| JP14 | 14 | `UIM_RESET` | - | 18 | SIM |
| JP15 | 16 | `UIM_VPP` (EC25: reserved) | - | 35 | - |
| JP16 | 19 | Reserved | - | 36 | - |
| JP17 | 33 | `PETp0` (EC25: reserved) | - | 8 | - |
| JP18 | 46 | `LED_WPAN#` (EC25: reserved) | - | 5 | - |

- The I2C and PCM pins are 1.8 V on the EC25 (table 22, note 1). The ESP32 is
  3.3 V. Close JP4-JP9 only on a host whose side of these pins is 3.3 V, or
  add a level shifter.
- A closed jumper has no Ioff buffer. A GPIO that drives high into a host
  that is off feeds it. The firmware must keep these pins as inputs while the
  slot has no 3.3 V.
- Only GPIO35 and GPIO36 (JP15, JP16) do not pulse at power-up. All other
  jumper GPIOs are in GPIO1-GPIO18 and make a 60 us low pulse (see the pin
  assignment notes), including the outputs `COEX_UART_TX` (GPIO13),
  `I2C_SCL` (GPIO10) and `PCM_DOUT` (GPIO4). Accept it or keep them inputs
  until boot ends.
- The EC25 note on pins 3 and 5: they must not be pulled high before startup.
- On a PCIe host, pins 7 and 33 carry PCIe signals (CLKREQ#, a transmit lane),
  and the SIM pins go to the host's SIM holder. Keep those jumpers open in a
  standard host.
- Not brought out: 6, 28, 48 (1.5 V supply on standard hosts) and 24 (3.3Vaux).

## Mechanical limits

| Item | Value | Effect |
|---|---|---|
| ESP32-S3-MINI-1 height | 2.4 mm | More than the 1.5 mm limit of M.2 type S3 |
| USB-C connector height | Approximately 3.2 mm | More than the limit of the two card types |
| mPCIe component height limit | Not confirmed (approximately 2.4 mm) | Do a check in the specification |

The card is a bench tool. It will not fit in an enclosure that is made for a
thin modem card. Do a check of the space above the slot of each host.

Layout rules:

- The module lies sideways with the antenna at the right long edge, so the
  screws and the socket latch at the far end stay out of its keepout. Keep
  copper out of the antenna area on all layers. Espressif's keepout is the
  antenna end plus 15 mm along the edge on each side (45.4 mm in all).
- On this board the U1 keepout and courtyard are trimmed by 1.5 mm at each
  end (local edit of U1 on the board): at the finger end so that slot pin 52
  (3.3 V) can be routed, at the far end to clear the right screw hole. Copper
  at the two ends can be about 13.5 mm from the antenna instead of 15 mm.
- The USB-C debug connector is on the left long edge.
- Put the USB-C connector where a cable does not touch the host board. The
  position is a layout decision: the end of the card has the antenna and the
  mounting holes.

## JLCPCB order settings

| Setting | mPCIe card | M.2 card |
|---|---|---|
| Layers | 4 | 4 |
| Thickness | 1.0 mm | 0.8 mm |
| Surface finish | ENIG | ENIG |
| Solder mask / silkscreen | Blue / white | Blue / white |
| Gold fingers | Yes, 30 degree chamfer | Yes, 20 degree chamfer |
| Assembly | Standard PCBA, top side | Standard PCBA, top side |

- The ESP32 module needs Standard PCBA with X-ray inspection.
- Confirm in the JLCPCB order page that the chamfer is available for the board
  size. This item is not confirmed.
- Parts with the type "Extended" add a fee for each part type.
- Copper to board edge: the KiCad rule is 0.3 mm. JLCPCB needs 0.2 mm from
  routed edges, with a ±0.2 mm outline tolerance (JLCPCB PCB capabilities,
  Outline). Some traces along the left edge, beside U2, are 0.3 mm from it.

## Bill of materials

The BOM of the mPCIe card comes from the schematic:
[`hardware/mpcie/out/bom-jlcpcb.csv`](../hardware/mpcie/out/bom-jlcpcb.csv).
It has the columns that JLCPCB uses (Comment, Designator, Footprint,
LCSC Part #).

JLCPCB types checked on 2026-11-28 against the JLCPCB part pages and the weekly
Basic/Preferred Extended list (lrks.github.io/jlcpcb-economic-parts).
"Preferred Extended" parts have no loading fee in an economic PCBA order.

| Group | Parts | JLCPCB type |
|---|---|---|
| Module | U1 ESP32-S3-MINI-1-N8 (C2913206) | Extended (no Basic module) |
| Debug port | U2 CP2102-GMR (C6568) | Preferred Extended |
| Debug port | J2 USB-C SH-U262-161N-4BVC11 (C22383468), through-hole shell | Extended (the owner's standard connector) |
| Debug port | U5 H5VUT2U (C20615824) | Preferred Extended |
| Debug port | Q2, Q3 SS8050 (C2150), SW1, SW2 (C318884) | Basic |
| Power | U3 TLV75733P (C485517) | Extended. The Basic AMS1117-3.3 has 1.1 V dropout: too little margin after D1 at 4.75 V VBUS. |
| Power | Q1 AO3401A (C15127), D1 B5819W (C8598) | Basic |
| Slot interface | U4 H5VUT2U (C20615824) | Preferred Extended |
| Slot interface, debug UART | U6, U8 SN74LVC3G34DCTR (C139356), U7 SN74LVC2G07DBVR (C37708) | Extended (no 74LVC part is Basic or Preferred) |
| Indicators | LED1 red KT-0603R (C2286), LED2 white KT-0603W (C2290), both 0603 | Basic |
| Passive parts | 0402 resistors and capacitors, 0603 and 0805 capacitors | Basic |

The M.2 card adds three SN74LV1T34DBVR buffers (C100024, Extended), three
100 nF capacitors and one 100k resistor.

Stock on 2026-11-28: C6568 32,178, C20615824 127,065 (2026-11-29),
C2290 2,250,418, C139356 4,171, C37708 24,575. Check again when you upload the BOM.

## KiCad files

See [`hardware/README.md`](../hardware/README.md).

## Sources

- Quectel EC25 Mini PCIe Hardware Design V2.3 (pins, levels, current).
- Mini PCIe card edge dimensions: the `mpcie-full-card` footprint of the public
  FT4232-mpcie KiCad project, and the KiCad footprint
  `Connector_PCBEdge:BUS_PCI_Express_Mini`.
- Quectel BG95-M3 Mini PCIe Hardware Design V1.1. Its pins are the same as the
  EC25 for all signals in this document. The BG96 Mini PCIe document was not
  available: do a check before you order boards.
- PCI Express M.2 Specification Rev 1.0 and Quectel EM06 Hardware Design.
- Espressif ESP32-S3-MINI-1 datasheet v1.7 and the ESP-USB documentation.
- JLCPCB part detail pages.
