DOOM_Ants -- what a player needs
===============================

The downloads are a Linux AppImage and a Windows zip. README.md, under
"Get it and play", says how to run each one and set the controls.


What you need
-------------

1. A DOOM game data file (a ".wad"). None is included, for licensing reasons.
   Freedoom's freedoom1.wad and freedoom2.wad are free. The shareware
   doom1.wad and retail doom.wad and doom2.wad also work.

2. Linux (AppImage): SDL2, SDL2_mixer, FluidSynth, a General-MIDI soundfont,
   the Vulkan loader and Ultra's HD art are inside the file. From your system
   it needs a glibc at least as new as README.md states.

3. Windows (zip): the SDL libraries and Ultra's HD art are inside the zip.
   vulkan-1.dll is not; it comes with your graphics driver.

4. The Solid and Ultra views need a graphics driver with Vulkan.

To use another soundfont with the AppImage, set DOOM_SOUNDFONT to its path
before launching.

To build from source instead, see "Building from source" in README.md.

Source code and bug reports: https://github.com/milnet01/DOOM_Ants
Licence: GPL v2 (see LICENSE.TXT).
