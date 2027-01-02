#!/bin/sh
# Assemble the dual-platform OpenEntune v0.2.0 pre-release USB assets:
#   - Jacinto 6 (J6 / DRA74x) full USB menu + installer payload support
#   - Jacinto 5 (J5 / DM814x) first full USB runtime with installation and
#     boot-slot management disabled in the menu
#
# Usage: scripts/make-v0.2-release.sh v0.2.0
# Requires a clean tagged tree and prebuilt binaries in $OPENENTUNE_BUILD and
# $OPENENTUNE_BUILD/j5 (or J5_BUILD).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi
: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

VERSION=${1:?usage: scripts/make-v0.2-release.sh <tag, e.g. v0.2.0>}
if [ -n "$(git -C "$ROOT" status --porcelain)" ]; then
    echo "ERROR: working tree is not clean" >&2
    exit 1
fi
if ! git -C "$ROOT" rev-parse -q --verify "refs/tags/$VERSION" >/dev/null; then
    echo "ERROR: tag $VERSION does not exist" >&2
    exit 1
fi

J5_BUILD=${J5_BUILD:-$OPENENTUNE_BUILD/j5}
RELEASE_DIR=${RELEASE_DIR:-$OPENENTUNE_BUILD/release/$VERSION}
mkdir -p "$RELEASE_DIR"

J6_OUT="$RELEASE_DIR/j6-usb-stick"
J6_TAR="$RELEASE_DIR/openentune-j6-entune-2.0-usb-$VERSION.files.tar.gz"
J6_IMG="$RELEASE_DIR/openentune-j6-entune-2.0-usb-$VERSION.img.bmap.zip"
J5_OUT="$RELEASE_DIR/j5-usb-stick"
J5_TAR="$RELEASE_DIR/openentune-j5-entune-2.0-usb-$VERSION.files.tar.gz"
J5_IMG="$RELEASE_DIR/openentune-j5-entune-2.0-usb-$VERSION.img.bmap.zip"

OPENENTUNE_VERSION="$VERSION" \
USB_OUT="$J6_OUT" USB_TARBALL="$J6_TAR" \
USB_PLATFORM_ID=j6 USB_PLATFORM_NAME="Jacinto 6 (J6) / DRA74x" \
    sh "$ROOT/scripts/package-usb.sh"

OPENENTUNE_VERSION="$VERSION" J5_BUILD="$J5_BUILD" \
USB_OUT="$J5_OUT" USB_TARBALL="$J5_TAR" \
    sh "$ROOT/scripts/package-j5-usb.sh"

# --- J6 validation ---
J6_REQUIRED="HfofshbSnnk.ti entune-menu backup.sh boot.sh openentuned aa-app cp-app touch_diag entune-term entune-bootslot ssh/start_ssh.sh ssh/dropbearmulti USB-README.txt PLATFORM.txt LICENSE NOTICE.md"
for f in $J6_REQUIRED; do
    if ! tar -tzf "$J6_TAR" | grep -qx "./$f"; then
        echo "ERROR: J6 archive is missing ./$f" >&2
        exit 1
    fi
done
if tar -tzf "$J6_TAR" | grep -E '(^|/)(authorized_keys|openentune\.conf)$|\.(dump|ifs|log)$'; then
    echo "ERROR: J6 archive contains private/config/dump/log content" >&2
    exit 1
fi
if tar -xOzf "$J6_TAR" ./PLATFORM.txt | grep -q '^platform=j6$' &&
   tar -xOzf "$J6_TAR" ./PLATFORM.txt | grep -q '^release_channel=pre-release$' &&
   tar -xOzf "$J6_TAR" ./PLATFORM.txt | grep -q '^dev_testing=no$'; then :; else
    echo "ERROR: J6 PLATFORM.txt has wrong platform/status" >&2
    exit 1
fi

# --- J5 validation ---
J5_REQUIRED="HfofshbSnnk.ti entune-menu backup.sh openentuned aa-app cp-app touch_diag entune-term entune-bootslot entune-keyd ssh/start_ssh.sh ssh/dropbearmulti USB-README.txt PLATFORM.txt LICENSE NOTICE.md"
for f in $J5_REQUIRED; do
    if ! tar -tzf "$J5_TAR" | grep -qx "./$f"; then
        echo "ERROR: J5 archive is missing ./$f" >&2
        exit 1
    fi
done
if tar -tzf "$J5_TAR" | grep -qx './boot.sh'; then
    echo "ERROR: first J5 release must not contain boot.sh" >&2
    exit 1
fi
if tar -tzf "$J5_TAR" | grep -E '(^|/)(authorized_keys|openentune\.conf)$|\.(dump|ifs|log)$'; then
    echo "ERROR: J5 archive contains private/config/dump/log content" >&2
    exit 1
fi
if tar -xOzf "$J5_TAR" ./PLATFORM.txt | grep -q '^platform=j5$' &&
   tar -xOzf "$J5_TAR" ./PLATFORM.txt | grep -q '^release_channel=pre-release$' &&
   tar -xOzf "$J5_TAR" ./PLATFORM.txt | grep -q '^dev_testing=yes$'; then :; else
    echo "ERROR: J5 PLATFORM.txt has wrong platform/status" >&2
    exit 1
fi

USB_IMAGE_NAME="OpenEntune Jacinto 6 (J6) Entune 2.0 USB (Pre-release)" \
USB_REQUIRED_FILES="$J6_REQUIRED" \
    sh "$ROOT/scripts/make-usb-image.sh" "$J6_OUT" "$J6_IMG" 6960 "$VERSION"

USB_IMAGE_NAME="OpenEntune Jacinto 5 (J5) Entune 2.0 USB (DEV-TESTING Pre-release)" \
USB_REQUIRED_FILES="$J5_REQUIRED" \
    sh "$ROOT/scripts/make-usb-image.sh" "$J5_OUT" "$J5_IMG" 6960 "$VERSION"

(
    cd "$RELEASE_DIR"
    sha256sum "openentune-j6-entune-2.0-usb-$VERSION.files.tar.gz" \
        "openentune-j6-entune-2.0-usb-$VERSION.img.bmap.zip" \
        "openentune-j5-entune-2.0-usb-$VERSION.files.tar.gz" \
        "openentune-j5-entune-2.0-usb-$VERSION.img.bmap.zip" > SHA256SUMS
)

echo "==> release directory: $RELEASE_DIR"
ls -l "$RELEASE_DIR"
cat "$RELEASE_DIR/SHA256SUMS"
