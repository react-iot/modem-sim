#!/usr/bin/env python3
"""Make the mPCIe PCB from the netlist: board setup, footprints, nets, placement.

Usage (KiCad's own Python, which has the pcbnew module):
  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3 \
      hardware/gen/gen_pcb.py

Reads  mpcie/out/modem-sim-mpcie.net (from build.sh)
Writes mpcie/modem-sim-mpcie.kicad_pcb  (no tracks: routing is done in KiCad)

The placement is a first proposal. A person must review it before routing.
ponytail: the script overwrites the board. After routing starts, stop using it
and edit the board in KiCad (as with the schematic generator).
"""
import os
import sys

import pcbnew as p

sys.path.insert(0, os.path.dirname(__file__))
import sexpr  # noqa: E402

HW = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
NET = os.path.join(HW, "mpcie/out/modem-sim-mpcie.net")
OUT = os.path.join(HW, "mpcie/modem-sim-mpcie.kicad_pcb")
LIBS = {"modem-sim": os.path.join(HW, "lib/modem-sim.pretty")}
SYS_LIBS = os.environ.get("KICAD_FOOTPRINTS",
                          "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints")

ORIGIN = (100.0, 150.0)   # J1 origin (card edge, centre line) on the sheet
HALF, LENGTH = 15.0, 50.95
PART_ZONE_Y = -3.8        # no parts between here and the card edge (fingers, socket)
LATCH = 5.8               # corner areas for the socket latch and the screws

# U1 lies sideways with the antenna at the right long edge, so the screws and
# the socket latch at the far end stay out of its keepout. Espressif's keepout
# (antenna end, plus 15 mm along the edge each side) is 45.4 mm long; the space
# between the right screw hole and the right fingers is 44.2 mm. The keepout
# clears the fingers and reaches 1.2 mm over the screw hole (an accepted DRC error).
U1_X, U1_Y = 5.0, -25.25   # module centre: antenna end 0.2 mm inside the right edge

# ref: (x, y, rotation). Card coordinates: x right, y up is negative, origin at
# the card edge centre. The fingers are at y = 0, the far end at y = -50.95.
# Nothing may go right of x = 10.25 (antenna keepout), except U1.
PLACE = {
    "J1": (0, 0, 0),
    "U1": (U1_X, U1_Y, 270),
    # Far end: USB-UART bridge, auto download, BOOT and RESET, module decoupling.
    "U2": (-4.0, -47.6, 0), "C15": (1.0, -49.4, 0), "C3": (1.0, -47.6, 0), "C16": (1.0, -45.9, 0),
    "Q2": (5.0, -48.6, 0), "Q3": (5.0, -44.8, 0), "R5": (8.0, -48.6, 90), "R6": (8.0, -44.8, 90),
    "SW1": (-11.0, -40.5, 0), "SW2": (-2.0, -40.5, 0), "R4": (-11.0, -44.6, 0),
    "R3": (3.4, -40.5, 90), "C9": (4.6, -40.5, 90),
    "C1": (3.0, -35.0, 0), "C2": (3.0, -36.2, 0),
    "J3": (7.8, -41.8, 0),  # test header (not fitted)
    # Left edge: USB-C (opening outwards), CC resistors, ESD array, VBUS diode.
    "J2": (-11.4, -27.0, 270), "R1": (-12.0, -33.6, 0), "R2": (-9.5, -33.6, 0), "C5": (-7.2, -33.6, 0),
    "U5": (-11.4, -19.3, 0), "D1": (-11.5, -15.6, 0),
    # Power: LDO from VBUS, P-FET from the slot 3.3 V.
    "C10": (-8.0, -15.6, 90), "U3": (-5.0, -15.6, 0), "C14": (-1.3, -15.4, 90),
    "C13": (0.8, -15.4, 90), "C11": (2.6, -15.4, 90),
    "Q1": (8.0, -8.6, 0), "R10": (9.4, -14.6, 90), "C12": (7.8, -5.0, 0), "C4": (5.4, -5.0, 90),
    # Slot USB: ESD array and the 0R links.
    "U4": (4.2, -9.0, 90), "R22": (6.8, -12.2, 90), "R23": (8.0, -12.2, 90),
    # Slot signals: series resistors in a row above the fingers, pull-ups above them.
    "R12": (-8.6, -5.0, 90), "R19": (-7.4, -5.0, 90), "R21": (-2.6, -5.0, 90),
    "R16": (-1.4, -5.0, 90), "R15": (-0.2, -5.0, 90), "R13": (1.0, -5.0, 90),
    "R20": (2.2, -5.0, 90), "R14": (3.4, -5.0, 90),
    "R9": (-1.4, -7.4, 90), "R8": (-0.2, -7.4, 90), "R7": (1.0, -7.4, 90),
    # Indicators.
    "LED1": (-12.6, -5.0, 0), "R17": (-12.6, -6.6, 0),
    "LED2": (-12.6, -8.2, 0), "R18": (-12.6, -9.8, 0),
    # Slot output buffers (supplied from the slot 3.3 V) between the ESP32 and the row.
    "U6": (-6.4, -11.0, 0), "C17": (-10.0, -8.0, 90),
    "U7": (-1.5, -11.0, 0), "C18": (1.65, -12.0, 0), "R24": (1.6, -13.3, 0), "R25": (3.6, -13.3, 0),
}


