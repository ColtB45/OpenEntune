# cp-app — OpenEntune CarPlay projection client (Entune 2.0)

`cp-app` is the separate, **GPL-3.0-only** CarPlay projection client for
OpenEntune.  It mirrors `aa-app`: it owns the phone-side protocol stack and
talks to `openentuned` through `PlatformClient` for shared hardware services.

**Status:** the wired CarPlay protocol core is ported and cross-built
(crypto/SRP, binary plist, lockdown/ usbmux/TLS, iAP2, AirPlay, CDC-NCM/lwIP,
H.264/audio/microphone/touch adaptation), and the host unit/simulation tests
pass.  The raw USB transport is not yet connected to the lockdown/iAP2
start-up path, so an actual iPhone session cannot start end-to-end yet.  Do
not treat it as working CarPlay on the target.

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
| `src/session/Session.*` | Session orchestrator: connects IPC, starts AirPlay with media/input hooks, owns shutdown order. |
| `src/core/Compat.*` | Shared C runtime helpers (logging, byte order, random, state files, monotonic clock). |
| `src/crypto/` | mbedTLS + Monocypher wrappers: HKDF-SHA512, ChaCha20-Poly1305, AES-CTR, Ed25519/X25519, SRP-6a, MFi certificate/signature check. |
| `src/bplist/` | Apple binary plist (`bplist00`) encoder/decoder with bounded decoding. |
| `src/lockdown/` | usbmux v2 framing, lockdown pairing (`Trust`), TLS StartSession/StartService to `com.apple.carkit.service`; transport injected via `mux_io` callbacks. |
| `src/iap2/` | iAP2 link framing/SYN/ACK, identification, MFi auth, media HID remote, `CarPlayStartSession`. |
| `src/airplay/` | Port 7000 receiver: HTTP/plist, `/info` (800x480 touch), pair-setup/pair-verify, auth-setup, SETUP streams, encrypted control/event channels, touch/media HID. |
| `src/net/` | CDC-NCM NTB16 framing + in-process lwIP IPv6/TCP/UDP (`NetLwip.c`, `Ncm.c`, `lwip_port/`); host `NetPosix.c`. |
| `src/mfi/` | `/dev/i2c2` + GPIO2 bit-30 MFi driver (lazy cert read, signing with certificate self-check/retry, guaranteed power-off) and Phase 1 probe. |
| `src/media/video/` | Stream 110 receiver: avcC -> Annex-B, ChaCha20-Poly1305 frames, sends `VideoConfig`/`VideoFrame` via `PlatformBridge`. |
| `src/media/audio/` | Streams 100/101/102 RTP decrypt, big-endian LPCM, polyphase resample to 48 kHz, sends PCM via `PlatformBridge`. |
| `src/media/mic/` | Platform 16 kHz mono mic callback -> resample/RTP/ChaCha20-Poly1305 to the iPhone. |
| `src/input/` | Platform touch/focus events -> AirPlay touch HID reports; touch stays owned by `openentuned`. |
| `src/usb/UsbProbe.*` | Raw QNX `usbdi` probe: Apple descriptor dump, exact `0xc0/0x52` request, re-enumeration, config select/reconnect, mux/NCM setup. |
| `src/util/Log.*` | Monotonic timestamped logging. |
| `src/transport/`, `src/state/` | Reserved for the raw USB transport glue and pairing state helper. Pairing state is written only under `/fs/sd0/p6/custom/carplay/`. |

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
`/fs/sd0/p6/custom/cp-app` or `/map/cp-app`.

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
