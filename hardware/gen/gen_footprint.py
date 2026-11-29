#!/usr/bin/env python3
"""Generate the footprint of the full-size Mini PCIe card edge.

Usage: gen_footprint.py <output .kicad_mod> [<KiCad footprint dir>]
With the KiCad footprint directory it also makes the USB-C footprint (usb_c()).

The footprint has the 52 contact fingers, the card outline on Edge.Cuts and
the two mounting holes. The origin is on the card edge, at the centre line.

Dimensions: PCI Express Mini Card Electromechanical Specification rev 1.2,
as used in the mpcie-full-card footprint of the public FT4232-mpcie project,
and compared with the contact positions of the KiCad socket footprint
Connector_PCBEdge:BUS_PCI_Express_Mini. Do a check against the specification
before the first order.
"""
import re
import sys
import uuid

NS = uuid.UUID("6f1d3c52-8f0a-4c56-9d57-6d6f64656d73")
PITCH = 0.8
PAD_W, PAD_L, PAD_Y = 0.6, 2.0, -1.55
WIDTH, LENGTH = 30.0, 50.95
TONGUE = 12.85      # half width of the connector tongue
SHOULDER_Y = -3.2   # the card becomes 30 mm wide here
FILLET = 0.8
KEY_X1, KEY_X2, KEY_Y = -4.5, -3.0, -3.25  # key notch, with a round end
HOLE_X, HOLE_Y, HOLE_D = 12.1, -48.05, 2.6
# Plated, exposed ring on both sides, on GND through the symbol's MP pin: the
# screws ground the card to the host. 5.0 mm leaves 0.4 mm to the board edges
# (centre 2.9 mm from each edge, edge clearance rule 0.3 mm).
HOLE_PAD = 5.0
KEEPOUT = 5.8       # area that the socket latch and the screws use


def uid(*key):
    return str(uuid.uuid5(NS, "mpcie-edge/" + "/".join(str(k) for k in key)))


def pad_x(number):
    """Centre of a finger. Odd numbers are on the top side."""
    index = (number - 1) // 2
    x = -11.7 + index * PITCH
    if number % 2 == 0:
        x += PITCH / 2
    if number >= 17:
        x += 4.0 - PITCH  # the key takes the place of four positions
    return round(x, 3)


def line(a, b, layer, width=0.05):
    return ('\t(fp_line (start %g %g) (end %g %g) (stroke (width %g) (type solid)) (layer "%s") (uuid "%s"))'
            % (a[0], a[1], b[0], b[1], width, layer, uid("line", a, b, layer)))


def arc(a, mid, b, layer, width=0.05):
    return ('\t(fp_arc (start %g %g) (mid %g %g) (end %g %g) (stroke (width %g) (type solid)) (layer "%s") (uuid "%s"))'
            % (a[0], a[1], mid[0], mid[1], b[0], b[1], width, layer, uid("arc", a, b, layer)))


