#!/bin/sh
# Assemble a ready-to-copy USB flash-drive tree for the stock-unit menu.
#
# The tree is laid out at the root of a FAT32 USB drive (mounted at /fs/U0):
#
#   HfofshbSnnk.ti        encoded launcher decoded by stock start.sh
#   USB-README.txt        short usage notes
#   entune-menu           fullscreen stock-unit menu
#   backup.sh             backup implementation adapted from tools/start.sh
#   boot.sh               payload boot script (required by MANAGE INSTALLATION)
#   openentuned           OpenEntune platform daemon
#   aa-app                Android Auto client
#   cp-app                CarPlay client
#   touch_diag            touch diagnostic
#   entune-term           USB-keyboard terminal
#   entune-bootslot       boot-slot selector and logged backup/restore worker
#   ssh/start_ssh.sh      SSH bring-up script
#   ssh/dropbearmulti     Dropbear multi-call binary
#
# Inputs:
#   $OPENENTUNE_BUILD/platform/openentuned.stripped
#   $OPENENTUNE_BUILD/aa-app/aa-app.stripped
#   $OPENENTUNE_BUILD/cp-app/cp-app.stripped
#   $OPENENTUNE_BUILD/tools/touch_diag
#   $OPENENTUNE_BUILD/tools/entune-term.stripped
#   $OPENENTUNE_BUILD/tools/entune-menu.stripped
#   $OPENENTUNE_BUILD/tools/entune-bootslot.stripped
#   $OPENENTUNE_BUILD/dropbear/dropbearmulti
#
# Output:
#   $OPENENTUNE_BUILD/usb-stick/
#   $OPENENTUNE_BUILD/openentune-entune-2.0-usb.tar.gz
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
TERM_BIN=${TERM_BIN:-$OPENENTUNE_BUILD/tools/entune-term.stripped}
MENU_BIN=${MENU_BIN:-$OPENENTUNE_BUILD/tools/entune-menu.stripped}
BOOTSLOT=${BOOTSLOT:-$OPENENTUNE_BUILD/tools/entune-bootslot.stripped}
DROPBEAR=${DROPBEAR:-$OPENENTUNE_BUILD/dropbear/dropbearmulti}
OUT=${USB_OUT:-$OPENENTUNE_BUILD/usb-stick}
TARBALL=${USB_TARBALL:-$OPENENTUNE_BUILD/openentune-entune-2.0-usb.tar.gz}
VERSION=${OPENENTUNE_VERSION:-v0.2.0}
PLATFORM_ID=${USB_PLATFORM_ID:-j6}
PLATFORM_NAME=${USB_PLATFORM_NAME:-Jacinto 6 (J6) / DRA74x}

for f in "$AA_APP" "$CP_APP" "$PLATFORM_BIN" "$TOUCH_DIAG" "$TERM_BIN" \
         "$MENU_BIN" "$BOOTSLOT" "$DROPBEAR"; do
    if [ ! -f "$f" ]; then
        echo "ERROR: missing input $f (build components first)" >&2
        exit 1
    fi
done
if [ ! -f "$ROOT/targets/entune-2.0/payload/backup.sh" ]; then
    echo "ERROR: backup.sh missing from payload sources" >&2
    exit 1
fi
if [ ! -f "$ROOT/targets/entune-2.0/payload/boot.sh" ]; then
    echo "ERROR: boot.sh missing from payload sources" >&2
    exit 1
fi
if [ ! -f "$ROOT/targets/entune-2.0/payload/HfofshbSnnk.ti.sh" ]; then
    echo "ERROR: HfofshbSnnk launcher script missing" >&2
    exit 1
fi

rm -rf "$OUT"
mkdir -p "$OUT/ssh"

cp "$ROOT/targets/entune-2.0/payload/USB-README.txt" "$OUT/USB-README.txt"
printf 'platform=%s\nplatform_name=%s\ntarget=entune-2.0-dra74x\nopenentune_version=%s\nrelease_channel=pre-release\ndev_testing=no\n' \
    "$PLATFORM_ID" "$PLATFORM_NAME" "$VERSION" > "$OUT/PLATFORM.txt"
cp "$ROOT/targets/entune-2.0/payload/backup.sh" "$OUT/backup.sh"
cp "$ROOT/targets/entune-2.0/payload/boot.sh" "$OUT/boot.sh"
python3 "$ROOT/tools/entune_encode.py" \
    "$ROOT/targets/entune-2.0/payload/HfofshbSnnk.ti.sh" \
    "$OUT/HfofshbSnnk.ti"
cp "$MENU_BIN" "$OUT/entune-menu"
cp "$PLATFORM_BIN" "$OUT/openentuned"
cp "$AA_APP" "$OUT/aa-app"
cp "$CP_APP" "$OUT/cp-app"
cp "$TOUCH_DIAG" "$OUT/touch_diag"
cp "$TERM_BIN" "$OUT/entune-term"
cp "$BOOTSLOT" "$OUT/entune-bootslot"
cp "$ROOT/targets/entune-2.0/payload/start_ssh.sh" "$OUT/ssh/start_ssh.sh"
cp "$DROPBEAR" "$OUT/ssh/dropbearmulti"
cp "$ROOT/LICENSE" "$OUT/LICENSE"
cp "$ROOT/NOTICE.md" "$OUT/NOTICE.md"
mkdir -p "$OUT/licenses"
cp "$ROOT"/licenses/* "$OUT/licenses/"

chmod 755 "$OUT/backup.sh" "$OUT/boot.sh" "$OUT/entune-menu" "$OUT/openentuned" \
    "$OUT/aa-app" "$OUT/cp-app" "$OUT/touch_diag" "$OUT/entune-term" \
    "$OUT/entune-bootslot" "$OUT/ssh/start_ssh.sh" \
    "$OUT/ssh/dropbearmulti"

for f in boot.sh openentuned aa-app cp-app touch_diag entune-term \
         entune-bootslot ssh/start_ssh.sh ssh/dropbearmulti; do
    if [ ! -f "$OUT/$f" ]; then
        echo "ERROR: required USB payload file missing: $f" >&2
        exit 1
    fi
done

if find "$OUT" -name authorized_keys -print | grep -q .; then
    echo "ERROR: authorized_keys must not be bundled; SSH uses passwordless root mode" >&2
    exit 1
fi
(cd "$OUT" && tar -czf "$TARBALL" .)

echo "==> USB stick tree: $OUT"
find "$OUT" -type f -printf '%m %p\n' | sort
echo "==> archive: $TARBALL"
ls -l "$TARBALL"
