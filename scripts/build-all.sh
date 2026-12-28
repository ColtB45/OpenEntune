#!/bin/sh
# Build the complete Entune 2.0 stack from scratch (after toolchain setup).
#
# Required external inputs (not distributed in this repository):
#   - QNX 6.5.0 ARMv7 toolchain, see docs/building.md
#   - Entune 2.0 target libscreen.so.1 for the import stub
#     (OPENENTUNE_LIBSCREEN=/path/to/libscreen.so.1)
#   - Stock secondary.ifs for the boot hook
#     (STOCK_IFS=/path/to/stock-secondary.ifs); skip with SKIP_IFS=1
#
# Usage:
#   OPENENTUNE_LIBSCREEN=... STOCK_IFS=... scripts/build-all.sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

run() {
    echo
    echo "############################################################"
    echo "# $*"
    echo "############################################################"
    "$@"
}

run "$ROOT/scripts/fetch-deps.sh"
run "$ROOT/scripts/fetch-cp-deps.sh"
run "$ROOT/scripts/build-framework.sh"
run "$ROOT/scripts/build-mbedtls.sh"
run "$ROOT/scripts/build-cp-deps.sh"
run "$ROOT/scripts/build-protobuf.sh"
run "$ROOT/scripts/gen-screen-stub.sh"
run "$ROOT/scripts/build-libavc.sh"
run "$ROOT/scripts/build-aasdk.sh"
run "$ROOT/scripts/build-aa-app.sh"
run "$ROOT/scripts/build-cp-app.sh"
run "$ROOT/scripts/build-platform.sh"
run "$ROOT/scripts/build-dropbear.sh"
run "$ROOT/scripts/build-tools.sh"
run "$ROOT/scripts/package-payload.sh"
run "$ROOT/scripts/package-usb.sh"

if [ "${SKIP_IFS:-0}" = "1" ]; then
    echo "==> skipping IFS hook build (SKIP_IFS=1)"
elif [ -n "${STOCK_IFS:-}" ]; then
    run "$ROOT/scripts/build-ifs.sh" "$STOCK_IFS"
else
    echo "==> skipping IFS hook build (set STOCK_IFS=/path/to/stock-secondary.ifs)"
fi

echo
echo "Build complete. Outputs are in $OPENENTUNE_BUILD"
