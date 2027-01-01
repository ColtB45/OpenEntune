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
IFSDUMP=${IFSDUMP:-ifsdump}

if [ ! -f "$STOCK_IFS" ]; then
    echo "ERROR: stock IFS not found: $STOCK_IFS" >&2
    echo "       Extract /prog2/secondary.ifs from the unit or set STOCK_IFS." >&2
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

echo "==> planning generic persistent boot hook"
python3 - "$STOCK_IFS" "$OUT_IFS" "$START_OFFSET" "$START_SIZE" <<'PY'
import struct
import sys

img_path, out_path, off, size = (sys.argv[1], sys.argv[2],
                                 int(sys.argv[3], 0), int(sys.argv[4], 0))
img = bytearray(open(img_path, "rb").read())
if off < 0 or size <= 0 or off + size > len(img):
    raise SystemExit("ERROR: invalid start.sh range in IFS")

sh = bytes(img[off:off + size])
hook_marker = b"/fs/sd0/p6/openentune/boot.sh"
if hook_marker in sh:
    raise SystemExit("ERROR: source IFS is already hooked")

block = (b"# OpenEntune persistent hook (managed block)\n"
         b"if test -f /fs/sd0/p6/openentune/boot.sh ;then\n"
         b"\tsh /fs/sd0/p6/openentune/boot.sh &\n"
         b"fi\n"
         b"# End OpenEntune persistent hook\n\n")

lines = sh.splitlines(keepends=True)
anchor = None
anchor_count = 0
cd_count = 0
cd_end = None
pos = 0
for line in lines:
    body = line.rstrip(b"\r\n")
    top = body.lstrip(b" \t")
    top_level = len(body) == len(top)
    if top_level and top.startswith(b"if test -e /fs/U0/HfofshbSnnk.ti"):
        anchor = pos
        anchor_count += 1
    elif top_level and top == b"cd /fs/sd0":
        cd_count += 1
        cd_end = pos + len(line)
    pos += len(line)
if anchor_count == 1:
    insert_at = anchor
elif anchor_count == 0 and cd_count == 1:
    insert_at = cd_end
else:
    raise SystemExit("ERROR: IFS hook anchor not found or not unique (fail-closed)")

patched = sh[:insert_at] + block + sh[insert_at:]
if len(patched) > size:
    # Generic compaction: drop full-line comments and blank lines except shebang.
    out = bytearray()
    first = True
    for line in patched.splitlines(keepends=True):
        stripped = line.lstrip(b" \t")
        if first and stripped.startswith(b"#!"):
            out += line
        elif b"OpenEntune persistent hook" in line:
            out += line
        elif stripped.startswith(b"#") or not stripped.strip(b" \t\r\n"):
            first = False
            continue
        else:
            out += line
        first = False
    patched = bytes(out)
if len(patched) > size:
    raise SystemExit("ERROR: patched start.sh does not fit original IFS slot "
                     "(fail-closed)")
patched += b"\n" * (size - len(patched))
img[off:off + size] = patched

# The QNX IFS image checksum is stored as the final LE32 word and is the
# two's complement of the sum of all preceding LE32 words.
if len(img) < 4 or len(img) % 4:
    raise SystemExit("ERROR: unexpected IFS image size")
nwords = len(img) // 4 - 1
words = struct.unpack_from("<%dI" % nwords, img, 0)
csum = (-sum(words)) & 0xFFFFFFFF
struct.pack_into("<I", img, len(img) - 4, csum)
open(out_path, "wb").write(img)
print("checksum 0x%08x" % csum)
PY
chmod u+w "$OUT_IFS" 2>/dev/null || true

echo "==> verifying hooked IFS"
python3 - "$OUT_IFS" "$START_OFFSET" "$START_SIZE" <<'PY'
import struct
import sys

path, off, size = sys.argv[1], int(sys.argv[2], 0), int(sys.argv[3], 0)
img = open(path, "rb").read()
if len(img) < 4 or len(img) % 4:
    raise SystemExit("ERROR: unexpected hooked IFS size")
if b"/fs/sd0/p6/openentune/boot.sh" not in img[off:off + size]:
    raise SystemExit("ERROR: hook block missing from patched start.sh")
nwords = len(img) // 4 - 1
words = struct.unpack_from("<%dI" % nwords, img, 0)
stored = struct.unpack_from("<I", img, len(img) - 4)[0]
if ((-sum(words)) & 0xFFFFFFFF) != stored:
    raise SystemExit("ERROR: IFS checksum verification failed")
PY

echo "==> $OUT_IFS"
ls -l "$OUT_IFS"
sha256sum "$OUT_IFS"
