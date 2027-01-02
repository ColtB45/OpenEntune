OpenEntune Jacinto 5 touch diagnostic (v0.0.2 DEV-TESTING)
==========================================================

This diagnostic image is for the 13TDDANA-DA10 (TI Jacinto 5 / DM814x)
head unit, tested with stock firmware 13TDDANA-DA10_0127.kwi.  The v0.0.1
display test succeeded on this unit.  This is a DEV-TESTING release and is a
passive touch-only diagnostic; it is not the normal OpenEntune Entune 2.0
release.

Files on this USB drive:

  HfofshbSnnk.ti       stock start.sh GenericTool launcher
  touch_diag-j5        Cortex-A8-safe touch diagnostic overlay
  openentune-j5.log    created after the test runs
  README-J5-DIAG.txt
  LICENSE, NOTICE.md, licenses/

Safety / behavior
-----------------
- This test runs touch_diag with `-N` (no-takeover): it registers and listens
  on its own ACUA touch pno 0x7f05 and does NOT unregister or modify the stock
  native touch listeners.
- It does NOT run backup, installer, boot-slot, SSH, or any /fs/sd0 write.
- No normal OpenEntune payload (openentuned/aa-app/cp-app/entune-term) is
  included on this image.
- The touch diagnostic overlay appears for 90 seconds.  The bottom bar shows
  a live `CLOSING IN 90s` countdown.  After 90 seconds the overlay destroys
  its Screen window and exits back to the native UI.
- Because native touch is NOT taken over, taps may also reach the stock UI
  behind the overlay.  That is expected for this passive test and is not a
  failure; the overlay closes automatically after 90 seconds.
- The launcher kills the stock crash handler (dumper) like the normal
  OpenEntune USB launcher, then runs the touch diagnostic.

Before testing
--------------
If touch was unresponsive from an earlier attempt with a normal OpenEntune
USB image, remove the USB drive and reboot the head unit first.

Test steps
----------
1. Write the v0.0.2 diagnostic image with balenaEtcher using Flash from file,
   or extract the files tarball to the root of a FAT32 USB drive.
2. Insert the USB drive and reboot the head unit.
3. Wait a few minutes: stock start.sh checks for /fs/U0/HfofshbSnnk.ti every
   30 seconds.
4. During the 90-second countdown, tap several spots across the screen.  Watch
   whether the crosshair/trail, X/Y, PRESS/MOVE/RELEASE state, and message
   counters respond.  Do not expect the stock UI behind the overlay to stay
   unchanged; taps may affect it while touch takeover is off.
5. Confirm that the countdown reaches 0 and the overlay closes back to the
   native UI after 90 seconds, and that native touch works afterward.
6. Remove the USB drive and share /openentune-j5.log from its root, along
   with what appeared on screen and whether touch events were detected.

If no openentune-j5.log appears on the USB root, stock start.sh did not run
the launcher.  If the log exists, it records uname, ACUA setup/register
results, verbose touch events, unregister status, and the exit code.