def load_netlist():
    root = sexpr.parse(open(NET, encoding="utf-8").read())
    comps = {}
    for c in sexpr.find(sexpr.first(root, "components"), "comp"):
        ref = sexpr.first(c, "ref")[1]
        comps[ref] = dict(value=sexpr.first(c, "value")[1],
                          footprint=sexpr.first(c, "footprint")[1],
                          uuid=sexpr.first(c, "tstamps")[1])
    nets = {}
    for n in sexpr.find(sexpr.first(root, "nets"), "net"):
        name = sexpr.first(n, "name")[1]
        for node in sexpr.find(n, "node"):
            nets[(sexpr.first(node, "ref")[1], sexpr.first(node, "pin")[1])] = name
    return comps, nets


def footprint(fpid):
    lib, name = fpid.split(":")
    path = LIBS.get(lib, os.path.join(SYS_LIBS, lib + ".pretty"))
    fp = p.FootprintLoad(path, name)
    if fp is None:
        raise SystemExit("footprint not found: " + fpid)
    fp.SetFPID(p.LIB_ID(lib, name))
    return fp


def mm(v):
    return p.FromMM(v)


def place(fp, x, y, rot):
    fp.SetOrientationDegrees(rot)
    fp.SetPosition(p.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y)))


def box(fp, layer=p.F_CrtYd):
    """Courtyard box in card coordinates (x1, y1, x2, y2)."""
    cy = fp.GetCourtyard(layer)
    b = cy.BBox() if cy.OutlineCount() else fp.GetBoundingBox(False)
    return (p.ToMM(b.GetLeft()) - ORIGIN[0], p.ToMM(b.GetTop()) - ORIGIN[1],
            p.ToMM(b.GetRight()) - ORIGIN[0], p.ToMM(b.GetBottom()) - ORIGIN[1])


def fab_box(fp):
    xs, ys = [], []
    for g in fp.GraphicalItems():
        if g.GetLayer() == p.F_Fab:
            b = g.GetBoundingBox()
            xs += [p.ToMM(b.GetLeft()), p.ToMM(b.GetRight())]
            ys += [p.ToMM(b.GetTop()), p.ToMM(b.GetBottom())]
    return (min(xs) - ORIGIN[0], min(ys) - ORIGIN[1], max(xs) - ORIGIN[0], max(ys) - ORIGIN[1])


def check(fps):
    """Courtyard overlaps and parts outside the allowed area. Returns problems."""
    probs = []
    boxes = {}
    for ref, fp in fps.items():
        if ref == "J1":
            continue
        boxes[ref] = fab_box(fp) if ref == "U1" else box(fp)
    for ref, (x1, y1, x2, y2) in boxes.items():
        over = 0.6 if ref == "J2" else 0  # the USB-C shell may overhang the edge
        if x1 < -HALF - over or x2 > HALF or y1 < -LENGTH or y2 > PART_ZONE_Y:
            probs.append("%s outside the part area %s" % (ref, tuple(round(v, 2) for v in boxes[ref])))
        if x2 > 10.25 and ref not in ("U1",):
            probs.append("%s in the antenna keepout" % ref)
        if (abs(x1) > HALF - LATCH or abs(x2) > HALF - LATCH) and y1 < -LENGTH + LATCH and ref != "U1":
            probs.append("%s in a latch area" % ref)
    refs = sorted(boxes)
    for i, a in enumerate(refs):
        for b in refs[i + 1:]:
            A, B = boxes[a], boxes[b]
            if A[0] < B[2] and B[0] < A[2] and A[1] < B[3] and B[1] < A[3]:
                probs.append("overlap %s %s" % (a, b))
    return probs


def main():
    # ponytail: the board is edited by hand since 2026-11-28; this script only made the first placement.
    if os.path.exists(OUT) and "--force" not in sys.argv:
        raise SystemExit(OUT + " exists and is edited by hand. Use --force to overwrite it.")
    comps, pin_nets = load_netlist()
    board = p.CreateEmptyBoard()
    board.SetCopperLayerCount(4)
    ds = board.GetDesignSettings()
    ds.SetBoardThickness(mm(1.0))

    nets = {}
    for name in sorted(set(pin_nets.values())):
        ni = p.NETINFO_ITEM(board, name)
        board.Add(ni)
        nets[name] = ni

    fps = {}
    for ref, c in comps.items():
        fp = footprint(c["footprint"])
        fp.SetReference(ref)
        fp.SetValue(c["value"])
        fp.SetPath(p.KIID_PATH("/" + c["uuid"]))
        board.Add(fp)
        for pad in fp.Pads():
            name = pin_nets.get((ref, pad.GetNumber()))
            if name:
                pad.SetNet(nets[name])
        fps[ref] = fp

    missing = set(comps) - set(PLACE)
    if missing:
        raise SystemExit("no position for: " + " ".join(sorted(missing)))
    for ref, (x, y, rot) in PLACE.items():
        place(fps[ref], x, y, rot)
    fps["J1"].SetLocked(True)

    probs = check(fps)
    for msg in probs:
        print("PLACEMENT:", msg)
    board.Save(OUT)
    print("wrote", OUT, "-", len(fps), "footprints,", len(nets), "nets")
    return 1 if probs else 0


if __name__ == "__main__":
    sys.exit(main())
