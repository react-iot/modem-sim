#!/usr/bin/env python3
"""Generate the schematic of the mPCIe modem simulator card, revision A.

Usage: gen_mpcie.py <KiCad symbol directory> <output directory>
See docs/hardware.md for the design description.
"""
import os
import sys

import symlib
from schematic import Schematic
from sexpr import Sym, dump, find, first

PROJECT = "modem-sim-mpcie"

FP_R = "Resistor_SMD:R_0402_1005Metric"
FP_C = "Capacitor_SMD:C_0402_1005Metric"
# SRV05-4 (hongjiacheng, JLCPCB Preferred Extended) on the USBLC6-2SC6 symbol:
# the same pins (5 = rail, 2 = GND, I/O on 1, 3, 4, 6), per its data sheet.
ESD_LCSC = "C7420376"
RES = {"0R": "C17168", "22R": "C25092", "1k": "C11702", "5.1k": "C25905", "10k": "C25744",
       "100k": "C25741"}

# CP2102 (not CP2102N) QFN-28 pins: CP2102/9 data sheet rev 1.8, table 9 and figure 2.
# (number, name, type, side, y). KiCad has no symbol for this part.
CP2102_PINS = [
    ("6", "VDD", "power_out", "L", 27.94), ("7", "REGIN", "power_in", "L", 25.4),
    ("8", "VBUS", "input", "L", 20.32), ("4", "D+", "bidirectional", "L", 15.24),
    ("5", "D-", "bidirectional", "L", 12.7), ("9", "~{RST}", "bidirectional", "L", 7.62),
    ("3", "GND", "power_in", "L", -25.4), ("29", "EP", "passive", "L", -27.94),
    ("26", "TXD", "output", "R", 27.94), ("25", "RXD", "input", "R", 25.4),
    ("24", "~{RTS}", "output", "R", 22.86), ("23", "~{CTS}", "input", "R", 20.32),
    ("28", "~{DTR}", "output", "R", 17.78), ("27", "~{DSR}", "input", "R", 15.24),
    ("1", "~{DCD}", "input", "R", 12.7), ("2", "~{RI}", "input", "R", 10.16),
    ("12", "SUSPEND", "output", "R", 5.08), ("11", "~{SUSPEND}", "output", "R", 2.54),
] + [(str(n), "NC", "no_connect", "R", -2.54 * (i + 1)) for i, n in enumerate([10] + list(range(13, 23)))]


# Slot side buffers, supplied from 3V3_SLOT. Their Ioff (partial power down)
# keeps the card from feeding a host that is off. Pins from the KiCad 74xGxx
# symbols (TI DCT and DBV packages).
LVC3G34_PINS = [("1", "1A", "input", "L", 2.54), ("6", "3A", "input", "L", 0), ("3", "2A", "input", "L", -2.54),
                ("8", "VCC", "power_in", "L", 5.08), ("4", "GND", "power_in", "L", -5.08),
                ("7", "1Y", "output", "R", 2.54), ("2", "3Y", "output", "R", 0), ("5", "2Y", "output", "R", -2.54)]
LVC2G07_PINS = [("1", "1A", "input", "L", 1.27), ("3", "2A", "input", "L", -1.27),
                ("5", "VCC", "power_in", "L", 3.81), ("2", "GND", "power_in", "L", -3.81),
                ("6", "1Y", "open_collector", "R", 1.27), ("4", "2Y", "open_collector", "R", -1.27)]

# name: (KiCad symbol for the fields, pins, half width, fields)
FLAT = {
    "CP2102-GM": ("Interface_USB:CP2102N-Axx-xQFN28", CP2102_PINS, 10.16, {
        "Value": "CP2102-GM", "Footprint": "Package_DFN_QFN:QFN-28-1EP_5x5mm_P0.5mm_EP3.25x3.25mm",
        "Datasheet": "https://www.silabs.com/documents/public/data-sheets/CP2102-9.pdf",
        "Description": "USB to UART bridge, QFN-28 (CP2102, not CP2102N)"}),
    "74LVC3G34": ("74xGxx:74LVC3G34", LVC3G34_PINS, 5.08, {
        "Footprint": "Package_SO:SSOP-8_2.95x2.8mm_P0.65mm"}),
    "74LVC2G07": ("74xGxx:74LVC2G07", LVC2G07_PINS, 5.08, {
        "Footprint": "Package_TO_SOT_SMD:SOT-23-6"}),
}


