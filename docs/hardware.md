# Hardware and target access

## Supported hardware

OpenEntune targets the Toyota **Entune 2.0** Panasonic 13.5CY DRA74x / Jacinto 6
family.  Only the **`13TDANNA-DA11`** head unit below is verified and tested;
see [entune-2.0-models.md](entune-2.0-models.md) for the complete confirmed
US/Mexico model ID list and notes on untested family variants.

| Item | Value |
| :--- | :--- |
| Head unit | Panasonic `13TDANNA-DA11` (Toyota `86100-35412`, CQ-XT15EAAJ) |
| SoC | TI DRA74x / Jacinto 6 — dual Cortex-A15 with NEON/VFPv4, SGX544 GPU |
| OS | QNX Neutrino 6.5.0 SP1 (`2014/02/12-15:46:21EST TI-DRA74X-EVM armle`) |
| ABI | ELF32 ARM EABI5, `e_flags 0x05000002`, interpreter `/usr/lib/ldqnx.so.2` |
| Display | Single 800×480 panel, QNX Screen 1.1 |
| Audio | QNX io-audio ALSA plugin API (`libasound.so.2` at `/proc/boot/libasound.so.2`) |
| USB | `io-usb` on `omap5-xhci` with client DDK `libusbdi.so.2` |
| Network | ASIX USB Ethernet (`devn-asix.so`) on `en0` when a dongle is attached |
| Internal storage | eMMC QNX6 partitions `p3`–`p7` under `/fs/sd0`; internal eMMC FAT32 `/map` (`/dev/sd1t12`, ~7.4 GB) |
| Removable storage | USB flash drive mounted at `/fs/U0` |
| Diagnostic console | QNX serial console on `/dev/ser3`, **115200 8N1** |

Other DRA74x Entune 2.0 model IDs are untested with OpenEntune; verify them
with the USB-only menu and a unit backup before installing.  Other Entune
generations (including the older 13CY / Jacinto 5 family) are unsupported and
unimplemented.  Do not apply these images, patches, or instructions to them.

## UART console

The target's QNX console is available on a UART at **115200 baud, 8 data bits,
no parity, 1 stop bit** (3.3 V TTL levels).  On the target it is `/dev/ser3`.

### Physical connector, location, and pinout

> **PLACEHOLDER — user input required.**
>
> The physical UART connector location, pad/header identification, pin
> numbering, pinout (TX, RX, GND, and any VCC/reference pins), and safe
> disassembly/access instructions for the 13.5CY board **have not been
> documented here yet**.
>
> `TODO(user): fill in the exact board location, connector/pad names, and
> pinout diagram or photograph reference before anyone connects a UART adapter.`
>
> Until this section is completed, verify the correct test points from board
> documentation or continuity checks rather than guessing.  Use a 3.3 V TTL
> USB-UART adapter; do not connect RS-232 voltage levels.  Always connect GND
> first and never drive a target TX/RX pin with a higher voltage.

### Host-side serial access

The included `tools/uart_exec.py` assumes a host-side serial bridge exposed
through a tmux pane (`uart-pi`, log `/tmp/uart.log` by default).  Edit the
`PI`, `LOG`, and serial-device settings at the top of the script if your host
bridge is named differently.  It also provides compressed Base64 file transfer
using the target-side `b64recv` helper; see [tools/README.md](../tools/README.md).

On the unit, keep command output compact and avoid commands that never return
(`top`, `sloginfo -w`, `less`, `cat /dev/...`, or `dd` without `count=`).

## Storage map

| Path | Medium | Purpose and policy |
| :--- | :--- | :--- |
| `/prog1/secondary.ifs` | Boot slot 1 | **Active boot image.**  OpenEntune hooks this image to run the persistent payload if present. |
| `/prog2/secondary.ifs` | Boot slot 2 | **Stock fallback.**  Leave stock manually; the Boot Slot Manager can restore a chosen backup to the passive slot with explicit confirmation. |
| `/fs/sd0/p3`–`p5`, `p7` | Internal eMMC QNX6 | Stock system data.  Treat as read-only; do not store custom files on `p3`. |
| `/fs/sd0/p6` | Internal eMMC QNX6 | Writable persistent partition.  OpenEntune payload lives in `/fs/sd0/p6/openentune/`. |
| `/fs/sd0` stock files | Internal eMMC QNX6 | `USRCONF`, `start.sh`, `SPID_*`, `libacua.so`, etc.  Do not modify unauthorized stock files. |
| `/map` | Internal eMMC FAT32 (`/dev/sd1t12`) | Persistent staging/recovery area (~7.4 GB).  Also searched by the boot and SSH scripts. |
| `/fs/U0` | USB flash drive | Removable transfer medium; disappears when unplugged. |
| `/tmp`, `/fs/tmpfs` | RAM | Volatile.  Do not rely on these for persistent files. |

The stock filesystem may be mounted read-only during normal use.  The boot
payload scripts and boot hook are designed around `/fs/sd0/p6/openentune/` and
`/map`; they do not require modifying stock `/fs/sd0` files or `p3`.

## Hardware and software traps

The following rules apply to every tool and app in this repository:

* **Never run `pidin fds`.**  Probing custom automotive resource-manager file
  descriptors and VUC IPC channels can trigger an immediate hardware watchdog
  reset.
* **Never touch `/dev/i2c4`.**  `vehicle.exe` exclusively owns the mXT540E
  touch digitizer on that bus.  Use the ACUA broadcast instead.
* **Never kill or restart `kingdom.exe` or `vehicle.exe`.**
* **Do not retry Screen/ACUA touch input or ACUA listener registration in a
  tight loop.**  Screen exposes no touch input device on this target, and
  ACUA returns `-5` when its 30-entry listener table is full.
* **Key listeners cannot be unregistered cleanly** through `vehicle.exe`'s
  API (its unregister path only handles the touch group).  Make key
  registration idempotent and reuse an existing entry.
* **Frame-buffer reads are uncached**; avoid unnecessary full-screen reads.
* **Unplugging the USB stick removes `/fs/U0`.**  Use `/map` or
  `/fs/sd0/p6/openentune` for persistent files.
* **Do not route 48 kHz stereo media audio through the 8 kHz HFP /
  VoiceTransfer path.**  Keep media/guidance playback on the discovered
  software-mixer speaker path described in [entune-2.0.md](entune-2.0.md)
  (card 1/dev 1 on the verified target).

## Target environment quirks

The stock QNX shell is minimal.  Commonly missing utilities include `head`,
`tail`, `tr`, `strings`, `sort`, `base64`, `nohup`, `sed`, `gdb`, `python`,
`wc`, `date`, and `df`.  `sleep` and `awk` are available.  `grep -c ""` and
`grep -m` are not supported.  The provided boot/SSH scripts and diagnostics
are written for this limited environment.

Dropbear SSH runs on TCP port 22 at **`10.1.1.47`** when the ASIX USB Ethernet
adapter is present and `start_ssh.sh` has started it.  See
[deployment.md](deployment.md) for root and SSH access.