def build():
    out = ['(footprint "mPCIe_Card_Edge_Full"', '\t(version 20241229)', '\t(generator "modem-sim-gen")',
           '\t(generator_version "9.0")', '\t(layer "F.Cu")',
           '\t(descr "Full-size PCI Express Mini Card (30 x 50.95 mm): edge fingers, outline and mounting holes. PCB thickness 1.0 mm.")',
           '\t(tags "mini pcie mpcie card edge")']
    for name, text, y, layer, hide in [("Reference", "REF**", -8, "F.SilkS", False),
                                       ("Value", "mPCIe_Card_Edge_Full", -6, "F.Fab", False),
                                       ("Datasheet", "", 0, "F.Fab", True),
                                       ("Description", "", 0, "F.Fab", True)]:
        out.append('\t(property "%s" "%s" (at 0 %g 0) (layer "%s")%s (uuid "%s") (effects (font (size 1 1) (thickness 0.15))))'
                   % (name, text, y, layer, " (hide yes)" if hide else "", uid("prop", name)))
    out.append('\t(attr exclude_from_pos_files exclude_from_bom)')

    m = FILLET * 0.70710678
    half = WIDTH / 2
    key_mid = ((KEY_X1 + KEY_X2) / 2, KEY_Y - (KEY_X2 - KEY_X1) / 2)
    e = "Edge.Cuts"
    out += [
        line((-TONGUE, 0), (KEY_X1, 0), e),
        line((KEY_X1, 0), (KEY_X1, KEY_Y), e),
        arc((KEY_X1, KEY_Y), key_mid, (KEY_X2, KEY_Y), e),
        line((KEY_X2, KEY_Y), (KEY_X2, 0), e),
        line((KEY_X2, 0), (TONGUE, 0), e),
        line((TONGUE, 0), (TONGUE, SHOULDER_Y + FILLET), e),
        arc((TONGUE, SHOULDER_Y + FILLET), (TONGUE + FILLET - m, SHOULDER_Y + FILLET - m),
            (TONGUE + FILLET, SHOULDER_Y), e),
        line((TONGUE + FILLET, SHOULDER_Y), (half, SHOULDER_Y), e),
        line((half, SHOULDER_Y), (half, -LENGTH), e),
        line((half, -LENGTH), (-half, -LENGTH), e),
        line((-half, -LENGTH), (-half, SHOULDER_Y), e),
        line((-half, SHOULDER_Y), (-TONGUE - FILLET, SHOULDER_Y), e),
        arc((-TONGUE - FILLET, SHOULDER_Y), (-TONGUE - FILLET + m, SHOULDER_Y + FILLET - m),
            (-TONGUE, SHOULDER_Y + FILLET), e),
        line((-TONGUE, SHOULDER_Y + FILLET), (-TONGUE, 0), e),
    ]
    # Areas near the mounting holes where the socket latch touches the card.
    for sx in (-1, 1):
        x1, x2 = sx * half, sx * (half - KEEPOUT)
        y1, y2 = -LENGTH, -LENGTH + KEEPOUT
        for a, b in [((x1, y1), (x2, y1)), ((x2, y1), (x2, y2)), ((x2, y2), (x1, y2)), ((x1, y2), (x1, y1))]:
            out.append(line(a, b, "Dwgs.User", 0.1))
    out.append('\t(fp_text user "No parts: latch and screw area" (at 0 %g 0) (layer "Dwgs.User") (uuid "%s") (effects (font (size 0.8 0.8) (thickness 0.1))))'
               % (-LENGTH + 2, uid("text", "keepout")))
    out.append('\t(fp_text user "Gold fingers: ENIG or hard gold, chamfer the card edge" (at 3 %g 0) (layer "Cmts.User") (uuid "%s") (effects (font (size 0.8 0.8) (thickness 0.1))))'
               % (-4.5, uid("text", "fingers")))

    for n in range(1, 53):
        side = "F" if n % 2 else "B"
        out.append('\t(pad "%d" smd rect (at %g %g) (size %g %g) (layers "%s.Cu" "%s.Mask") (uuid "%s"))'
                   % (n, pad_x(n), PAD_Y, PAD_W, PAD_L, side, side, uid("pad", n)))
    for sx in (-1, 1):
        out.append('\t(pad "MP" thru_hole circle (at %g %g) (size %g %g) (drill %g) (layers "*.Cu" "*.Mask") (uuid "%s"))'
                   % (sx * HOLE_X, HOLE_Y, HOLE_PAD, HOLE_PAD, HOLE_D, uid("hole", sx)))
    out.append(')')
    return "\n".join(out) + "\n"


