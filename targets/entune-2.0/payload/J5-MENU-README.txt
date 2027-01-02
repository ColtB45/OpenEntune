OpenEntune Jacinto 5 (J5) USB menu — v0.2.0 DEV-TESTING
=======================================================

This image is for the 13TDDANA-DA10 (TI Jacinto 5 / DM814x, Cortex-A8)
head unit with stock firmware 13TDDANA-DA10_0127.kwi.  It is the first full
OpenEntune USB pre-release for Jacinto 5.  It is a DEV-TESTING build; keep
your stock firmware and USB drive available.

Menu actions on Jacinto 5:

  BACKUP UNIT            enabled
  RUN OPENENTUNE         enabled (starts OpenEntune from this USB drive)
  SYSTEM INFO            enabled (Status and Identity pages)
  MANAGE INSTALLATION    disabled in this first J5 release
  REBOOT UNIT            enabled
  EXIT TO STOCK UI       enabled
  BOOT SLOT              disabled in this first J5 release
  TERMINAL               enabled (USB keyboard terminal)

USB root contents:

  HfofshbSnnk.ti       stock start.sh GenericTool launcher
  entune-menu          J5-safe full USB menu
  backup.sh            backup script (J5-aware)
  openentuned          J5-safe OpenEntune platform daemon
  aa-app               J5-safe Android Auto client
  cp-app               J5-safe CarPlay client
  touch_diag           J5-safe touch diagnostic / preflight helper
  entune-term          J5-safe USB keyboard terminal
  entune-bootslot      backup helper used for slot image backup
  entune-keyd          physical-key drainer / HOME publisher for the menu
  ssh/start_ssh.sh
  ssh/dropbearmulti    optional SSH helper
  USB-README.txt, PLATFORM.txt
  LICENSE, NOTICE.md, licenses/

First J5 release limitations
----------------------------
- MANAGE INSTALLATION and BOOT SLOT are disabled.  This release does not
  install OpenEntune into /fs/sd0 or modify /prog1/secondary.ifs,
  /prog2/secondary.ifs, or any boot slot.  OpenEntune runs from the USB drive
  only; keep the drive attached while using Run OpenEntune.
- Jacinto 5 is a single-core Cortex-A8 with 512 MB RAM.  Android Auto and
  CarPlay may be slow; full hardware validation on J5 is still pending.
- The J5 QSPI/NOR layout is not used by this bundle.  Backup Unit skips the
  DRA74x /dev/mem QSPI dump and records that in the backup log/identity.

Safety / behavior
-----------------
- The menu takes over ACUA touch for normal operation.  The launcher runs a
  quick touch_diag --regtest preflight first; if that fails, the menu is
  aborted before touch takeover.  After the menu exits, `entune-menu
  --restore` runs as a restore watchdog only if a saved native-touch
  snapshot still exists.
- The TERMINAL tile launches `entune-term` full screen with USB keyboard
  input, Ctrl-Alt-Q exit, right-edge touch scrollbar, and physical HOME close
  back to the menu.
- The launcher starts `entune-keyd` for the menu's standalone terminal.
  When RUN OPENENTUNE is selected, the menu stops keyd cleanly and
  openentuned takes over key node 0x7f02 for the selector/terminal.
- Backup Unit saves identity, logs, RAM archive, runtime state, the eMMC
  dump, and /prog1 + /prog2 secondary.ifs slot images and manifests.
- Do not use `pidin fds`, do not touch /dev/i2c4, and do not modify stock
  /fs/sd0 files.

Test steps
----------
1. Write the v0.2.0 J5 image with balenaEtcher (Flash from file), or extract
   the files tarball to the root of a FAT32 USB drive (8 GB+ recommended).
2. Insert the drive and reboot the unit; stock start.sh checks for
   /fs/U0/HfofshbSnnk.ti every 30 seconds.
3. Confirm the menu appears with MANAGE INSTALLATION and BOOT SLOT greyed
   out, and BACKUP UNIT, RUN OPENENTUNE, SYSTEM INFO, REBOOT UNIT, EXIT TO
   STOCK UI, and TERMINAL active.
4. Test touch navigation and SYSTEM INFO (STATUS and IDENTITY), then
   BACKUP UNIT (about 4 GB free, ~25 minutes on J5).
5. Open TERMINAL and test USB keyboard input, Ctrl-Alt-Q, touch scrollbar,
   and physical HOME returning to the menu.
6. Run RUN OPENENTUNE FROM USB.  Confirm openentuned starts, double-APPS
   opens the selector, and Android Auto / CarPlay / TERMINAL can be selected.
   USB must remain attached; EXIT or reboot returns to normal operation.
7. Share /openentune-j5.log from the USB root and any app logs with failures.
