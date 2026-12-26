# CMake toolchain for QNX Neutrino 6.5.0 armle-v7 (ARMv7-A, EABI5, softfp).
#
#   source scripts/env.sh
#   cmake -DCMAKE_TOOLCHAIN_FILE="$PWD/scripts/qnx-armv7.cmake" <src>
#
# Toolchain: luka-dev/qnx65-armv7-toolchain (GCC 8.5.0 + gas 2.38 + SDP
# 6.5.0 sysroot).  Output ABI: ELF32 ARM EABI5, e_flags 0x5000002,
# interpreter /usr/lib/ldqnx.so.2.

set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 6.5.0)
set(CMAKE_SYSTEM_PROCESSOR armv7)

set(_tc arm-unknown-nto-qnx6.5.0eabi)
set(CMAKE_C_COMPILER   ${_tc}-gcc)
set(CMAKE_CXX_COMPILER ${_tc}-g++)
set(CMAKE_ASM_COMPILER ${_tc}-gcc)
set(CMAKE_AR           ${_tc}-ar)
set(CMAKE_RANLIB       ${_tc}-ranlib)
set(CMAKE_STRIP        ${_tc}-strip)
set(CMAKE_NM           ${_tc}-nm)
set(CMAKE_OBJCOPY      ${_tc}-objcopy)
set(CMAKE_OBJDUMP      ${_tc}-objdump)

if(DEFINED ENV{QNX_TARGET})
  set(_qnx_target $ENV{QNX_TARGET})
elseif(DEFINED ENV{OPENENTUNE_TC})
  set(_qnx_target $ENV{OPENENTUNE_TC}/sdp/target/qnx6)
else()
  set(_qnx_target $ENV{HOME}/qnx650/qnx65-armv7-toolchain/sdp/target/qnx6)
endif()

set(CMAKE_SYSROOT ${_qnx_target})
set(CMAKE_FIND_ROOT_PATH ${_qnx_target} ${_qnx_target}/armle-v7)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(ENV{PKG_CONFIG_SYSROOT_DIR} ${_qnx_target})
set(ENV{PKG_CONFIG_LIBDIR} ${_qnx_target}/armle-v7/usr/lib/pkgconfig)

# Cross: target binaries cannot run at configure time.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
