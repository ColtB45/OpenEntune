# cp-app — OpenEntune CarPlay projection client (Entune 2.0)

`cp-app` is the separate, **GPL-3.0-only** CarPlay projection client for
OpenEntune.  It mirrors `aa-app`: it owns the phone-side protocol stack and
talks to `openentuned` through `PlatformClient` for shared hardware services.

**Status:** wired CarPlay is working and bench-verified on an iPhone XS
(iOS 18.7.13).  Verified end-to-end: raw USB `0x52` switch and config
selection, CDC-NCM/lwIP, lockdown pairing/TLS, MFi iAP2 authentication,
AirPlay video through `openentuned`'s Screen pipeline, aligned 800x480 touch,
unplug/replug recovery, the APPS selector entry and HOME native/projected
focus toggle.  Audio and microphone adaptation are implemented and
host-tested; real amplifier/speaker and microphone/ECNR hardware validation
and iOS 19+ testing remain.

## Architecture

`openentuned` owns the single-owner Entune 2.0 platform resources:

- QNX Screen H.264 decode/post pipeline and projection focus
- ACUA touch takeover/restore and physical keys
- ALSA media/guidance output (card 1 / dev 1)
- Sound.exe/ECNR microphone capture
- APPS selector and projection-app lifecycle/USB arbitration

`cp-app` is a `PlatformClient` app.  Modules:

| Module | Responsibility |
| :--- | :--- |
| `src/platform/PlatformBridge.*` | Only module that talks the OpenEntune AF_UNIX IPC (`cp-app` hello, video config/frames, audio, mic, touch/focus, and the platform Parked Mode setting for future CarPlay use). |
| `src/session/Session.*` | Session orchestrator: connects IPC, brings up USB/NCM, starts AirPlay with media/input hooks, runs lockdown/iAP2, owns shutdown order. |
| `src/session/WiredBench.*` | Headless `--probe wired`: same wired USB/NCM/lockdown/iAP2/AirPlay chain without `openentuned` IPC and with UDP/TCP stream drains only. |
| `src/core/Compat.*` | Shared C runtime helpers (logging, byte order, random, state files, monotonic clock). |
| `src/crypto/` | mbedTLS + Monocypher wrappers: HKDF-SHA512, ChaCha20-Poly1305, AES-CTR, Ed25519/X25519, SRP-6a, MFi certificate/signature check. |
| `src/bplist/` | Apple binary plist (`bplist00`) encoder/decoder with bounded decoding. |
| `src/lockdown/` | usbmux v2 framing, lockdown pairing (`Trust`), TLS StartSession/StartService to `com.apple.carkit.service`; transport injected via `mux_io` callbacks. |
| `src/iap2/` | iAP2 link framing/SYN/ACK, identification, MFi auth, media HID remote, `CarPlayStartSession`. |
| `src/airplay/` | Port 7000 receiver: HTTP/plist, `/info` (800x480 touch, OEM car icon/label), pair-setup/pair-verify, auth-setup, SETUP streams, encrypted control/event channels, touch/media HID, and inbound `requestUI` handling (CarPlay car icon returns to native UI). |
| `src/net/` | CDC-NCM NTB16 framing + in-process lwIP IPv6/TCP/UDP (`NetLwip.c`, `Ncm.c`, `lwip_port/`); host `NetPosix.c`. |
| `src/mfi/` | `/dev/i2c2` + GPIO2 bit-30 MFi driver (lazy cert read, signing with certificate self-check/retry, guaranteed power-off) and Phase 1 probe. |
| `src/media/video/` | Stream 110 receiver: avcC -> Annex-B, ChaCha20-Poly1305 frames, sends `VideoConfig`/`VideoFrame` via `PlatformBridge`. |
| `src/media/audio/` | Streams 100/101/102 RTP decrypt, NEON-accelerated big-endian LPCM conversion, polyphase resample to 48 kHz, sends PCM via `PlatformBridge`. |
| `src/media/mic/` | Platform 16 kHz mono mic callback -> resample/RTP/ChaCha20-Poly1305 to the iPhone. |
| `src/input/` | Platform touch/focus events -> AirPlay touch HID reports; touch stays owned by `openentuned`. |
| `src/usb/CpUsb.*` | Persistent raw QNX `usbdi` device/pipes for the wired session, adapted from the GPLv3 reference: descriptor scan, direct `0x52` from the current configuration, re-enumeration, config select, full-speed 4096-byte read cap, pending-URB-safe close, and pausing Entune's stock `peripheral.exe` iPod manager only around the `0x52` request (resumed right after, before config select, with `openentuned` disabling stock's post-`0x52` insertion callback for the session) while releasing any per-device `io-audio -d usb ... cap_name=ipod-...` handler. |
| `src/usb/UsbProbe.*` | Read-only/bench raw USB probe: Apple descriptor dump, exact `0xc0/0x52` request, re-enumeration, config select/reconnect, mux/NCM setup. |
| `src/transport/UsbLink.*` | Owns `CpUsb`, starts in-process lwIP/NCM, pumps NCM receive blocks, and exposes the mux as lockdown `mux_io` callbacks. |
| `src/util/Log.*` | Monotonic timestamped logging; defaults to stdout at warning/error threshold, honors `OPENENTUNE_LOG_LEVEL`/`OPENENTUNE_LOG_FILE`/`OPENENTUNE_VERBOSE`. Optional `CP_PROFILE=1` emits per-stage CPU profile summaries. |
| `src/state/` | Reserved for a pairing-state helper. Pairing/identity state is written only under `/fs/sd0/p6/openentune/carplay/`, or `/tmp/openentune-carplay/` until reboot when running from USB without the installed payload folder. |

