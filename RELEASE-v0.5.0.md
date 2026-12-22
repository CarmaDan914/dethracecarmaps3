# Dethrace PS3 v0.5.0 – Performance & Installation Update

This release improves rendering performance in cockpit view, shortens race loading times and simplifies installation for both Carmageddon and Splat Pack. Thanks to everyone who suggested creating the data folders during installation.

## What's changed
- The package includes DATA and MUSIC folders with instructions for both editions. The game recreates missing folders on launch.
- A missing dethrace.ini is created automatically. Existing settings are preserved. The new defaults select graphics settings based on the files available for the chosen edition.
- Race loading now indexes pedestrian definitions and avoids repeated fog updates. On one test track, development builds went from about 15 seconds to 5.55 seconds between race selection and the end of race initialization. Results vary by track and hardware.
- Ogg Vorbis music playback was confirmed on a real PS3 during P49 testing.
- To prevent collision-related mirror corruption, cockpit shake is disabled in live cockpit view with the mirror on. Smoke and sparks are omitted from the mirror.

## Installation and updates
Back up your game files, saves and settings before updating. Install the PKG over the existing installation. Do not uninstall the previous version first.

Use your own original game files. Copy the contents of each DATA folder into the matching location below. GENERAL.TXT must be directly inside DATA.
- /dev_hdd0/game/DTHR00001/USRDIR/CARMAGEDDON/DATA/
- /dev_hdd0/game/DTHR00001/USRDIR/SPLATPACK/DATA/

Optional music goes in the MUSIC folder alongside DATA for the chosen edition. Use Ogg Vorbis files named Track02.ogg through Track09.ogg. Track02.ogg is required for music detection. Match the capitalization exactly.

Both editions share /dev_hdd0/game/DTHR00001/USRDIR/dethrace.ini. Close the game before editing. To regenerate defaults, rename the file to dethrace.ini.bak first, then launch the game again.

Game data and music are not included. Based on https://github.com/dethrace-labs/dethrace
