#!/bin/sh
# Assemble a ready-to-copy USB flash-drive tree for the Jacinto 5 / J5
# OpenEntune pre-release.  The first J5 release runs OpenEntune from USB and
# intentionally omits installation management and boot-slot switching.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"
J5_BUILD=${J5_BUILD:-$OPENENTUNE_BUILD/j5}
VERSION=${OPENENTUNE_VERSION:-v0.2.0}
OUT=${USB_OUT:-$OPENENTUNE_BUILD/j5-usb-stick}
TARBALL=${USB_TARBALL:-$OPENENTUNE_BUILD/openentune-j5-entune-2.0-usb-$VERSION.files.tar.gz}

PLATFORM_BIN=${PLATFORM_BIN:-$J5_BUILD/platform/openentuned.stripped}
AA_APP=${AA_APP:-$J5_BUILD/aa-app/aa-app.stripped}
CP_APP=${CP_APP:-$J5_BUILD/cp-app/cp-app.stripped}
TOUCH_DIAG=${TOUCH_DIAG:-$J5_BUILD/j5-diag/touch_diag-j5}
TERM_BIN=${TERM_BIN:-$J5_BUILD/j5-diag/entune-term-j5}
MENU_BIN=${MENU_BIN:-$J5_BUILD/j5-diag/entune-menu-j5-menu}
BOOTSLOT=${BOOTSLOT:-$J5_BUILD/j5-diag/entune-bootslot-j5}
KEYD=${KEYD:-$J5_BUILD/j5-diag/entune-keyd-j5}
LAUNCHER_TI=${LAUNCHER_TI:-$J5_BUILD/j5-diag/HfofshbSnnk-menu.ti}
DROPBEAR=${DROPBEAR:-$J5_BUILD/dropbear/dropbearmulti}

for f in "$PLATFORM_BIN" "$AA_APP" "$CP_APP" "$TOUCH_DIAG" "$TERM_BIN" \
         "$MENU_BIN" "$BOOTSLOT" "$KEYD" "$LAUNCHER_TI" "$DROPBEAR"; do
    if [ ! -f "$f" ]; then
        echo "ERROR: missing J5 input $f (build the J5 stack first)" >&2
        exit 1
    fi
done
for f in "$ROOT/targets/entune-2.0/payload/backup.sh" \
         "$ROOT/targets/entune-2.0/payload/J5-MENU-README.txt" \
         "$ROOT/targets/entune-2.0/payload/start_ssh.sh"; do
    if [ ! -f "$f" ]; then
        echo "ERROR: missing J5 payload source $f" >&2
        exit 1
    fi
done

rm -rf "$OUT"
mkdir -p "$OUT/ssh" "$OUT/licenses"

cp "$ROOT/targets/entune-2.0/payload/J5-MENU-README.txt" "$OUT/USB-README.txt"
printf 'platform=j5\nplatform_name=Jacinto 5 (J5) / DM814x\ntarget=13TDDANA-DA10\nopenentune_version=%s\nrelease_channel=pre-release\ndev_testing=yes\n' \
    "$VERSION" > "$OUT/PLATFORM.txt"
cp "$ROOT/targets/entune-2.0/payload/backup.sh" "$OUT/backup.sh"
cp "$LAUNCHER_TI" "$OUT/HfofshbSnnk.ti"
cp "$MENU_BIN" "$OUT/entune-menu"
cp "$PLATFORM_BIN" "$OUT/openentuned"
cp "$AA_APP" "$OUT/aa-app"
cp "$CP_APP" "$OUT/cp-app"
cp "$TOUCH_DIAG" "$OUT/touch_diag"
cp "$TERM_BIN" "$OUT/entune-term"
cp "$BOOTSLOT" "$OUT/entune-bootslot"
cp "$KEYD" "$OUT/entune-keyd"
cp "$ROOT/targets/entune-2.0/payload/start_ssh.sh" "$OUT/ssh/start_ssh.sh"
cp "$DROPBEAR" "$OUT/ssh/dropbearmulti"
cp "$ROOT/LICENSE" "$OUT/LICENSE"
cp "$ROOT/NOTICE.md" "$OUT/NOTICE.md"
cp "$ROOT"/licenses/* "$OUT/licenses/"

chmod 755 "$OUT/backup.sh" "$OUT/entune-menu" "$OUT/openentuned" \
    "$OUT/aa-app" "$OUT/cp-app" "$OUT/touch_diag" "$OUT/entune-term" \
    "$OUT/entune-bootslot" "$OUT/entune-keyd" "$OUT/ssh/start_ssh.sh" \
    "$OUT/ssh/dropbearmulti"

for f in HfofshbSnnk.ti entune-menu backup.sh openentuned aa-app cp-app \
         touch_diag entune-term entune-bootslot entune-keyd \
         ssh/start_ssh.sh ssh/dropbearmulti USB-README.txt PLATFORM.txt; do
    if [ ! -f "$OUT/$f" ]; then
        echo "ERROR: required J5 USB file missing: $f" >&2
        exit 1
    fi
done
if [ -f "$OUT/boot.sh" ]; then
    echo "ERROR: first J5 release must not include boot.sh" >&2
    exit 1
fi
if find "$OUT" -name authorized_keys -print | grep -q .; then
    echo "ERROR: authorized_keys must not be bundled" >&2
    exit 1
fi
(cd "$OUT" && tar -czf "$TARBALL" .)

echo "==> J5 USB stick tree: $OUT"
find "$OUT" -type f -printf '%m %p\n' | sort
echo "==> archive: $TARBALL"
ls -l "$TARBALL"
