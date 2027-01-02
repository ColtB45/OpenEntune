#!/bin/sh

# OpenEntune Jacinto 5 diagnostic launcher.
# Runs the Cortex-A8-safe display test without ACUA touch takeover, shows the
# USB menu with a 90-second countdown, logs to the USB root, then exits and
# destroys its Screen window so the native UI returns.

LOG=/fs/U0/openentune-j5.log
BIN=/fs/U0/entune-menu-j5

slay -f dumper 2>/dev/null

{
    echo "=== OpenEntune Jacinto 5 diagnostic ==="
    echo "launcher start"
    echo "uname: $(uname -a 2>&1)"
    if test -x "$BIN"; then
        "$BIN" --no-touch --diag-seconds 90
        echo "entune-menu-j5 exit=$?"
    else
        echo "entune-menu-j5 not found or not executable at $BIN"
        echo "entune-menu-j5 exit=127"
    fi
    echo "launcher done"
} > "$LOG" 2>&1
