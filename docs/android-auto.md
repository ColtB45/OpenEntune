# Android Auto app

`apps/android-auto/` contains the working Android Auto head-unit app (`aa-app`)
for the verified **Entune 2.0 DRA74x target only** (see
[entune-2.0-models.md](entune-2.0-models.md) for the model ID family; other
listed model IDs are untested).  It uses aasdk for the Android Auto protocol,
mbedTLS for TLS, and protobuf for messages.  Display decode/posting, ALSA playback,
Sound.exe microphone capture, ACUA touch/keys, focus, and USB phone arbitration
are shared services owned by the `openentuned` platform daemon
(`targets/entune-2.0/platform/`); `aa-app` is an IPC client over
`/tmp/openentune-platform.sock`.

## Verified behavior

* USB/AOAP connect, TLS 1.2 session, and Android Auto service discovery with
  the phone.
* Software H.264 decode in `openentuned` on two Cortex-A15 cores
  (`AA_VIDEO_CORES=1` available for testing) with NEON conversion to packed
  B,G,R,A and QNX Screen overlay at Z-order `1000000` above the stock UI.
  Compressed access units arrive over IPC; decode, colour conversion, and
  Screen posting run on the daemon's video worker thread while the app's
  asio thread continues USB/touch/control handling.  ACKs return after the
  daemon processed each packet, preserving two-credit pacing.
* 48 kHz stereo media audio and 16/48 kHz mono guidance audio on the
  runtime-discovered ALSA software-mixer endpoint (card 1/dev 1 on the verified target)
  with low CPU/memory usage and bounded queue.
* 16 kHz mono microphone upstream through Sound.exe VoiceIn/ECNR (ALSA
  fallback available).
* Panel touch through the daemon's ACUA listener with native touch
  takeover/restore; touch can be disabled/passive with
  `AA_TOUCH_NO_TAKEOVER=1` (set on `openentuned`).
* Physical HOME key routed by the daemon for native/projected toggle: single
  HOME hides projection and returns to native focus while keeping the
  USB/control session alive; double HOME restores projected focus (500 ms
  window).
* Double APPS opens the daemon selector (Android Auto, CarPlay, Touch
  Diagnostic, Parked Mode, System Info, Reboot Unit).  System Info shows the
  unit identity/firmware data; Reboot Unit has a confirmation screen and then
  restarts the head unit via `/proc/boot/shutdown`.  CarPlay launches the
  wired `cp-app` projection client.  Single or double APPS dismisses the menu;
  HOME dismisses the menu and then performs its normal native/projected focus
  action.  Selecting Touch Diagnostic launches `touch_diag` on pno `0x7f04`
  with `-k` (touch overlay only; `openentuned` keeps the physical key listener
  on `0x7f02`) and restores projection touch afterwards; double HOME or double
  APPS stops it.  The selector window is destroyed on hide and recreated on
  show so the panel reliably clears it.
* **GAL negotiation:** `aa-app` always requests GAL protocol 6.0.  Modern
  phones negotiate 6.x and use the modern/PDK-6 path; if a phone rejects 6.0,
  fails before auth, or does not answer the version request within 3 seconds,
  `aa-app` reconnects once with the legacy 1.6 request and remembers that
  fallback until the session authenticates or the phone is unplugged.
* The selector's **PARKED MODE** row toggles a platform-wide setting (off by
  default, persisted in `/fs/sd0/p6/openentune/openentune.conf`).  It applies to
  the next phone connection and only controls sensor reporting.  When
  enabled, `aa-app` advertises speed/parking-brake/gear sensors reporting
  speed=0, parking brake engaged and gear=PARK, in addition to the existing
  driving-status/night-mode sensors.  Combined with a GAL 6.x negotiation,
  this lets Android Auto treat the head unit as parked and video-app capable
  so parked-only apps (Morphe YouTube, games) can appear.  It is synthetic
  parked state: enable only for parked use; leaving it on ignores real
  vehicle motion.  The setting is also delivered over platform IPC
  (`MsgParkedMode`) for future CarPlay use.
* Newly attached phones preempt the active session: `openentuned` stops the
  app child, resets the old AOAP accessory device, handshakes the new phone,
  and restarts `aa-app`.
* Unplug/replug recovery for phone/USB sessions; `aa-app reset` clears a stale
  AOAP accessory-mode device.
* SDP advertises Sensor 1 (driving status + night mode; Parked Mode also
  advertises speed, parking brake and gear), Media audio 3 (48000/16/2),
  Guidance audio 4 (16000/16/1 and 48000/16/1), Video 5
  (H.264 BP 800×480@30), Input 8 (capacitive 800×480 with keycodes),
  Microphone 9 (16000/16/1, mandatory), and Media playback status 13, in
  ascending channel order.

## Source layout

* `apps/android-auto/src/main.cpp` — app entry point, USB/session/connection
  handling, SDP, video/audio/microphone/input channels, and PlatformClient
  integration.
* `targets/entune-2.0/platform/` — `openentuned`: `acua_input.cpp` (touch/keys),
  `video_service.cpp` + `screen_video.cpp` (libavc/NEON/Screen), `audio_output.h`
  (ALSA), `mic_capture.cpp` (Sound.exe/ALSA/file), `selector.cpp` (APPS menu),
  and `main.cpp` (focus, USB arbiter, app host, IPC server).
* `framework/include/openentune/IpcProtocol.hpp`,
  `framework/include/openentune/PlatformClient.hpp`,
  `framework/src/PlatformClient.cpp` — shared platform IPC contract/client.

## Build