def flat_symbol(lib_dir, name):
    """A one-unit symbol: the fields of a KiCad symbol, a box and the given pins.
    The schematic generator places only unit 1, so multi-unit symbols are flattened."""
    src, pins, half, fields = FLAT[name]
    sym = symlib.load(lib_dir, src)
    sym[2:] = [x for x in sym[2:] if not (isinstance(x, list) and x[0] == "symbol")]
    for prop in find(sym, "property"):
        if prop[1] in fields:
            prop[2] = fields[prop[1]]
    ys = [y for *_, y in pins]
    font = [Sym("effects"), [Sym("font"), [Sym("size"), 1.27, 1.27]]]
    box = [Sym("rectangle"), [Sym("start"), -half, max(ys) + 2.54], [Sym("end"), half, min(ys) - 2.54],
           [Sym("stroke"), [Sym("width"), 0.254], [Sym("type"), Sym("default")]],
           [Sym("fill"), [Sym("type"), Sym("background")]]]
    sym.append([Sym("symbol"), name + "_0_1", box])
    sym.append([Sym("symbol"), name + "_1_1"] + [
        [Sym("pin"), Sym(kind), Sym("line"),
         [Sym("at"), -half - 2.54 if side == "L" else half + 2.54, y, 0 if side == "L" else 180],
         [Sym("length"), 2.54], [Sym("name"), pname, font], [Sym("number"), num, font]]
        for num, pname, kind, side, y in pins])
    sym[1] = "modem-sim:" + name
    return sym


def write_library(lib_dir, path):
    syms = []
    for name in FLAT:
        sym = flat_symbol(lib_dir, name)
        sym[1] = name
        syms.append(sym)
    tree = [Sym("kicad_symbol_lib"), [Sym("version"), 20241209],
            [Sym("generator"), "kicad_symbol_editor"], [Sym("generator_version"), "9.0"]] + syms
    with open(path, "w", encoding="utf-8") as f:
        f.write(dump(tree) + "\n")


