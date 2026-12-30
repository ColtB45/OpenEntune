# OpenEntune v0.1.0 — first Entune 2.0 release (pre-release)

OpenEntune is an open platform for Toyota Entune head units running QNX
Neutrino.  This first pre-release targets the verified **Entune 2.0 Panasonic
13.5CY** unit (`13TDANNA-DA11`, Toyota `86100-35412`, CQ-XT15EAAJ) only.

## Highlights

- **Android Auto (`aa-app`)** over USB/AOAP using aasdk, mbedTLS, protobuf, and
  the shared OpenEntune platform services.
- **Apple CarPlay (`cp-app`)** wired client: USB `0x52` handoff, CDC-NCM/lwIP,
  lockdown pairing/TLS, MFi iAP2 authentication, AirPlay video, aligned
  800x480 touch, unplug/replug recovery, APPS selector, and HOME
  native/projected focus.
- **`openentuned` platform daemon:** ACUA touch/keys, focus/selector, QNX
  Screen video pipeline, ALSA playback, Sound.exe/ECNR microphone capture,
  USB arbitration, and the AF_UNIX platform API.
- **USB stock-unit menu (`entune-menu`):**
  - Backup unit (logs, RAM, QSPI NOR, eMMC, both boot-slot images).
  - Run OpenEntune from USB.
  - Two-page System Info: live per-core/overall CPU, memory, persistent
    writable storage used/free, active/next boot slot, and identity/firmware.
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
| Entune 2.0 13.5CY target | Verified |
| Android Auto (`aa-app`) | Working / verified / needs testing |
| Apple CarPlay (`cp-app`) | Working / bench-verified / needs testing |
| Other Entune generations | Unsupported |
| Backup camera | Not implemented |

**Needs testing:**
- **Android Auto:** boot-time auto-connect needs broader phone testing. Some
  phones (Pixel 8 Pro on Android 17) do not auto-connect after a unit reboot
  and must be unplugged/replugged.
- **CarPlay:** all testing has been with an iPhone XS on iOS 18; iOS 19+ needs
  testing.
- **Both:** real amplifier/speaker and microphone/ECNR hardware validation.

## Install

See [install.md](install.md) for full instructions.  The primary asset is the
balenaEtcher image `openentune-entune-2.0-usb-v0.1.0.img.zip` for an 8 GB or
larger USB flash drive.  In balenaEtcher choose **Flash from URL** and use:

```text
https://github.com/ColtB45/OpenEntune/releases/download/v0.1.0/openentune-entune-2.0-usb-v0.1.0.img.zip
```

Alternatively download the `.img.zip` and use **Flash from file**.  The
archive contains `.meta/image.bmap` so Etcher writes and verifies mapped
blocks.  No manual FAT32 formatting, extraction, or file copying is needed.
The `openentune-entune-2.0-usb-v0.1.0.tar.gz` tarball remains available for
manual FAT32 copying.

Once the USB drive is written, boot the unit, optionally run **BACKUP UNIT**,
then use **MANAGE INSTALLATION → INSTALL / UPDATE** and reboot.  Keep the USB
drive attached during install and keep the unit backup for recovery.

## Known limitations

- Only Entune 2.0 is supported/verified.
- Wired CarPlay on iOS 18 (iPhone XS) only; iOS 19+ untested.
- Real amplifier/speaker and microphone/ECNR hardware validation remains.
- Android Auto boot-time auto-connect varies by phone (Pixel 8 Pro/Android 17
  requires unplug/replug after a unit reboot).
- Boot-image creation supports uncompressed QNX IFS images that contain the
  expected `fs/sd0/start.sh` USB-launcher anchor; compressed or unsupported
  layouts abort without changes.
- Backup camera is not implemented.

## Artifacts

- `openentune-entune-2.0-usb-v0.1.0.img.zip` — balenaEtcher bmap image for an 8 GB+ USB flash drive
- `openentune-entune-2.0-usb-v0.1.0.tar.gz` — manual FAT32 copy alternative
- `SHA256SUMS`

Source is available from the `v0.1.0` git tag.  No separate payload tarball
is published for this release.  Stock firmware, vendor libraries, dumps, and
personal keys are not redistributed.

## License

OpenEntune is licensed under **GPL-3.0-only**; see `LICENSE` and `NOTICE.md`.
`apps/carplay/` remains a separate GPL-3.0-only component; third-party
components retain their licenses (see `licenses/` and `apps/carplay/NOTICE.md`).
