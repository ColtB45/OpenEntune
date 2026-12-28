OpenEntune Entune 2.0 USB menu
==============================

1. Copy the contents of this folder to the root of a FAT32 USB flash drive.
2. Insert the drive into the head unit and boot it (stock /prog2 is fine).
   The stock start.sh decodes HfofshbSnnk.ti and launches entune-menu on the
   screen (usually about 30 seconds after boot).
3. Choose an action on the touchscreen:
   - BACKUP UNIT: dumps logs, RAM, QSPI NOR and eMMC to this drive.
   - RUN OPENENTUNE FROM USB: starts SSH and openentuned from this drive.
   - SYSTEM INFO: shows unit identity, firmware versions and OS.
   - INSTALL OPENENTUNE: not implemented yet.
   - REBOOT UNIT: confirms, closes the menu and restarts the unit.
   - EXIT TO STOCK UI: restores native touch and closes the menu.

The backup is written to <Platform>_<serial>/ on this drive. It can take
about 15 minutes and needs about 4 GB of free space. Do not unplug the drive
while it is running. The menu offers Shutdown Unit when the backup finishes.

Logs while running:
  /tmp/entune-menu.log
  /tmp/entune-backup.log
  /tmp/entune-backup.status
  /tmp/openentuned.log
  /tmp/start_ssh.log

This menu does not install anything into internal storage. See the OpenEntune
documentation (docs/deployment.md and docs/tools README) for details.