def build(lib_dir):
    s = Schematic(lib_dir, PROJECT, "Modem simulator, mPCIe card", "A")
    for name in FLAT:
        s.add_symbol("modem-sim:" + name, flat_symbol(lib_dir, name))

    def r(ref, value, x, y, a, b):
        s.part(ref, "Device:R", value, x, y, {"1": a, "2": b}, FP_R, RES[value])

    def c(ref, value, x, y, a, b="GND", fp=FP_C, lcsc="C1525"):
        s.part(ref, "Device:C", value, x, y, {"1": a, "2": b}, fp, lcsc)

    def flag(n, x, y, net):
        s.part("#FLG%02d" % n, "power:PWR_FLAG", "PWR_FLAG", x, y, {"1": net}, in_bom=False)

    # ------------------------------------------------------------ module
    s.text(25, 22, "ESP32-S3 module")
    s.part("U1", "RF_Module:ESP32-S3-MINI-1", "ESP32-S3-MINI-1-N8", 76.2, 88.9, {
        "3V3": "+3V3", "GND": "GND", "EN": "EN", "IO0": "BOOT",
        "USB_D-": "USB_MCU_DN", "USB_D+": "USB_MCU_DP",
        "TXD0": "DBG_TX", "RXD0": "DBG_RX",
        "IO17": "MDM_TX_MCU", "IO18": "MDM_RX_MCU", "IO8": "MDM_RTS_MCU", "IO9": "MDM_CTS_MCU",
        "IO7": "RI_MCU", "IO6": "DTR_MCU", "IO4": "PERST_MCU", "IO5": "WDIS_MCU",
        "IO15": "LED_WWAN_MCU", "IO16": "WAKE_MCU",
    }, "RF_Module:ESP32-S2-MINI-1", "C2913206")
    c("C1", "100nF", 30.48, 152.4, "+3V3")
    c("C2", "100nF", 38.1, 152.4, "+3V3")
    c("C13", "10uF", 45.72, 152.4, "+3V3", fp="Capacitor_SMD:C_0603_1608Metric", lcsc="C19702")
    c("C14", "22uF", 53.34, 152.4, "+3V3", fp="Capacitor_SMD:C_0805_2012Metric", lcsc="C45783")
    r("R3", "10k", 68.58, 152.4, "+3V3", "EN")
    c("C9", "1uF", 76.2, 152.4, "EN", lcsc="C52923")
    r("R4", "10k", 83.82, 152.4, "+3V3", "BOOT")
    sw = "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A"
    s.part("SW1", "Switch:SW_Push", "BOOT", 40.64, 185.42, {"1": "BOOT", "2": "GND"}, sw, "C318884")
    s.part("SW2", "Switch:SW_Push", "RESET", 78.74, 185.42, {"1": "EN", "2": "GND"}, sw, "C318884")

    # ------------------------------------------------------ slot connector
    s.text(140, 22, "Mini PCIe card edge (pin functions of the Quectel cards)")
    s.part("J1", "Connector:Bus_PCI_Express_Mini", "mPCIe card edge", 190.5, 88.9, {
        "1": "WAKE_N", "2": "3V3_SLOT", "39": "3V3_SLOT", "41": "3V3_SLOT", "52": "3V3_SLOT",
        "GND": "GND",
        "11": "MDM_RX_SLOT", "13": "MDM_TX_SLOT", "23": "MDM_CTS_SLOT", "25": "MDM_RTS_SLOT",
        "17": "RI_SLOT", "31": "DTR_SLOT", "20": "WDIS_SLOT", "22": "PERST_SLOT",
        "36": "USB_SLOT_DN", "38": "USB_SLOT_DP", "42": "LED_WWAN_N",
    }, "modem-sim:mPCIe_Card_Edge_Full", in_bom=False)
    # Inputs from the host: 1k protection, 10k pull-up to the slot 3.3 V on the
    # control inputs (to the slot rail, so that a host that is off is not fed and
    # reads as PERST# low = modem off).
    x = 139.7
    for i, (ref, slot, mcu) in enumerate([("R12", "MDM_RX_SLOT", "MDM_RX_MCU"),
                                          ("R13", "MDM_CTS_SLOT", "MDM_CTS_MCU"),
                                          ("R14", "DTR_SLOT", "DTR_MCU"),
                                          ("R15", "PERST_SLOT", "PERST_MCU"),
                                          ("R16", "WDIS_SLOT", "WDIS_MCU")]):
        r(ref, "1k", x + i * 7.62, 185.42, slot, mcu)
    for i, (ref, slot, mcu) in enumerate([("R19", "MDM_TX_SLOT", "MDM_TX_BUF"),
                                          ("R20", "MDM_RTS_SLOT", "MDM_RTS_BUF"),
                                          ("R21", "RI_SLOT", "RI_BUF")]):
        r(ref, "22R", x + (i + 6) * 7.62, 185.42, slot, mcu)
    for i, (ref, net) in enumerate([("R7", "DTR_SLOT"), ("R8", "PERST_SLOT"), ("R9", "WDIS_SLOT")]):
        r(ref, "10k", x + (i + 10) * 7.62, 185.42, "3V3_SLOT", net)
    c("C4", "100nF", x + 14 * 7.62, 185.42, "3V3_SLOT")
    c("C12", "10uF", x + 15 * 7.62, 185.42, "3V3_SLOT", fp="Capacitor_SMD:C_0603_1608Metric",
      lcsc="C19702")
    s.part("J3", "Connector_Generic:Conn_01x06", "Test header", 111.76, 259.08, {
        "1": "+3V3", "2": "GND", "3": "MDM_TX_SLOT", "4": "MDM_RX_SLOT", "5": "MDM_RTS_SLOT",
        "6": "MDM_CTS_SLOT",
    }, "Connector_PinHeader_1.27mm:PinHeader_1x06_P1.27mm_Vertical", dnp=True, in_bom=False)

    # ------------------------------------------------- slot output buffers
    # Outputs to the host go through buffers supplied from the slot 3.3 V. With
    # the host off, the buffers have no supply and Ioff keeps their outputs off.
    s.text(345, 22, "Slot outputs: no current into a host that is off")
    s.part("U6", "modem-sim:74LVC3G34", "SN74LVC3G34DCTR", 370.84, 45.72, {
        "1A": "MDM_TX_MCU", "1Y": "MDM_TX_BUF", "2A": "MDM_RTS_MCU", "2Y": "MDM_RTS_BUF",
        "3A": "RI_MCU", "3Y": "RI_BUF", "VCC": "3V3_SLOT", "GND": "GND",
    }, "Package_SO:SSOP-8_2.95x2.8mm_P0.65mm", "C139356")
    s.part("U7", "modem-sim:74LVC2G07", "SN74LVC2G07DBVR", 370.84, 76.2, {
        "1A": "LED_WWAN_MCU", "1Y": "LED_WWAN_N", "2A": "WAKE_MCU", "2Y": "WAKE_N",
        "VCC": "3V3_SLOT", "GND": "GND",
    }, "Package_TO_SOT_SMD:SOT-23-6", "C37708")
    c("C17", "100nF", 391.16, 45.72, "3V3_SLOT")
    c("C18", "100nF", 391.16, 76.2, "3V3_SLOT")
    # The open-drain buffer inputs need a defined level while the ESP32 boots.
    r("R24", "10k", 347.98, 99.06, "+3V3", "LED_WWAN_MCU")
    r("R25", "10k", 355.6, 99.06, "+3V3", "WAKE_MCU")

    # ------------------------------------------------------------ slot USB
    s.text(262, 22, "Slot USB (phase 2 firmware)")
    s.part("U4", "Power_Protection:USBLC6-2SC6", "SRV05-4", 279.4, 45.72, {
        "1": "USB_SLOT_DN", "6": "USB_SLOT_DN", "3": "USB_SLOT_DP", "4": "USB_SLOT_DP",
        "5": "3V3_SLOT", "2": "GND",
    }, "Package_TO_SOT_SMD:SOT-23-6", ESD_LCSC)
    r("R22", "0R", 314.96, 45.72, "USB_SLOT_DN", "USB_MCU_DN")
    r("R23", "0R", 322.58, 45.72, "USB_SLOT_DP", "USB_MCU_DP")

    # ----------------------------------------------------------- debug USB
    s.text(262, 78, "Debug and program port (USB-C, CP2102 on UART0)")
    s.part("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", 269.24, 114.3, {
        "VBUS": "VBUS", "GND": "GND", "SHIELD": "GND", "CC1": "CC1", "CC2": "CC2",
        "D+": "DBG_DP", "D-": "DBG_DN",
    }, "modem-sim:USB_C_Receptacle_ShouHan_TYPE-C_16P_QTWT", "C5187472")
    r("R1", "5.1k", 302.26, 101.6, "CC1", "GND")
    r("R2", "5.1k", 309.88, 101.6, "CC2", "GND")
    c("C5", "100nF", 317.5, 101.6, "VBUS")
    s.part("U5", "Power_Protection:USBLC6-2SC6", "SRV05-4", 345.44, 104.14, {
        "1": "DBG_DN", "6": "DBG_DN", "3": "DBG_DP", "4": "DBG_DP", "5": "VBUS", "2": "GND",
    }, "Package_TO_SOT_SMD:SOT-23-6", ESD_LCSC)
    # CP2102 bus-powered (as in the owner's EasyEDA design): REGIN and VBUS on
    # USB VBUS, so the bridge only runs while the debug cable is in. VDD is the
    # internal 3.3 V regulator output. Caps per data sheet section 10, figure 6.
    # RST and the unused modem inputs may be left open (table 9).
    s.part("U2", "modem-sim:CP2102-GM", "CP2102-GMR", 284.48, 172.72, {
        "VDD": "BRIDGE_3V3", "REGIN": "VBUS", "VBUS": "VBUS", "GND": "GND", "EP": "GND",
        "D+": "DBG_DP", "D-": "DBG_DN",
        "TXD": "DBG_RX", "RXD": "DBG_TX", "~{DTR}": "DBG_DTR", "~{RTS}": "DBG_RTS",
    }, "Package_DFN_QFN:QFN-28-1EP_5x5mm_P0.5mm_EP3.25x3.25mm", "C6568")
    c("C3", "100nF", 317.5, 152.4, "BRIDGE_3V3")
    c("C15", "4.7uF", 317.5, 137.16, "BRIDGE_3V3", fp="Capacitor_SMD:C_0603_1608Metric", lcsc="C19666")
    c("C16", "1uF", 325.12, 137.16, "VBUS", lcsc="C52923")
    # Automatic download circuit
    sot = "Package_TO_SOT_SMD:SOT-23"
    r("R5", "10k", 332.74, 152.4, "DBG_DTR", "Q2_B")
    r("R6", "10k", 340.36, 152.4, "DBG_RTS", "Q3_B")
    s.part("Q2", "Transistor_BJT:SS8050", "SS8050", 337.82, 187.96,
           {"B": "Q2_B", "E": "DBG_RTS", "C": "EN"}, sot, "C2150")
    s.part("Q3", "Transistor_BJT:SS8050", "SS8050", 375.92, 187.96,
           {"B": "Q3_B", "E": "DBG_DTR", "C": "BOOT"}, sot, "C2150")

    # --------------------------------------------------------------- power
    s.text(130, 215, "Power: slot 3.3 V through Q1, or USB through D1 and U3")
    s.part("Q1", "Transistor_FET:AO3401A", "AO3401A", 152.4, 248.92,
           {"G": "VBUS", "D": "3V3_SLOT", "S": "+3V3"}, sot, "C15127")
    r("R10", "100k", 177.8, 248.92, "VBUS", "GND")
    s.part("D1", "Device:D_Schottky", "B5819W", 198.12, 233.68, {"A": "VBUS", "K": "VIN_LDO"},
           "Diode_SMD:D_SOD-123", "C8598")
    s.part("U3", "Regulator_Linear:TLV75733PDBV", "TLV75733PDBVR", 220.98, 259.08, {
        "IN": "VIN_LDO", "EN": "VIN_LDO", "GND": "GND", "OUT": "+3V3",
    }, "Package_TO_SOT_SMD:SOT-23-5", "C485517")
    c("C10", "1uF", 248.92, 248.92, "VIN_LDO", lcsc="C52923")
    c("C11", "1uF", 256.54, 248.92, "+3V3", lcsc="C52923")
    flag(1, 271.78, 238.76, "GND")
    flag(2, 271.78, 254, "3V3_SLOT")
    flag(3, 271.78, 269.24, "VIN_LDO")
    flag(4, 271.78, 223.52, "VBUS")

    # ---------------------------------------------------------- indicators
    s.text(25, 215, "Indicators")
    led = "LED_SMD:LED_0603_1608Metric"
    r("R17", "1k", 30.48, 238.76, "+3V3", "LED1_A")
    s.part("LED1", "Device:LED", "Red, power", 55.88, 238.76, {"A": "LED1_A", "K": "GND"}, led, "C2286")
    r("R18", "1k", 30.48, 264.16, "+3V3", "LED2_A")
    s.part("LED2", "Device:LED", "White, registered", 55.88, 264.16,
           {"A": "LED2_A", "K": "LED_WWAN_MCU"}, led, "C2290")

    s.check()
    return s


def main():
    lib_dir, out_dir = sys.argv[1], sys.argv[2]
    s = build(lib_dir)
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, PROJECT + ".kicad_sch"), "w", encoding="utf-8") as f:
        f.write(s.render())
    write_library(lib_dir, os.path.join(out_dir, "..", "lib", "modem-sim.kicad_sym"))
    print("%d parts, %d nets" % (len(s.refs), len(s.nets)))


if __name__ == "__main__":
    main()
