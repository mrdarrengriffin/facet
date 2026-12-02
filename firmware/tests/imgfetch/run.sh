#!/bin/bash
# Host stress test of the panel's image fetch (firmware/fw_images.h: worker task, queue, pump, hand-off) on simulated
# ESP-IDF (shim/), twice: ASan + UBSan, then TSan. Fixtures from the imgdec test (run that once first, or this does).
#   firmware/tests/imgfetch/run.sh        Exit 0 = all checks passed in both builds, no sanitizer reports.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../../.." && pwd)
[ -f "$ROOT/local.env" ] && . "$ROOT/local.env"
FX=${FW_CACHE:-$ROOT/renderer/.cache}/imgdec/fx
[ -f "$FX/rgba.png" ] && [ -f "$FX/photo.jpg" ] || "$ROOT/firmware/tests/imgdec/run.sh" >/dev/null
O=${FW_CACHE:-$ROOT/renderer/.cache}/imgfetch; mkdir -p "$O"
INC="-I$HERE/shim -I$ROOT/firmware -I$ROOT/renderer/core"
for san in asan tsan; do
  # SIM_SPEED: simulated ms per host ms (fetch_test.cpp); low enough that a decode on a busy host stays inside the timeouts
  if [ $san = asan ]; then S="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"; sp=20; else S="-fsanitize=thread"; sp=10; fi
  for try in 1 2; do  # exit 3 = the host was too busy for the timings (fetch_test.cpp): once more at half the speed
  FL="-O1 -g $S -DSIM_SPEED=$sp $INC"
  gcc $FL -c "$ROOT/firmware/fw_pngle.c" -o "$O/pngle-$san.o"
  gcc $FL -c "$ROOT/firmware/fw_miniz.c" -o "$O/miniz-$san.o"
  gcc $FL -fwrapv -c "$ROOT/firmware/fw_tjpgd.c" -o "$O/tjpgd-$san.o"
  g++ $FL -std=c++17 -pthread "$HERE/fetch_test.cpp" "$O/pngle-$san.o" "$O/miniz-$san.o" "$O/tjpgd-$san.o" -o "$O/fetch-$san"
  echo "== $san"
  r=0; TSAN_OPTIONS="halt_on_error=1 report_signal_unsafe=0" "$O/fetch-$san" "$FX" || r=$?
  [ $r = 3 ] && [ $try = 1 ] && { echo "== $san again at SIM_SPEED $((sp / 2)): the host was busy"; sp=$((sp / 2)); continue; }
  [ $r = 0 ] || exit $r
  break
  done
done
