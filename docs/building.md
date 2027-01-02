# Building OpenEntune from scratch

Everything here cross-compiles on a Linux x86-64 host for QNX Neutrino 6.5.0
on ARMv7-A (ARM EABI5, softfp).  Generated files, fetched dependencies, the
toolchain, firmware images, and vendor libraries are kept outside git and are
ignored by `.gitignore`.

## 1. Host prerequisites

Install standard build tools on the host:

* `git`, `curl`, `tar`, `patch`, `make`, `python3`
* `cmake` and `ninja`
* a host C/C++ compiler for building host `protoc`
* optionally Docker, if you build the QNX toolchain image yourself

Approximate disk use: toolchain image/tree ~2 GB, fetched sources ~1 GB,
build outputs ~1 GB, plus the stock IFS and firmware inputs you supply.

## 2. Install the QNX 6.5 ARMv7 toolchain

OpenEntune expects the `luka-dev/qnx65-armv7-toolchain` GCC 8.5.0 toolchain
(GCC 8.5.0 + gas 2.38 + QNX 6.5 SDP binutils 2.19 + QNX 6.5.0 sysroot) in a
directory laid out as:

```
$OPENENTUNE_TC/
  sdp/
    host/linux/x86/usr/bin/ntoarmv7-gcc, ntoarmv7-g++, ntoarmv7-ar, ...
    target/qnx6/...
    etc/qnx/...
```

Default `OPENENTUNE_TC` is `~/qnx650/qnx65-armv7-toolchain`.

### Build the image and extract the host/target tree

```sh
git clone https://github.com/luka-dev/qnx65-armv7-toolchain.git \
    ~/qnx650/qnx65-armv7-toolchain
cd ~/qnx650/qnx65-armv7-toolchain

# Compiler only (~771 MB image); build only what OpenEntune needs.
# (Use the default "full" target if you also want Go/Rust.)
./host-scripts/qnx-run.sh build 8.5

# Copy the installed toolchain + SDP tree out of the image so it can be
# invoked directly from the host.
docker create --name qnx-tc-extract qnx65-armv7-toolchain:8.5 true
docker cp qnx-tc-extract:/opt/qnx650/. \
    ~/qnx650/qnx65-armv7-toolchain/sdp/
docker rm qnx-tc-extract
```

If you already have a prebuilt `qnx65-armv7-toolchain` checkout or container
tree, place or symlink it at `$OPENENTUNE_TC` instead.  Verify the wrappers:

```sh
source scripts/env.sh
ntoarmv7-gcc --version        # GCC 8.5.0
ntoarmv7-g++ --version
```

The target's own `libstdc++.so.6` is the old GCC 4.4.2 build and lacks
`__cxx11` symbols, so OpenEntune links C++ apps statically against
`libstdc++` and `libgcc`.  The toolchain's GCC 8 `libstdc++.a` and
`libstdc++fs` archive are used automatically by the build scripts.

### Environment variables

`scripts/env.sh` defines the build contract.  Source it from the repository
root before building:

```sh
source scripts/env.sh
```

| Variable | Default | Meaning |
| :--- | :--- | :--- |
| `OPENENTUNE_ROOT` | repository root | Repo location. |
| `OPENENTUNE_TC` | `~/qnx650/qnx65-armv7-toolchain` | Toolchain/SDP tree. |
| `QNX_HOST` | `$OPENENTUNE_TC/sdp/host/linux/x86` | Host tools (also added to `PATH`). |
| `QNX_TARGET` | `$OPENENTUNE_TC/sdp/target/qnx6` | Target sysroot. |
| `OPENENTUNE_TP` | `<repo>/third_party` | Fetched/patch upstream source trees. |
| `OPENENTUNE_BUILD` | `<repo>/build` | Build tree and default outputs. |
| `OPENENTUNE_PREFIX` | `$OPENENTUNE_BUILD/sysroot` | Cross install prefix (libraries/headers). |
| `OPENENTUNE_LIBSCREEN` | `$OPENENTUNE_BUILD/target-libs/libscreen.so.1` | Target Screen library used to generate the link stub. |
| `OPENENTUNE_CFLAGS` | `-include stddef.h` | Baseline C flags. |
| `CC`/`CXX`/`AR`/`RANLIB`/`STRIP` | `ntoarmv7-*` | Cross tool aliases. |

