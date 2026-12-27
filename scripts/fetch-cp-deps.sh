#!/bin/sh
# Fetch the extra third-party sources used by cp-app (wired CarPlay).
#
#   scripts/fetch-cp-deps.sh
#
# Everything is written below $OPENENTUNE_TP (gitignored).  Re-running is safe.
#
# Pinned inputs:
#   Monocypher 4.0.2 (BSD-2-Clause OR CC0-1.0) - Ed25519 / X25519 for AirPlay
#   lwIP 2.2.1 (BSD-3-Clause)                  - IPv6/TCP/UDP over CDC-NCM
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi
TP=${OPENENTUNE_TP:?source scripts/env.sh first}

mkdir -p "$TP/downloads"

LWIP_URL=https://github.com/lwip-tcpip/lwip/archive/refs/tags/STABLE-2_2_1_RELEASE.tar.gz
LWIP_SHA256=ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539
MONOCYPHER_URL=https://github.com/LoupVaillant/Monocypher/archive/refs/tags/4.0.2.tar.gz
MONOCYPHER_SHA256=bc1ca30b1b2654e4e7daf2492c0d204200e55137f23fda6b7142fd7d523bd6b4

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

# --- lwIP 2.2.1 -----------------------------------------------------------
if [ -f "$TP/lwip-2.2.1/src/core/init.c" ]; then
    echo "==> cached lwip-2.2.1"
else
    tgz="$TP/downloads/lwip-2.2.1.tar.gz"
    fetch_file "$LWIP_URL" "$tgz" "$LWIP_SHA256"
    rm -rf "$TP/lwip-2.2.1"
    mkdir -p "$TP/lwip-2.2.1"
    tar -xzf "$tgz" -C "$TP/lwip-2.2.1" --strip-components=1
fi

# --- Monocypher 4.0.2 -----------------------------------------------------
if [ -f "$TP/monocypher-4.0.2/src/monocypher.c" ]; then
    echo "==> cached monocypher-4.0.2"
else
    tgz="$TP/downloads/monocypher-4.0.2.tar.gz"
    fetch_file "$MONOCYPHER_URL" "$tgz" "$MONOCYPHER_SHA256"
    rm -rf "$TP/monocypher-4.0.2"
    mkdir -p "$TP/monocypher-4.0.2"
    tar -xzf "$tgz" -C "$TP/monocypher-4.0.2" --strip-components=1
fi

echo "==> cp-app third-party inputs ready in $TP"
