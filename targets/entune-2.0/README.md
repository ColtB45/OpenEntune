# Entune 2.0 target

Verified target support for the Panasonic 13.5CY DRA74x head unit
(`13TDANNA-DA11`, Toyota `86100-35412`, CQ-XT15EAAJ) running QNX Neutrino 6.5.0
SP1 on TI DRA74x.  See
[docs/entune-2.0-models.md](../../docs/entune-2.0-models.md) for the complete
confirmed US/Mexico DRA74x model ID list; the other listed model IDs are
untested with OpenEntune, and other Entune generations are unsupported.

| Path | Purpose |
| :--- | :--- |
| `target.env` | Target identity, architecture flags, payload/staging paths, SSH/UART constants, active/fallback IFS paths. |
| `include/screen/screen.h` | QNX Screen shim header (the QNX 6.5 sysroot has none). |
| `acua/acua_gotfix.c`, `.h`, `acua_gotfix_table.c` | `libacua.so` GOT repair (1485 R_ARM_JUMP_SLOT entries; two unused libgcc frame-registration slots remain unresolved and are logged as expected). Regenerate the table with `scripts/gen-acua-gotfix.py <libacua.so>` if needed; `libacua.so` is not redistributed. |
| `dropbear/localoptions.h`, `qnx_compat.c` | QNX 6.5 Dropbear configuration and compatibility functions. |
| `patches/start.sh-persistent-hook.patch` | Stock IFS `start.sh` patch installing the `/fs/sd0/p6/openentune/boot.sh` hook; applied by `scripts/build-ifs.sh`. |
| `patches/usblauncher.lua-android-auto.patch` | Optional stock `usblauncher.lua` ignore rules for Android Auto USB IDs. |
| `payload/boot.sh` | Starts/seeds the QNX random source, then starts SSH and `openentuned` from `/fs/sd0/p6/openentune` or `/map`.  Logs default to stdout/stderr at warning/error threshold (`OPENENTUNE_LOG_LEVEL=info|verbose`, `OPENENTUNE_LOG_FILE` opt in). |
| `payload/start_ssh.sh` | Brings up ASIX Ethernet at `10.1.1.47`, sets up `/dev/urandom` (waiting until readable), host key, and starts Dropbear in passwordless root mode (`-B`).  No `authorized_keys` file is used.  Prefers files next to the script (for a self-contained `/fs/U0/ssh` payload) before the persistent paths. |
| `payload/backup.sh` | Backup implementation run by the USB menu; follows the known-good `start.sh` dump format, omits the unsafe `pidin fds` probe, saves both boot-slot images/manifests under `slots/`, and leaves shutdown to the menu. |
| `payload/HfofshbSnnk.ti.sh` | Launcher source encoded into the USB `HfofshbSnnk.ti`; kills `dumper` and starts `/fs/U0/entune-menu`. |
| `payload/USB-README.txt` | Short instructions copied to the USB flash drive root. |
| `system_info.c`, `system_info.h` | Shared SPID/version/USRCONF/uname reader used by the USB menu and the double-APPS selector System Info screen. |
| `system_status.c`, `system_status.h` | Shared live QNX status sampler: per-core CPU idle-thread time, memory from `/proc` + syspage asinfo, persistent writable mounts via `getmntinfo`/`statvfs`. |
| `oe_font.c`, `oe_font.h` | Shared 5x7 ASCII font (printable ASCII incl. lowercase/symbols; menus render uppercase) used by `touch_diag`, the USB menu and the selector. |
| `oe_draw.c`, `oe_draw.h` | Shared clipped rectangle fill; wide rows use 128-bit NEON stores on ARMv7 while glyph-sized fills remain scalar. Used by the USB menu and the selector (`touch_diag` keeps its own background fill). |
| `boot_slot_info.c`, `boot_slot_info.h` | Shared helper-path lookup and `entune-bootslot status` parser for the menus. |
| `slot_backup.c`, `slot_backup.h` | Slot backup manifest (`slots/<slot>/info.txt`), path and CRC32 helpers. |
| `maintenance_log.c`, `maintenance_log.h` | Shared backup-folder resolution/creation and append-only `logs/maintenance.log` writer. |
| `slot_maintenance.c`, `slot_maintenance.h` | Background slot-image backup and verified passive-slot restore worker used by `entune-bootslot`. |
| `oe_sha256.c`, `oe_sha256.h` | Shared SHA-256 file hashing for slot-image comparison and install/update logs. |
| `ifs_image.c`, `ifs_image.h` | Read-only QNX IFS directory walker and generic hook-image patcher (uncompressed images only; comment trimming, slot padding, checksum recompute). |
| `install_payload.c`, `install_payload.h` | Atomic p6 payload install/update with required-file validation, optional-file handling, CarPlay/config/key preservation and staged directory swap. |
| `platform/` | `openentuned` platform daemon: ACUA input, focus/selector (including two-page System Info, Boot Slot manager, Reboot Unit), Screen/libavc video, ALSA/mic, USB arbiter (launches `aa-app`/`cp-app`), IPC server. |

See [docs/entune-2.0.md](../../docs/entune-2.0.md) for verified display,
ACUA input, audio, microphone, USB/SDP, and focus-switching behavior, and
[docs/deployment.md](../../docs/deployment.md) for safe installation and
recovery.  Other DRA74x Entune 2.0 model IDs are untested; other Entune
generations (including the older 13CY / Jacinto 5 family) are unsupported.

Only `/prog1/secondary.ifs` is ever hooked manually; keep `/prog2/secondary.ifs`
stock unless the Boot Slot Manager explicitly restores a chosen backup to the
passive slot (which replaces `/prog2` when booted from `/prog1`).  Persistent
files belong in `/fs/sd0/p6/openentune/`, never on `p3`.
