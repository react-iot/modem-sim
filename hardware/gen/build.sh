#!/bin/sh
# Generate the KiCad files and check them.
# Uses the local KiCad (macOS app) when it is installed, else Docker (kicad/kicad:9.0).
# Usage: hardware/gen/build.sh
set -eu
HW=$(cd "$(dirname "$0")/.." && pwd)
APP=/Applications/KiCad/KiCad.app/Contents
P=modem-sim-mpcie
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

if [ -x "$APP/MacOS/kicad-cli" ]; then
  SYMBOLS=$APP/SharedSupport/symbols
  FOOTPRINTS=$APP/SharedSupport/footprints
  CLI="$APP/MacOS/kicad-cli"
  run() { (cd "$HW/mpcie" && "$CLI" "$@"); }
else
  IMAGE=kicad/kicad:9.0
  docker run --rm -u 0 -v "$TMP":/out $IMAGE sh -c \
    'mkdir -p /out/sym /out/fp && cp /usr/share/kicad/symbols/*.kicad_sym /out/sym/ &&
     cp -r /usr/share/kicad/footprints/Connector_USB.pretty /out/fp/ && chmod -R a+r /out'
  SYMBOLS=$TMP/sym
  FOOTPRINTS=$TMP/fp
  run() {
    docker run --rm -u 0 -v "$HW":/hw -w /hw/mpcie $IMAGE sh -c '
      mkdir -p /root/.config/kicad/9.0
      cp /usr/share/kicad/template/sym-lib-table /usr/share/kicad/template/fp-lib-table /root/.config/kicad/9.0/
      kicad-cli "$@"; chmod -R a+rw /hw/mpcie/out /hw/lib' sh "$@"
  }
fi

# 1. Generate the footprints, the symbol library and the schematic.
mkdir -p "$HW/lib/modem-sim.pretty" "$HW/mpcie/out"
python3 "$HW/gen/gen_footprint.py" "$HW/lib/modem-sim.pretty/mPCIe_Card_Edge_Full.kicad_mod" "$FOOTPRINTS"
python3 "$HW/gen/gen_mpcie.py" "$SYMBOLS" "$HW/mpcie"

# 2. Electrical rule check, PDF, netlist and BOM.
run sch erc --severity-all --exit-code-violations -o out/erc.rpt $P.kicad_sch || true
run sch export pdf -o out/$P.pdf $P.kicad_sch
run sch export netlist -o out/$P.net $P.kicad_sch
run sch export bom --exclude-dnp --fields "Value,Reference,Footprint,LCSC" \
    --labels "Comment,Designator,Footprint,LCSC Part #" --group-by "Value,Footprint,LCSC" \
    --ref-range-delimiter "" -o out/bom-jlcpcb.csv $P.kicad_sch
echo "ERC result:"; tail -3 "$HW/mpcie/out/erc.rpt"
