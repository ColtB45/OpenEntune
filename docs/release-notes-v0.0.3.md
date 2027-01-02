# OpenEntune v0.0.3 — Jacinto 5 USB menu (DEV-TESTING)

> **DEV-TESTING ONLY.** This is not the normal OpenEntune Entune 2.0 DRA74x
> release and does not supersede v0.1.7. It targets the **13TDDANA-DA10**
> (TI Jacinto 5 / DM814x) head unit with stock firmware
> `13TDDANA-DA10_0127.kwi`. Do not use it to install OpenEntune, change boot
> slots, or modify `/fs/sd0`.

This release brings the normal OpenEntune USB menu to Jacinto 5 with the
features that are safe and supported on that platform. The v0.0.1 display
diagnostic and v0.0.2 passive touch diagnostic confirmed menu rendering,
countdown/close, and ACUA touch input on the reference `13TDDANA-DA10` unit.
v0.0.1 and v0.0.2 remain available; this release does not withdraw them.

## What this bundle does

- Runs the **Cortex-A8-safe** `entune-menu` through the stock `start.sh`
  `/fs/U0/HfofshbSnnk.ti` GenericTool hook. The launcher:
  1. Preflights touch takeover/restore with `touch_diag 1 0x7f05 2000000 -T`.
     If the preflight fails, the menu is aborted before touch takeover and
     the saved native touch snapshot is restored.
  2. Runs `entune-menu` with ACUA touch takeover enabled.
  3. Always runs `entune-menu --restore` afterward as a restore watchdog,
     whether the menu exited normally or stopped unexpectedly.
  4. Logs `uname`, preflight, menu, restore, and exit status to
     `/fs/U0/openentune-j5.log`.
- Shows the normal 2x4 USB menu with **only these three tiles disabled**
  (greyed out, excluded from hit-testing, and blocked from activation):
  - **Run OpenEntune from USB**
  - **Manage Installation**
  - **Boot Slot**
- Leaves these actions enabled and functional:
  - **Backup Unit** — writes the standard identity, logs, RAM archive,
    runtime state, and whole-device eMMC dump, plus `/prog1` and `/prog2`
    `secondary.ifs` images and manifests. On Jacinto 5 the DRA74x
    `/dev/mem` QSPI NOR dump is skipped with an explicit note in the backup
    log and `ident.txt`. Slot-image copies use the new
    `entune-bootslot backup-image` command, which does not open the DRA74x
    boot-record/QSPI APIs.
  - **System Info** — live Status page (CPU, memory, storage) with the
    boot-slot lines replaced by `BOOT SLOT INFO: NOT USED ON JACINTO 5`,
    and the Identity page.
  - **Reboot Unit** — uses the stock `/proc/boot/shutdown` path.
  - **Exit to Stock UI** — unregisters the menu listener, restores native
    ACUA touch, destroys the Screen overlay, and returns to the stock UI.
- Initializes the Screen window before ACUA touch takeover so a display
  failure cannot leave native touch disabled.
- Includes **`entune-term`** (Cortex-A8-safe build) on the USB drive, along
  with `touch_diag` and `entune-bootslot`. `entune-term` is not launched by
  the menu because Run OpenEntune is disabled in this build.
- Excludes `openentuned`, `aa-app`, `cp-app`, `boot.sh`, installer payload,
  boot-image hooks, and SSH startup files.

## Testing notes

1. Write the v0.0.3 image with balenaEtcher (**Flash from file**), or extract
   the files tarball to the root of a FAT32 USB drive (8 GB+ recommended).
2. Insert the drive and boot the unit; stock `start.sh` checks for
   `/fs/U0/HfofshbSnnk.ti` every 30 seconds.
3. Confirm the menu appears with **RUN OPENENTUNE**, **MANAGE INSTALLATION**,
   and **BOOT SLOT** greyed out, and the other four tiles active.
4. Test touch navigation, **SYSTEM INFO** (STATUS and IDENTITY), **EXIT TO
   STOCK UI**, and confirm native touch works again afterward.
5. Reopen the menu and test **REBOOT UNIT**.
6. For **BACKUP UNIT**, use a drive with about 4 GB free and keep power and
   USB connected for roughly 15 minutes. Confirm the completion screen, the
   `done` marker, `ident.txt`, `sd0.dump`, and `slots/prog1` + `slots/prog2`
   files, and note that QSPI was skipped on Jacinto 5.
7. Share `/openentune-j5.log` from the USB root and the backup result/log
   details with any failures.

## Build verification and known limitations

- All five J5 binaries (`entune-menu`, `entune-menu-j5`, `touch_diag`,
  `entune-term`, `entune-bootslot`) were cross-built with
  `-mcpu=cortex-a8 -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp`;
  the build checks reject fused-MAC attributes and non-Cortex-A8
  instructions (SDIV/UDIV/VFMA).
- On the DRA74x bench unit, the J5 touch regtest preflight passed with zero
  listener-table differences after restore, the J5 menu started with
  `j5=1`, took over and restored native touch with exit code 0, and
  `entune-menu --restore` completed successfully.
- **Not yet verified on physical Jacinto 5 hardware:** normal-menu touch
  takeover/restore, Backup Unit end-to-end, Reboot Unit, and Exit to Stock
  UI. Use the checklist above before relying on this build.
- The J5 QSPI/NOR layout is unknown; Backup Unit intentionally skips the
  DRA74x QSPI dump rather than reading `/dev/mem` at a DRA74x-specific
  offset.
- OpenEntune runtime, installer, boot-slot switching, Android Auto, CarPlay,
  and SSH remain unsupported on Jacinto 5 in this bundle.

## Artifacts

- [`openentune-j5-diag-v0.0.3.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.3/openentune-j5-diag-v0.0.3.img.bmap.zip)
  — balenaEtcher extended image with `.meta/image.bmap` and
  `.meta/manifest.json`
- [`openentune-j5-diag-v0.0.3.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.0.3/openentune-j5-diag-v0.0.3.files.tar.gz)
  — manual FAT32 copy alternative

## SHA-256

```text
3eedb4bb207944e173e8930bfe3b629f2eb976de4588039573e20ac1647d42fa  openentune-j5-diag-v0.0.3.img.bmap.zip
69d7d222df0f4decaafa66a24c68f8f54581c9c217596153a7772c4c761c8060  openentune-j5-diag-v0.0.3.files.tar.gz
```

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
Third-party components retain their licenses (see `licenses/`).
