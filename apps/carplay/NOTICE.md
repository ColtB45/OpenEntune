# Notices for cp-app

`cp-app` (including `scripts/build-cp-app.sh`, `scripts/fetch-cp-deps.sh`,
`scripts/build-cp-deps.sh`, `scripts/test-cp-app.sh`, `apps/carplay/src/` and
`apps/carplay/tests/`) is licensed under the GNU General Public License
version 3 only (`GPL-3.0-only`).  See
[LICENSE-GPL-3.0.txt](LICENSE-GPL-3.0.txt).

Copyright (C) 2026 OpenEntune contributors

This component is a separate program from the OpenEntune platform daemon and
Android Auto app.  It communicates with the platform daemon only through the
generic OpenEntune platform IPC socket.

## Included third-party components

- **nbt_carplay ported sources** — `crypto/`, `bplist/`, `lockdown/`,
  `iap2/`, `airplay/`, `net/Ncm.c`, `net/Net*.c`, `net/lwip_port/`,
  `usb/CpUsb.*`, `transport/UsbLink.*`, `media/video/AnnexB.h`,
  `media/audio/HqResample.h`, and the adapted `tests/test_bplist.c` /
  `tests/test_ncm_host.c`.
  Copyright (C) 2026 Valentin Radu, licensed under **GPL-3.0-only**.
  Portions were modified for OpenEntune's 800x480 touch panel and platform
  IPC (see file headers).
- **lwIP 2.2.1** — BSD-3-Clause; see
  [licenses/LICENSE-lwIP-2.2.1.txt](licenses/LICENSE-lwIP-2.2.1.txt).
  Built by `scripts/build-cp-deps.sh` from
  `https://github.com/lwip-tcpip/lwip` tag `STABLE-2_2_1_RELEASE`.
- **Monocypher 4.0.2** — BSD-2-Clause or CC0-1.0; see
  [licenses/LICENSE-Monocypher-4.0.2.md](licenses/LICENSE-Monocypher-4.0.2.md).
  Built by `scripts/build-cp-deps.sh` from
  `https://github.com/LoupVaillant/Monocypher` tag `4.0.2`.
- **mbedTLS 2.28.8** — Apache-2.0; built into `$OPENENTUNE_PREFIX` by
  `scripts/build-mbedtls.sh` (SHA-1/SHA-256/SHA-512, HKDF, AES-CTR,
  ChaCha20-Poly1305, RSA, X.509/TLS, CTR-DRBG).

## Wireless (future milestone)

Wireless CarPlay is not included in this milestone.  Before enabling it, keep
the notices and source/rebuild information for every added dependency:

- libopus 1.5.2 (BSD-3-Clause)
- FAAD2 2.11.2 (GPL-2.0-or-later)
- FreeBSD rtwn pieces (BSD/ISC)
- Linux rtw88 (GPL-2.0 OR BSD-3-Clause, used under BSD-3-Clause)
- Realtek firmware redistribution notices where applicable

No PolyForm Noncommercial-1.0.0 code may be included in `cp-app`.  In
particular, the reference `aa_bt.c` Bluetooth link is PolyForm Noncommercial
and must be replaced by an independent Entune implementation before wireless
support is added.
