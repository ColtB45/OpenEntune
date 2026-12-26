# Android Auto app

`apps/android-auto/` contains the working Android Auto head-unit app (`aa-app`)
for **Entune 2.0 only**.  It uses aasdk for the Android Auto protocol, mbedTLS
for TLS, protobuf for messages, AOSP libavc for software H.264 decode, the QNX
Screen import stub for overlay output, QNX ALSA for audio, and ACUA for touch
and physical buttons.

## Verified behavior

* USB/AOAP connect, TLS 1.2 session, and Android Auto service discovery with
  the phone.
* Software H.264 decode on two Cortex-A15 cores (`AA_VIDEO_CORES=1` available
  for testing) with NEON conversion to packed B,G,R,A and QNX Screen overlay at
  Z-order `1000000` above the stock UI. Decode, colour conversion, and Screen
  posting run on a dedicated video worker thread so touch, USB, and protocol
  handling stay responsive while complex frames render.
* 48 kHz stereo media audio and 16/48 kHz mono guidance audio on card 1/dev 1
  software mixer with low CPU/memory usage and bounded queue.
* 16 kHz mono microphone upstream through Sound.exe VoiceIn/ECNR (ALSA
  fallback available).
* Panel touch through ACUA with native touch takeover/restore; touch can be
  disabled/passive with `AA_TOUCH_NO_TAKEOVER=1`.
* Physical HOME key for native/projected toggle: single HOME hides projection
  and returns to native focus while keeping the USB/control session alive;
  double HOME restores projected focus (500 ms window).
* Unplug/replug recovery for phone/USB sessions; `aa-app reset` clears a stale
  AOAP accessory-mode device.
* SDP advertises Sensor 1, Media audio 3 (48000/16/2), Guidance audio 4
  (16000/16/1 and 48000/16/1), Video 5 (H.264 BP 800×480@30), Input 8
  (capacitive 800×480 with keycodes), Microphone 9 (16000/16/1, mandatory), and
  Media playback status 13, in ascending channel order.

## Source layout

* `apps/android-auto/src/main.cpp` — app entry point, USB/session/connection
  handling, SDP, video/audio/microphone/input channels, ACUA touch/key
  listeners, touch takeover, HOME key controller, audio/mic instances.
* `apps/android-auto/src/screen_video.cpp` / `.h` — libavc decode, BT.601
  limited-range YUV420P to packed B,G,R,A conversion, Screen window/buffers,
  and frame posting.

## Build

`aa-app` is built by `scripts/build-aa-app.sh` as part of
`scripts/build-all.sh`; see [building.md](building.md).  It links
`$OPENENTUNE_BUILD/aasdk-arm/libaasdk.a`, `libs/libusb-shim/libusb.a`,
mbedTLS/protobuf/libavc static libraries, the generated `libscreen.so` link
stub, and QNX `libasound.so.2`.

## Running and deployment

The packaged payload puts `aa-app` at `/fs/sd0/p6/custom/aa-app` (preferred) or
`/map/aa-app` (staging fallback), started in the background by `boot.sh` or
launched manually.  See [deployment.md](deployment.md).  Do not overwrite a
running binary in place; transfer as `.new` and `mv`.

## Runtime switches

| Variable | Effect |
| :--- | :--- |
| `AA_TOUCH_NO_TAKEOVER=1` | Do not unregister native touch listeners; passive listen/overlay only. |
| `AA_TOUCH_CMD=1` | Also listen for synthetic touch commands appended to `/map/touch.cmd` (`x y down|up|move`). |
| `AA_AUDIO_DEVICE=card,dev` | Override playback device; default 1,1.  `preferred` warns and falls back to 1,1. |
| `AA_MIC_RAW=1` | Bypass Sound.exe and capture from ALSA `pcmC0D0c` (card 0/dev 0). |
| `AA_MIC_ECNR=0` | Keep Sound VoiceIn but do not enable ECNR. |
| `AA_MIC_FILE=<path>` | Stream raw 16 kHz mono S16LE PCM from a file for bench testing. |
| `AA_MIC_FILE_LOOP=1` | Loop the file source instead of silence after EOF. |
| `AA_MIC_DEVICE=preferred\|card,dev` | ALSA capture device override; default card 0/dev 0. |
| `AA_VIDEO_CORES=1` | Restrict H.264 decode to one core (default two). |
| `AA_VERBOSE=1` | Enable verbose app/video logging. |
| `AA_LOG_DEBUG=1` | Enable aasdk debug logging. |
| `AA_CAPTURE=1` (or set) | Capture the H.264 Annex-B stream (SPS/PPS first) to `/map/video.h264`. |
| `AA_DUMP_SDP=1` | Dump the serialized Service Discovery response to `/map/sd.bin`. |
| `AA_SDP_FILE=<path>` | Override the built SDP with a raw serialized `ServiceDiscoveryResponse` for diagnosis. |
| `AA_PROFILE=1` (or set) | Enable video profiling logs. |

Logging goes to the QNX console (UART and SSH session); keep logs compact when
using the serial console.

## Commands and signals

* `aa-app reset` — reset USB devices left in Android Auto accessory mode
  (`18d1:2d00` / `18d1:2d01`) and exit.  Use when a phone is stuck and does not
  re-enumerate on its own.
* `SIGUSR2` (`kill -USR2 <pid>`) — request projected focus for an active
  session.

## Limitations

* Entune 2.0 only.
* No hardware H.264 decoder on this system; decode is software on ARMv7 NEON.
* Bench cannot validate real microphone/ECNR/AEC quality or the stock
  microphone/DCM reference path without the actual vehicle hardware.
* Knob rotation and steering-wheel buttons are not part of this app.
* Firmware updates may remove the boot hook; see
  [deployment.md](deployment.md#firmware-updates).
