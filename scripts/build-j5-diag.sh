#!/bin/sh
# Cross-build the Jacinto 5 (Cortex-A8) display diagnostic for entune-menu.
#
# Output:
#   $OPENENTUNE_BUILD/j5-diag/entune-menu-j5
#   $OPENENTUNE_BUILD/j5-diag/HfofshbSnnk.ti
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"
: "${OPENENTUNE_PREFIX:?source scripts/env.sh first}"

CC=${CC:-ntoarmv7-gcc}
STRIP=${STRIP:-ntoarmv7-strip}
CROSS=${CROSS:-ntoarmv7}
OUT=${J5_DIAG_OUT:-$OPENENTUNE_BUILD/j5-diag}
ARCHFLAGS=${J5_ARCHFLAGS:-"-mcpu=cortex-a8 -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp"}

if [ ! -f "$OPENENTUNE_PREFIX/lib/libscreen.so" ]; then
    echo "ERROR: $OPENENTUNE_PREFIX/lib/libscreen.so not found (run scripts/gen-screen-stub.sh)" >&2
    exit 1
fi

mkdir -p "$OUT"

echo "==> building J5 diagnostic entune-menu ($ARCHFLAGS)"
$CC -O2 -Wall -Wextra $ARCHFLAGS -include stddef.h \
    -I"$ROOT/targets/entune-2.0" \
    -I"$ROOT/framework/include" \
    -I"$ROOT/targets/entune-2.0/include" \
    -I"$ROOT/targets/entune-2.0/acua" \
    -I"$ROOT/targets/entune-2.0/compat" \
    "$ROOT/tools/entune-menu.c" \
    "$ROOT/targets/entune-2.0/system_info.c" \
    "$ROOT/targets/entune-2.0/oe_font.c" \
    "$ROOT/targets/entune-2.0/oe_draw.c" \
    "$ROOT/targets/entune-2.0/system_status.c" \
    "$ROOT/targets/entune-2.0/boot_slot_info.c" \
    "$ROOT/targets/entune-2.0/maintenance_log.c" \
    "$ROOT/targets/entune-2.0/slot_backup.c" \
    "$ROOT/targets/entune-2.0/oe_sha256.c" \
    "$ROOT/targets/entune-2.0/ifs_image.c" \
    "$ROOT/targets/entune-2.0/install_payload.c" \
    "$ROOT/targets/entune-2.0/acua/acua_gotfix.c" \
    "$ROOT/targets/entune-2.0/acua/acua_regs.c" \
    "$ROOT/targets/entune-2.0/compat/oe_elf.c" \
    -o "$OUT/entune-menu-j5.unstripped" \
    -L"$OPENENTUNE_PREFIX/lib" -lscreen -lsocket -lnbutil
$STRIP -o "$OUT/entune-menu-j5" "$OUT/entune-menu-j5.unstripped" \
    2>/dev/null || cp "$OUT/entune-menu-j5.unstripped" "$OUT/entune-menu-j5"
rm -f "$OUT/entune-menu-j5.unstripped"

if command -v "${CROSS}-readelf" >/dev/null 2>&1; then
    if "${CROSS}-readelf" -A "$OUT/entune-menu-j5" | grep -q 'Fused-MAC'; then
        echo "ERROR: J5 diagnostic binary has fused-MAC attributes" >&2
        exit 1
    fi
fi
if command -v "${CROSS}-objdump" >/dev/null 2>&1; then
    if "${CROSS}-objdump" -d "$OUT/entune-menu-j5" 2>/dev/null | \
            grep -Eiq '\b(sdiv|udiv|vfma|vfms|vfnma|vfnms)\b'; then
        echo "ERROR: J5 diagnostic binary contains unsupported instructions" >&2
        exit 1
    fi
fi

python3 "$ROOT/tools/entune_encode.py" \
    "$ROOT/targets/entune-2.0/payload/HfofshbSnnk-j5-diag.ti.sh" \
    "$OUT/HfofshbSnnk.ti"

ls -l "$OUT/entune-menu-j5" "$OUT/HfofshbSnnk.ti"
sha256sum "$OUT/entune-menu-j5" "$OUT/HfofshbSnnk.ti"
