# Hardware

KiCad files (KiCad 10; the generator can also use KiCad 9 in Docker) for the modem simulator cards. The design description is in
[`docs/hardware.md`](../docs/hardware.md).

| Path | Content |
|---|---|
| `mpcie/` | KiCad project of the mPCIe card: schematic, project file, library tables |
| `mpcie/out/` | Outputs: schematic PDF, netlist, JLCPCB BOM, ERC report |
| `lib/` | Project symbol library and footprint library (Mini PCIe card edge) |
| `gen/` | Scripts that generate the schematic, the symbol and the footprint |

## Status

| Item | Status |
|---|---|
| mPCIe schematic | Complete. KiCad ERC: 0 errors, 0 warnings. Not reviewed by a person. |
| mPCIe card edge footprint | Generated. Not yet compared with the specification drawing. |
| mPCIe PCB layout | Placed (first placement from `gen/gen_pcb.py`, then edited by hand: edit in KiCad from now on). Not routed. Module sideways, antenna at the right edge. One accepted DRC error: the keepout reaches over the right screw hole. |
| M.2 card | Not started |

## The schematic is generated

`mpcie/modem-sim-mpcie.kicad_sch` comes from `gen/gen_mpcie.py`. The parts
have no wires between them. A net label on each pin makes the connection.
This is a correct KiCad schematic, but it is less easy to read than a drawn
schematic.

- To change the circuit, change `gen/gen_mpcie.py` and run `gen/build.sh`
  (it uses the local KiCad app, else Docker).
- If you prefer to draw the schematic by hand from this point, stop the use of
  the generator and edit the file in KiCad.

## Start the PCB layout

1. Open `mpcie/modem-sim-mpcie.kicad_pro` in KiCad 10.
2. Run `gen/gen_pcb.py` with the KiCad Python (see the script header), or in the PCB editor select Tools > Update PCB from Schematic.
3. The footprint of J1 contains the card outline (Edge.Cuts), the 52 fingers
   and the two mounting holes. Put J1 at a fixed position and lock it.
4. Set the board thickness to 1.0 mm and the copper layers to 4.
5. Obey the layout rules in `docs/hardware.md` (antenna area, part height,
   latch and screw areas).

## Checks before the first order

1. Compare the J1 footprint with the PCI Express Mini Card Electromechanical
   Specification rev 1.2. The dimensions come from a public KiCad footprint
   and agree with the contact positions of the KiCad socket footprint, but
   nobody compared them with the specification drawing.
2. Compare the U1 footprint (`RF_Module:ESP32-S2-MINI-1`, the footprint that
   the KiCad library gives for the ESP32-S3-MINI-1 symbol) with the
   ESP32-S3-MINI-1 datasheet.
3. Confirm the Quectel BG96 Mini PCIe pin functions.
4. Confirm the stock of each part when you upload the BOM to JLCPCB.
