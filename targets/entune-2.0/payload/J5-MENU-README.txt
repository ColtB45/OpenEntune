OpenEntune Jacinto 5 USB menu (v0.0.3 DEV-TESTING)
==================================================

This image is for the 13TDDANA-DA10 (TI Jacinto 5 / DM814x) head unit,
tested with stock firmware 13TDDANA-DA10_0127.kwi.  It is a DEV-TESTING
Jacinto 5 build of the normal OpenEntune USB menu, not the DRA74x release.

Menu actions on Jacinto 5:

  BACKUP UNIT            enabled
  RUN OPENENTUNE         disabled (not supported on J5 in this build)
  SYSTEM INFO            enabled (Status and Identity pages)
  MANAGE INSTALLATION    disabled (not supported on J5 in this build)
  REBOOT UNIT            enabled
  EXIT TO STOCK UI       enabled
  BOOT SLOT              disabled (not supported on J5 in this build)

USB root contents:

  HfofshbSnnk.ti       stock start.sh GenericTool launcher
  entune-menu          J5-safe normal USB menu
  backup.sh            backup script (J5-aware)
  touch_diag           J5-safe preflight/restore helper
  entune-term          included terminal binary (not launched by this menu)
  entune-bootslot      backup helper used only for slot image backup
  README-J5-MENU.txt
  LICENSE, NOTICE.md, licenses/

Safety / behavior
-----------------
- The menu takes over ACUA touch for normal operation.  The launcher runs a
  quick touch_diag --regtest preflight first; if that fails, the menu is
  aborted before touch takeover.  After the menu exits (normally or not), the
  launcher runs `entune-menu --restore` to restore the native touch snapshot.
- No OpenEntune payload (openentuned/aa-app/cp-app), installer payload, boot
  image hook, or SSH startup files are included.  This menu cannot install
  OpenEntune or change boot slots.
- Backup Unit saves identity, logs, RAM archive, runtime state, the eMMC dump,
  and /prog1 + /prog2 secondary.ifs slot images.  On Jacinto 5 the DRA74x
  QSPI NOR /dev/mem dump is skipped and noted in the backup log/identity.
- touch_diag and entune-term are included on the USB drive; entune-term is
  not launched by this menu (Run OpenEntune is disabled).

Test steps
----------
1. Write the v0.0.3 image with balenaEtcher (Flash from file), or extract the
   files tarball to the root of a FAT32 USB drive (8 GB+ recommended).
2. Insert the drive and reboot the unit; stock start.sh checks for
   /fs/U0/HfofshbSnnk.ti every 30 seconds.
3. Confirm the menu appears with RUN OPENENTUNE, MANAGE INSTALLATION, and
   BOOT SLOT greyed out.
4. Test touch navigation, SYSTEM INFO (STATUS and IDENTITY), EXIT TO STOCK
   UI, and REBOOT UNIT.  Confirm native touch works again after exiting.
5. For BACKUP UNIT, use a drive with about 4 GB free and keep power/USB
   connected for ~15 minutes.  Confirm the completion screen, the `done`
   marker, identity/dump files, and slots/prog1 + slots/prog2 images.
6. Share /openentune-j5.log from the USB root and the backup result/log
   details with any failures.
