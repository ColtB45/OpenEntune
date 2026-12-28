#!/bin/sh
# Build the hooked Entune 2.0 secondary.ifs from a stock image.
#
# The hook runs /fs/sd0/p6/openentune/boot.sh if that persistent payload exists,
# while leaving the stock boot flow intact.  Only /prog1/secondary.ifs is
# modified on a unit; /prog2/secondary.ifs remains stock as the fallback.
#
# Usage:
#   scripts/build-ifs.sh <stock-secondary.ifs> [output.ifs]
#   STOCK_IFS=<path> OUT_IFS=<path> scripts/build-ifs.sh
#
# Requires ifsdump (from qnx_dumpers) to locate fs/sd0/start.sh in the IFS.
# If ifsdump is unavailable, pass the offsets explicitly:
#   START_OFFSET=0x... START_SIZE=0x... scripts/build-ifs.sh ...
#
# Output default: $OPENENTUNE_BUILD/secondary.ifs.hook
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

STOCK_IFS=${1:-${STOCK_IFS:-$OPENENTUNE_ROOT/fw/secondary.ifs}}
OUT_IFS=${2:-${OUT_IFS:-$OPENENTUNE_BUILD/secondary.ifs.hook}}
PATCHFILE=${IFS_PATCH:-$ROOT/targets/entune-2.0/patches/start.sh-persistent-hook.patch}
IFSDUMP=${IFSDUMP:-ifsdump}

if [ ! -f "$STOCK_IFS" ]; then
    echo "ERROR: stock IFS not found: $STOCK_IFS" >&2
    echo "       Extract /prog2/secondary.ifs from the unit or set STOCK_IFS." >&2
    exit 1
fi
if [ ! -f "$PATCHFILE" ]; then
    echo "ERROR: patch not found: $PATCHFILE" >&2
    exit 1
fi

if [ -z "${START_OFFSET:-}" ] || [ -z "${START_SIZE:-}" ]; then
    if ! command -v "$IFSDUMP" >/dev/null 2>&1; then
        echo "ERROR: ifsdump not found; set IFSDUMP or START_OFFSET/START_SIZE." >&2
        exit 1
    fi
    info=$("$IFSDUMP" -v "$STOCK_IFS" | awk '$3 == "fs/sd0/start.sh" { print $1, $2; exit }')
    if [ -z "$info" ]; then
        echo "ERROR: fs/sd0/start.sh not found in $STOCK_IFS" >&2
        exit 1
    fi
    START_OFFSET=${info%% *}
    START_SIZE=${info##* }
fi

echo "==> stock start.sh at $START_OFFSET size $START_SIZE"
STOCK_SHA=$(sha256sum "$STOCK_IFS" | awk '{print $1}')
if [ "$STOCK_SHA" != "b6023a6980d9a4494b0a85cb9e17614fa087dabfdf38bb0b99ead7eb7aa4d86b" ]; then
    echo "NOTE: stock IFS differs from the verified Entune 2.0 build (sha256 $STOCK_SHA)."
    echo "      Proceeding because start.sh was located and the patch must apply cleanly."
fi

TMP=${TMPDIR:-/tmp/opencode}
WORK=$(mktemp -d "$TMP/openentune-ifs.XXXXXX" 2>/dev/null || mktemp -d)
trap 'rm -rf "$WORK"' EXIT

python3 - "$STOCK_IFS" "$WORK/start.sh" "$START_OFFSET" "$START_SIZE" <<'PY'
import sys
img, out, off, size = sys.argv[1], sys.argv[2], int(sys.argv[3], 0), int(sys.argv[4], 0)
data = open(img, "rb").read()[off:off + size]
open(out, "wb").write(data)
PY

echo "==> applying persistent boot hook patch"
(cd "$WORK" && patch -s start.sh < "$PATCHFILE")

HATCHED_SIZE=$(wc -c < "$WORK/start.sh" | tr -d ' ')
if [ "$HATCHED_SIZE" -gt "$((START_SIZE))" ]; then
    echo "ERROR: patched start.sh is larger than the IFS slot ($HATCHED_SIZE > $((START_SIZE)))" >&2
    exit 1
fi

cp "$STOCK_IFS" "$OUT_IFS"
chmod u+w "$OUT_IFS"

python3 - "$OUT_IFS" "$WORK/start.sh" "$START_OFFSET" "$START_SIZE" <<'PY'
import struct
import sys

img_path, sh_path, off, size = sys.argv[1], sys.argv[2], int(sys.argv[3], 0), int(sys.argv[4], 0)
img = bytearray(open(img_path, "rb").read())
sh = open(sh_path, "rb").read()
if len(sh) > size:
    raise SystemExit("patched start.sh too large")
sh = sh + b"\n" * (size - len(sh))
img[off:off + size] = sh

# The QNX IFS image checksum is stored as the final LE32 word and is the
# two's complement of the sum of all preceding LE32 words.
if len(img) < 4 or len(img) % 4:
    raise SystemExit("unexpected IFS image size")
nwords = len(img) // 4 - 1
words = struct.unpack_from("<%dI" % nwords, img, 0)
csum = (-sum(words)) & 0xFFFFFFFF
struct.pack_into("<I", img, len(img) - 4, csum)
open(img_path, "wb").write(img)
print("checksum 0x%08x" % csum)
PY

echo "==> $OUT_IFS"
ls -l "$OUT_IFS"
sha256sum "$OUT_IFS"
