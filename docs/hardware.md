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
  USB D+/D- ─► U4 ESD ─┼─────────────────┘  │  │ UART0               │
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

J2 has a project footprint: the KiCad HRO TYPE-C-31-M-12 footprint with the
outer signal pads moved to the SHOU HAN drawing (centres 6.40 and 4.80 mm
apart, KiCad has 6.50 and 4.90 mm).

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
- Not covered: the test header J3 (not fitted) connects directly to the slot UART.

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
| 43 / 44 | UART0 TX / RX | - | - | To CP2102 (debug port) |
| 17 | Modem UART TX (out) | 13 `UART_TX` | header | 22R in series |
| 18 | Modem UART RX (in) | 11 `UART_RX` | header | 1k in series |
| 8 | Modem UART RTS (out) | 25 `UART_RTS` | - | 22R in series |
| 9 | Modem UART CTS (in) | 23 `UART_CTS` | - | 1k in series |
| 7 | RI (out) | 17 `RI` | - | 22R in series |
| 6 | DTR (in) | 31 `DTR` | - | 10k pull-up |
| 4 | Modem power (in) | 22 `PERST#` | 6 `FULL_CARD_POWER_OFF#` | M.2: through U6, 100k pull-down |
| 10 | Reset (in) | - | 67 `RESET#` | M.2: through U7 (1.8 V signal) |
| 5 | Radio disable (in) | 20 `W_DISABLE#` | 8 `W_DISABLE1#` | M.2: through U8 |
| 15 | WWAN LED (open drain out) | 42 `LED_WWAN#` | 10 `LED_1#` | Also drives LED2 |
| 16 | Wake (open drain out) | 1 `WAKE#` | - | Reserved. No firmware function yet. |
| 0 | BOOT button, automatic download | - | - | Strapping pin |
| EN | RESET button, automatic download | - | - | 10k pull-up, 1 uF |

Do not use GPIO3, GPIO45 and GPIO46. They are strapping pins.

The pin names on the Quectel cards are from the point of view of the modem.
`UART_RX` (pin 11) is an input to the card.

## Other connector pins

| Pins | mPCIe | M.2 Key B |
|---|---|---|
| 3.3 V supply | 2, 39, 41, 52 | 2, 4, 70, 72, 74 |
| Ground | 4, 9, 15, 18, 21, 26, 27, 29, 34, 35, 37, 40, 43, 50 | 3, 5, 11, 27, 33, 39, 45, 51, 57, 71, 73 |
| SIM (not connected, add test pads) | 8, 10, 12, 14 | 30, 32, 34, 36, 66 |
| Card type | - | `CONFIG_0` pin 21 = GND, `CONFIG_1` pin 69 = GND, `CONFIG_2` pin 75 and `CONFIG_3` pin 1 = not connected (same as the Quectel EM06) |
| All other pins | Not connected | Not connected |

Do not connect mPCIe pin 24. The standard gives it 3.3 V, but the Quectel
cards mark it as reserved.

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
- Add a 6-pin test header or pads: 3V3, GND, modem UART TX, RX, RTS, CTS.

## JLCPCB order settings

| Setting | mPCIe card | M.2 card |
|---|---|---|
| Layers | 4 | 4 |
| Thickness | 1.0 mm | 0.8 mm |
| Surface finish | ENIG | ENIG |
| Gold fingers | Yes, 30 degree chamfer | Yes, 20 degree chamfer |
| Assembly | Standard PCBA, top side | Standard PCBA, top side |

- The ESP32 module needs Standard PCBA with X-ray inspection.
- Confirm in the JLCPCB order page that the chamfer is available for the board
  size. This item is not confirmed.
- Parts with the type "Extended" add a fee for each part type.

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
| Debug port | J2 USB-C SHOU HAN TYPE-C 16P QTWT (C5187472) | Extended (the owner's standard connector) |
| Debug port | U5 SRV05-4 (C7420376) | Preferred Extended |
| Debug port | Q2, Q3 SS8050 (C2150), SW1, SW2 (C318884) | Basic |
| Power | U3 TLV75733P (C485517) | Extended. The Basic AMS1117-3.3 has 1.1 V dropout: too little margin after D1 at 4.75 V VBUS. |
| Power | Q1 AO3401A (C15127), D1 B5819W (C8598) | Basic |
| Slot interface | U4 SRV05-4 (C7420376) | Preferred Extended |
| Slot interface | U6 SN74LVC3G34DCTR (C139356), U7 SN74LVC2G07DBVR (C37708) | Extended (no 74LVC part is Basic or Preferred) |
| Indicators | LED1 red KT-0603R (C2286), LED2 white KT-0603W (C2290), both 0603 | Basic |
| Passive parts | 0402 resistors and capacitors, 0603 and 0805 capacitors | Basic |

The M.2 card adds three SN74LV1T34DBVR buffers (C100024, Extended), three
100 nF capacitors and one 100k resistor.

Stock on 2026-11-28: C5187472 133,130, C6568 32,178, C7420376 536,064,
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