Override any variable before sourcing if you reuse an existing cache, for
example:

```sh
OPENENTUNE_TP=/path/to/third_party \
OPENENTUNE_BUILD=/path/to/build \
source scripts/env.sh
```

## 3. External inputs you must supply

These files come from hardware/firmware you own and are **not distributed**:

1. **`libscreen.so.1`** — the target's QNX Screen library.  Copy it from the
   unit (`/usr/lib/libscreen.so.1` or equivalent target path) or extract it
   from the Entune 2.0 firmware image.  Set `OPENENTUNE_LIBSCREEN` to its path.
   It is only read at build time to generate an import stub (`libscreen.so`
   with SONAME `libscreen.so.1`); the real library is used at runtime on the
   unit.  OpenEntune does not commit the vendor library or the generated stub.
2. **Stock `secondary.ifs`** — the unmodified Entune 2.0 boot image, for
   example copied from `/prog2/secondary.ifs` on the unit or extracted from a
   firmware image.  Set `STOCK_IFS` to its path when running
   `scripts/build-ifs.sh` / `scripts/build-all.sh`.  Keep the stock image
   untouched as your reference and fallback.
3. **`libacua.so`** — no longer needed at build time.  OpenEntune repairs
   `libacua.so` dynamically at runtime by parsing its ELF32 program headers,
   dynamic relocations, and exported symbols; there is no generated per-
   firmware GOT table.  The stock binary stays on the target and is not
   redistributed.

Place `libscreen.so.1` at `$OPENENTUNE_BUILD/target-libs/libscreen.so.1` if
you want to use the default `OPENENTUNE_LIBSCREEN` path.

## 4. One-shot build

From the repository root:

```sh
source scripts/env.sh
export OPENENTUNE_LIBSCREEN=/path/to/libscreen.so.1
export STOCK_IFS=/path/to/stock-secondary.ifs
scripts/build-all.sh
```

`build-all.sh` runs, in order:

1. `scripts/fetch-deps.sh`
2. `scripts/fetch-cp-deps.sh`
3. `scripts/build-framework.sh`
4. `scripts/build-mbedtls.sh`
5. `scripts/build-cp-deps.sh`
6. `scripts/build-protobuf.sh`
7. `scripts/gen-screen-stub.sh`
8. `scripts/build-libavc.sh`
9. `scripts/build-aasdk.sh`
10. `scripts/build-aa-app.sh`
11. `scripts/build-cp-app.sh`
12. `scripts/build-platform.sh`
13. `scripts/build-dropbear.sh`
14. `scripts/build-tools.sh`
15. `scripts/package-payload.sh`
16. `scripts/package-usb.sh`
17. `scripts/build-ifs.sh "$STOCK_IFS"` (unless `SKIP_IFS=1`; skipped with a
    note if `STOCK_IFS` is unset)

Each script can be run individually after `source scripts/env.sh`.

## 5. What each script does

### `scripts/fetch-deps.sh`

Downloads and verifies pinned third-party sources below `$OPENENTUNE_TP` and
applies the maintained patches from `libs/patches/`:

| Dependency | Version / commit | Purpose |
| :--- | :--- | :--- |
| Boost | 1.83.0 (headers only) | aasdk/Asio. |
| mbedTLS | 2.28.8 (tag `v2.28.8`) | TLS 1.2 for Android Auto and cp-app; X.509 timezone patch applied. |
| Monocypher | 4.0.2 | Ed25519/X25519 for `cp-app` AirPlay pairing (via `fetch-cp-deps.sh`). |
| lwIP | 2.2.1 (`STABLE-2_2_1_RELEASE`) | IPv6/TCP/UDP over CDC-NCM inside `cp-app` (via `fetch-cp-deps.sh`). |
| protobuf | 3.19.6 | aasdk protobuf runtime and host `protoc`. |
| aasdk | opencardev/aasdk `9bf6adf933665dee26532201719fac14a047ccf1` | Android Auto protocol stack; USB reconnect, unaligned timestamp, microphone response, and AOAP-only hub filter patches applied. |
| AOSP libavc | `platform/external/libavc` tag `android-13.0.0_r1`, commit `bf205b2249025635ce25384370bc54c6b4385600` | Software H.264 decoder with QNX ARMv7 NEON alignment patch. |
| Dropbear | 2024.86 | Key-only SSH server for diagnostics; QNX blank-password fallback patch applied. |

Re-running `fetch-deps.sh` is safe and reuses complete trees; patches already
applied are detected and skipped.

### `scripts/build-framework.sh`

Compiles `framework/src/*.cpp` into
`$OPENENTUNE_BUILD/framework/libopenentune_framework.a` for building new
platform apps against the contracts in `framework/include/openentune/`,
using the Cortex-A15/NEON/VFPv4 flags and section GC used by the target builds.

### `scripts/build-mbedtls.sh`

CMake/Ninja cross build of mbedTLS 2.28.8 with `scripts/qnx-armv7.cmake`,
Cortex-A15/NEON/VFPv4 flags and section GC, static libraries only,
programs/tests off, installed into `$OPENENTUNE_PREFIX`.
Outputs `libmbedtls.a`, `libmbedx509.a`, `libmbedcrypto.a` and headers.

### `scripts/build-protobuf.sh`

Builds protobuf 3.19.6 twice:

* Host `protoc` and host libraries in `$OPENENTUNE_BUILD/protobuf-host`
  (installed to `$OPENENTUNE_BUILD/host`).
* Cross ARMv7 static libraries and headers installed into `$OPENENTUNE_PREFIX`
  with Cortex-A15/NEON/VFPv4 flags and section GC.

### `scripts/gen-screen-stub.sh`

Parses the target `libscreen.so.1` dynamic symbol table, emits stubs for every
exported `screen_*` function, and compiles
`$OPENENTUNE_PREFIX/lib/libscreen.so` with SONAME `libscreen.so.1`.  At runtime
the target's real library is loaded.  The script does not modify or copy the
input vendor library.

### `scripts/build-libavc.sh`

Compiles AOSP libavc with the NEON assembly enabled for Cortex-A15, using the
QNX compatibility source in `libs/libavc-compat/` (for missing `strnlen` and
headers).  Outputs `$OPENENTUNE_PREFIX/lib/libavcdec.a` and public headers
under `$OPENENTUNE_PREFIX/include/libavc/`.

### `scripts/build-aasdk.sh`

Generates `aap_protobuf` C++ sources using the host `protoc`, excludes
aasdk's stock OpenSSL `Transport/SSLWrapper.cpp`, and builds the mbedTLS-backed
replacement and QNX random source from `libs/aasdk-port/`.  Includes
`libs/libusb-shim/include` for `<libusb.h>` and `libs/aasdk-port/include`
first for `<openssl/ssl.h>`, and builds with Cortex-A15/NEON/VFPv4 flags and
section GC.  Outputs
`$OPENENTUNE_BUILD/aasdk-arm/libaasdk.a`.

### `scripts/build-aa-app.sh`

Builds `aa-app` from `apps/android-auto/src/` and the shared platform IPC
client (`framework/src/PlatformClient.cpp`) with Cortex-A15/NEON/VFPv4 flags
and section GC, links static `libstdc++`/`libgcc`, aasdk, libusb shim,
mbedTLS, and protobuf.
Outputs `$OPENENTUNE_BUILD/aa-app/aa-app` and `aa-app.stripped`.

### `scripts/fetch-cp-deps.sh` / `scripts/build-cp-deps.sh`

