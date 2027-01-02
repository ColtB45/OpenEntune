#!/bin/sh
# Assemble the minimal Jacinto 5 diagnostic USB tree and files tarball.
#
# Variants (J5_DIAG_VARIANT):
#   display  HfofshbSnnk.ti + entune-menu-j5  (default)
#   touch    HfofshbSnnk.ti + touch_diag-j5
#
# The tree also contains README-J5-DIAG.txt, LICENSE, NOTICE.md, licenses/.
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
        ;;
    touch)
        BIN_DEFAULT="$OPENENTUNE_BUILD/j5-diag/touch_diag-j5"
        BIN_NAME=touch_diag-j5
        LAUNCHER_DEFAULT="$OPENENTUNE_BUILD/j5-diag/HfofshbSnnk-touch.ti"
        README_DEFAULT="$ROOT/targets/entune-2.0/payload/J5-TOUCH-DIAG-README.txt"
        ;;
    *)
        echo "ERROR: unknown J5_DIAG_VARIANT: $VARIANT" >&2
        exit 1
        ;;
esac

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

mkdir -p "$OUT/licenses"
rm -f "$OUT/entune-menu-j5" "$OUT/touch_diag-j5"

cp "$BIN" "$OUT/$BIN_NAME"
cp "$LAUNCHER" "$OUT/HfofshbSnnk.ti"
cp "$README" "$OUT/README-J5-DIAG.txt"
cp "$ROOT/LICENSE" "$OUT/LICENSE"
cp "$ROOT/NOTICE.md" "$OUT/NOTICE.md"
cp "$ROOT"/licenses/* "$OUT/licenses/"

chmod 755 "$OUT/$BIN_NAME"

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
