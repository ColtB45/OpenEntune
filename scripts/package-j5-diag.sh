#!/bin/sh
# Assemble the minimal Jacinto 5 diagnostic USB tree and files tarball.
#
# Variants (J5_DIAG_VARIANT):
#   display  HfofshbSnnk.ti + entune-menu-j5  (default)
#   touch    HfofshbSnnk.ti + touch_diag-j5
#   menu     HfofshbSnnk.ti + entune-menu, backup.sh, touch_diag,
#            entune-term, entune-bootslot, entune-keyd
#
# The tree also contains README-J5-DIAG.txt / README-J5-MENU.txt, LICENSE,
# NOTICE.md, licenses/.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi
: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

VARIANT=${J5_DIAG_VARIANT:-display}
case "$VARIANT" in
    display)
        BIN_DEFAULT="$OPENENTUNE_BUILD/j5-diag/entune-menu-j5"
        BIN_NAME=entune-menu-j5
        LAUNCHER_DEFAULT="$OPENENTUNE_BUILD/j5-diag/HfofshbSnnk.ti"
        README_DEFAULT="$ROOT/targets/entune-2.0/payload/J5-DIAG-README.txt"
        README_NAME=README-J5-DIAG.txt
        ;;
    touch)
        BIN_DEFAULT="$OPENENTUNE_BUILD/j5-diag/touch_diag-j5"
        BIN_NAME=touch_diag-j5
        LAUNCHER_DEFAULT="$OPENENTUNE_BUILD/j5-diag/HfofshbSnnk-touch.ti"
        README_DEFAULT="$ROOT/targets/entune-2.0/payload/J5-TOUCH-DIAG-README.txt"
        README_NAME=README-J5-DIAG.txt
        ;;
    menu)
        BIN_DEFAULT="$OPENENTUNE_BUILD/j5-diag/entune-menu-j5-menu"
        BIN_NAME=entune-menu
        LAUNCHER_DEFAULT="$OPENENTUNE_BUILD/j5-diag/HfofshbSnnk-menu.ti"
        README_DEFAULT="$ROOT/targets/entune-2.0/payload/J5-MENU-README.txt"
        README_NAME=README-J5-MENU.txt
        ;;
    *)
        echo "ERROR: unknown J5_DIAG_VARIANT: $VARIANT" >&2
        exit 1
        ;;
esac
EXTRA_TOUCH="$OPENENTUNE_BUILD/j5-diag/touch_diag-j5"
EXTRA_TERM="$OPENENTUNE_BUILD/j5-diag/entune-term-j5"
EXTRA_BOOTSLOT="$OPENENTUNE_BUILD/j5-diag/entune-bootslot-j5"
EXTRA_KEYD="$OPENENTUNE_BUILD/j5-diag/entune-keyd-j5"
EXTRA_BACKUP="$ROOT/targets/entune-2.0/payload/backup.sh"

BIN=${J5_DIAG_BIN:-$BIN_DEFAULT}
LAUNCHER=${J5_DIAG_LAUNCHER:-$LAUNCHER_DEFAULT}
README=${J5_DIAG_README:-$README_DEFAULT}
OUT=${J5_DIAG_USB_OUT:-$OPENENTUNE_BUILD/j5-diag-usb-stick}
TARBALL=${J5_DIAG_TARBALL:-$OPENENTUNE_BUILD/openentune-j5-diag.files.tar.gz}

for f in "$BIN" "$LAUNCHER" "$README" "$ROOT/LICENSE" "$ROOT/NOTICE.md"; do
    if [ ! -f "$f" ]; then
        echo "ERROR: missing input $f (run scripts/build-j5-diag.sh)" >&2
        exit 1
    fi
done
if [ "$VARIANT" = "menu" ]; then
    for f in "$EXTRA_TOUCH" "$EXTRA_TERM" "$EXTRA_BOOTSLOT" "$EXTRA_KEYD" "$EXTRA_BACKUP"; do
        if [ ! -f "$f" ]; then
            echo "ERROR: missing menu input $f (run scripts/build-j5-diag.sh)" >&2
            exit 1
        fi
    done
fi

mkdir -p "$OUT/licenses"
rm -f "$OUT/entune-menu" "$OUT/entune-menu-j5" "$OUT/touch_diag" \
    "$OUT/touch_diag-j5" "$OUT/entune-term" "$OUT/entune-term-j5" \
    "$OUT/entune-bootslot" "$OUT/entune-bootslot-j5" "$OUT/entune-keyd" \
    "$OUT/entune-keyd-j5" "$OUT/backup.sh" \
    "$OUT/README-J5-DIAG.txt" "$OUT/README-J5-MENU.txt"

cp "$BIN" "$OUT/$BIN_NAME"
cp "$LAUNCHER" "$OUT/HfofshbSnnk.ti"
cp "$README" "$OUT/$README_NAME"
cp "$ROOT/LICENSE" "$OUT/LICENSE"
cp "$ROOT/NOTICE.md" "$OUT/NOTICE.md"
cp "$ROOT"/licenses/* "$OUT/licenses/"

if [ "$VARIANT" = "menu" ]; then
    cp "$EXTRA_TOUCH" "$OUT/touch_diag"
    cp "$EXTRA_TERM" "$OUT/entune-term"
    cp "$EXTRA_BOOTSLOT" "$OUT/entune-bootslot"
    cp "$EXTRA_KEYD" "$OUT/entune-keyd"
    cp "$EXTRA_BACKUP" "$OUT/backup.sh"
    chmod 755 "$OUT/entune-menu" "$OUT/touch_diag" "$OUT/entune-term" \
        "$OUT/entune-bootslot" "$OUT/entune-keyd" "$OUT/backup.sh"
else
    chmod 755 "$OUT/$BIN_NAME"
fi

if find "$OUT" \( -name authorized_keys -o -name openentune.conf -o \
        -name '*.dump' -o -name '*.ifs' -o -name '*.log' \) -print | \
        grep -q .; then
    echo "ERROR: diagnostic USB tree contains private/config/dump/log content" >&2
    exit 1
fi

mkdir -p "$(dirname "$TARBALL")"
(cd "$OUT" && tar -czf "$TARBALL" .)

echo "==> J5 diagnostic USB tree: $OUT"
find "$OUT" -type f -printf '%m %p\n' | sort
echo "==> archive: $TARBALL"
ls -l "$TARBALL"
