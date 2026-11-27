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
RES = {"0R": "C17168", "22R": "C25092", "1k": "C11702", "5.1k": "C25905", "10k": "C25744",
       "100k": "C25741"}


def ch340c_3v3(lib_dir):
    """CH340C for a 3.3 V supply. The datasheet connects V3 to VCC in this
    condition, so V3 is a passive pin here. In the KiCad library it is a
    power output, which gives an ERC error when the regulator drives the net."""
    sym = symlib.load(lib_dir, "Interface_USB:CH340C")
    for sub in find(sym, "symbol"):
        for pin in find(sub, "pin"):
            if first(pin, "name")[1] == "V3":
                pin[1] = Sym("passive")
    return symlib.rename(sym, "CH340C", "CH340C_3V3")


def write_library(lib_dir, path):
    sym = ch340c_3v3(lib_dir)
    sym[1] = "CH340C_3V3"
    tree = [Sym("kicad_symbol_lib"), [Sym("version"), 20241209],
            [Sym("generator"), "kicad_symbol_editor"], [Sym("generator_version"), "9.0"], sym]
    with open(path, "w", encoding="utf-8") as f:
        f.write(dump(tree) + "\n")


def build(lib_dir):
    s = Schematic(lib_dir, PROJECT, "Modem simulator, mPCIe card", "A")
    s.add_symbol("modem-sim:CH340C_3V3", ch340c_3v3(lib_dir))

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
        "IO15": "LED_WWAN_N", "IO16": "WAKE_N",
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
    # Inputs from the host: 1k protection, 10k pull-up on the control inputs.
    x = 139.7
    for i, (ref, slot, mcu) in enumerate([("R12", "MDM_RX_SLOT", "MDM_RX_MCU"),
                                          ("R13", "MDM_CTS_SLOT", "MDM_CTS_MCU"),
                                          ("R14", "DTR_SLOT", "DTR_MCU"),
                                          ("R15", "PERST_SLOT", "PERST_MCU"),
                                          ("R16", "WDIS_SLOT", "WDIS_MCU")]):
        r(ref, "1k", x + i * 7.62, 185.42, slot, mcu)
    for i, (ref, slot, mcu) in enumerate([("R19", "MDM_TX_SLOT", "MDM_TX_MCU"),
                                          ("R20", "MDM_RTS_SLOT", "MDM_RTS_MCU"),
                                          ("R21", "RI_SLOT", "RI_MCU")]):
        r(ref, "22R", x + (i + 6) * 7.62, 185.42, slot, mcu)
    for i, (ref, net) in enumerate([("R7", "DTR_MCU"), ("R8", "PERST_MCU"), ("R9", "WDIS_MCU")]):
        r(ref, "10k", x + (i + 10) * 7.62, 185.42, "+3V3", net)
    c("C4", "100nF", x + 14 * 7.62, 185.42, "3V3_SLOT")
    c("C12", "10uF", x + 15 * 7.62, 185.42, "3V3_SLOT", fp="Capacitor_SMD:C_0603_1608Metric",
      lcsc="C19702")
    s.part("J3", "Connector_Generic:Conn_01x06", "Test header", 111.76, 259.08, {
        "1": "+3V3", "2": "GND", "3": "MDM_TX_SLOT", "4": "MDM_RX_SLOT", "5": "MDM_RTS_SLOT",
        "6": "MDM_CTS_SLOT",
    }, "Connector_PinHeader_1.27mm:PinHeader_1x06_P1.27mm_Vertical", dnp=True, in_bom=False)

    # ------------------------------------------------------------ slot USB
    s.text(262, 22, "Slot USB (phase 2 firmware)")
    s.part("U4", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", 279.4, 45.72, {
        "1": "USB_SLOT_DN", "6": "USB_SLOT_DN", "3": "USB_SLOT_DP", "4": "USB_SLOT_DP",
        "5": "3V3_SLOT", "2": "GND",
    }, "Package_TO_SOT_SMD:SOT-23-6", "C7519")
    r("R22", "0R", 314.96, 45.72, "USB_SLOT_DN", "USB_MCU_DN")
    r("R23", "0R", 322.58, 45.72, "USB_SLOT_DP", "USB_MCU_DP")

    # ----------------------------------------------------------- debug USB
    s.text(262, 78, "Debug and program port (USB-C, CH340C on UART0)")
    s.part("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", 269.24, 114.3, {
        "VBUS": "VBUS", "GND": "GND", "SHIELD": "GND", "CC1": "CC1", "CC2": "CC2",
        "D+": "DBG_DP", "D-": "DBG_DN",
    }, "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12", "C165948")
    r("R1", "5.1k", 302.26, 101.6, "CC1", "GND")
    r("R2", "5.1k", 309.88, 101.6, "CC2", "GND")
    c("C5", "100nF", 317.5, 101.6, "VBUS")
    s.part("U5", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", 345.44, 104.14, {
        "1": "DBG_DN", "6": "DBG_DN", "3": "DBG_DP", "4": "DBG_DP", "5": "VBUS", "2": "GND",
    }, "Package_TO_SOT_SMD:SOT-23-6", "C7519")
    s.part("U2", "modem-sim:CH340C_3V3", "CH340C", 284.48, 172.72, {
        "VCC": "+3V3", "V3": "+3V3", "GND": "GND", "UD+": "DBG_DP", "UD-": "DBG_DN",
        "TXD": "DBG_RX", "RXD": "DBG_TX", "~{DTR}": "CH_DTR", "~{RTS}": "CH_RTS",
    }, "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm", "C84681")
    c("C3", "100nF", 317.5, 152.4, "+3V3")
    # Automatic download circuit
    sot = "Package_TO_SOT_SMD:SOT-23"
    r("R5", "10k", 332.74, 152.4, "CH_DTR", "Q2_B")
    r("R6", "10k", 340.36, 152.4, "CH_RTS", "Q3_B")
    s.part("Q2", "Transistor_BJT:SS8050", "SS8050", 337.82, 187.96,
           {"B": "Q2_B", "E": "CH_RTS", "C": "EN"}, sot, "C2150")
    s.part("Q3", "Transistor_BJT:SS8050", "SS8050", 375.92, 187.96,
           {"B": "Q3_B", "E": "CH_DTR", "C": "BOOT"}, sot, "C2150")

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

    # ---------------------------------------------------------- indicators
    s.text(25, 215, "Indicators")
    led = "LED_SMD:LED_0603_1608Metric"
    r("R17", "1k", 30.48, 238.76, "+3V3", "LED1_A")
    s.part("LED1", "Device:LED", "Red, power", 55.88, 238.76, {"A": "LED1_A", "K": "GND"}, led, "C2286")
    r("R18", "1k", 30.48, 264.16, "+3V3", "LED2_A")
    s.part("LED2", "Device:LED", "Green, registered", 55.88, 264.16,
           {"A": "LED2_A", "K": "LED_WWAN_N"}, led, "C72043")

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
