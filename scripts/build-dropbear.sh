#!/bin/sh
# Cross-build dropbearmulti (dropbear, dbclient, dropbearkey, scp) for
# QNX Neutrino 6.5.0 / ARMv7-A.
#
# Requires Dropbear 2024.86 (with libs/patches/dropbear-2024.86-qnx-blankpass.patch
# applied) from scripts/fetch-deps.sh.
#
# Output:
#   $OPENENTUNE_BUILD/dropbear/dropbearmulti
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

: "${OPENENTUNE_TP:?source scripts/env.sh first}"
: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

SRC=${DROPBEAR_SRC:-$OPENENTUNE_TP/dropbear-2024.86}
OUT=${DROPBEAR_OUT:-$OPENENTUNE_BUILD/dropbear}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 2)}

CC=${CC:-ntoarmv7-gcc}
STRIP=${STRIP:-ntoarmv7-strip}

if [ ! -f "$SRC/configure" ]; then
    echo "ERROR: Dropbear source not found at $SRC (run scripts/fetch-deps.sh)" >&2
    exit 1
fi

cp "$ROOT/targets/entune-2.0/dropbear/localoptions.h" "$SRC/localoptions.h"

echo "==> building QNX compatibility object"
$CC -mcpu=cortex-a15 -mtune=cortex-a15 -mfpu=neon-vfpv4 -mfloat-abi=softfp \
    -O2 -fno-stack-protector -c "$ROOT/targets/entune-2.0/dropbear/qnx_compat.c" \
    -o "$SRC/qnx_compat.o"

if [ ! -f "$SRC/config.status" ]; then
    echo "==> configuring Dropbear"
    (
        cd "$SRC"
        CC="$CC -mcpu=cortex-a15 -mtune=cortex-a15 -mfpu=neon-vfpv4 -mfloat-abi=softfp" \
        CFLAGS="-O2 -fno-stack-protector" \
        LDFLAGS="-lsocket" \
        ./configure \
            --host=arm-unknown-nto-qnx6.5.0eabi \
            --disable-harden \
            --disable-zlib \
            --disable-syslog \
            --disable-utmp \
            --disable-utmpx \
            --disable-wtmp \
            --disable-wtmpx \
            --disable-lastlog
    )
fi

echo "==> building dropbearmulti"
make -C "$SRC" PROGRAMS="dropbear dbclient dropbearkey scp" MULTI=1 \
    LDFLAGS="$SRC/qnx_compat.o -lsocket" -j "$JOBS"

mkdir -p "$OUT"
$STRIP -o "$OUT/dropbearmulti" "$SRC/dropbearmulti" 2>/dev/null || \
    cp "$SRC/dropbearmulti" "$OUT/dropbearmulti"
chmod 755 "$OUT/dropbearmulti"

echo "==> $OUT/dropbearmulti"
ls -l "$OUT/dropbearmulti"
