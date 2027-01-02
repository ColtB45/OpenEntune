#!/bin/sh
# Cross-build the Jacinto 5 (Cortex-A8) menu, terminal, touch diagnostic,
# and backup-helper binaries.
#
# Output:
#   $OPENENTUNE_BUILD/j5-diag/entune-menu-j5
#   $OPENENTUNE_BUILD/j5-diag/entune-menu-j5-menu
#   $OPENENTUNE_BUILD/j5-diag/HfofshbSnnk.ti
#   $OPENENTUNE_BUILD/j5-diag/HfofshbSnnk-menu.ti
#   $OPENENTUNE_BUILD/j5-diag/touch_diag-j5
#   $OPENENTUNE_BUILD/j5-diag/HfofshbSnnk-touch.ti
#   $OPENENTUNE_BUILD/j5-diag/entune-term-j5
#   $OPENENTUNE_BUILD/j5-diag/entune-bootslot-j5
#   $OPENENTUNE_BUILD/j5-diag/entune-keyd-j5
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

echo "==> building J5 normal-menu entune-menu (-DOPENENTUNE_J5=1, $ARCHFLAGS)"
$CC -O2 -Wall -Wextra -DOPENENTUNE_J5=1 $ARCHFLAGS -include stddef.h \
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
    -o "$OUT/entune-menu-j5-menu.unstripped" \
    -L"$OPENENTUNE_PREFIX/lib" -lscreen -lsocket -lnbutil
$STRIP -o "$OUT/entune-menu-j5-menu" "$OUT/entune-menu-j5-menu.unstripped" \
    2>/dev/null || cp "$OUT/entune-menu-j5-menu.unstripped" "$OUT/entune-menu-j5-menu"
rm -f "$OUT/entune-menu-j5-menu.unstripped"

echo "==> building J5 diagnostic touch_diag ($ARCHFLAGS)"
$CC -O2 $ARCHFLAGS -include stddef.h \
    -I"$ROOT/framework/include" \
    -I"$ROOT/targets/entune-2.0" \
    -I"$ROOT/targets/entune-2.0/include" \
    -I"$ROOT/targets/entune-2.0/acua" \
    -I"$ROOT/targets/entune-2.0/compat" \
    "$ROOT/tools/touch_diag.c" \
    "$ROOT/targets/entune-2.0/oe_font.c" \
    "$ROOT/targets/entune-2.0/acua/acua_gotfix.c" \
    "$ROOT/targets/entune-2.0/acua/acua_regs.c" \
    "$ROOT/targets/entune-2.0/compat/oe_elf.c" \
    -o "$OUT/touch_diag-j5.unstripped" \
    -L"$OPENENTUNE_PREFIX/lib" -lscreen -lsocket
$STRIP -o "$OUT/touch_diag-j5" "$OUT/touch_diag-j5.unstripped" \
    2>/dev/null || cp "$OUT/touch_diag-j5.unstripped" "$OUT/touch_diag-j5"
rm -f "$OUT/touch_diag-j5.unstripped"

echo "==> building J5 diagnostic entune-term ($ARCHFLAGS)"
$CC -O2 -Wall -Wextra $ARCHFLAGS -include stddef.h \
    -I"$ROOT/targets/entune-2.0" \
    -I"$ROOT/targets/entune-2.0/include" \
    "$ROOT/tools/entune-term.c" \
    "$ROOT/targets/entune-2.0/oe_term_font.c" \
    "$ROOT/targets/entune-2.0/oe_draw.c" \
    -o "$OUT/entune-term-j5.unstripped" \
    -L"$OPENENTUNE_PREFIX/lib" -lscreen -lsocket -lnbutil -lusbdi
$STRIP -o "$OUT/entune-term-j5" "$OUT/entune-term-j5.unstripped" \
    2>/dev/null || cp "$OUT/entune-term-j5.unstripped" "$OUT/entune-term-j5"
rm -f "$OUT/entune-term-j5.unstripped"

echo "==> building J5 diagnostic entune-bootslot ($ARCHFLAGS)"
$CC -O2 -Wall -Wextra $ARCHFLAGS -include stddef.h \
    -I"$ROOT/framework/include" \
    -I"$ROOT/targets/entune-2.0" \
    -I"$ROOT/targets/entune-2.0/acua" \
    -I"$ROOT/targets/entune-2.0/compat" \
    "$ROOT/tools/entune-bootslot.c" \
    "$ROOT/targets/entune-2.0/slot_maintenance.c" \
    "$ROOT/targets/entune-2.0/slot_backup.c" \
    "$ROOT/targets/entune-2.0/maintenance_log.c" \
    "$ROOT/targets/entune-2.0/system_info.c" \
    "$ROOT/targets/entune-2.0/acua/acua_gotfix.c" \
    "$ROOT/targets/entune-2.0/compat/oe_elf.c" \
    -o "$OUT/entune-bootslot-j5.unstripped"
