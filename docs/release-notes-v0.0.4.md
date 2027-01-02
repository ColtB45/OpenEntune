# OpenEntune v0.0.4 — Jacinto 5 USB menu with terminal (DEV-TESTING)

> **DEV-TESTING ONLY.** This is not the normal OpenEntune Entune 2.0 DRA74x
> release and does not supersede v0.1.7. It targets the **13TDDANA-DA10**
> (TI Jacinto 5 / DM814x) head unit with stock firmware
> `13TDDANA-DA10_0127.kwi`. Do not use it to install OpenEntune, change boot
> slots, or modify `/fs/sd0`.

This release adds the **TERMINAL** entry to the Jacinto 5 USB menu and
provides the missing terminal integration on that platform. It supersedes
the v0.0.3 Jacinto 5 menu build, which included `entune-term` in the bundle
but did not expose it in the menu. v0.0.1, v0.0.2, and v0.0.3 remain
available; this release does not withdraw them.

## What this bundle does

- Runs the **Cortex-A8-safe** `entune-menu` through the stock `start.sh`
  `/fs/U0/HfofshbSnnk.ti` GenericTool hook. The launcher:
  1. Preflights touch takeover/restore with `touch_diag 1 0x7f05 2000000 -T`.
     If the preflight fails, the menu is aborted before touch takeover and
     the saved native touch snapshot is restored.
  2. Starts `entune-keyd` in the background to own/reuse ACUA key node
     `0x7f02`, drain physical-key messages, and publish physical HOME presses
     to `/tmp/entune-j5-home.count`. The key listener entry cannot be
     unregistered from vehicle.exe, so the drainer stays resident until the
     unit is rebooted; this prevents an abandoned key queue from overflowing
     while not interfering with stock key delivery.
  3. Runs `entune-menu` with ACUA touch takeover enabled.
  4. Always runs `entune-menu --restore` afterward as a restore watchdog,
     whether the menu exited normally or stopped unexpectedly.
  5. Logs `uname`, preflight, menu, restore, and exit status to
     `/fs/U0/openentune-j5.log`.
- Shows the normal 2x4 USB menu with these three tiles disabled (greyed out,
  excluded from hit-testing, and blocked from activation):
  - **Run OpenEntune from USB**
  - **Manage Installation**
  - **Boot Slot**
- Adds the enabled **TERMINAL** tile in the eighth grid slot (when
  `/fs/U0/entune-term` is executable):
  - Launches the Cortex-A8-safe `entune-term` full-screen terminal with USB
    HID keyboard input and `/proc/boot/ksh` shell.
  - The menu hides its own Screen overlay and acts as the platform touch
    bridge for the terminal, so the right-edge touch scrollbar works without
    `openentuned`.
  - **Physical HOME** closes the terminal and returns to the menu.
  - **Ctrl-Alt-Q** exits the terminal and returns to the menu.
  - On terminal exit the menu re-shows its overlay and resumes touch
    handling without releasing the native-touch takeover snapshot.
- Keeps **Backup Unit**, **System Info**, **Reboot Unit**, and **Exit to
  Stock UI** enabled and functional:
  - **Backup Unit** saves identity, logs, RAM archive, runtime state, the
    whole-device eMMC dump, and `/prog1` + `/prog2` `secondary.ifs` images
    and manifests. On Jacinto 5 the DRA74x `/dev/mem` QSPI NOR dump is
    skipped with an explicit note. Slot image copies use
    `entune-bootslot backup-image`, which does not open DRA74x boot-record/
    QSPI APIs.
  - **System Info** shows live Status with the boot-slot lines replaced by
    `BOOT SLOT INFO: NOT USED ON JACINTO 5`, plus the Identity page.
  - **Reboot Unit** uses the stock `/proc/boot/shutdown` path.
  - **Exit to Stock UI** unregisters the menu listener, restores native
    ACUA touch, destroys the Screen overlay, and returns to the stock UI.
- Bundle includes `entune-menu`, `backup.sh`, `touch_diag`, `entune-term`,
  `entune-bootslot`, and `entune-keyd`, plus README and licenses. It still
  excludes `openentuned`, `aa-app`, `cp-app`, `boot.sh`, installer payload,
  boot-image hooks, and SSH startup files.

