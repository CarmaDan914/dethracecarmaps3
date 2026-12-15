# Build information

## Tested development environment

- Ubuntu 24.04 under WSL2
- PowerPC64 GCC 7.2.0
- CMake 3.28.3
- PS3DEV
- PSL1GHT
- RSXKit
- cgcomp
- bin2s

## Original development layout

    ~/dethrace
    ~/rsxkit
    ~/PSL1GHT-source
    ~/cmake/toolchains/ps3.cmake

PS3DEV was installed in /usr/local/ps3dev.

The working release links against the runtime library
built from the PSL1GHT source tree:

    ~/PSL1GHT-source/ppu/librt/lib/ppu/librt.a

The installed SDK runtime library may differ.

## Release configuration

    CMAKE_BUILD_TYPE=Release
    DETHRACE_PLATFORM_PS3=ON
    DETHRACE_PLATFORM_SDL1=OFF
    DETHRACE_PLATFORM_SDL2=OFF
    DETHRACE_PLATFORM_SDL3=OFF
    DETHRACE_3DFX_PATCH=ON
    DETHRACE_FIX_BUGS=ON
    DETHRACE_NET_ENABLED=OFF
    DETHRACE_SOUND_ENABLED=ON
    DETHRACE_INSTALL=OFF
    DETHRACE_WERROR=OFF
    DETHRACE_PS3_DIAGNOSTICS=OFF

## Build status

The original development build was tested successfully
on real PS3 hardware.

A clean portable rebuild has compiled successfully,
but has not yet passed runtime testing.

The v0.2.1 public PKG is based on the original working
development build.

Both Carmageddon and Splat Pack have been tested successfully
on real PS3 hardware. A clean rebuild of v0.2.1 has not yet
been independently verified.

## Original build commands

With the original development directory layout:

    cd ~/rsxkit
    make -j$(nproc)

    cd ~/dethrace
    cmake -S . -B build-ps3 \
      -DCMAKE_TOOLCHAIN_FILE=$HOME/cmake/toolchains/ps3.cmake \
      -DCMAKE_BUILD_TYPE=Release \
      -DDETHRACE_PLATFORM_PS3=ON \
      -DDETHRACE_PLATFORM_SDL1=OFF \
      -DDETHRACE_PLATFORM_SDL2=OFF \
      -DDETHRACE_PLATFORM_SDL3=OFF \
      -DDETHRACE_3DFX_PATCH=ON \
      -DDETHRACE_FIX_BUGS=ON \
      -DDETHRACE_NET_ENABLED=OFF \
      -DDETHRACE_SOUND_ENABLED=ON \
      -DDETHRACE_INSTALL=OFF \
      -DDETHRACE_WERROR=OFF \
      -DDETHRACE_PS3_DIAGNOSTICS=OFF

    cmake --build build-ps3 -j$(nproc)

These commands document the development configuration.
A reproducible clean build is not yet verified.

## Modified PSL1GHT runtime

The PS3 port uses a modified PSL1GHT runtime library.

Base revision:
dd4e8c9be744e3273d665c393fa6d97a87402e2e

Apply patches/PSL1GHT-librt.patch to the PSL1GHT
source tree before rebuilding the runtime library.

The patch includes filesystem compatibility changes.

## Original PKG packaging commands

    powerpc64-ps3-elf-strip dethrace-v0.2.1-public.elf
    sprxlinker dethrace-v0.2.1-public.elf
    make_self_npdrm dethrace-v0.2.1-public.elf release-v0.2.1-package/USRDIR/EBOOT.BIN UP0001-DTHR00001_00-0000000000000000
    pkg --contentid=UP0001-DTHR00001_00-0000000000000000 release-v0.2.1-package Dethrace_PS3_v0.2.1_PUBLIC.pkg
    package_finalize Dethrace_PS3_v0.2.1_PUBLIC.pkg

The package directory requires PARAM.SFO and
USRDIR/EBOOT.BIN. ICON0.PNG is optional.


## v0.2.1 package metadata

- TITLE: Dethrace
- TITLE_ID: DTHR00001
- APP_VER: 02.01
- Menu version: v0.2.1

The original public Dethrace PS3 XMB icon is retained.

Release packaging assets are available in packaging/ps3/.

The game selection artwork is embedded in:

    dethrace/src/harness/platforms/ps3_dualgame_art.h

Original playable game data must be supplied by the user.
