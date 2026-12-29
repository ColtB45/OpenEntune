OpenEntune Entune 2.0 USB menu
==============================

1. Copy the contents of this folder to the root of a FAT32 USB flash drive.
2. Insert the drive into the head unit and boot it (stock /prog2 is fine).
   The stock start.sh decodes HfofshbSnnk.ti and launches entune-menu on the
   screen (usually about 30 seconds after boot).
3. Choose an action on the touchscreen:
   - BACKUP UNIT: dumps logs, RAM, QSPI NOR, eMMC and both boot-slot images.
   - RUN OPENENTUNE FROM USB: starts SSH and openentuned from this drive.
   - SYSTEM INFO: live CPU, memory, persistent storage, boot slot; identity page.
   - BOOT SLOT: toggle next slot, back up either slot, restore passive slot.
   - UNINSTALL OPENENTUNE: available only when /fs/sd0/p6/openentune exists;
     otherwise this cell keeps the grey INSTALL OPENENTUNE placeholder.
   - REBOOT UNIT: confirms, closes the menu and restarts the unit.
   - EXIT TO STOCK UI: restores native touch and closes the menu.

USB-only uninstall removes /fs/sd0/p6/openentune and leaves /map, /prog1 and
/prog2 untouched.  Boot-slot and uninstall actions require this drive because
their BEGIN/RESULT logs are appended to the backup folder.

The backup is written to <Platform>_<serial>/ on this drive, including
slots/prog1/ and slots/prog2/ images and logs/maintenance.log. It can take
about 15 minutes and needs about 4 GB of free space. Do not unplug the drive
while it is running. The menu offers Shutdown Unit when the backup finishes.

Logs while running:
  /tmp/entune-menu.log
  /tmp/entune-backup.log
  /tmp/entune-backup.status
  /tmp/entune-maint.log
  /tmp/entune-maint.status
  /tmp/openentuned.log
  /tmp/start_ssh.log

This menu does not install anything into internal storage. See the OpenEntune
documentation (docs/deployment.md and docs/tools README) for details.
