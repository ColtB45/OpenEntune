#!/bin/sh
# Fetch and patch all third-party inputs for OpenEntune (Entune 2.0).
#
#   scripts/fetch-deps.sh
#
# Everything is written below $OPENENTUNE_TP (default: <repo>/third_party)
# and is gitignored.  Re-running is safe: complete trees are left alone and
# patches that are already applied are skipped.  To reuse an existing cache:
#
#   OPENENTUNE_TP=../third_party scripts/fetch-deps.sh
#
# Pinned inputs:
#   aasdk             opencardev/aasdk @ 9bf6adf933665dee26532201719fac14a047ccf1
#   libavc            AOSP platform/external/libavc @ bf205b2249025635ce25384370bc54c6b4385600
#                     (tag android-13.0.0_r1)
#   boost headers     1.83.0
#   mbedTLS           2.28.8 (tag v2.28.8)
#   protobuf          3.19.6 (protobuf-all-3.19.6.tar.gz)
#   Dropbear          2024.86
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi
TP=${OPENENTUNE_TP:?source scripts/env.sh first}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 2)}

mkdir -p "$TP/downloads"

AASDK_URL=https://github.com/opencardev/aasdk.git
AASDK_COMMIT=9bf6adf933665dee26532201719fac14a047ccf1
LIBAVC_URL=https://android.googlesource.com/platform/external/libavc
LIBAVC_COMMIT=bf205b2249025635ce25384370bc54c6b4385600
LIBAVC_TAG=android-13.0.0_r1
BOOST_URL=https://archives.boost.io/release/1.83.0/source/boost_1_83_0.tar.bz2
BOOST_SHA256=6478edfe2f3305127cffe8caf73ea0176c53769f4bf1585be237eb30798c3b8e
MBEDTLS_URL=https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v2.28.8.tar.gz
MBEDTLS_SHA256=4fef7de0d8d542510d726d643350acb3cdb9dc76ad45611b59c9aa08372b4213
PROTOBUF_URL=https://github.com/protocolbuffers/protobuf/releases/download/v3.19.6/protobuf-all-3.19.6.tar.gz
PROTOBUF_SHA256=e815887fcd7d5a91e94c1efbf46d48b6db32928c14f71987f6018f7afd115983
DROPBEAR_URL=https://matt.ucc.asn.au/dropbear/releases/dropbear-2024.86.tar.bz2
DROPBEAR_SHA256=e78936dffc395f2e0db099321d6be659190966b99712b55c530dd0a1822e0a5e

sha256_of() {
    sha256sum "$1" | awk '{print $1}'
}

fetch_file() {
    url=$1
    dest=$2
    want=$3
    if [ -f "$dest" ] && [ "$(sha256_of "$dest")" = "$want" ]; then
        echo "==> cached $(basename "$dest")"
        return 0
    fi
    tmp="$dest.part"
    echo "==> fetching $(basename "$dest")"
    curl -fL --retry 3 --connect-timeout 20 -o "$tmp" "$url"
    got=$(sha256_of "$tmp")
    if [ "$got" != "$want" ]; then
        echo "ERROR: sha256 mismatch for $dest" >&2
        echo "  expected $want" >&2
        echo "  got      $got" >&2
        return 1
    fi
    mv "$tmp" "$dest"
}

apply_patch() {
    dir=$1
    patchfile=$2
    if (cd "$dir" && patch -p1 -R --dry-run -s < "$patchfile" >/dev/null 2>&1); then
        echo "==> $(basename "$patchfile") already applied in $(basename "$dir")"
        return 0
    fi
    echo "==> applying $(basename "$patchfile") to $(basename "$dir")"
    (cd "$dir" && patch -p1 -s < "$patchfile")
}

# --- Boost 1.83.0 headers -------------------------------------------------
if [ -f "$TP/boost/version.hpp" ]; then
    echo "==> cached boost headers ($TP/boost)"
else
    boost_tgz="$TP/downloads/boost_1_83_0.tar.bz2"
    fetch_file "$BOOST_URL" "$boost_tgz" "$BOOST_SHA256"
    echo "==> extracting Boost 1.83.0 headers"
    mkdir -p "$TP/boost"
    tar -xjf "$boost_tgz" -C "$TP/boost" --strip-components=2 boost_1_83_0/boost
fi

# --- mbedTLS 2.28.8 -------------------------------------------------------
if [ -f "$TP/mbedtls-2.28.8/CMakeLists.txt" ]; then
    echo "==> cached mbedtls-2.28.8"
