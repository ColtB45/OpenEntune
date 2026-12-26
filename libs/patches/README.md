# Patches

Port and target patches maintained by OpenEntune.  Third-party patches are
applied to fetched trees below `$OPENENTUNE_TP` by `scripts/fetch-deps.sh`;
the target/IFS patches are described in their own sections.

## Third-party source patches

Applied with `patch -p1` from the root of the matching source tree.

### `mbedtls-2.28.8-x509-timezone.patch`

Applies to `$OPENENTUNE_TP/mbedtls-2.28.8` (mbedTLS 2.28.8).

The Android Auto head-unit certificate shipped by aasdk carries explicit
numeric timezone offsets in its validity fields (`notBefore: ...-0700`,
`notAfter: ...-0700`).  RFC 5280 requires `Z` or no suffix, so stock
mbedTLS 2.28.8 rejects the certificate with
`MBEDTLS_ERR_X509_INVALID_DATE` (-9216).  The patch accepts `+hhmm`/`-hhmm`
and normalizes the result to UTC.

### `aasdk-usb-reconnect.patch`

Applies to `$OPENENTUNE_TP/aasdk` (opencardev/aasdk).

Fixes USB handling across phone unplug/replug cycles:

- `USBWrapper::hotplugRegisterCallback()` retained a pointer to a stack
  local instead of owning the callback handle, so re-registering the
  hotplug watcher after session teardown could deregister a stale handle.
  The handle is now heap-allocated and owned by `HotplugCallbackHandle`.
- `AOAPDevice` kept a raw pointer to an interface descriptor owned by the
  caller's configuration descriptor; it now stores `interfaceNumber_` by
  value.

### `aasdk-timestamp-unaligned-load.patch`

Applies to `$OPENENTUNE_TP/aasdk`.

`Timestamp` decoded an 8-byte value via `reinterpret_cast` from an arbitrary
offset in a decrypted frame, which compiles to unaligned `LDRD` on ARMv7 and
can raise `SIGBUS`.  The patch uses `memcpy`.

### `aasdk-microphone-response-id.patch`

Applies to `$OPENENTUNE_TP/aasdk`.

`MediaSourceService::sendMicrophoneOpenResponse()` used the
`MEDIA_MESSAGE_MICROPHONE_REQUEST` ID (`32773`) instead of
`MEDIA_MESSAGE_MICROPHONE_RESPONSE` (`32774`), so the phone could not parse
the head unit's microphone open/close response.  The response now uses the
correct ID.

### `libavc-qnx-armv7-unaligned-neon.patch`

Applies to `$OPENENTUNE_TP/libavc` (AOSP `platform/external/libavc`,
`android-13.0.0_r1`).

The QNX 6.5 kernel faults on unaligned single-lane NEON `.16`/`.32` loads
and `vld4.16` transposes used by libavc's motion-compensation kernels.  The
patch replaces those accesses with `.8` loads or scalar `ldr`/`str`
sequences so NEON stays enabled on the Cortex-A15 while decoding remains
bit-exact.

### `dropbear-2024.86-qnx-blankpass.patch`

Applies to `$OPENENTUNE_TP/dropbear-2024.86` (Dropbear 2024.86).

QNX 6.5 has no usable passwd database for Dropbear's normal authentication
path.  The patch lets the server synthesize a root account when
`allowblankpass` is enabled and permits an empty-password root login in that
mode.  OpenEntune's `start_ssh.sh` runs Dropbear in key-only mode
(`-s -g`), so this patch is only a fallback for recovery access; the
target-side `qnx_compat.c` supplies `getpwnam`, `getpwuid`, and `vasprintf`.

## Target patches

### `targets/entune-2.0/patches/usblauncher.lua-android-auto.patch`

Applies to the extracted stock IFS file `/etc/usblauncher.lua`.

`usblauncher` claims and resets USB devices it recognizes.  An Android Auto
phone enumerates as `18d1:4ee1` before the AOAP handshake and as
`18d1:2d00`/`18d1:2d01` in accessory mode after `ACC_REQ_START`.  The patch
adds `Ignore` rules for both so the stock launcher does not reset the port;
`aa-app` owns the device through `io-usb`/`libusbdi`.

The stock `/etc` lives inside the read-only IFS, so this patch is optional
hardening rather than a deployed requirement.  `aa-app` keeps the session
open by completing TLS, which avoids the `4ee1` <-> `2d00` cycling.

### `targets/entune-2.0/patches/start.sh-persistent-hook.patch`

Applies to the stock IFS file `/fs/sd0/start.sh`.  `scripts/build-ifs.sh`
applies this patch to the copy of `start.sh` found in the stock
`secondary.ifs`, pads it to the original slot size, writes it back, and
recomputes the IFS checksum.

The hook adds, before the USB `HfofshbSnnk.ti` block:

```sh
# Persistent custom hook: run internal p6 payload if present.
if test -f /fs/sd0/p6/custom/boot.sh ;then
	sh /fs/sd0/p6/custom/boot.sh &
fi
```

Only `/prog1/secondary.ifs` is modified on a unit.  `/prog2/secondary.ifs`
remains stock as the boot fallback; never patch both slots.
