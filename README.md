# Dethrace PS3 v0.5.0 – Performance & Installation Update

[Download v0.5.0](https://github.com/CarmaDan914/dethracecarmaps3/releases/tag/v0.5.0) · [Changelog and installation guide](RELEASE-v0.5.0.md)

This native PS3 port supports Carmageddon and Splat Pack. Supply your own game files. The package includes no game data or music.

## Quick start

1. Back up your game folders, saves and settings. Install the PKG over the previous version without uninstalling it.
2. Open `/dev_hdd0/game/DTHR00001/USRDIR/` and copy the contents of the original DATA folder into `CARMAGEDDON/DATA/` or `SPLATPACK/DATA/`. Check that `GENERAL.TXT` is directly inside DATA.
3. For optional music, place your Ogg Vorbis tracks in the matching MUSIC folder alongside DATA. Use the exact names `Track02.ogg` through `Track09.ogg`. Track02.ogg enables music detection.
4. Launch the game and select an installed edition. The game creates a shared `USRDIR/dethrace.ini` if missing. Existing settings are preserved.

Race loading on one test track dropped from about 15 to 5.55 seconds across development builds. The cockpit view has improved performance. To keep the rear-view mirror stable, live cockpit shake is disabled with the mirror on, and the mirror omits smoke and sparks.

---

## Earlier project documentation (v0.2.1)

For current installation instructions, use the quick start above.

# Dethrace PS3

## Native Carmageddon port for PlayStation 3

**Version 0.2.1 - Splat Pack Update**

A native PlayStation 3 homebrew port of Dethrace,
bringing Carmageddon and the Splat Pack expansion to PS3
without DOS or Windows emulation.

## Features

- Support for Carmageddon and Carmageddon Splat Pack.
- Graphical game selection menu with original cover artwork.
- Independent game directories and saved games.
- Improved Splat Pack compatibility.
- Fixed in-game map 3D preview.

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
- Original Carmageddon and/or Splat Pack game files.
- Carmageddon 3dfx-compatible game data.

Tested on PlayStation 3 Super Slim,
firmware 4.88 with PS3HEN.

## Installation

1. Download Dethrace_PS3_v0.2.1_PUBLIC.pkg from Releases.
2. Install the PKG on your PlayStation 3.
3. Prepare your original game data with the appropriate 3dfx patches.
4. Copy the game directories to the PS3.
5. Launch Dethrace from the XMB and select your game.

### Required directory structure

    /dev_hdd0/game/DTHR00001/USRDIR/
        EBOOT.BIN
        CARMAGEDDON/
            DATA/
                GENERAL.TXT
        SPLATPACK/
            DATA/
                GENERAL.TXT

### Carmageddon

Copy the original Carmageddon DATA directory into
CARMAGEDDON and apply the original Carmageddon 3dfx patch.

### Carmageddon Splat Pack

1. Prepare the original Splat Pack DATA directory.
2. Apply the standard Splat Pack 3dfx patch.
3. Copy missing shared files from the original Carmageddon DATA.
4. Do not overwrite existing Splat Pack files.
5. Do not copy saved games from Carmageddon.
6. Ensure that file and directory names are uppercase.
7. Copy the prepared DATA directory into SPLATPACK.

Some Splat Pack distributions require shared files from
the original Carmageddon installation, including keymaps,
fonts and menu animations.

### Updating from v0.1.0

Install the new PKG over the previous installation.
Back up your existing game data and saved games first.

For dual-game support, place the original Carmageddon DATA
directory inside CARMAGEDDON and the expansion DATA directory
inside SPLATPACK.

Do not uninstall the existing application before updating.

## Current limitations

This release remains under active development.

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

Original playable game DATA directories are not included.
Users must supply their own legally obtained game data.

This is an unofficial fan-made homebrew port.
