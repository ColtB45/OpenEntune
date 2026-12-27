# CarPlay (placeholder)

**Not implemented.**  This directory reserves the app location for a future
Apple CarPlay implementation built on OpenEntune's shared platform services.

There is currently no CarPlay protocol stack, authentication/MFi code,
build script, or verified behavior in this repository.  Do not treat anything
here as a working CarPlay feature.

Future work should implement a projection client using
`framework/include/openentune/PlatformClient.hpp` (video/audio/touch/mic over
`/tmp/openentune-platform.sock`) and be launched by `openentuned` when an
Apple device is selected.  CarPlay hardware prerequisites (MFi authentication,
USB NCM, and Wi-Fi/Bluetooth for wireless) are future platform work and are
not present in this repository.  Only Entune 2.0 is currently verified for
the platform overall; CarPlay itself is unimplemented on all targets.