Fetches and cross-builds the extra dependencies of `cp-app`: Monocypher 4.0.2
(Ed25519/X25519, BSD-2-Clause or CC0-1.0) and lwIP 2.2.1 (IPv6/TCP/UDP over
CDC-NCM, BSD-3-Clause) with Cortex-A15/NEON/VFPv4 flags and section GC.
Outputs `$OPENENTUNE_BUILD/cp-deps/libmonocypher.a` and `liblwip.a`.

### `scripts/build-cp-app.sh`

Builds `cp-app` from `apps/carplay/src/` and the shared platform IPC client
(`framework/src/PlatformClient.cpp`) with Cortex-A15/NEON/VFPv4 flags and
section GC, links static `libstdc++`/`libgcc`, mbedTLS, Monocypher, lwIP and
raw QNX `usbdi`.
`cp-app` is a separate GPLv3 component (see `apps/carplay/README.md`).  It
contains the wired CarPlay protocol core (crypto/bplist/lockdown/iAP2/AirPlay,
NCM/lwIP, media and touch adaptation), the raw `io-usb` transport
(`transport/UsbLink`, `usb/CpUsb`), and `--probe mfi|usb|wired|all`.  Normal
mode connects to `openentuned` and runs the full wired session; `--probe wired`
runs the same protocol chain headlessly for bench bring-up.  Outputs
`$OPENENTUNE_BUILD/cp-app/cp-app` and `cp-app.stripped`.

### `scripts/test-cp-app.sh`

Builds the host-side dependencies/tests and checks `cp-app`'s crypto
(including SRP-6a and MFi RSA/SHA-1 verification), binary plist, iAP2
framing/simulated session, AirPlay `/info`/TLV8/request handling, H.264/audio
adaptation, microphone RTP encryption and an end-to-end lwIP/NCM TCP/UDP
echo test.  Test binaries stay under `$OPENENTUNE_BUILD/host-tests/`.

### `scripts/build-platform.sh`

Builds `openentuned` from `targets/entune-2.0/platform/`: ACUA touch/keys, QNX
Screen/libavc video pipeline, ALSA playback, Sound.exe/ALSA microphone
capture, APPS selector, USB phone arbitration, and the AF_UNIX platform server.
Uses Cortex-A15/NEON/VFPv4 flags and section GC.  Links static
`libstdc++`/`libgcc`, libavc, the libscreen link stub, QNX `libasound.so.2`,
the libusb shim, and the ACUA GOT fixer.  Outputs
`$OPENENTUNE_BUILD/platform/openentuned` and `openentuned.stripped`.

### `scripts/build-dropbear.sh`

Applies `targets/entune-2.0/dropbear/localoptions.h`, compiles the QNX
compatibility shim (`qnx_compat.c`), configures Dropbear for
`arm-unknown-nto-qnx6.5.0eabi` with hardening/zlib/syslog/utmp/wtmp/lastlog
disabled, and builds a single `dropbearmulti` containing `dropbear`,
`dbclient`, `dropbearkey`, and `scp`.  Output:
`$OPENENTUNE_BUILD/dropbear/dropbearmulti`.

### `scripts/build-tools.sh`

Cross-builds the curated target tools from `tools/`:

* `b64recv` — UART Base64/zlib receiver.
* `b64send` — UART Base64/zlib sender (links `-lz`).
* `touch_diag` — ACUA touch/button diagnostic linked against the screen stub,
  shared 5x7 font and `targets/entune-2.0/acua/` GOT support.
* `entune-menu` — fullscreen stock-unit USB menu (backup, run-from-USB,
  two-page System Info, boot-slot manager, Manage Installation with payload
  install/update/uninstall and hook-image creation) linked against the screen
  stub, shared status/font/NEON-draw/backup/SHA-256/IFS/payload modules and
  `libacua` GOT support.
* `entune-term` — USB-keyboard terminal using raw `usbdi` HID input, a PTY
  shell, and a classic VGA/console 8x16 bitmap font.
* `entune-bootslot` — boot-slot selector plus logged backup/restore worker
  commands using the stock backup API and shared slot-maintenance modules.

