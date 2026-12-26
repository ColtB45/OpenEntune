# OpenEntune cross-build environment for QNX Neutrino 6.5.0 / ARMv7-A.
#
# Usage (from anywhere in the repository):
#   source scripts/env.sh
#
# Toolchain: GCC 8.5.0 (C++17) + gas 2.38 + SDP binutils 2.19 + QNX 6.5.0
# sysroot.  Output ABI: ELF32 ARM EABI5, e_flags 0x5000002, interpreter
# /usr/lib/ldqnx.so.2.  The target's libstdc++.so.6 is GCC 4.4.2 (no
# __cxx11), so C++ executables link with -static-libstdc++ -static-libgcc.
#
# Inputs kept outside git:
#   OPENENTUNE_TP     fetched upstream sources (default: <repo>/third_party)
#   OPENENTUNE_BUILD  build tree and install prefix (default: <repo>/build)
#   OPENENTUNE_TC     qnx65-armv7-toolchain checkout/build
#                     (default: ~/qnx650/qnx65-armv7-toolchain)
#
# Override any of them before sourcing, e.g. to reuse an existing cache:
#   OPENENTUNE_TP=../third_party OPENENTUNE_BUILD=../build source scripts/env.sh

if [ -n "${BASH_SOURCE:-}" ]; then
    _oe_env_path=${BASH_SOURCE}
else
    _oe_env_path=$0
fi

if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    if [ -f "$PWD/scripts/env.sh" ]; then
        OPENENTUNE_ROOT=$PWD
    elif [ -f "$PWD/../scripts/env.sh" ]; then
        OPENENTUNE_ROOT=$(CDPATH= cd -- "$PWD/.." && pwd)
    elif [ -f "$_oe_env_path" ]; then
        OPENENTUNE_ROOT=$(CDPATH= cd -- "$(dirname -- "$_oe_env_path")/.." && pwd)
    else
        echo "env.sh: source scripts/env.sh from the OpenEntune tree" >&2
        return 1 2>/dev/null || exit 1
    fi
fi
export OPENENTUNE_ROOT

# Toolchain checkout/build directory.  The upstream repository is
# luka-dev/qnx65-armv7-toolchain; see docs/building.md for building it with
# Docker or native tools and placing the resulting SDP tree here.
export OPENENTUNE_TC=${OPENENTUNE_TC:-$HOME/qnx650/qnx65-armv7-toolchain}
export QNX_HOST=${QNX_HOST:-$OPENENTUNE_TC/sdp/host/linux/x86}
export QNX_TARGET=${QNX_TARGET:-$OPENENTUNE_TC/sdp/target/qnx6}
export QNX_CONFIGURATION=${QNX_CONFIGURATION:-$OPENENTUNE_TC/sdp/etc/qnx}
export PATH="$QNX_HOST/usr/bin:$PATH"
export LD_LIBRARY_PATH="$QNX_HOST/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# Fetched upstream sources, build outputs, and the cross install prefix.
export OPENENTUNE_TP=${OPENENTUNE_TP:-$OPENENTUNE_ROOT/third_party}
export OPENENTUNE_BUILD=${OPENENTUNE_BUILD:-$OPENENTUNE_ROOT/build}
export OPENENTUNE_PREFIX=${OPENENTUNE_PREFIX:-$OPENENTUNE_BUILD/sysroot}

# Target libscreen.so.1 used only to generate the link-time import stub.
# Supply it from an extracted firmware image or a copy pulled from the unit.
export OPENENTUNE_LIBSCREEN=${OPENENTUNE_LIBSCREEN:-$OPENENTUNE_BUILD/target-libs/libscreen.so.1}

# Target identity and the cross compiler aliases installed by the toolchain.
export OPENENTUNE_TARGET=${OPENENTUNE_TARGET:-entune-2.0}
export CROSS=${CROSS:-ntoarmv7}
export CC=${CC:-$CROSS-gcc}
export CXX=${CXX:-$CROSS-g++}
export AR=${AR:-$CROSS-ar}
export RANLIB=${RANLIB:-$CROSS-ranlib}
export STRIP=${STRIP:-$CROSS-strip}

# QNX 6.5 libc headers leak size_t into several third-party headers; force it.
export OPENENTUNE_CFLAGS=${OPENENTUNE_CFLAGS:--include stddef.h}

unset _oe_env_path
