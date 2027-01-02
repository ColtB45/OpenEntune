# Scripts

From-scratch build, packaging, and boot-image helpers.  Full usage and
prerequisites are documented in [docs/building.md](../docs/building.md).
Target builds use `-mcpu=cortex-a15 -mtune=cortex-a15 -mfpu=neon-vfpv4
-mfloat-abi=softfp` and section GC (`-ffunction-sections -fdata-sections`
with `--gc-sections`) where applicable.

| Script | Purpose |
| :--- | :--- |
| `env.sh` | Cross-build environment contract (`OPENENTUNE_*`, toolchain paths, compilers).  Source before building. |
| `qnx-armv7.cmake` | CMake toolchain file for QNX 6.5.0 ARMv7-A softfp. |
| `fetch-deps.sh` | Fetch/patch pinned Boost, mbedTLS, protobuf, aasdk, libavc, Dropbear. |
| `fetch-cp-deps.sh` | Fetch pinned Monocypher 4.0.2 and lwIP 2.2.1 for `cp-app`. |
| `build-all.sh` | Orchestrate the full stack and payload/IFS build. |
| `build-framework.sh` | Build `libopenentune_framework.a` skeleton library (platform IPC client is compiled into apps directly). |
| `build-mbedtls.sh` | Cross-build static mbedTLS 2.28.8. |
| `build-protobuf.sh` | Build host `protoc` and target static protobuf 3.19.6. |
| `gen-screen-stub.sh` | Generate `libscreen.so` link stub from target `libscreen.so.1`. |
| `build-libavc.sh` | Cross-build AOSP libavc (`libavcdec.a`) with QNX NEON patch/compat. |
| `build-aasdk.sh` | Generate protobuf sources and build `libaasdk.a` with mbedTLS port. |
| `build-aa-app.sh` | Cross-build the `aa-app` Android Auto projection client for Entune 2.0. |
| `build-cp-deps.sh` | Cross-build Monocypher 4.0.2 and lwIP 2.2.1 static libraries for `cp-app`. |
| `build-cp-app.sh` | Cross-build `cp-app`, the GPLv3 CarPlay projection client/probe for Entune 2.0. |
| `test-cp-app.sh` | Build/run host tests for `cp-app` crypto, bplist, iAP2, AirPlay, media and NCM/lwIP. |
| `build-platform.sh` | Cross-build the `openentuned` platform daemon for Entune 2.0.  Set `OPENENTUNE_TEST_HOOKS=1` (and a separate `OUT=`) for the diagnostic HOME-injection hook. |
| `build-dropbear.sh` | Cross-build `dropbearmulti` for QNX 6.5. |
| `build-tools.sh` | Cross-build `b64recv`, `b64send`, `touch_diag`, `screen_watch`, `entune-menu`, `entune-term`, `entune-bootslot`. |
| `package-payload.sh` | Assemble `payload/{openentune,map}` tree and tar.gz (no SSH key files). |
| `package-usb.sh` | Assemble the stock-unit J6 USB flash-drive tree (`usb-stick/`) with `HfofshbSnnk.ti`, `entune-menu`, backup script, OpenEntune binaries and SSH files. |
| `package-j5-usb.sh` | Assemble the first full Jacinto 5/J5 USB tree (USB runtime; no installer/boot-slot management). |
| `build-j5-diag.sh` | Cross-build the Cortex-A8-safe Jacinto 5 `entune-menu-j5` and `touch_diag-j5` diagnostic binaries and encode their 90-second launchers. |
| `package-j5-diag.sh` | Assemble the minimal Jacinto 5 diagnostic USB tree and files tarball (`J5_DIAG_VARIANT=display` or `touch`). |
| `make-j5-diag-release.sh` | Build the clean tagged Jacinto 5 diagnostic files tarball and balenaEtcher image and write `SHA256SUMS` (`J5_DIAG_VARIANT=display` or `touch`). |
| `make-usb-image.sh` | Build a balenaEtcher extended `.img.zip` (raw MBR/FAT32 USB image plus `.meta/image.bmap` and `.meta/manifest.json`); requires `bmap-tools`, `dosfstools`, and loop-mount privileges. |
| `make-release.sh` | Build the clean tagged USB tarball and balenaEtcher image and write their combined `SHA256SUMS`. |
| `make-v0.2-release.sh` | Build the dual-platform v0.2.0 J6 and J5 USB tarballs, balenaEtcher images and `SHA256SUMS`. |
| `build-ifs.sh` | Build a hooked stock `secondary.ifs` with the generic fail-closed persistent boot hooker and checksum verification. |