Outputs: `$OPENENTUNE_BUILD/tools/{b64recv,b64send,touch_diag,entune-menu,entune-term,entune-bootslot}`
(plus stripped copies of the last three).

### `scripts/package-payload.sh`

Assembles `$OPENENTUNE_BUILD/payload/` with identical ready-to-deploy trees for
both locations searched by the boot scripts:

```
openentune/             # install to /fs/sd0/p6/openentune/
  boot.sh
  openentuned
  aa-app
  cp-app
  touch_diag
  entune-term
  ssh/start_ssh.sh
  ssh/dropbearmulti
map/                    # stage/copy to /map/
  boot.sh
  openentuned
  aa-app
  cp-app
  touch_diag
  entune-term
  ssh/start_ssh.sh
  ssh/dropbearmulti
```

It also writes a tar.gz archive
`$OPENENTUNE_BUILD/openentune-entune-2.0-payload.tar.gz`.

### `scripts/package-usb.sh`

Assembles the stock-unit USB flash-drive tree at
`$OPENENTUNE_BUILD/usb-stick/` (and
`$OPENENTUNE_BUILD/openentune-entune-2.0-usb.tar.gz`).  Copy the tree contents
to the root of a FAT32 USB drive:

```
HfofshbSnnk.ti        # encoded launcher for stock start.sh
USB-README.txt
entune-menu
backup.sh
openentuned
aa-app
cp-app
touch_diag
entune-term
entune-bootslot
ssh/start_ssh.sh
ssh/dropbearmulti
LICENSE
NOTICE.md
licenses/
```

`HfofshbSnnk.ti` is generated from
`targets/entune-2.0/payload/HfofshbSnnk.ti.sh` with
`tools/entune_encode.py`.  The USB menu can run OpenEntune directly from the
drive, or install/update the persistent `/fs/sd0/p6/openentune/` payload and
hooked passive boot image through **MANAGE INSTALLATION**.

### Jacinto 5 USB bundle (`scripts/make-j5-diag-release.sh`)

A separate Jacinto 5 pipeline targets the TI Jacinto 5 / DM814x
(13TDDANA-DA10) head unit:

* `scripts/build-j5-diag.sh` builds `entune-menu-j5`, `entune-menu-j5-menu`
  (`-DOPENENTUNE_J5=1`), `touch_diag-j5`, `entune-term-j5`,
  `entune-bootslot-j5`, and `entune-keyd-j5` with Cortex-A8-safe flags
  (`-mcpu=cortex-a8 -mfpu=neon -mfloat-abi=softfp`) and encodes the
  launchers under `targets/entune-2.0/payload/`.  Build checks reject
  fused-MAC attributes and non-Cortex-A8 instructions (SDIV/UDIV/VFMA).
* `scripts/package-j5-diag.sh` assembles a minimal USB tree and files
  tarball (`J5_DIAG_VARIANT=display`, `touch`, or `menu`).  Diagnostic
  variants contain only the selected launcher/binary,
  `README-J5-DIAG.txt`, and licenses.  The `menu` variant contains
  `HfofshbSnnk.ti` (J5 menu launcher), `entune-menu`, `backup.sh`,
  `touch_diag`, `entune-term`, `entune-bootslot`, `entune-keyd`,
  `README-J5-MENU.txt`, and licenses; it excludes `openentuned`, `aa-app`,
  `cp-app`, `boot.sh`, installer payload, and SSH files.
* `scripts/make-j5-diag-release.sh v0.0.5` (with
  `J5_DIAG_VARIANT=menu`) produces `openentune-j5-diag-v0.0.5.files.tar.gz`
  and `openentune-j5-diag-v0.0.5.img.bmap.zip` from a clean tagged tree.
  The first full Jacinto 5 pre-release uses the same Cortex-A8 build profile for
