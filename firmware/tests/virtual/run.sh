#!/bin/bash
# Smoke test of the virtual panel (#235): the real firmware built for ESPHome's host platform (esphome/facet-virtual.yaml),
# run headless under Xvfb at each size, driven through its ESPHome API. It boots and draws, every screen opens, a toast
# draws, a tap lands, and it never crashes. What only a chip has (memory, timing, the displays, OTA) is not tested here.
#   firmware/tests/virtual/run.sh [720|480 ...]     default: both. Exit 0 = every check passed at every size.
# Needs: esphome (PATH or $ESPHOME) and its Python's aioesphomeapi ($ESPHOME_PY), libsdl2-dev, Xvfb, xdotool, ImageMagick (import). Missing any: says so, exits 0.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../../.." && pwd)
[ -f "$ROOT/local.env" ] && . "$ROOT/local.env"
ESPHOME=${ESPHOME:-esphome}
for t in "$ESPHOME" Xvfb xdotool import; do command -v "$t" >/dev/null || { echo "SKIP virtual: no $t"; exit 0; }; done
OUT=${FW_CACHE:-$ROOT/renderer/.cache}/virtual; mkdir -p "$OUT"
# a Python with aioesphomeapi: $ESPHOME_PY, else the one beside esphome (its venv), else python3
PY=${ESPHOME_PY:-$(dirname "$(readlink -f "$(command -v "$ESPHOME")")")/python}
[ -x "$PY" ] && "$PY" -c 'import aioesphomeapi' 2>/dev/null || PY=python3
"$PY" -c 'import aioesphomeapi' 2>/dev/null || { echo "SKIP virtual: no aioesphomeapi for $PY"; exit 0; }

fail=0
sizes=("$@"); [ ${#sizes[@]} -gt 0 ] || sizes=(720 480)
for size in "${sizes[@]}"; do
  case $size in 720) den=1.5x; api=16053; disp=91 ;; 480) den=1x; api=16054; disp=92 ;; *) echo "size 720 or 480"; exit 2 ;; esac
  name=facet-virtual-test-$size
  echo "== build $size ($den)"
  (cd "$ROOT" && node firmware/bundle.mjs --density "$den" --out "esphome/gen/virtual-$size") >"$OUT/build-$size.log" 2>&1
  (cd "$ROOT/esphome" && ESPHOME_BUILD_ROOT="$OUT/build" "$ESPHOME" -s facet_root "$ROOT" -s size "$size" -s density "$den" \
      -s name "$name" -s api_port "$api" compile facet-virtual.yaml) >>"$OUT/build-$size.log" 2>&1 \
      || { echo "FAIL build $size (log $OUT/build-$size.log)"; tail -20 "$OUT/build-$size.log"; fail=1; continue; }
  bin=$OUT/build/$name/.pioenvs/$name/program
  echo "== smoke $size"
  "$PY" -I "$HERE/smoke.py" --bin "$bin" --size "$size" --api "$api" --display "$disp" --out "$OUT/$size" || fail=1
done
exit $fail