`aa-app` is built by `scripts/build-aa-app.sh` and `openentuned` by
`scripts/build-platform.sh` as part of `scripts/build-all.sh`; see
[building.md](building.md).  `aa-app` links `$OPENENTUNE_BUILD/aasdk-arm/libaasdk.a`,
`libs/libusb-shim/libusb.a`, and mbedTLS/protobuf static libraries.
`openentuned` links libavc, the generated `libscreen.so` stub, QNX
`libasound.so.2`, and the libusb shim.

## Running and deployment

The packaged payload puts `openentuned` and `aa-app` at
`/fs/sd0/p6/openentune/` (preferred) or `/map/` (staging fallback).  `boot.sh`
starts `openentuned`; the daemon launches `/fs/sd0/p6/openentune/aa-app` then
`/map/aa-app` when an Android phone is selected.  See
[deployment.md](deployment.md).  Do not overwrite a running binary in place;
transfer as `.new` and `mv`.

## Runtime switches

| Variable | Effect |
| :--- | :--- |
| `AA_TOUCH_NO_TAKEOVER=1` | Do not unregister native touch listeners; passive listen/overlay only (read by `openentuned`). |
| `AA_TOUCH_CMD=1` | Also listen for synthetic touch commands appended to `/map/touch.cmd` (`x y down|up|move`). |
| `AA_AUDIO_DEVICE=card,dev` | Override playback device; otherwise discovered from stock MME SQL or `/dev/snd`.  `preferred` warns and uses discovered output (read by `openentuned`). |
| `AA_MIC_RAW=1` | Bypass Sound.exe and capture from the discovered ALSA capture node (card 0/dev 0 on the verified target). |
| `AA_MIC_ECNR=0` | Keep Sound VoiceIn but do not enable ECNR. |
| `AA_MIC_FILE=<path>` | Stream raw 16 kHz mono S16LE PCM from a file for bench testing. |
| `AA_MIC_FILE_LOOP=1` | Loop the file source instead of silence after EOF. |
| `AA_MIC_DEVICE=preferred\|card,dev` | ALSA capture device override; otherwise discovered from `/dev/snd`. |
| `AA_VIDEO_CORES=1` | Restrict H.264 decode to one core (default two; can reduce CPU but may stutter on complex frames). |
| `AA_VERBOSE=1` | Enable verbose app/video logging (alias for `OPENENTUNE_VERBOSE=1`). |
| `OPENENTUNE_LOG_LEVEL=warn\|info\|verbose` | Log threshold; default `warn` shows warnings/errors only. |
| `OPENENTUNE_VERBOSE=1` | Shorthand for `OPENENTUNE_LOG_LEVEL=verbose`. |
| `OPENENTUNE_LOG_FILE=<path>` | Append logs to `<path>` instead of stdout/stderr (`-` disables). |
| `AA_LOG_DEBUG=1` | Enable aasdk debug logging. |
| `AA_CAPTURE=1` (or set) | Capture the H.264 Annex-B stream (SPS/PPS first) to `/map/video.h264`. |
| `AA_DUMP_SDP=1` | Dump the serialized Service Discovery response to `/map/sd.bin`. |
| `AA_SDP_FILE=<path>` | Override the built SDP with a raw serialized `ServiceDiscoveryResponse` for diagnosis. |
| `AA_PROFILE=1` (or set) | Enable video profiling logs. |

Display/audio/microphone/input environment switches (`AA_AUDIO_DEVICE`,
`AA_MIC_*`, `AA_VIDEO_CORES`, `AA_TOUCH_NO_TAKEOVER`, `AA_PROFILE`, `AA_VERBOSE`)
are read by `openentuned`; launch the daemon with those variables set.  The
daemon's child `aa-app` inherits the environment and reads its own protocol
diagnostics (`AA_CAPTURE`, `AA_DUMP_SDP`, `AA_SDP_FILE`, `AA_LOG_DEBUG`,
`AA_TOUCH_CMD`, `AA_TOUCH_NO_TAKEOVER` is checked by the daemon).
By default logs go to the program's stdout/stderr (the QNX console/UART or
SSH session) at warning/error threshold.  Set `OPENENTUNE_LOG_LEVEL=info` for
normal lifecycle logs, `OPENENTUNE_LOG_LEVEL=verbose` (or
`OPENENTUNE_VERBOSE=1`/`AA_VERBOSE=1`) for detailed diagnostics, and
`OPENENTUNE_LOG_FILE=<path>` to append logs to a file instead; keep logs
compact when using the serial console.

## Commands and signals

* `aa-app reset` — reset USB devices left in Android Auto accessory mode
  (`18d1:2d00` / `18d1:2d01`) and exit.  Use when a phone is stuck and does not
  re-enumerate on its own.  Normal preemption is handled by `openentuned`, which
  also runs the AOAP control handshake for newly attached phones.
* `SIGUSR2` (`kill -USR2 <pid>`) — request projected focus for an active
  session.

## Limitations

* Verified Entune 2.0 DRA74x target (`13TDANNA-DA11`) only; other model IDs
  in [entune-2.0-models.md](entune-2.0-models.md) are untested.
* No hardware H.264 decoder on this system; decode is software on ARMv7 NEON.
* Bench cannot validate real microphone/ECNR/AEC quality or the stock
  microphone/DCM reference path without the actual vehicle hardware.
* Knob rotation and steering-wheel buttons are not part of this app.
* Boot-time auto-connect needs broader testing.  It has been verified with
  Pixel 5, but some phones (Pixel 8 Pro on Android 17) do not auto-connect
  after a head-unit reboot with the phone attached and must be unplugged and
  replugged.
* Firmware updates may remove the boot hook; see
  [deployment.md](deployment.md#firmware-updates).
