# OpenEntune framework and platform model

OpenEntune separates **platform services** (target-specific, reusable) from
**apps** (protocol/feature-specific).  The goal is to let Android Auto, CarPlay, a future
backup-camera app, and other custom apps share one set of
display/audio/input/storage/network services instead of each talking to QNX and
Entune internals directly.

## Current state

* `targets/entune-2.0/platform/` builds **`openentuned`**, the platform daemon
  for Entune 2.0.  It owns ACUA touch takeover/restore and the persistent key
  listener, physical focus (HOME single/double), the double-APPS app selector
  and touch_diag launcher, the single QNX Screen H.264 decode/convert/post
  worker, runtime-discovered ALSA playback (card 1/dev 1 on the verified target), Sound.exe VoiceIn/ECNR microphone
  capture, and USB phone arbitration/child lifecycle.
* `framework/include/openentune/IpcProtocol.hpp` defines the AF_UNIX wire
  protocol; `framework/include/openentune/PlatformClient.hpp` and
  `framework/src/PlatformClient.cpp` are the app-side client library.
* `apps/android-auto/src/main.cpp` is now a projection client: it owns the
  aasdk/USB/TLS/session protocol stack, sends compressed video access units,
  PCM audio, touch attach/detach, microphone open/close, and projection/focus
  state to the daemon.  It no longer links libscreen/libavc or touches ACUA,
  ALSA, or Sound.exe directly.
* `framework/include/openentune/` also retains the original C++17 platform/app
  contracts (`Platform.hpp`, `Service.hpp`, `App.hpp`, `Runtime.hpp`) for
  future in-process apps; `scripts/build-framework.sh` builds that skeleton
  archive.

`apps/carplay/` builds `cp-app`, a separate GPLv3 projection client that mirrors
`aa-app`'s platform split (video/audio/mic/touch/focus through
`PlatformClient`; USB/NCM/lockdown/iAP2/AirPlay/MFi inside the app).  The wired
protocol core and raw USB transport are implemented; bench testing on an
iPhone XS (iOS 18) verified video, aligned touch, pairing/TLS, MFi iAP2
authentication, unplug/replug recovery, selector entry and HOME
native/projected focus toggle.  Audio/microphone hardware validation and
iOS 19+ testing remain.  Android Auto boot-time auto-connect also needs
broader phone testing.  A backup-camera app remains a placeholder.

## Platform services

The contract header `framework/include/openentune/Platform.hpp` exposes:

| Service | Responsibility on Entune 2.0 |
| :--- | :--- |
| `VideoOutput` | QNX Screen overlay window, 800×480, Z-order above stock UI (1000000 for AA), lazy open, frame posting, visibility for native/projected focus. |
| `AudioOutput` | QNX ALSA playback on the runtime-discovered speaker endpoint with a bounded queue/writer thread. |
| `AudioInput` | 16 kHz mono S16LE capture through Sound.exe VoiceIn/ECNR with ALSA fallback; never route 48 kHz stereo media through 8 kHz HFP. |
| `InputSource` | ACUA touch (`0x80000040`/`0x210`, pno `0x7f03`) with takeover/restore, and additive physical keys (`0x80000041`/`0x211`, pno `0x7f02`). |
| `FileSystem` | Stable access to persistent `/fs/sd0/p6/openentune` and staging `/map`, respecting storage policy. |
| `Network` | Optional diagnostic SSH bridge (`start_ssh.sh`) on `10.1.1.47`. |
| `Logger` | Tagged logging with warning/error default, optional info/verbose levels (`OPENENTUNE_LOG_LEVEL`). |

`Platform::info()` reports the target identity, OS, CPU, display geometry, and
default playback device so apps can adapt without hard-coding a unit.

## Lifecycle

`Runtime` owns registered services and apps:

1. Services start in registration order; if a service fails, previously
   started services are stopped in reverse order and `start()` returns false.
2. Apps start in registration order; failure stops all apps and services.
3. `Runtime::stop()` stops apps in reverse order, then services in reverse
   order.

Startup is expected to be non-blocking or to run background work on app-owned
threads/Asio strands.  The existing AA app demonstrates the pattern: video
initializes lazily on the first video packet, audio writers run on dedicated
threads, ACUA listeners own pthreads, and USB/session handling runs on an Asio
`io_service` with a hotplug thread.

