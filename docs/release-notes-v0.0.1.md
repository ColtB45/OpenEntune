# OpenEntune v0.0.1 — Jacinto 5 diagnostic (DEV-TESTING)

> **DEV-TESTING / DIAGNOSTIC ONLY.** This is not the normal OpenEntune
> Entune 2.0 release and does not supersede v0.1.7. It targets the
> **13TDDANA-DA10** (TI Jacinto 5 / DM814x) head unit with stock firmware
> `13TDDANA-DA10_0127.kwi` for a display-only test. Do not use it to install
> OpenEntune, back up the unit, change boot slots, or modify `/fs/sd0`.

## What this bundle does

- Runs a **Cortex-A8-safe** `entune-menu-j5` build (ARMv7, VFPv3/NEONv1
  compatible) from the USB drive through the stock `start.sh`
  `/fs/U0/HfofshbSnnk.ti` GenericTool hook.
- Launches with:
  ```sh
  entune-menu-j5 --no-touch --diag-seconds 90
  ```
- Shows the OpenEntune USB menu for **90 seconds** with a visible countdown
  in the bottom-right tile (`CLOSING IN 90s`), then destroys its Screen
  window and exits back to the native UI.
- **Does not take over ACUA touch**, so native touch remains available and
  cannot be left disabled by this test.
- Includes none of the normal OpenEntune payload (`openentuned`, `aa-app`,
  `cp-app`, `entune-term`, installer/backup/boot-slot scripts, or SSH).
- Writes `uname`, menu output, and exit status to `/fs/U0/openentune-j5.log`.

## Testing steps

1. If touch was unresponsive from a previous OpenEntune USB attempt, remove
   the USB drive and reboot the unit first.
2. Write the v0.0.1 diagnostic image to an 8 GB+ USB drive with balenaEtcher
   (**Flash from file**), or extract the files tarball to the root of a FAT32
   USB drive.
3. Insert the drive and boot the unit; stock `start.sh` checks for
   `/fs/U0/HfofshbSnnk.ti` every 30 seconds.
4. Do not tap the screen; this is a display-only test.
5. Confirm whether:
   - the OpenEntune USB menu appears with `JACINTO 5 DISPLAY TEST - NO TOUCH TAKEOVER`;
   - the `CLOSING IN 90s` countdown reaches 0;
   - the menu closes and returns to the native UI;
   - `/openentune-j5.log` exists on the USB drive.
6. Share `/openentune-j5.log` and the screen observations.

If no `openentune-j5.log` appears, the stock USB launcher did not run the
diagnostic script. If the log exists, it records `uname`, menu output, and the
exit status.

## Known limitations

- Not validated on physical Jacinto 5 hardware yet; this release exists to
  collect the first on-unit display test result (reported in issue #12).
- The normal OpenEntune features (Android Auto, CarPlay, terminal,
  backup, installer, boot-slot manager, SSH) are not included or supported on
  Jacinto 5 in this diagnostic bundle.
- Display operations use the same QNX Screen API as the DRA74x build but
  against the Jacinto 5 target's `libscreen.so.1`; the diagnostic log will help
  identify any remaining differences.
- Stock `start.sh` kills `dumper` before launching the menu, matching the
  normal OpenEntune USB launcher.

## Artifacts

- [`openentune-j5-diag-v0.0.1.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.1/openentune-j5-diag-v0.0.1.img.bmap.zip)
  — balenaEtcher extended image with `.meta/image.bmap` and
  `.meta/manifest.json`
- [`openentune-j5-diag-v0.0.1.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.1/openentune-j5-diag-v0.0.1.files.tar.gz)
  — manual FAT32 copy alternative

## SHA-256

```text
838627c7334e638c268fe52b6c821cdca688bc6d20199acc36d44bd6620177d8  openentune-j5-diag-v0.0.1.img.bmap.zip
ae822f5804fc1ebd0c46a9ee43fa5c05084a6f257f2e249e78e60193602ffe73  openentune-j5-diag-v0.0.1.files.tar.gz
```

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
Third-party components retain their licenses (see `licenses/`).
