# OpenEntune framework and platform model

OpenEntune separates **platform services** (target-specific, reusable) from
**apps** (protocol/feature-specific).  The goal is to let Android Auto, future
CarPlay support, a backup-camera app, and other custom apps share one set of
display/audio/input/storage/network services instead of each talking to QNX and
Entune internals directly.

## Current state

* `framework/include/openentune/` defines the C++17 platform/app/service
  contracts (`Platform.hpp`, `Service.hpp`, `App.hpp`, `Runtime.hpp`).
* `framework/src/Runtime.cpp` implements a minimal deterministic service/app
  start/stop runtime.
* The Entune 2.0 platform implementations of these services are the verified
  pieces currently used by the Android Auto app under
  `targets/entune-2.0/` and `apps/android-auto/src/`.
* `scripts/build-framework.sh` builds `libopenentune_framework.a` for the
  target; it is a skeleton to build on.  The Android Auto app currently keeps
  its own direct implementations and has not yet been refactored to route every
  call through the interfaces.

CarPlay and backup-camera directories are placeholders with no implementation.

## Platform services

The contract header `framework/include/openentune/Platform.hpp` exposes:

| Service | Responsibility on Entune 2.0 |
| :--- | :--- |
| `VideoOutput` | QNX Screen overlay window, 800×480, Z-order above stock UI (1000000 for AA), lazy open, frame posting, visibility for native/projected focus. |
| `AudioOutput` | QNX ALSA playback on card 1/dev 1 with a bounded queue/writer thread. |
| `AudioInput` | 16 kHz mono S16LE capture through Sound.exe VoiceIn/ECNR with ALSA fallback; never route 48 kHz stereo media through 8 kHz HFP. |
| `InputSource` | ACUA touch (`0x80000040`/`0x210`, pno `0x7f03`) with takeover/restore, and additive physical keys (`0x80000041`/`0x211`, pno `0x7f02`). |
| `FileSystem` | Stable access to persistent `/fs/sd0/p6/custom` and staging `/map`, respecting storage policy. |
| `Network` | Optional diagnostic SSH bridge (`start_ssh.sh`) on `10.1.1.47`. |
| `Logger` | Tagged logging at error/warn/info/debug levels. |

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

Focus switching (`requestNativeFocus()` / `requestProjectedFocus()`) is
currently app-local in the Android Auto session (single HOME = native, double
HOME = projected, `SIGUSR2` = projected).  The framework runtime methods are
advisory hooks for a future shared focus service.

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

The current deployment package is a simple payload tree:

```
/fs/sd0/p6/custom/
  boot.sh
  aa-app                (or another app binary)
  ssh/start_ssh.sh
  ssh/dropbearmulti
  ssh/authorized_keys
```

The hooked `/prog1/secondary.ifs` `start.sh` runs
`/fs/sd0/p6/custom/boot.sh &` when present.  `boot.sh` starts SSH and one
foreground app (`aa-app`).  A full multi-app framework launcher can replace
this boot script as additional apps are implemented; until then, the Android
Auto app is the only foreground app.

Persistent files belong in `/fs/sd0/p6/custom/`; `/map` is a persistent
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
   targets and CarPlay remain unsupported until implemented and verified.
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
