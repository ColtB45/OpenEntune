# OpenEntune v0.1.6 — Entune 2.0 release (pre-release)

OpenEntune is an open platform for Toyota Entune head units running QNX
Neutrino.  This pre-release targets the **Entune 2.0 Panasonic 13.5CY
DRA74x** family; the verified reference unit is **`13TDANNA-DA11`**
(Toyota `86100-35412`, CQ-XT15EAAJ).  See
[entune-2.0-models.md](entune-2.0-models.md) for the complete confirmed
US/Mexico DRA74x model ID list.  Other model IDs in that family are untested
with OpenEntune; other Entune generations are unsupported.

## Changes in v0.1.6

- **Firmware-agnostic runtime compatibility:** removed the generated
  per-firmware ACUA GOT table, fixed `vehicle.exe` listener address, fixed
  `peripheral.exe` callback offsets, and hardcoded ALSA card/device selection.
  The platform now:
  - reparses ELF32 program/dynamic headers and repairs `libacua.so` PLT slots
    at runtime using exported symbols;
  - discovers `vehicle.exe`'s listener table by scanning its writable loaded
    segment;
  - discovers the stock `peripheral.exe` USB/iPod callback layout at runtime;
  - discovers ALSA playback and capture endpoints from stock MME SQL or
    `/dev/snd`, retaining environment-variable overrides;
  - uses a shared state-directory resolver with USB-only and stock-boot
    fallbacks;
  - builds hooked boot images with a generic, fail-closed IFS patcher that
    locates `fs/sd0/start.sh` and verifies the inserted marker, image size,
    and IFS checksum.
  Runtime compatibility was verified on `13TDANNA-DA11` firmware **0146** and
  **0167**.
- **Touch restore fix after USB menu exit:** the runtime listener-table scanner
  now remains able to locate the table after all touch-group entries are
  removed and only unremovable key-group entries remain.  This fixes native
  touch becoming unresponsive after exiting the USB menu on 0146 while
  physical buttons continued to work.  `entune-menu --restore` also reports
  restore failures instead of silently succeeding.
- **System Info identity version:** the IDENTITY pages in `entune-menu` and the
  `openentuned` selector now show the combined firmware identity, for example
  `13TDANNA-DA11_0146 (01010192)`, derived from the platform ID and
  `13cymain_version.dat`.  `openentuned --compat-probe` includes the same
  `identity=` value.
- **Backup progress and elapsed time:** the backup progress bar now tracks the
  growing `sd0.dump` file during the eMMC dump instead of stopping at 32% until
  the dump completes.  The backup completion screen now shows elapsed time in
  `HH:MM:SS` format in a larger font.
- **Stock-boot SSH helper:** `start_ssh.sh` creates and guards `/tmp/root`
  before linking `.profile`, so SSH bring-up works on stock slots without the
  persistent IFS hook.
- **No hardcoded unit model in Android Auto:** `aa-app` uses
  `OPENENTUNE_HEAD_UNIT_MODEL` or the generic `Entune 2.0` identity instead of
  hardcoding `13TDANNA-DA11`.

### Included from v0.1.5

- **CarPlay NCM notifications on newer iPhones:** keeps a read pending on the
  CDC-NCM interrupt/notification endpoint while the link is active.
- **USB-only CarPlay pairing state:** keeps pairing and AirPlay identity in
  `/tmp/openentune-carplay` until reboot when `/fs/sd0/p6/openentune` is not
  installed.
- Includes the v0.1.4 boot-slot QSPI commit-confirmation and USB maintenance
  logging fixes, the v0.1.3 `prog1` install free-space recovery flow, and the
  v0.1.2 firmware 0167, USB menu teardown, CarPlay touch handoff, HOME focus,
  and screen visibility latency fixes.

## Highlights

- **Android Auto (`aa-app`)** over USB/AOAP using aasdk, mbedTLS, protobuf, and
  the shared OpenEntune platform services.
- **Apple CarPlay (`cp-app`)** wired client: USB `0x52` handoff, CDC-NCM/lwIP,
  lockdown pairing/TLS, MFi iAP2 authentication, AirPlay video, aligned
  800x480 touch, unplug/replug recovery, APPS selector, and HOME
  native/projected focus.
- **`openentuned` platform daemon:** ACUA touch/keys, focus/selector, QNX
  Screen video pipeline, runtime-discovered ALSA playback, Sound.exe/ECNR
  microphone capture, USB arbitration, and the AF_UNIX platform API.
- **USB stock-unit menu (`entune-menu`):**
  - Backup unit (logs, RAM, QSPI NOR, eMMC, both boot-slot images) with
    continuous eMMC progress and completion elapsed time.
  - Run OpenEntune from USB.
  - Two-page System Info: live per-core/overall CPU, memory, persistent
    writable storage used/free, active/next boot slot, and identity/firmware
    including the version string.
  - Boot Slot Manager: toggle next slot, back up either slot, restore the
    passive slot from a verified backup.
  - Manage Installation: install/update/reinstall payload, build a hooked
    boot image from the unit's uncompressed stock image, and uninstall
    (including restoring stock `prog1` from an unhooked `prog2`).
