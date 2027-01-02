#!/bin/sh
# Assemble the public Jacinto 5 diagnostic release assets for a tagged version.
#
# Usage: scripts/make-j5-diag-release.sh v0.0.1
#        J5_DIAG_VARIANT=touch scripts/make-j5-diag-release.sh v0.0.2
#        J5_DIAG_VARIANT=menu scripts/make-j5-diag-release.sh v0.0.4
# Requires the tagged commit to be clean and the toolchain/build environment
# prepared.  Produces a minimal files tarball and balenaEtcher extended USB
# image.  The display/touch variants are diagnostic-only; the menu variant
# includes the J5-safe menu, J5-aware backup, touch preflight, entune-term,
# and slot-image helper, but no OpenEntune daemon/installer/boot/SSH payload.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
if [ -z "${OPENENTUNE_ROOT:-}" ]; then
    . "$ROOT/scripts/env.sh"
fi
: "${OPENENTUNE_BUILD:?source scripts/env.sh first}"

VERSION=${1:?usage: scripts/make-j5-diag-release.sh <tag, e.g. v0.0.1>}
VARIANT=${J5_DIAG_VARIANT:-display}
case "$VARIANT" in
    display)
        BIN_NAME=entune-menu-j5
        README_NAME=README-J5-DIAG.txt
        REQUIRED_FILES="HfofshbSnnk.ti entune-menu-j5 README-J5-DIAG.txt LICENSE NOTICE.md"
        IMAGE_NAME="OpenEntune Jacinto 5 Diagnostic (DEV-TESTING)"
        ;;
    touch)
        BIN_NAME=touch_diag-j5
        README_NAME=README-J5-DIAG.txt
        REQUIRED_FILES="HfofshbSnnk.ti touch_diag-j5 README-J5-DIAG.txt LICENSE NOTICE.md"
        IMAGE_NAME="OpenEntune Jacinto 5 Touch Diagnostic (DEV-TESTING)"
        ;;
    menu)
        BIN_NAME=entune-menu
        README_NAME=README-J5-MENU.txt
        REQUIRED_FILES="HfofshbSnnk.ti entune-menu backup.sh touch_diag entune-term entune-bootslot entune-keyd README-J5-MENU.txt LICENSE NOTICE.md"
        IMAGE_NAME="OpenEntune Jacinto 5 USB Menu (DEV-TESTING)"
        ;;
    *)
        echo "ERROR: unknown J5_DIAG_VARIANT: $VARIANT" >&2
        exit 1
        ;;
esac
if [ -n "$(git -C "$ROOT" status --porcelain)" ]; then
    echo "ERROR: working tree is not clean" >&2
    exit 1
fi
if ! git -C "$ROOT" rev-parse -q --verify "refs/tags/$VERSION" >/dev/null; then
    echo "ERROR: tag $VERSION does not exist" >&2
    exit 1
fi

RELEASE_DIR=${RELEASE_DIR:-$OPENENTUNE_BUILD/release/$VERSION}
USB_OUT="$RELEASE_DIR/usb-stick"
USB_TARBALL="$RELEASE_DIR/openentune-j5-diag-$VERSION.files.tar.gz"
USB_IMAGE="$RELEASE_DIR/openentune-j5-diag-$VERSION.img.bmap.zip"
mkdir -p "$RELEASE_DIR"

sh "$ROOT/scripts/build-j5-diag.sh"

J5_DIAG_VARIANT="$VARIANT" J5_DIAG_USB_OUT="$USB_OUT" \
    J5_DIAG_TARBALL="$USB_TARBALL" \
    sh "$ROOT/scripts/package-j5-diag.sh"

if tar -tzf "$USB_TARBALL" | grep -E '(^|/)(authorized_keys|openentune\.conf)$|\.(dump|ifs|log)$'; then
    echo "ERROR: diagnostic archive contains private/config/dump/log content" >&2
    exit 1
fi
for f in $REQUIRED_FILES; do
    if ! tar -tzf "$USB_TARBALL" | grep -qx "./$f"; then
        echo "ERROR: diagnostic archive is missing required file ./$f" >&2
        exit 1
    fi
done
if tar -tzf "$USB_TARBALL" | grep -Eq '^\./(openentuned|aa-app|cp-app|boot\.sh|ssh)(/|$)'; then
    echo "ERROR: diagnostic archive unexpectedly contains normal OpenEntune payload" >&2
    exit 1
fi
if [ "$VARIANT" != "menu" ] && tar -tzf "$USB_TARBALL" | grep -Eq '^\./(entune-menu|touch_diag|entune-term|entune-bootslot|backup\.sh)$'; then
    echo "ERROR: diagnostic archive unexpectedly contains normal menu payload" >&2
    exit 1
fi
if [ "$VARIANT" = "touch" ] && tar -tzf "$USB_TARBALL" | grep -Eq '^\./entune-menu-j5$'; then
    echo "ERROR: touch diagnostic archive unexpectedly contains entune-menu-j5" >&2
    exit 1
fi
if [ "$VARIANT" = "display" ] && tar -tzf "$USB_TARBALL" | grep -Eq '^\./touch_diag-j5$'; then
    echo "ERROR: display diagnostic archive unexpectedly contains touch_diag-j5" >&2
    exit 1
fi
if [ "$VARIANT" = "menu" ] && tar -tzf "$USB_TARBALL" | grep -Eq '^\./(entune-menu-j5|touch_diag-j5|entune-term-j5|entune-bootslot-j5|entune-keyd-j5)$'; then
    echo "ERROR: menu archive unexpectedly contains -j5 build names" >&2
    exit 1
fi

USB_IMAGE_NAME="$IMAGE_NAME" \
USB_REQUIRED_FILES="$REQUIRED_FILES" \
    sh "$ROOT/scripts/make-usb-image.sh" "$USB_OUT" "$USB_IMAGE" 6960 "$VERSION"

(
    cd "$RELEASE_DIR"
    sha256sum "openentune-j5-diag-$VERSION.files.tar.gz" \
        "openentune-j5-diag-$VERSION.img.bmap.zip" > SHA256SUMS
)

echo "==> release directory: $RELEASE_DIR"
ls -l "$RELEASE_DIR"
cat "$RELEASE_DIR/SHA256SUMS"
