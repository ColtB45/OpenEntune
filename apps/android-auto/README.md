# Android Auto (Entune 2.0)

Working Android Auto head-unit app (`aa-app`) for the verified Entune 2.0 target.

* Sources: `src/main.cpp` (uses the shared `framework/src/PlatformClient.cpp`
  and `openentuned` platform daemon in `targets/entune-2.0/platform/`)
* Build: `scripts/build-aa-app.sh` (or `scripts/build-all.sh`)
* Documentation: [docs/android-auto.md](../../docs/android-auto.md)

Only Entune 2.0 is verified; other Entune generations are unsupported.
Boot-time auto-connect needs broader phone testing: some phones (Pixel 8 Pro
on Android 17) do not auto-connect after a unit reboot and must be
unplugged/replugged.  Real amplifier/speaker and microphone/ECNR hardware
validation also remains.

Logging defaults to warning/error on stdout/stderr; `OPENENTUNE_LOG_LEVEL=info`
or `verbose` and `OPENENTUNE_LOG_FILE=<path>` opt in to more detail.  See
[docs/android-auto.md](../../docs/android-auto.md) for runtime switches,
video decode cores, Parked Mode, and recovery notes.
