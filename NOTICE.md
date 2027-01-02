# OpenEntune notices

OpenEntune is licensed under the **GNU General Public License version 3 only**
(`GPL-3.0-only`); see [LICENSE](LICENSE).

`apps/carplay/` (`cp-app`) is a separate GPL-3.0-only program with its own
notices in [apps/carplay/NOTICE.md](apps/carplay/NOTICE.md).

## Third-party components included in release binaries

Release binaries are built from the pinned upstream revisions listed in
[docs/building.md](docs/building.md). Their licenses remain their own:

- **aasdk** — GPL-3.0-only; Android Auto protocol stack used by `aa-app`.
- **mbedTLS 2.28.8** — Apache-2.0; see
  [licenses/LICENSE-mbedTLS-2.28.8.txt](licenses/LICENSE-mbedTLS-2.28.8.txt).
- **protobuf 3.19.6** — BSD-3-Clause; see
  [licenses/LICENSE-protobuf-3.19.6.txt](licenses/LICENSE-protobuf-3.19.6.txt).
- **AOSP libavc (Android 13)** — Apache-2.0; see
  [licenses/NOTICE-libavc.txt](licenses/NOTICE-libavc.txt).
- **lwIP 2.2.1** — BSD-3-Clause; see
  [licenses/LICENSE-lwIP-2.2.1.txt](licenses/LICENSE-lwIP-2.2.1.txt).
- **Monocypher 4.0.2** — BSD-2-Clause or CC0-1.0; see
  [licenses/LICENSE-Monocypher-4.0.2.md](licenses/LICENSE-Monocypher-4.0.2.md).
- **Dropbear 2024.86** (with LibTomMath/LibTomCrypt) — permissive
  MIT-style/public-domain licenses; see
  [licenses/LICENSE-Dropbear-2024.86.txt](licenses/LICENSE-Dropbear-2024.86.txt).
- **VGA 8x16 terminal font** (`u_vga16.bdf` / Lat15-VGA16 from Debian
  console-setup) — permissive BSD-style notice; see
  [licenses/LICENSE-VGA16-font.txt](licenses/LICENSE-VGA16-font.txt).
- **Boost 1.83.0** (headers only, via aasdk/Asio) — Boost Software
  License 1.0.
- **nbt_carplay ported sources** — GPL-3.0-only; see
  [apps/carplay/NOTICE.md](apps/carplay/NOTICE.md).

Stock Entune firmware, IFS images, vendor libraries (`libacua.so`,
`libcpp.so*`, `libscreen.so.1`), device dumps, and personal keys are not
redistributed by OpenEntune.
