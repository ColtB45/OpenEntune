# OpenEntune v0.2.0 — Entune 2.0 J6 + J5 pre-release

This pre-release provides separate, clearly identified USB assets for both
Entune 2.0 hardware families.  **Both platforms are pre-release builds, but
only the Jacinto 5 (J5) asset is DEV-TESTING:**

- **Jacinto 6 (J6 / DRA74x)** — normal full OpenEntune USB pre-release for the
  verified `13TDANNA-DA11` family.
- **Jacinto 5 (J5 / DM814x)** — first full OpenEntune USB **DEV-TESTING**
  pre-release for the `13TDDANA-DA10` unit with stock firmware
  `13TDDANA-DA10_0127.kwi`, CPU-safe for Cortex-A8.

> **J5 is DEV-TESTING; J6 is not.** The first J5 release runs OpenEntune from
> the USB drive only.  **MANAGE INSTALLATION** and **BOOT SLOT** are disabled
> in the J5 menu; this release does not install to `/fs/sd0`, modify `/prog1`
> or `/prog2`, or change boot slots.  J6 remains the verified full-install
> target.

## Platform assets

### Jacinto 6 / J6 (DRA74x) — pre-release (not DEV-TESTING)
- Full OpenEntune runtime: `openentuned`, `aa-app`, `cp-app`, `entune-term`,
  `touch_diag`, `entune-bootslot`, SSH helper, menu, backup, installer and
  boot-slot support.
- Includes the latest CarPlay OEM Exit-tile/requestUI handling and carkit
  callback-lifetime fix ([#13](https://github.com/ColtB45/OpenEntune/pull/13),
  contributed by [@parker-woolaver](https://github.com/parker-woolaver)).
- Uses the existing J6 DRA74x Cortex-A15 build and full installer flow.

### Jacinto 5 / J5 (DM814x / Cortex-A8) — DEV-TESTING pre-release
- Cortex-A8-safe builds (`-mcpu=cortex-a8 -mtune=cortex-a8 -mfpu=neon
  -mfloat-abi=softfp`) of `openentuned`, `aa-app`, `cp-app`, `entune-term`,
  `touch_diag`, `entune-bootslot`, Dropbear and the J5 menu/key helper.
  Build verification rejects fused-MAC attributes and non-Cortex-A8
  instructions (SDIV/UDIV/VFMA).
- Enabled menu actions:
  - **BACKUP UNIT** — identity, logs, RAM archive, runtime state, eMMC dump,
    and `/prog1` + `/prog2` `secondary.ifs` images; skips the DRA74x QSPI
    dump with a clear note.
  - **RUN OPENENTUNE FROM USB** — starts OpenEntune (openentuned selector,
    Android Auto, CarPlay, terminal) from the USB drive.  The USB drive must
    remain attached while OpenEntune is running.  The menu cleanly restores
    native touch and hands key node `0x7f02` over to `openentuned` before
    launching it.
  - **SYSTEM INFO** — live Status (single-core CPU, memory, storage, J5
    boot-slot N/A note) and Identity pages.
  - **REBOOT UNIT** — stock `/proc/boot/shutdown`.
  - **EXIT TO STOCK UI** — restores native touch and closes the menu.
  - **TERMINAL** — J5 USB-keyboard terminal with Ctrl-Alt-Q exit, touch
    scrollbar, and physical HOME returning to the menu.
- Disabled in the first J5 release:
  - **MANAGE INSTALLATION** (no installer payload or boot-hook management)
  - **BOOT SLOT** (no boot-slot switching/restore)
- J5 notes:
  - Single-core Cortex-A8 at 720 MHz with 512 MB RAM; Android Auto/CarPlay
    may be slow and full on-hardware J5 runtime validation is still pending.
  - J5 has no `/map` persistent FAT32 partition; this release runs from USB
    and does not depend on `/map` or `/fs/sd0/p6/openentune`.
  - The J5 backup layout confirms `/prog1/secondary.ifs` and
    `/prog2/secondary.ifs` are root-qnx6 files matching the stock 0127
    imagefs; no QSPI `/dev/mem` operation is performed.

## Artifacts

### Jacinto 6 (J6)
- [`openentune-j6-entune-2.0-usb-v0.2.0.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.2.0/openentune-j6-entune-2.0-usb-v0.2.0.img.bmap.zip)
  — balenaEtcher extended image with `.meta/image.bmap` and `.meta/manifest.json`
- [`openentune-j6-entune-2.0-usb-v0.2.0.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.2.0/openentune-j6-entune-2.0-usb-v0.2.0.files.tar.gz)
  — manual FAT32 copy alternative

### Jacinto 5 (J5)
- [`openentune-j5-entune-2.0-usb-v0.2.0.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.2.0/openentune-j5-entune-2.0-usb-v0.2.0.img.bmap.zip)
  — balenaEtcher extended image with `.meta/image.bmap` and `.meta/manifest.json`
- [`openentune-j5-entune-2.0-usb-v0.2.0.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.2.0/openentune-j5-entune-2.0-usb-v0.2.0.files.tar.gz)
  — manual FAT32 copy alternative

Each USB root contains `PLATFORM.txt` with `release_channel=pre-release`,
`dev_testing=no` for J6 and `dev_testing=yes` for J5, plus `platform=j6` or
`platform=j5`, `USB-README.txt`, and the platform-specific binaries.

## SHA-256

```text
3784e93d7f14994b04f163f7a77833776153cbbd2636048c95de4d31aec3382e  openentune-j6-entune-2.0-usb-v0.2.0.img.bmap.zip
c9ca4a44ada5adf8f25f507b8018be2a31be3a0b4524905fc269c0c158b819e1  openentune-j6-entune-2.0-usb-v0.2.0.files.tar.gz
97fdbfdeca289b38097882e4c7ea7fbd7349dd20746b2861e09e27f2212bbc39  openentune-j5-entune-2.0-usb-v0.2.0.img.bmap.zip
9c7c5cd6d1e03fb82dc87754c1a6acdd036d673ae4369da57ce46a04d6ada7f2  openentune-j5-entune-2.0-usb-v0.2.0.files.tar.gz
```

## Previous releases

v0.1.7 (J6 full release) and the J5 diagnostic releases v0.0.1–v0.0.5
remain available and are not withdrawn.

## Contributors

Thanks to [@parker-woolaver](https://github.com/parker-woolaver) for the
CarPlay carkit callback-lifetime fix in
[#13](https://github.com/ColtB45/OpenEntune/pull/13).

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
Third-party components retain their licenses (see `licenses/`).  `apps/carplay/`
remains a separate GPL-3.0-only component.
