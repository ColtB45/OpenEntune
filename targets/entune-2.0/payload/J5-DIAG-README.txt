OpenEntune Jacinto 5 display diagnostic (v0.0.1 DEV-TESTING)
============================================================

This diagnostic image is for the 13TDDANA-DA10 (TI Jacinto 5 / DM814x)
head unit, tested with stock firmware 13TDDANA-DA10_0127.kwi.  It is a
DEV-TESTING release and is display-only; it is not the normal OpenEntune
Entune 2.0 release.

Files on this USB drive:

  HfofshbSnnk.ti       stock start.sh GenericTool launcher
  entune-menu-j5       Cortex-A8-safe display test menu
  openentune-j5.log    created after the test runs
  README-J5-DIAG.txt
  LICENSE, NOTICE.md, licenses/

Safety / behavior
-----------------
- This test does NOT take over ACUA touch.  Native touch stays available.
- It does NOT run backup, installer, boot-slot, SSH, or any /fs/sd0 write.
- No normal OpenEntune payload (openentuned/aa-app/cp-app/entune-term) is
  included on this image.
- The OpenEntune USB menu appears for 90 seconds.  The bottom-right tile
  shows "CLOSING IN 90s" and counts down.  After 90 seconds the overlay
  closes, destroys its Screen window, and returns to the native UI.
- The launcher kills the stock crash handler (dumper) like the normal
  OpenEntune USB launcher, then runs the diagnostic menu.

Before testing
--------------
If touch was unresponsive from an earlier attempt with a normal OpenEntune
USB image, remove the USB drive and reboot the head unit first.

Test steps
----------
1. Write the v0.0.1 diagnostic image with balenaEtcher using Flash from file,
   or extract the files tarball to the root of a FAT32 USB drive.
2. Insert the USB drive and reboot the head unit.
3. Wait a few minutes: stock start.sh checks for /fs/U0/HfofshbSnnk.ti every
   30 seconds.
4. Do not tap the menu; this is a display-only test with touch takeover off.
5. Observe whether the menu appears, whether the bottom-right countdown
   reaches 0, and whether it closes back to the native UI after 90 seconds.
6. Remove the USB drive and share /openentune-j5.log from its root, along
   with what appeared on screen.

If no openentune-j5.log appears on the USB root, stock start.sh did not run
the launcher.  If the log exists, it records uname, menu output, and the exit
status.
