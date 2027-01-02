# OpenEntune v0.0.2 — Jacinto 5 touch diagnostic (DEV-TESTING)

> **DEV-TESTING / DIAGNOSTIC ONLY.** This is not the normal OpenEntune
> Entune 2.0 release and does not supersede v0.1.7. It targets the
> **13TDDANA-DA10** (TI Jacinto 5 / DM814x) head unit with stock firmware
> `13TDDANA-DA10_0127.kwi` for a passive touch diagnostic. Do not use it to
> install OpenEntune, back up the unit, change boot slots, or modify
> `/fs/sd0`.

The v0.0.1 display-only diagnostic confirmed on the reference `13TDDANA-DA10`
unit that the Cortex-A8-safe menu renders, counts down, closes, and returns to
the native UI.  This release uses the existing `touch_diag` overlay to test
touch input on the same Jacinto 5 unit.

## What this bundle does

- Runs the **Cortex-A8-safe** `touch_diag-j5` overlay through the stock
  `start.sh` `/fs/U0/HfofshbSnnk.ti` GenericTool hook:
  ```sh
  touch_diag-j5 90 0x7f05 3000000 -N -v
  ```
- Uses `-N` (**no takeover**): registers/listens on its own ACUA touch pno
  `0x7f05` and does **not** unregister or modify the stock native touch
  listeners.  Native touch stays available and cannot be left disabled by
  this test.
- Shows the live `touch_diag` screen for **90 seconds** with a visible
  `CLOSING IN 90s` countdown in the bottom bar, crosshair/trail, X/Y,
  PRESS/MOVE/RELEASE state, message counters, and raw `0x210` payload.
- Writes ACUA setup/register results, verbose touch events, unregister status,
  and exit status to `/fs/U0/openentune-j5.log`.
- After 90 seconds it destroys its Screen window and exits back to the native
  UI.  It does not include the normal OpenEntune payload or installer/backup/
  boot-slot/SSH files.

## Testing notes

Because native touch is intentionally left active for this passive test,
taps on the overlay may also reach the stock UI behind it.  That is expected;
the overlay closes automatically after 90 seconds and native touch remains
available.

If touch was unresponsive from an earlier OpenEntune USB attempt, remove the
USB drive and reboot the unit first.

1. Write the v0.0.2 diagnostic image with balenaEtcher (**Flash from file**),
   or extract the files tarball to the root of a FAT32 USB drive.
2. Insert the drive and boot the unit; stock `start.sh` checks for
   `/fs/U0/HfofshbSnnk.ti` every 30 seconds.
3. Tap several spots across the screen during the 90-second countdown and
   observe whether the crosshair/trail, X/Y, state, and message counters
   respond.
4. Confirm the countdown reaches 0, the overlay closes back to native UI, and
   native touch still works afterward.
5. Share `/openentune-j5.log` from the USB root along with screen observations.

If no `openentune-j5.log` appears, the stock USB launcher did not run the
diagnostic script.  If the log exists, it records `uname`, ACUA setup/register
results, verbose touch events, unregister status, and exit code.

## Known limitations

- Not yet validated on physical Jacinto 5 hardware for touch; this release
  collects the first passive touch test result.
- The normal OpenEntune features (Android Auto, CarPlay, terminal, backup,
  installer, boot-slot manager, SSH) are not included or supported on
  Jacinto 5 in this diagnostic bundle.
- v0.0.1 (display diagnostic) remains available; this v0.0.2 release is an
  additional diagnostic build and does not withdraw v0.0.1.

## Artifacts

- [`openentune-j5-diag-v0.0.2.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.2/openentune-j5-diag-v0.0.2.img.bmap.zip)
  — balenaEtcher extended image with `.meta/image.bmap` and
  `.meta/manifest.json`
- [`openentune-j5-diag-v0.0.2.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.2/openentune-j5-diag-v0.0.2.files.tar.gz)
  — manual FAT32 copy alternative

## SHA-256

```text
c9c4f3b8c8c1db8397f06850eaf62d3aebeebd9058b7f815e20c46b7a03fb0bc  openentune-j5-diag-v0.0.2.img.bmap.zip
64b430089be11bab7b385a07443bd336cad3670b098d65a0661d9d0fb42a4082  openentune-j5-diag-v0.0.2.files.tar.gz
```

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
Third-party components retain their licenses (see `licenses/`).
