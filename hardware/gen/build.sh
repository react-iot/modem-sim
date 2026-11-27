#!/bin/sh
# Generate the KiCad files and check them. Needs Docker.
# Usage: hardware/gen/build.sh
set -eu
HW=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=kicad/kicad:9.0
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# 1. Copy the KiCad symbol libraries from the image.
docker run --rm -u 0 -v "$TMP":/out $IMAGE sh -c 'cp /usr/share/kicad/symbols/*.kicad_sym /out/ && chmod a+r /out/*'

# 2. Generate the footprint, the symbol library and the schematic.
mkdir -p "$HW/lib/modem-sim.pretty" "$HW/mpcie/out"
python3 "$HW/gen/gen_footprint.py" "$HW/lib/modem-sim.pretty/mPCIe_Card_Edge_Full.kicad_mod"
python3 "$HW/gen/gen_mpcie.py" "$TMP" "$HW/mpcie"

# 3. Electrical rule check, PDF, netlist and BOM.
docker run --rm -u 0 -v "$HW":/hw -w /hw/mpcie $IMAGE sh -c '
  set -e
  mkdir -p /root/.config/kicad/9.0
  cp /usr/share/kicad/template/sym-lib-table /usr/share/kicad/template/fp-lib-table /root/.config/kicad/9.0/
  P=modem-sim-mpcie
  kicad-cli sch erc --severity-all --exit-code-violations -o out/erc.rpt $P.kicad_sch
  kicad-cli sch export pdf -o out/$P.pdf $P.kicad_sch
  kicad-cli sch export netlist -o out/$P.net $P.kicad_sch
  kicad-cli sch export bom --exclude-dnp --fields "Value,Reference,Footprint,LCSC" \
      --labels "Comment,Designator,Footprint,LCSC Part #" --group-by "Value,Footprint,LCSC" \
      --ref-range-delimiter "" -o out/bom-jlcpcb.csv $P.kicad_sch
  kicad-cli fp upgrade /hw/lib/modem-sim.pretty >/dev/null 2>&1 || true
  chmod -R a+rw out /hw/lib
'
echo "ERC result:"; tail -3 "$HW/mpcie/out/erc.rpt"
