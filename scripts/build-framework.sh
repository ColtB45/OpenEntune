#!/bin/sh
# Build the OpenEntune framework skeleton library.
#
# Output: $OPENENTUNE_BUILD/framework/libopenentune_framework.a
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi

: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

CXX=${CXX:-ntoarmv7-g++}
AR=${AR:-ntoarmv7-ar}
OUT=${FRAMEWORK_OUT:-$OPENENTUNE_BUILD/framework}
ARCHFLAGS=${ENTUNE_ARCHFLAGS:-"-mcpu=cortex-a15 -mtune=cortex-a15 -mfpu=neon-vfpv4 -mfloat-abi=softfp"}

CXXFLAGS="-std=c++17 -O2 -fPIC -include stddef.h -ffunction-sections -fdata-sections $ARCHFLAGS -I$ROOT/framework/include"

mkdir -p "$OUT/obj"
for src in "$ROOT"/framework/src/*.cpp; do
    [ -f "$src" ] || continue
    obj="$OUT/obj/$(basename "$src" .cpp).o"
    echo "==> compiling $(basename "$src")"
    $CXX $CXXFLAGS -c -o "$obj" "$src"
done

rm -f "$OUT/libopenentune_framework.a"
$AR rcs "$OUT/libopenentune_framework.a" "$OUT"/obj/*.o
ls -l "$OUT/libopenentune_framework.a"
