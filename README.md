# Dethrace PS3

## Native Carmageddon port for PlayStation 3

**Version 0.1.0 - Public Preview**

A native PlayStation 3 homebrew port of Dethrace,
bringing the original 1997 Carmageddon to PS3
without DOS or Windows emulation.

## Features

- Native PowerPC64 execution.
- Hardware-accelerated RSX 3D rendering.
- Custom BRender RSX renderer using RSXKit.
- 720p video output.
- Texture mapping and transparency.
- Dynamic environment mapping.
- Distance fog.
- Working menus and HUD.
- Native DualShock 3 support.
- Analog steering, acceleration and braking.
- Native PS3 audio backend.
- Intro and cutscene playback with audio.
- Installable PS3 PKG package.
- Optional developer diagnostics.

## Requirements

- PlayStation 3 with homebrew support.
- Original Carmageddon game files.
- Carmageddon 3dfx-compatible game data.

Tested on PlayStation 3 Super Slim,
firmware 4.88 with PS3HEN.

## Installation

1. Download the PKG from the Releases section.
2. Install the PKG on your PlayStation 3.
3. Copy your original Carmageddon DATA directory
   into:

       /dev_hdd0/game/DTHR00001/USRDIR/

4. Ensure that the required 3dfx game data is present.
5. Launch Dethrace from the XMB.

## Current limitations

This is an early public preview.

- Rendering differences compared with the PC version.
- Distance fog and background rendering need refinement.
- Original soundtrack support is incomplete.
- Network multiplayer is not supported.
- Extended stability testing is still required.

## Source code

- dethrace/ - Modified Dethrace engine and BRender.
- rsxkit/ - Modified RSXKit graphics library.
- cmake/ - PS3 cross-compilation configuration.

See BUILD.md for development environment information.

## Credits

- PS3 port: CarmaDan914
- Dethrace developers and contributors
- RSXKit: ricowp81
- BRender: Argonaut Software
- PSL1GHT and PS3DEV contributors
- Miniaudio developers
- Original Carmageddon: Stainless Games

## Upstream projects

- https://github.com/dethrace-labs/dethrace
- https://github.com/dethrace-labs/BRender-v1.3.2
- https://github.com/ricowp81/rsxkit

## License

Dethrace is distributed under the GNU GPL v3.
BRender and RSXKit retain their MIT licenses.

Original Carmageddon game files are not included.
Users must supply their own legally obtained game data.

This is an unofficial fan-made homebrew port.
