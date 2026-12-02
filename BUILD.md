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

The public PKG is based on the original working build.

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