Project emblem assets used for the CarPlay OEM "Exit" tile live in
[`assets/`](../../assets/) (`openentune-icon-120.png`, `-180.png`, `-512.png`);
the 120/180 PNGs are embedded into `/info` by `src/airplay/OemIcon.h`.

## Build

```sh
source scripts/env.sh
scripts/fetch-cp-deps.sh
scripts/build-cp-deps.sh
scripts/build-cp-app.sh
```

Output: `$OPENENTUNE_BUILD/cp-app/cp-app` and `cp-app.stripped`.
`scripts/build-all.sh` fetches/builds the extra dependencies and builds
`cp-app`; `scripts/package-payload.sh` packages it at
`/fs/sd0/p6/openentune/cp-app` or `/map/cp-app`.

## Host tests

```sh
source scripts/env.sh
scripts/test-cp-app.sh
```

Covers bplist round-trip and safety limits, SHA/HKDF/AEAD/Ed25519/X25519,
MFi RSA/SHA-1 signature verification, full SRP-6a client/server proof, iAP2
framing and simulated authentication/CarPlayStartSession flow, AirPlay
request/response/TLV8/`/info` via a loopback request, H.264 Annex-B adaptation,
audio format bits, microphone RTP encryption, and an end-to-end two-process
lwIP/NCM TCP 2 MB + UDP echo test.

## Phase 1 bench probes

No iPhone is required to verify the MFi probe or the no-device USB path:

```sh
# MFi only (/dev/i2c2; GPIO2 bit 30 powered off on exit); verifies the
# signature against the chip certificate inside cp-app
cp-app --probe mfi --out /map/carplay-probe/mfi

# Read-only Apple descriptor audit; no device changes
cp-app --probe usb --seconds 60

# Send the exact CarPlay vendor request and report re-enumeration
cp-app --probe usb --seconds 60 --carplay

# Also select the mux+NCM config, reconnect usbdi, open NCM pipes and set NTB params
cp-app --probe usb --seconds 60 --carplay --ncm --ncm-seconds 3

# Full headless wired chain: USB/NCM/lwIP, AirPlay, lockdown/TLS, iAP2/MFi,
# CarPlayStartSession; drains media sockets without decoding/rendering
cp-app --probe wired --seconds 60 --run-seconds 120
```

The USB probe uses raw QNX `usbdi`, does not kill stock processes, and logs
`EBUSY` if a stock handler holds an interface.  The MFi probe never touches
`/dev/i2c4` and powers the chip off on every exit path.

## License

`cp-app` is licensed under **GPL-3.0-only**; see
[LICENSE-GPL-3.0.txt](LICENSE-GPL-3.0.txt) and [NOTICE.md](NOTICE.md).
It is a separate process from `openentuned`/`aa-app` and communicates only
through the generic OpenEntune platform IPC.  Do not mix PolyForm
Noncommercial code into this component; future wireless dependencies must
remain GPLv3-compatible or be independently replaced.