$STRIP -o "$OUT/entune-bootslot-j5" "$OUT/entune-bootslot-j5.unstripped" \
    2>/dev/null || cp "$OUT/entune-bootslot-j5.unstripped" "$OUT/entune-bootslot-j5"
rm -f "$OUT/entune-bootslot-j5.unstripped"

echo "==> building J5 key daemon entune-keyd ($ARCHFLAGS)"
$CC -O2 -Wall -Wextra $ARCHFLAGS -include stddef.h \
    -I"$ROOT/framework/include" \
    -I"$ROOT/targets/entune-2.0" \
    -I"$ROOT/targets/entune-2.0/acua" \
    -I"$ROOT/targets/entune-2.0/compat" \
    "$ROOT/tools/entune-keyd.c" \
    "$ROOT/targets/entune-2.0/acua/acua_gotfix.c" \
    "$ROOT/targets/entune-2.0/acua/acua_regs.c" \
    "$ROOT/targets/entune-2.0/compat/oe_elf.c" \
    -o "$OUT/entune-keyd-j5.unstripped" \
    -L"$OPENENTUNE_PREFIX/lib" -lsocket
$STRIP -o "$OUT/entune-keyd-j5" "$OUT/entune-keyd-j5.unstripped" \
    2>/dev/null || cp "$OUT/entune-keyd-j5.unstripped" "$OUT/entune-keyd-j5"
rm -f "$OUT/entune-keyd-j5.unstripped"

for bin in "$OUT/entune-menu-j5" "$OUT/entune-menu-j5-menu" \
           "$OUT/touch_diag-j5" "$OUT/entune-term-j5" \
           "$OUT/entune-bootslot-j5" "$OUT/entune-keyd-j5"; do
    if command -v "${CROSS}-readelf" >/dev/null 2>&1; then
        if "${CROSS}-readelf" -A "$bin" | grep -q 'Fused-MAC'; then
            echo "ERROR: J5 diagnostic binary has fused-MAC attributes: $bin" >&2
            exit 1
        fi
    fi
    if command -v "${CROSS}-objdump" >/dev/null 2>&1; then
        if "${CROSS}-objdump" -d "$bin" 2>/dev/null | \
                grep -Eiq '\b(sdiv|udiv|vfma|vfms|vfnma|vfnms)\b'; then
            echo "ERROR: J5 diagnostic binary contains unsupported instructions: $bin" >&2
            exit 1
        fi
    fi
done

python3 "$ROOT/tools/entune_encode.py" \
    "$ROOT/targets/entune-2.0/payload/HfofshbSnnk-j5-diag.ti.sh" \
    "$OUT/HfofshbSnnk.ti"
python3 "$ROOT/tools/entune_encode.py" \
    "$ROOT/targets/entune-2.0/payload/HfofshbSnnk-j5-touch-diag.ti.sh" \
    "$OUT/HfofshbSnnk-touch.ti"
python3 "$ROOT/tools/entune_encode.py" \
    "$ROOT/targets/entune-2.0/payload/HfofshbSnnk-j5-menu.ti.sh" \
    "$OUT/HfofshbSnnk-menu.ti"

ls -l "$OUT/entune-menu-j5" "$OUT/entune-menu-j5-menu" \
    "$OUT/HfofshbSnnk.ti" \
    "$OUT/HfofshbSnnk-menu.ti" "$OUT/touch_diag-j5" \
    "$OUT/HfofshbSnnk-touch.ti" "$OUT/entune-term-j5" \
    "$OUT/entune-bootslot-j5" "$OUT/entune-keyd-j5"
sha256sum "$OUT/entune-menu-j5" "$OUT/entune-menu-j5-menu" \
    "$OUT/HfofshbSnnk.ti" \
    "$OUT/HfofshbSnnk-menu.ti" "$OUT/touch_diag-j5" \
    "$OUT/HfofshbSnnk-touch.ti" "$OUT/entune-term-j5" \
    "$OUT/entune-bootslot-j5" "$OUT/entune-keyd-j5"