- **Automatic boot-counter maintenance:** `openentuned` runs a guarded
  `entune-bootslot auto-maintain` after healthy startup when near the IPL
  cycle threshold, without changing a pending slot switch.
- **Touch Diagnostic** and shared 5×7 font across diagnostics and menus.
- **Optional SSH:** `start_ssh.sh` brings up Dropbear in passwordless root
  mode on `10.1.1.47` when ASIX USB Ethernet is available.  No SSH key file is
  bundled.

## Support status

| Feature | Status |
| :--- | :--- |
| Entune 2.0 13.5CY DRA74x (verified on `13TDANNA-DA11`) | Verified on DA11 firmware 0146 and 0167; other model IDs untested |
| Android Auto (`aa-app`) | Working / verified / needs testing |
| Apple CarPlay (`cp-app`) | Working / bench-verified / needs testing |
| Other Entune generations | Unsupported |
| Backup camera | Not implemented |

**Needs testing:**
- **Other Entune 2.0 model IDs:** the other confirmed US/Mexico DRA74x model
  IDs in [entune-2.0-models.md](entune-2.0-models.md) are untested with
  OpenEntune.
- **Android Auto:** boot-time auto-connect needs broader phone testing. Some
  phones (Pixel 8 Pro on Android 17) do not auto-connect after a unit reboot
  and must be unplugged/replugged.
- **CarPlay:** all testing has been with an iPhone XS on iOS 18; iOS 19+ needs
  testing.
- **Both:** real amplifier/speaker and microphone/ECNR hardware validation.

## Install

See [install.md](install.md) for full instructions.  The primary artifact is
the balenaEtcher image
[`openentune-entune-2.0-usb-v0.1.6.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.1.6/openentune-entune-2.0-usb-v0.1.6.img.bmap.zip)
for an 8 GB or larger USB flash drive.  Download it, then in balenaEtcher
choose **Flash from file** and select the downloaded ZIP.  Do not use **Flash
from URL**, because it does not use the bmap sparse mode.  The archive
contains `.meta/image.bmap` and `.meta/manifest.json` so Etcher writes and
verifies mapped blocks.  No manual FAT32 formatting, extraction, or file
copying is needed.  The manual FAT32 tarball is
[`openentune-entune-2.0-usb-v0.1.6.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.1.6/openentune-entune-2.0-usb-v0.1.6.files.tar.gz).

Once the USB drive is written, boot the unit, optionally run **BACKUP UNIT**,
then use **MANAGE INSTALLATION → INSTALL / UPDATE** and reboot.  Keep the USB
drive attached during install and keep the unit backup for recovery.

## Known limitations

- Only the verified Entune 2.0 DRA74x target `13TDANNA-DA11` is validated;
  other Entune 2.0 model IDs in [entune-2.0-models.md](entune-2.0-models.md)
  are untested, and other Entune generations are unsupported.
- Wired CarPlay on iOS 18 (iPhone XS) only; iOS 19+ untested.
- Real amplifier/speaker and microphone/ECNR hardware validation remains.
- Android Auto boot-time auto-connect varies by phone (Pixel 8 Pro/Android 17
  requires unplug/replug after a unit reboot).
- Boot-image creation supports uncompressed QNX IFS images that contain the
  expected `fs/sd0/start.sh` anchor; compressed or unsupported layouts abort
  without changes.
- Backup camera is not implemented.

## Artifacts

- `openentune-entune-2.0-usb-v0.1.6.img.bmap.zip` — balenaEtcher extended
  bmap image for an 8 GB+ USB flash drive
- `openentune-entune-2.0-usb-v0.1.6.files.tar.gz` — manual FAT32 copy
  alternative

The v0.1.5, v0.1.4, v0.1.3, v0.1.2, and v0.1.1 releases and tags remain for
source/history, but their USB image assets have been withdrawn; use v0.1.6 for
USB installation.  Source is available from the `v0.1.6`, `v0.1.5`, `v0.1.4`,
`v0.1.3`, `v0.1.2`, `v0.1.1`, and historical `v0.1.0` tags.  No separate
payload tarball or separate checksum asset is published.  Stock firmware,
vendor libraries, dumps, and personal keys are not redistributed.

## SHA-256

```text
54fed548f76f038ca9174db144d388257b55477e8ce451b0470038eb4afc06c6  openentune-entune-2.0-usb-v0.1.6.img.bmap.zip
61b3743a30d3ed81602e088f0a6022a4a627ebdeb41ebcc851cda2d6d35d588d  openentune-entune-2.0-usb-v0.1.6.files.tar.gz
```

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
`apps/carplay/` remains a separate GPL-3.0-only component; third-party
components retain their licenses (see `licenses/` and `apps/carplay/NOTICE.md`).