Focus switching is owned by `openentuned`: single HOME asks the active app to
yield to native UI, double HOME asks it to return to projection, and
`SIGUSR2` remains an aa-app-local projected-focus request.  Double APPS opens
the daemon selector (Android Auto, CarPlay, Touch Diagnostic, Parked Mode,
System Info, Reboot Unit, Boot Slot, Terminal).  Terminal launches the
USB-keyboard `entune-term` overlay (touch events are routed to it from the
platform daemon for its right-edge scrollbar).  System Info displays live CPU/memory/
storage status and SPID/firmware/uname identity; Boot Slot manages the
persistent boot record and slot backups/restores;
Reboot Unit confirms and restarts via `/proc/boot/shutdown` after daemon
shutdown.
The Parked Mode row toggles the persisted platform setting delivered to apps
via `MsgParkedMode` (`PlatformClient::parkedMode()` /
`setParkedModeCallback()`).  Selecting
CarPlay launches the wired `cp-app` projection client.
A newly attached phone preempts the previous session; the daemon resets the
old AOAP accessory device, performs the AOAP handshake for the new phone, and
restarts the projection app.

## Target separation

Target-specific code lives under `targets/<target-id>/`:

```
targets/entune-2.0/
  target.env            Hardware/software identity, paths, SSH IP, active/fallback IFS
  include/screen/       QNX Screen shim header
  acua/                 libacua GOT fixer and generated slot table
  dropbear/             localoptions.h and qnx_compat.c for Dropbear
  patches/              IFS start.sh hook and optional usblauncher patch
  payload/              boot.sh and start_ssh.sh payload scripts
```

Reusable third-party ports live under `libs/` (`aasdk-port`, `libusb-shim`,
`libavc-compat`, `patches`).  Apps live under `apps/<app-id>/`.

Adding another Entune generation requires a new `targets/<id>/` with its own
verified hardware details and platform implementations.  Do not assume Entune
2.0 constants apply elsewhere.

## Packaging model

The current deployment package is:

```
/fs/sd0/p6/openentune/
  boot.sh
  openentuned           platform daemon
  aa-app                Android Auto projection app
  cp-app                CarPlay projection client (GPLv3; wired bench-verified)
  touch_diag            selector-launched panel diagnostic
  entune-term           selector-launched USB-keyboard terminal
  entune-bootslot       persistent boot-slot selector + slot backup/restore worker
  ssh/start_ssh.sh
  ssh/dropbearmulti
```

The hooked `/prog1/secondary.ifs` `start.sh` runs
`/fs/sd0/p6/openentune/boot.sh &` when present.  `boot.sh` starts/seeds the
QNX random source, then starts SSH and `openentuned`.  The daemon connects projection apps to its AF_UNIX socket and
launches `aa-app` when an Android phone is selected and `cp-app` when an Apple
device or CarPlay selector entry is selected.

Persistent files belong in `/fs/sd0/p6/openentune/`; `/map` is a persistent
staging/recovery fallback.  Proprietary binaries and firmware are never placed
in this repository.

## Writing an app

A new app should:

1. Implement `openentune::App` (id, display name, `start(Platform&)`,
   `stop()`, `isRunning()`).
2. Use the `Platform` service interfaces for display, audio, input, storage,
   and logging where available; avoid direct vendor-library calls in app code.
   If a target capability is missing from the interfaces, extend
   `framework/include/openentune/Platform.hpp` and implement it under the
   target rather than hard-coding target constants in the app.
3. Own its protocol/session state and threads; fail gracefully if an optional
   service (for example Electronically controlled microphone/ECNR or network)
   is unavailable.
4. Build with `source scripts/env.sh` and the cross toolchain, honoring the
   target ABI rules (ARMv7-A softfp, static `libstdc++`/`libgcc`, QNX 6.5 libc).
5. Add a packaging step and document its runtime switches, hardware
   requirements, and limitations.  Keep Entune 2.0-only claims honest; other
   targets remain unsupported, and CarPlay is supported only to the extent
   verified in [apps/carplay/README.md](../apps/carplay/README.md).
6. Keep platform safety rules: never `pidin fds`, never touch `/dev/i2c4`,
   never kill `vehicle.exe`/`kingdom.exe`, never store custom files on `p3`,
   and never patch both boot slots.

## Suggested directory for new target/platform code

* `framework/` — interfaces, runtime, shared utilities (no target-specific
  dependencies).
* `targets/entune-2.0/` — target implementations/adapters for framework
  services, platform headers, payload scripts, target patches.
* `libs/` — reusable ported libraries and maintained patches.
* `apps/<app>/` — app implementation and app README.
* `scripts/` — from-scratch fetch/build/package/deploy helpers.