## Testing notes

1. Write the v0.0.4 image with balenaEtcher (**Flash from file**), or extract
   the files tarball to the root of a FAT32 USB drive (8 GB+ recommended).
2. Insert the drive and boot the unit; stock `start.sh` checks for
   `/fs/U0/HfofshbSnnk.ti` every 30 seconds.
3. Confirm the menu appears with **RUN OPENENTUNE**, **MANAGE INSTALLATION**,
   and **BOOT SLOT** greyed out, and **BACKUP UNIT**, **SYSTEM INFO**,
   **REBOOT UNIT**, **EXIT TO STOCK UI**, and **TERMINAL** active.
4. Open **TERMINAL** with a USB keyboard attached. Confirm the shell works,
   tap/drag the right-edge touch scrollbar, press **Ctrl-Alt-Q** to return
   to the menu, reopen **TERMINAL**, then press physical **HOME** to close it
   back to the menu.
5. Test touch navigation, **SYSTEM INFO** (STATUS and IDENTITY), **EXIT TO
   STOCK UI**, and confirm native touch works again afterward. Reopen the
   menu and test **REBOOT UNIT**.
6. For **BACKUP UNIT**, use a drive with about 4 GB free and keep power and
   USB connected for roughly 15 minutes. Confirm the completion screen, the
   `done` marker, `ident.txt`, `sd0.dump`, and `slots/prog1` + `slots/prog2`
   files, and note that QSPI was skipped on Jacinto 5.
7. Share `/openentune-j5.log` from the USB root and the backup result/log
   details with any failures.

## Build verification and known limitations

- All J5 binaries (`entune-menu`, `entune-menu-j5`, `touch_diag`,
  `entune-term`, `entune-bootslot`, `entune-keyd`) were cross-built with
  `-mcpu=cortex-a8 -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp`;
  the build checks reject fused-MAC attributes and non-Cortex-A8
  instructions (SDIV/UDIV/VFMA).
- On the DRA74x bench unit, the J5 touch regtest preflight passed with zero
  listener-table differences after restore. The J5 menu started with
  `j5=1`, took over and restored native touch with exit code 0, launched
  `entune-term` over the menu, served its touch socket
  (`terminal touch attached`), closed the terminal when the published HOME
  counter changed and returned to the menu.  `entune-keyd` started, reused
  key node `0x7f02`, and drained keys without faults.
- **Not yet verified on physical Jacinto 5 hardware:** terminal keyboard
  input, touch-scrollbar forwarding, physical HOME delivery through
  `entune-keyd`, normal-menu touch takeover/restore, Backup Unit end-to-end,
  Reboot Unit, and Exit to Stock UI. Use the checklist above before relying
  on this build.
- The J5 QSPI/NOR layout is unknown; Backup Unit intentionally skips the
  DRA74x QSPI dump rather than reading `/dev/mem` at a DRA74x-specific
  offset.
- `entune-keyd` intentionally remains resident until reboot because ACUA key
  listener entries cannot be removed from `vehicle.exe`. It only drains key
  messages and publishes HOME events; it does not alter stock touch/key
  delivery or restart any vehicle service.
- OpenEntune runtime, installer, boot-slot switching, Android Auto, CarPlay,
  and SSH remain unsupported on Jacinto 5 in this bundle.

## Artifacts

- [`openentune-j5-diag-v0.0.4.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.4/openentune-j5-diag-v0.0.4.img.bmap.zip)
  — balenaEtcher extended image with `.meta/image.bmap` and
  `.meta/manifest.json`
- [`openentune-j5-diag-v0.0.4.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.4/openentune-j5-diag-v0.0.4.files.tar.gz)
  — manual FAT32 copy alternative

## SHA-256

```text
b2d94e3db56d663c1de9c31da48cf79978f00d678681aadf2d169cdfd00a010f  openentune-j5-diag-v0.0.4.img.bmap.zip
5735432a2f368792c4a0c4cc1f5bf196c3d3bf2b5d81bd0b78baad915fd3af22  openentune-j5-diag-v0.0.4.files.tar.gz
```

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
Third-party components retain their licenses (see `licenses/`).
