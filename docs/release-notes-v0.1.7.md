# OpenEntune v0.1.7 — Entune 2.0 release (pre-release)

OpenEntune is an open platform for Toyota Entune head units running QNX
Neutrino.  This pre-release targets the **Entune 2.0 Panasonic 13.5CY
DRA74x** family; the verified reference unit is **`13TDANNA-DA11`**
(Toyota `86100-35412`, CQ-XT15EAAJ).  See
[entune-2.0-models.md](entune-2.0-models.md) for the complete confirmed
US/Mexico DRA74x model ID list.  Other model IDs in that family are untested
with OpenEntune; other Entune generations are unsupported.

## Changes in v0.1.7

- **USB-keyboard terminal (`entune-term`):** added the selector's
  **TERMINAL** entry and a full-screen 800x480 terminal overlay:
  - raw `libusbdi` boot-protocol HID keyboard input with explicit USB
    configuration/interface selection and hotplug reconnect;
  - PTY shell using `/proc/boot/ksh`, ANSI/VT100 cursor movement, erase,
    scroll regions, SGR colours, scrollback, arrows/function keys, and
    Ctrl-letter combinations;
  - classic VGA/console 8x16 bitmap font on a 96x26 character grid, with the
    bundled font license notice;
  - `PS1`-controlled default prompt showing the current directory with
    `$HOME` abbreviated to `~` and a `#` privilege symbol (`~#`, `/#`,
    `/map#`), starting in `/tmp/root`;
  - `PageUp` / `PageDown` full-page scrollback, `Ctrl-Alt-Q` exit, and a
    touch-interactive scrollbar on the right edge with tap-to-jump and
    thumb dragging;
  - physical `HOME` closes the terminal overlay (selector stays topmost
    when open, then closes first);
  - removed the earlier `Ctrl-Alt-R` shell-restart shortcut;
  - `openentuned` routes ACUA touch events to the terminal over the
    platform IPC socket without preempting active projection apps, restores
    native touch when the terminal exits, and clears the touch route on
    disconnect;
  - the USB menu/payload packaging includes `entune-term` and sets
    `OPENENTUNE_TERM_APP` for the USB launch path.
- **Installer progress display fix (`entune-menu`):**
  - shows `CHECKING BOOT IMAGES`, `HASHING PROG1`, and `HASHING PROG2`
    immediately instead of remaining at 0%;
  - shows `BUILDING BOOT IMAGE` and `VERIFYING BOOT IMAGE` stages and
    corrected later-stage progress percentages;
  - preserves the `VUPDATA_RESUME.BIN` root-space retry wait.
- **Model documentation cleanup:** restricted the supported-model list to
  confirmed Panasonic 13.5CY DRA74x/Jacinto 6 Entune 2.0 units, updated the
  model list and removed unsupported Jacinto 5 entries.

## Highlights

- **Android Auto (`aa-app`)** over USB/AOAP using aasdk, mbedTLS, protobuf, and
  the shared OpenEntune platform services.
- **Apple CarPlay (`cp-app`)** wired client: USB `0x52` handoff, CDC-NCM/lwIP,
  lockdown pairing/TLS, MFi iAP2 authentication, AirPlay video, aligned
  800x480 touch, unplug/replug recovery, APPS selector, and HOME
  native/projected focus.
- **`openentuned` platform daemon:** ACUA touch/keys, focus/selector, QNX
  Screen video pipeline, runtime-discovered ALSA playback, Sound.exe/ECNR
  microphone capture, USB arbitration, the AF_UNIX platform API, and touch
  forwarding for the terminal overlay.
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
- **USB-keyboard terminal (`entune-term`):** selector-launched diagnostic
  root shell with a classic VGA/console 8x16 font, full-page scrollback,
  touch scrollbar, and physical HOME close.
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
| USB-keyboard terminal (`entune-term`) | Added / bench-verified on the reference unit; wider keyboard and touch testing remains |
| Other Entune generations | Unsupported |
| Backup camera | Not implemented |

