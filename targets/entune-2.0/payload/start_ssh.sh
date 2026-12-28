#!/proc/boot/ksh

# Script directory: prefer binaries/keys next to this script first.  That
# keeps a USB payload (/fs/U0/ssh/start_ssh.sh) self-contained on a stock
# unit while preserving the persistent /fs/sd0/p6/openentune order when installed.
SCRIPT_DIR=""
case "$0" in
    */*) SCRIPT_DIR=${0%/*} ;;
esac

# 1. Stop noisy/conflicting background daemons
slay -f dumper 2>/dev/null

# 2. Bring up ASIX USB Ethernet on en0 (10.1.1.47/24)
TARGET="ifwatchd"
TIMEOUT=30
i=0
while [ -z "$(slay -p "$TARGET" 2>/dev/null)" ] && [ "$i" -lt "$TIMEOUT" ]; do
    sleep 1
    i=$((i + 1))
        echo "Waiting for $TARGET"
done
echo "Killing $TARGET"
slay -f -Q "$TARGET"

if ! ifconfig en0 >/dev/null 2>&1; then
    mount -Tio-pkt /proc/boot/devn-asix.so
fi
ifconfig en0 10.1.1.47/24 up

# 3. Locate dropbearmulti and install symlinks in /tmp
BIN_SRC=""
if [ -n "$SCRIPT_DIR" ] && [ -s "$SCRIPT_DIR/dropbearmulti" ]; then
    BIN_SRC="$SCRIPT_DIR/dropbearmulti"
fi
if [ -z "$BIN_SRC" ]; then
    for candidate in /fs/sd0/p6/openentune/ssh/dropbearmulti /fs/sd0/p6/openentune/dropbearmulti /map/ssh/dropbearmulti /map/dropbearmulti /fs/U0/ssh/dropbearmulti /fs/U0/dropbearmulti; do
        if [ -s "$candidate" ]; then
            BIN_SRC="$candidate"
            break
        fi
    done
fi

if [ -z "$BIN_SRC" ]; then
    echo "ERROR: dropbearmulti not found next to script, /fs/sd0/p6/openentune, /map, or /fs/U0"
    exit 1
fi

for app in dropbear dbclient dropbearkey scp ssh; do
    ln -sf "$BIN_SRC" "/tmp/$app"
done

# 4. Ensure /dev/urandom is seeded and PTY driver is running
if [ ! -e /dev/urandom ] && [ -x /fs/sd0/random ]; then
    i=0
    /fs/sd0/random -p -t
    while [ ! -e /dev/urandom ] && [ "$i" -lt 50 ]; do
        sleep 0.1
        i=$((i + 1))
    done
fi
if [ -e /dev/urandom ]; then
    i=0
    while [ "$i" -lt 50 ]; do
        if dd if=/dev/urandom of=/dev/null bs=1 count=1 2>/dev/null; then
            break
        fi
        sleep 0.1
        i=$((i + 1))
    done
fi
pidin a | grep '[d]evc-pty' >/dev/null || /proc/boot/devc-pty &

# 5. Install authorized_keys into 0700 /tmp/root/.ssh for strict Dropbear checks
mkdir -p /tmp/root/.ssh
chmod 700 /tmp/root /tmp/root/.ssh
KEYS_SRC=""
if [ -n "$SCRIPT_DIR" ] && [ -s "$SCRIPT_DIR/authorized_keys" ]; then
    KEYS_SRC="$SCRIPT_DIR/authorized_keys"
fi
if [ -z "$KEYS_SRC" ]; then
    for keysrc in /fs/sd0/p6/openentune/ssh/authorized_keys /map/ssh/authorized_keys /fs/U0/ssh/authorized_keys; do
        if [ -s "$keysrc" ]; then
            KEYS_SRC="$keysrc"
            break
        fi
    done
fi
if [ -n "$KEYS_SRC" ]; then
    cp "$KEYS_SRC" /tmp/root/.ssh/authorized_keys
    chmod 600 /tmp/root/.ssh/authorized_keys
fi

# 6. Persist host key on /map/ssh so fingerprint never changes across reboots
if [ -f /map/ssh/dropbear_ed25519_host_key ]; then
    HOST_KEY="/map/ssh/dropbear_ed25519_host_key"
else
    HOST_KEY="/tmp/dropbear_ed25519_host_key"
fi
[ -s "$HOST_KEY" ] || /tmp/dropbearkey -t ed25519 -f "$HOST_KEY"

# 7. Preserve PATH
if [ ! -f /tmp/root/.profile ]; then
    if [ -f /map/ssh/.profile ]; then
        ln -sf /map/ssh/.profile /tmp/root/.profile
    else
        if [ -d /map/ssh ] && [ -w /map/ssh ]; then
            PFILE=/map/ssh/.profile
        else
            PFILE=/tmp/root/.profile
        fi
        cat << 'EOF' > "$PFILE"
export PATH=":/tmp:/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/fs/sd0:/fs/sd0/cmd:/:/opt/bin"
EOF
        if [ "$PFILE" != "/tmp/root/.profile" ]; then
            ln -sf "$PFILE" /tmp/root/.profile
        fi
    fi
fi

# 8. Start Dropbear
# Start Dropbear in passwordless root mode (-B disables password)
# /tmp/dropbear -B -p 22 -r "$HOST_KEY"

# Start Dropbear in key-only mode (-s disables password auth, -g disables root password)
/tmp/dropbear -s -g -p 22 -r "$HOST_KEY"