`openentuned`, `aa-app`, `cp-app`, Dropbear and tools (`ENTUNE_ARCHFLAGS`
override in the component build scripts and a separate `OPENENTUNE_BUILD`).
`scripts/package-j5-usb.sh` assembles that USB runtime (no `boot.sh`, no
installer/boot-slot management); `scripts/make-v0.2-release.sh v0.2.1`
produces both the J6 and J5 release assets with `PLATFORM.txt` markers.
The display launcher runs `entune-menu-j5 --no-touch --diag-seconds 90`;
  the touch launcher runs `touch_diag-j5 90 0x7f05 3000000 -N -v`.  Both
  show a 90-second countdown, log to `/fs/U0/openentune-j5.log`, and exit
  back to the native UI without touching native ACUA listeners.  The menu
  launcher preflights touch takeover/restore with `touch_diag -T`, starts
  `entune-keyd` to drain physical keys and publish HOME presses, runs
  `entune-menu` with Run OpenEntune, Manage Installation, and Boot Slot
  disabled, and always runs `entune-menu --restore` afterward.  The J5 menu
  exposes a TERMINAL tile that launches `entune-term`; while the terminal is
  active the menu forwards ACUA touch events to its right-edge scrollbar and
  closes it on physical HOME, returning to the menu on HOME or Ctrl-Alt-Q.

### `scripts/build-ifs.sh`

Builds a hooked `secondary.ifs` from the stock image:

1. Uses `ifsdump -v` (from `qnx_dumpers`, expected on `PATH`) to locate the
   `fs/sd0/start.sh` offset and size.  If `ifsdump` is not available, set
   `START_OFFSET` and `START_SIZE` explicitly; on the verified Entune 2.0
   stock image they are `START_OFFSET=0x0a03a000` and
   `START_SIZE=0x00000a28` (2600 bytes).
2. Extracts `start.sh` and plans a generic hook: inserts a marked idempotent
   `/fs/sd0/p6/openentune/boot.sh` block at the stock `GenericTool` boundary if
   present, otherwise after the top-level `cd /fs/sd0` line.  Ambiguous or
   missing anchors fail closed.  If the block does not fit, only full-line
   comments/blank lines are compacted; if it still does not fit, the script
   refuses to write.
3. Writes the patched script back into the same slot, padded with newlines to
   the original size, through a staged output file.
4. Recomputes and verifies the IFS trailing little-endian 32-bit checksum
   (`-sum(preceding LE32 words) mod 2^32`) and checks the hook marker.

For the verified stock Entune 2.0 image the generic hook build output SHA-256 is:

```
77684803022d132f49f6f962fc3fd78e54efeecc9c8f042c850776927cd79a3c
```

The stock input verified here has SHA-256
`b6023a6980d9a4494b0a85cb9e17614fa087dabfdf38bb0b99ead7eb7aa4d86b`.
A different stock image triggers a warning and is still planned generically
only when a safe anchor, fitting slot, and checksum verification succeed.

Output default: `$OPENENTUNE_BUILD/secondary.ifs.hook`.  **Only flash this to
`/prog1/secondary.ifs`; leave `/prog2/secondary.ifs` stock.**

## 6. Toolchain and build notes

* QNX 6.5 headers leak `size_t` into several third-party headers, hence
  `-include stddef.h`.
* `PTHREAD_ONCE_INIT` is an unsigned brace initializer on QNX 6.5; Boost.Asio
  trips `-Wnarrowing`, so C++ builds use `-Wno-narrowing`.
* aasdk TLS needs mbedTLS's X.509 timezone patch; without it the Android Auto
  head-unit certificate fails to parse at runtime (`MBEDTLS_ERR_X509_INVALID_DATE`).
* The target has no usable Screen headers or linkable `libscreen`; the
  generated import stub stands in at link time.
* `libscreen.local` or other proprietary runtime files are not built here.
* Rebuild individual components after changes:

```sh
source scripts/env.sh
scripts/build-libavc.sh
scripts/build-aasdk.sh
scripts/build-aa-app.sh
scripts/build-tools.sh
scripts/package-payload.sh
DROPBEAR=$OPENENTUNE_BUILD/dropbear/dropbearmulti \
    scripts/package-usb.sh
```