**Needs testing:**
- **Other Entune 2.0 model IDs:** the other confirmed US/Mexico DRA74x model
  IDs in [entune-2.0-models.md](entune-2.0-models.md) are untested with
  OpenEntune.
- **Android Auto:** boot-time auto-connect needs broader phone testing.  Some
  phones (Pixel 8 Pro on Android 17) do not auto-connect after a unit reboot
  and must be unplugged/replugged.
- **CarPlay:** all testing has been with an iPhone XS on iOS 18; iOS 19+ needs
  testing.
- **USB terminal:** tested with a Logitech USB receiver on the reference unit;
  broader USB keyboard layouts, hubs, and touch/scrollbar usage need testing.
- **Both projection apps:** real amplifier/speaker and microphone/ECNR
  hardware validation.

## Install

See [install.md](install.md) for full instructions.  The primary artifact is
the balenaEtcher image
[`openentune-entune-2.0-usb-v0.1.7.img.bmap.zip`](https://github.com/ColtB45/OpenEntune/releases/download/v0.1.7/openentune-entune-2.0-usb-v0.1.7.img.bmap.zip)
for an 8 GB or larger USB flash drive.  Download it, then in balenaEtcher
choose **Flash from file** and select the downloaded ZIP.  Do not use **Flash
from URL**, because it does not use the bmap sparse mode.  The archive
contains `.meta/image.bmap` and `.meta/manifest.json` so Etcher writes and
verifies mapped blocks.  No manual FAT32 formatting, extraction, or file
copying is needed.  The manual FAT32 tarball is
[`openentune-entune-2.0-usb-v0.1.7.files.tar.gz`](https://github.com/ColtB45/OpenEntune/releases/download/v0.1.7/openentune-entune-2.0-usb-v0.1.7.files.tar.gz).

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
- The USB terminal requires `openentuned` for physical HOME close and the
  touch scrollbar; launching `entune-term` standalone provides keyboard
  input only.
- Boot-image creation supports uncompressed QNX IFS images that contain the
  expected `fs/sd0/start.sh` anchor; compressed or unsupported layouts abort
  without changes.
- Backup camera is not implemented.

## Artifacts

- `openentune-entune-2.0-usb-v0.1.7.img.bmap.zip` — balenaEtcher extended
  bmap image for an 8 GB+ USB flash drive
- `openentune-entune-2.0-usb-v0.1.7.files.tar.gz` — manual FAT32 copy
  alternative

The v0.1.6, v0.1.5, v0.1.4, v0.1.3, v0.1.2, and v0.1.1 releases and tags
remain for source/history, but their USB image assets have been withdrawn;
use v0.1.7 for USB installation.  Source is available from the `v0.1.7`,
`v0.1.6`, `v0.1.5`, `v0.1.4`, `v0.1.3`, `v0.1.2`, `v0.1.1`, and historical
`v0.1.0` tags.  No separate payload tarball or separate checksum asset is
published.  Stock firmware, vendor libraries, dumps, and personal keys are not
redistributed.

## SHA-256

```text
94baad55ab985dfeaab67847d63d4bef8d64fc6e820acffeb3657565f50fd767  openentune-entune-2.0-usb-v0.1.7.img.bmap.zip
4e6f1e9d4f75e6fd5aa9e918f4974faf5ebee6a3bf8001f15dba558f7b7634bf  openentune-entune-2.0-usb-v0.1.7.files.tar.gz
```

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
`apps/carplay/` remains a separate GPL-3.0-only component; third-party
components retain their licenses (see `licenses/` and `apps/carplay/NOTICE.md`).
The terminal's classic VGA 8x16 glyph data is covered by
[licenses/LICENSE-VGA16-font.txt](https://github.com/ColtB45/OpenEntune/blob/v0.1.7/licenses/LICENSE-VGA16-font.txt).
