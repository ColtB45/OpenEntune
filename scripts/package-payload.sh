#!/bin/sh
# Assemble the Entune 2.0 persistent payload tree.
#
# The tree mirrors the layout expected on the unit:
#
#   <out>/openentune/boot.sh                -> /fs/sd0/p6/openentune/boot.sh
#   <out>/openentune/openentuned            -> /fs/sd0/p6/openentune/openentuned
#   <out>/openentune/aa-app                 -> /fs/sd0/p6/openentune/aa-app
#   <out>/openentune/cp-app                 -> /fs/sd0/p6/openentune/cp-app
#   <out>/openentune/touch_diag             -> /fs/sd0/p6/openentune/touch_diag
#   <out>/openentune/entune-bootslot        -> /fs/sd0/p6/openentune/entune-bootslot
#   <out>/openentune/ssh/start_ssh.sh       -> /fs/sd0/p6/openentune/ssh/start_ssh.sh
#   <out>/openentune/ssh/dropbearmulti      -> /fs/sd0/p6/openentune/ssh/dropbearmulti
#   <out>/openentune/ssh/authorized_keys    (if AUTHORIZED_KEYS is supplied)
#
# The boot scripts also search /map and /map/ssh, so the same files can be
# staged on the persistent FAT32 /map partition for recovery/testing.
#
# Inputs:
#   $OPENENTUNE_BUILD/platform/openentuned.stripped
#   $OPENENTUNE_BUILD/aa-app/aa-app.stripped
#   $OPENENTUNE_BUILD/cp-app/cp-app.stripped
#   $OPENENTUNE_BUILD/tools/touch_diag
#   $OPENENTUNE_BUILD/tools/entune-bootslot.stripped
#   $OPENENTUNE_BUILD/dropbear/dropbearmulti
#   AUTHORIZED_KEYS=/path/to/authorized_keys (optional)
#
# Output:
#   $OPENENTUNE_BUILD/payload/ and openentune-entune-2.0-payload.tar.gz
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

AA_APP=${AA_APP:-$OPENENTUNE_BUILD/aa-app/aa-app.stripped}
CP_APP=${CP_APP:-$OPENENTUNE_BUILD/cp-app/cp-app.stripped}
PLATFORM_BIN=${PLATFORM_BIN:-$OPENENTUNE_BUILD/platform/openentuned.stripped}
TOUCH_DIAG=${TOUCH_DIAG:-$OPENENTUNE_BUILD/tools/touch_diag}
BOOTSLOT=${BOOTSLOT:-$OPENENTUNE_BUILD/tools/entune-bootslot.stripped}
DROPBEAR=${DROPBEAR:-$OPENENTUNE_BUILD/dropbear/dropbearmulti}
OUT=${PAYLOAD_OUT:-$OPENENTUNE_BUILD/payload}
TARBALL=${PAYLOAD_TARBALL:-$OPENENTUNE_BUILD/openentune-entune-2.0-payload.tar.gz}

if [ ! -f "$AA_APP" ]; then
    echo "ERROR: $AA_APP not found (run scripts/build-aa-app.sh)" >&2
    exit 1
fi
if [ ! -f "$CP_APP" ]; then
    echo "ERROR: $CP_APP not found (run scripts/build-cp-app.sh)" >&2
    exit 1
fi
if [ ! -f "$PLATFORM_BIN" ]; then
    echo "ERROR: $PLATFORM_BIN not found (run scripts/build-platform.sh)" >&2
    exit 1
fi
if [ ! -f "$TOUCH_DIAG" ]; then
    echo "ERROR: $TOUCH_DIAG not found (run scripts/build-tools.sh)" >&2
    exit 1
fi
if [ ! -f "$BOOTSLOT" ]; then
    echo "ERROR: $BOOTSLOT not found (run scripts/build-tools.sh)" >&2
    exit 1
fi
if [ ! -f "$DROPBEAR" ]; then
    echo "ERROR: $DROPBEAR not found (run scripts/build-dropbear.sh)" >&2
    exit 1
fi

rm -rf "$OUT"
mkdir -p "$OUT/openentune/ssh" "$OUT/map/ssh"

cp "$ROOT/targets/entune-2.0/payload/boot.sh" "$OUT/openentune/boot.sh"
cp "$ROOT/targets/entune-2.0/payload/start_ssh.sh" "$OUT/openentune/ssh/start_ssh.sh"
cp "$ROOT/targets/entune-2.0/payload/boot.sh" "$OUT/map/boot.sh"
cp "$ROOT/targets/entune-2.0/payload/start_ssh.sh" "$OUT/map/ssh/start_ssh.sh"
cp "$PLATFORM_BIN" "$OUT/openentune/openentuned"
cp "$PLATFORM_BIN" "$OUT/map/openentuned"
cp "$AA_APP" "$OUT/openentune/aa-app"
cp "$AA_APP" "$OUT/map/aa-app"
cp "$CP_APP" "$OUT/openentune/cp-app"
cp "$CP_APP" "$OUT/map/cp-app"
cp "$TOUCH_DIAG" "$OUT/openentune/touch_diag"
cp "$TOUCH_DIAG" "$OUT/map/touch_diag"
cp "$BOOTSLOT" "$OUT/openentune/entune-bootslot"
cp "$BOOTSLOT" "$OUT/map/entune-bootslot"
cp "$DROPBEAR" "$OUT/openentune/ssh/dropbearmulti"
cp "$DROPBEAR" "$OUT/map/ssh/dropbearmulti"

chmod 755 "$OUT/openentune/boot.sh" "$OUT/openentune/openentuned" \
    "$OUT/openentune/aa-app" "$OUT/openentune/cp-app" "$OUT/openentune/touch_diag" \
    "$OUT/openentune/entune-bootslot" \
    "$OUT/openentune/ssh/start_ssh.sh" "$OUT/openentune/ssh/dropbearmulti" \
    "$OUT/map/boot.sh" "$OUT/map/openentuned" "$OUT/map/aa-app" \
    "$OUT/map/cp-app" "$OUT/map/touch_diag" "$OUT/map/entune-bootslot" \
    "$OUT/map/ssh/start_ssh.sh" "$OUT/map/ssh/dropbearmulti"

if [ -n "${AUTHORIZED_KEYS:-}" ]; then
    if [ ! -f "$AUTHORIZED_KEYS" ]; then
        echo "ERROR: AUTHORIZED_KEYS not found: $AUTHORIZED_KEYS" >&2
        exit 1
    fi
    cp "$AUTHORIZED_KEYS" "$OUT/openentune/ssh/authorized_keys"
    cp "$AUTHORIZED_KEYS" "$OUT/map/ssh/authorized_keys"
    chmod 600 "$OUT/openentune/ssh/authorized_keys" "$OUT/map/ssh/authorized_keys"
else
    echo "NOTE: AUTHORIZED_KEYS not set; copy your public key to"
    echo "      /fs/sd0/p6/openentune/ssh/authorized_keys and /map/ssh/authorized_keys"
fi

(cd "$OUT" && tar -czf "$TARBALL" openentune map)

echo "==> payload tree: $OUT"
find "$OUT" -type f -printf '%m %p\n' | sort
echo "==> archive: $TARBALL"
ls -l "$TARBALL"
