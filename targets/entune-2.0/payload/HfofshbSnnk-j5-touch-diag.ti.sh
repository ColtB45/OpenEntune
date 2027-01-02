#!/bin/sh

# OpenEntune Jacinto 5 touch diagnostic launcher.
# Runs touch_diag-j5 in passive (no-takeover) mode for 90 seconds with a
# visible countdown, logging to the USB root, then exits back to native UI.

LOG=/fs/U0/openentune-j5.log
BIN=/fs/U0/touch_diag-j5

slay -f dumper 2>/dev/null

{
    echo "=== OpenEntune Jacinto 5 touch diagnostic ==="
    echo "launcher start"
    echo "uname: $(uname -a 2>&1)"
    if test -x "$BIN"; then
        "$BIN" 90 0x7f05 3000000 -N -v
        echo "touch_diag-j5 exit=$?"
    else
        echo "touch_diag-j5 not found or not executable at $BIN"
        echo "touch_diag-j5 exit=127"
    fi
    echo "launcher done"
} > "$LOG" 2>&1
