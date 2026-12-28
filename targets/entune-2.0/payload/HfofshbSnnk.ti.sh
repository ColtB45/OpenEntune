#!/bin/sh

# Stock Entune start.sh decodes HfofshbSnnk.ti into /tmp/GenericTool.sh and
# runs it when a USB drive containing the file is present at boot.
# This launcher starts the fullscreen entune-menu from the USB root.

# Stop the Panasonic crash handler before running a custom binary.
slay -f dumper 2>/dev/null

if test -x /fs/U0/entune-menu ;then
	/fs/U0/entune-menu > /tmp/entune-menu.log 2>&1
	echo "entune-menu exited with status $?" >> /tmp/entune-menu.log
else
	echo "entune-menu not found or not executable at /fs/U0/entune-menu" > /tmp/entune-menu.log
fi
