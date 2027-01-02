#!/bin/sh

# OpenEntune Jacinto 5 USB menu launcher.
# Preflights ACUA takeover/restore, runs the normal menu with J5-disabled
# tiles, and restores the native touch snapshot after the menu exits.

LOG=/fs/U0/openentune-j5.log
MENU=/fs/U0/entune-menu
TDIAG=/fs/U0/touch_diag
KEYD=/fs/U0/entune-keyd

slay -f dumper 2>/dev/null

{
    echo "=== OpenEntune Jacinto 5 USB menu ==="
    echo "launcher start"
    echo "uname: $(uname -a 2>&1)"
    if test -x "$TDIAG"; then
        "$TDIAG" 1 0x7f05 2000000 -T
        RT=$?
        echo "touch regtest exit=$RT"
        if test "$RT" != "0"; then
            echo "touch regtest failed; restoring snapshot"
            "$TDIAG" 1 0x7f05 2000000 -r
            echo "touch restore exit=$?"
            echo "launcher aborting menu"
            echo "launcher done"
            exit 1
        fi
    fi
    if test -x "$KEYD"; then
        "$KEYD" > /tmp/entune-j5-keyd.out 2>&1 &
        echo "entune-keyd started"
    else
        echo "entune-keyd not found; physical HOME key unavailable"
    fi
    if test -x "$MENU"; then
        "$MENU"
        echo "entune-menu exit=$?"
        if test -f /tmp/entune_menu_touch.bak ;then
            "$MENU" --restore
            echo "restore exit=$?"
        else
            echo "restore skipped (no saved snapshot)"
        fi
    else
        echo "entune-menu not found or not executable at $MENU"
    fi
    echo "launcher done"
} > "$LOG" 2>&1
