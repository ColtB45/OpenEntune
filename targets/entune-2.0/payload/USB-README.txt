OpenEntune Entune 2.0 USB menu — Jacinto 6 (J6 / DRA74x)
=========================================================

This image is the Jacinto 6 / DRA74x (13TDANNA-DA11 family) OpenEntune
USB pre-release (v0.2.0).  It is the normal full OpenEntune pre-release for
J6.  For the Jacinto 5 / DM814x target use the separate J5 DEV-TESTING
release asset.

1. Copy the contents of this folder to the root of a FAT32 USB flash drive.
2. Insert the drive into the head unit and boot it (stock /prog2 is fine).
   The stock start.sh decodes HfofshbSnnk.ti and launches entune-menu on the
   screen (usually about 30 seconds after boot).
3. Choose an action on the touchscreen:
   - BACKUP UNIT: dumps logs, RAM, QSPI NOR, eMMC and both boot-slot images.
   - RUN OPENENTUNE FROM USB: starts SSH and openentuned from this drive.
     Double-APPS then offers TERMINAL for a USB-keyboard shell overlay.
   - SYSTEM INFO: live CPU, memory, persistent storage, boot slot; identity page.
   - BOOT SLOT: toggle next slot, back up either slot, restore passive slot.
   - MANAGE INSTALLATION: status page with INSTALL / UPDATE and UNINSTALL.
     INSTALL/UPDATE installs/updates the payload and can build hooked prog1
     from the unit's stock image; UNINSTALL removes the payload and restores
     stock prog1 from unhooked prog2. Both require this USB drive for logs.
     Keep boot.sh in the USB root; MANAGE INSTALLATION requires it as the
     installed payload boot script.
   - REBOOT UNIT: confirms, closes the menu and restarts the unit.
   - EXIT TO STOCK UI: restores native touch and closes the menu.

USB-only uninstall removes /fs/sd0/p6/openentune and, when prog1 is hooked,
restores stock prog1 from an unhooked prog2; /map is untouched.  Install,
update, uninstall and boot-slot actions require this drive because their
BEGIN/RESULT logs are appended to the backup folder.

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
