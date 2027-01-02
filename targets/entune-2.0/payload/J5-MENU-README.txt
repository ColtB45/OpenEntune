OpenEntune Jacinto 5 USB menu (v0.0.4 DEV-TESTING)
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
  TERMINAL               enabled (USB keyboard terminal)

USB root contents:

  HfofshbSnnk.ti       stock start.sh GenericTool launcher
  entune-menu          J5-safe normal USB menu
  backup.sh            backup script (J5-aware)
  touch_diag           J5-safe preflight/restore helper
  entune-term          J5-safe USB keyboard terminal
  entune-bootslot      backup helper used only for slot image backup
  entune-keyd          persistent physical-key drainer / HOME publisher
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
- The TERMINAL tile launches `entune-term` full screen.  USB keyboard input
  and Ctrl-Alt-Q exit are supported; the right-edge touch scrollbar works and
  the physical HOME button closes the terminal and returns to the menu.
- The launcher starts `entune-keyd` in the background.  It reuses key node
  0x7f02, drains physical-key messages safely, and publishes HOME presses
  until the unit is rebooted (vehicle.exe key-listener entries cannot be
  unregistered).  It does not interfere with stock touch/key handling.

Test steps
----------
1. Write the v0.0.3 image with balenaEtcher (Flash from file), or extract the
   files tarball to the root of a FAT32 USB drive (8 GB+ recommended).
2. Insert the drive and reboot the unit; stock start.sh checks for
   /fs/U0/HfofshbSnnk.ti every 30 seconds.
3. Confirm the menu appears with RUN OPENENTUNE, MANAGE INSTALLATION, and
   BOOT SLOT greyed out, and the other tiles including TERMINAL active.
4. Open TERMINAL, confirm the USB keyboard shell works, drag/tap the right-
   edge touch scrollbar, press Ctrl-Alt-Q to exit to the menu, and reopen
   TERMINAL then press physical HOME to close it back to the menu.
5. Test touch navigation, SYSTEM INFO (STATUS and IDENTITY), EXIT TO STOCK
   UI, and REBOOT UNIT.  Confirm native touch works again after exiting.
6. For BACKUP UNIT, use a drive with about 4 GB free and keep power/USB
   connected for ~15 minutes.  Confirm the completion screen, the `done`
   marker, identity/dump files, and slots/prog1 + slots/prog2 images.
7. Share /openentune-j5.log from the USB root and the backup result/log
   details with any failures.