def usb_c(hro):
    """SH-U262-161N-4BVC11 (LCSC C22383468, through-hole shell) from KiCad's HRO
    TYPE-C-31-M-12: LCSC's EasyEDA land pattern moved into the HRO frame (signal pad
    centres kept, dy -1.585 mm). The shell slots and pegs sit about 0.2 mm off HRO's."""
    t = hro

    def sub(pat, rep, n_exp, flags=0):
        nonlocal t
        t, n = re.subn(pat, rep, t, flags=flags)
        assert n == n_exp, (pat, n)

    sub(r'USB_C_Receptacle_HRO_TYPE-C-31-M-12', 'USB_C_Receptacle_SH-U262-161N-4BVC11', t.count('USB_C_Receptacle_HRO_TYPE-C-31-M-12'))
    # Signal pads: outer at 3.2 / 2.4 mm (HRO 3.25 / 2.45), all 1.3 mm long (HRO 1.45).
    sub(r'(\(at -?)3\.25( -4\.045\))', r'\g<1>3.2\2', 4)
    sub(r'(\(at -?)2\.45( -4\.045\))', r'\g<1>2.4\2', 4)
    sub(r'\(size 0\.6 1\.45\)', '(size 0.6 1.3)', 8)
    sub(r'\(size 0\.3 1\.45\)', '(size 0.3 1.3)', 8)
    # Shell slots (GND): front y -3.305, 0.7x1.8 in 1.2x2.2; rear y 0.875, 0.7x1.3 in 1.2x1.8.
    sub(r'(\(at -?4\.32 )-3\.13\)\s*\(size 1 2\.1\)\s*\(drill oval 0\.6 1\.7\)',
        r'\1-3.305)\n\t\t(size 1.2 2.2)\n\t\t(drill oval 0.7 1.8)', 2)
    sub(r'(\(at -?4\.32 )1\.05\)\s*\(size 1 1\.6\)\s*\(drill oval 0\.6 1\.2\)',
        r'\g<1>0.875)\n\t\t(size 1.2 1.8)\n\t\t(drill oval 0.7 1.3)', 2)
    # Locating pegs: 0.70 mm at y -2.805.
    sub(r'(\(at -?2\.89 )-2\.6\)\s*\(size 0\.65 0\.65\)\s*\(drill 0\.65\)',
        r'\1-2.805)\n\t\t(size 0.7 0.7)\n\t\t(drill 0.7)', 2)
    # 3D model: LCSC STEP, turned 180 deg about z. Offset fitted on the STEP geometry itself
    # (LCSC's own placement is 2.2 mm off): after the turn the pegs (model y -3.65) land on
    # the footprint pegs (y -2.805), the pin tails (model y -5.30..-4.45) span -4.46..-3.61
    # around the pad centre -4.045, and the tails sit at z = 0. KiCad turns, then offsets.
    sub(r'\(model "[^"]*"\s*\(offset\s*\(xyz [^)]*\)\s*\)',
        '(model "${KIPRJMOD}/../lib/modem-sim.3dshapes/USB_C_SH-U262-161N-4BVC11.step"\n\t\t(offset\n\t\t\t(xyz 0 -0.845 0)\n\t\t)', 1)
    sub(r'(\(model "[^"]*SH-U262[^"]*"(?:(?!\(model ).)*?\(rotate\s*\(xyz )0 0 0\)', r'\g<1>0 0 180)', 1, re.S)
    sub(r'\(descr "[^"]*"\)', '(descr "USB Type-C receptacle, USB 2.0, SH-U262-161N-4BVC11 (LCSC C22383468), '
        'through-hole shell. LCSC land pattern in the KiCad HRO TYPE-C-31-M-12 frame.")', 1)
    return t


if __name__ == "__main__":
    assert pad_x(1) == -11.7 and pad_x(16) == -5.7 and pad_x(17) == -2.1 and pad_x(52) == 11.9
    with open(sys.argv[1], "w", encoding="utf-8") as f:
        f.write(build())
    if len(sys.argv) > 2:
        src = sys.argv[2] + "/Connector_USB.pretty/USB_C_Receptacle_HRO_TYPE-C-31-M-12.kicad_mod"
        dst = sys.argv[1].rsplit("/", 1)[0] + "/USB_C_Receptacle_SH-U262-161N-4BVC11.kicad_mod"
        with open(src, encoding="utf-8") as f, open(dst, "w", encoding="utf-8") as g:
            g.write(usb_c(f.read()))