else
    mbed_tgz="$TP/downloads/mbedtls-2.28.8.tar.gz"
    # Existing workspace caches may already hold the archive under another name.
    if [ -f "$TP/mbedtls.tar.gz" ] && [ "$(sha256_of "$TP/mbedtls.tar.gz")" = "$MBEDTLS_SHA256" ]; then
        cp "$TP/mbedtls.tar.gz" "$mbed_tgz"
    else
        fetch_file "$MBEDTLS_URL" "$mbed_tgz" "$MBEDTLS_SHA256"
    fi
    tar -xzf "$mbed_tgz" -C "$TP"
fi
apply_patch "$TP/mbedtls-2.28.8" "$ROOT/libs/patches/mbedtls-2.28.8-x509-timezone.patch"

# --- protobuf 3.19.6 ------------------------------------------------------
if [ -f "$TP/protobuf-3.19.6/cmake/CMakeLists.txt" ]; then
    echo "==> cached protobuf-3.19.6"
else
    pb_tgz="$TP/downloads/protobuf-all-3.19.6.tar.gz"
    if [ -f "$TP/protobuf-3.19.6.tar.gz" ] && [ "$(sha256_of "$TP/protobuf-3.19.6.tar.gz")" = "$PROTOBUF_SHA256" ]; then
        cp "$TP/protobuf-3.19.6.tar.gz" "$pb_tgz"
    else
        fetch_file "$PROTOBUF_URL" "$pb_tgz" "$PROTOBUF_SHA256"
    fi
    tar -xzf "$pb_tgz" -C "$TP"
fi

# --- aasdk ----------------------------------------------------------------
if [ -d "$TP/aasdk/.git" ] && [ -f "$TP/aasdk/CMakeLists.txt" ]; then
    echo "==> cached aasdk ($(git -C "$TP/aasdk" rev-parse --short HEAD 2>/dev/null || echo unknown))"
else
    echo "==> cloning aasdk @ $AASDK_COMMIT"
    git clone --no-checkout "$AASDK_URL" "$TP/aasdk"
    git -C "$TP/aasdk" fetch --depth 1 origin "$AASDK_COMMIT"
    git -C "$TP/aasdk" checkout --detach FETCH_HEAD
fi
apply_patch "$TP/aasdk" "$ROOT/libs/patches/aasdk-usb-reconnect.patch"
apply_patch "$TP/aasdk" "$ROOT/libs/patches/aasdk-timestamp-unaligned-load.patch"
apply_patch "$TP/aasdk" "$ROOT/libs/patches/aasdk-microphone-response-id.patch"
apply_patch "$TP/aasdk" "$ROOT/libs/patches/aasdk-usb-only-aoap.patch"
apply_patch "$TP/aasdk" "$ROOT/libs/patches/aasdk-gal-version.patch"
apply_patch "$TP/aasdk" "$ROOT/libs/patches/aasdk-gal-compat.patch"

# --- AOSP libavc ----------------------------------------------------------
if [ -f "$TP/libavc/decoder/ih264d_api.c" ]; then
    echo "==> cached libavc ($(git -C "$TP/libavc" rev-parse --short HEAD 2>/dev/null || echo unknown))"
else
    echo "==> cloning libavc @ $LIBAVC_COMMIT"
    git clone --depth 1 --branch "$LIBAVC_TAG" "$LIBAVC_URL" "$TP/libavc"
    got=$(git -C "$TP/libavc" rev-parse HEAD)
    if [ "$got" != "$LIBAVC_COMMIT" ]; then
        echo "ERROR: libavc tag $LIBAVC_TAG resolved to $got, expected $LIBAVC_COMMIT" >&2
        exit 1
    fi
fi
apply_patch "$TP/libavc" "$ROOT/libs/patches/libavc-qnx-armv7-unaligned-neon.patch"

# --- Dropbear 2024.86 -----------------------------------------------------
if [ -f "$TP/dropbear-2024.86/configure" ]; then
    echo "==> cached dropbear-2024.86"
else
    db_tgz="$TP/downloads/dropbear-2024.86.tar.bz2"
    fetch_file "$DROPBEAR_URL" "$db_tgz" "$DROPBEAR_SHA256"
    tar -xjf "$db_tgz" -C "$TP"
fi
apply_patch "$TP/dropbear-2024.86" "$ROOT/libs/patches/dropbear-2024.86-qnx-blankpass.patch"

echo "==> third-party inputs ready in $TP"
