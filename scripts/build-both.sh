#!/bin/sh
# Builds the firmware for both boards and runs every offline check. No device is touched.
#
#   scripts/build-both.sh                         build + test
#   scripts/build-both.sh --baseline SHA256SUMS   also require the Mini IV files to match the sums in that file
#                                                 (made with `sha256sum firmware/build/openmpk4*.bin` on upstream,
#                                                 same compiler: proof that the board layer changed nothing there)
#
# Needs arm-none-eabi-gcc, make, a host cc and python3; with the python module unicorn it also boots each image in an
# emulator (tools/fw_smoke.py). Without Akai's stock images only the app packages are built
# and the checks that need them are skipped (tools/fetch_stock.py; for the Plus II: --board plus2 --from-file).
set -eu
cd "$(dirname "$0")/.."
BASELINE=""
if [ "${1:-}" = "--baseline" ]; then BASELINE=$(cd "$(dirname "$2")" && pwd)/$(basename "$2"); fi
unset OPENMPK_BOARD

step() { printf '\n==== %s\n' "$*"; }

step "build: Mini IV";                 make -C firmware BOARD=mini4
step "build: Plus II";                 make -C firmware BOARD=plus2
step "build: Plus II, probe image";    make -C firmware BOARD=plus2 PROBE=always
step "host tests: Mini IV";            make -C firmware BOARD=mini4 test
step "host tests: Plus II";            make -C firmware BOARD=plus2 test
step "host test: probe mode";          make -C firmware BOARD=plus2 test-probe
if python3 -I -c 'import unicorn' 2>/dev/null; then
    # the built images run in an emulator against a model of each unit; every flash access is trapped (tools/fw_smoke.py)
    step "emulated boot: Mini IV";             python3 -I tools/fw_smoke.py --board mini4
    step "emulated boot: Plus II";             python3 -I tools/fw_smoke.py --board plus2
    step "emulated boot: Plus II, probe image"; python3 -I tools/fw_smoke.py --board plus2 --probe
else
    step "emulated boot: skipped, the python module unicorn is not installed (pip install unicorn)"
fi
step "selftest: Mini IV";              python3 -I tools/selftest.py --board mini4
step "selftest: Plus II";              python3 -I tools/selftest.py --board plus2
step "selftest: probe tool";           python3 -I tools/plus2_probe.py selftest
step "selftest: stock fetch";          python3 -I tools/test_fetch_stock.py
P2_STOCK=$(python3 -I tools/mkimage.py --board plus2 --find-stock 2>/dev/null | sed -n 's/^.*: //p' | tail -n 1 || true)
if [ -n "$P2_STOCK" ] && [ -f "$P2_STOCK" ]; then
    step "Plus II layout against the stock image"; python3 -I tools/plus2_layout.py "$P2_STOCK"
else
    step "Plus II layout against the stock image: skipped, no Plus II stock image"
fi
step "images"
sha256sum firmware/build/openmpk4*.bin firmware/build-plus2/openmpk-plus2*.bin firmware/build-plus2-probe/openmpk-plus2-probe*.bin
if [ -n "$BASELINE" ]; then
    step "Mini IV against the upstream baseline"
    sha256sum -c "$BASELINE"
fi
step "ALL DONE"
