TEKKEN TAG TOURNAMENT 2 - native PC port, Linux build (beta)
============================================================

A native Linux build of the TTT2 Recomp port (the same game and online code as the Windows
release of the same version). It ships no game data: ttt2_setup builds the game files from
your own copy of the game.

THIS IS A BETA. It has been seen booting to the attract mode on one PC; controllers, Steam
lobbies, real-GPU performance, gameplay and Linux-vs-Windows online matches are not tested yet.
Please report what works and what does not on the issues page.


REQUIREMENTS
------------
- x86_64 Linux with glibc 2.38 or newer (Ubuntu 24.04, Fedora 39, Debian 13, Arch or newer),
  and OpenSSL 3 (libssl.so.3).
- A Vulkan 1.1 graphics driver (Mesa RADV / ANV / NVK, or NVIDIA's driver).
- For online play: the Steam client running and logged in.
SDL3, DXVK Native, vkd3d-shader and the Steam API library are in lib/.


GAME FILES
----------
The game needs a "game" folder built from YOUR OWN copy of the game: the Xbox 360 disc image
(.iso) of Tekken Tag Tournament 2 (USA, Europe) and Title Update 3 (the file
TU_174Q22P_0000008000000.00000000000O2). About 13 GB of free space is needed.

- Start ./ttt2.sh: without game files it offers to install them, with file pickers when zenity
  or kdialog is installed (and a progress bar with zenity).
- Or from a terminal:
      ./ttt2.sh --install /path/to/disc.iso /path/to/TU_174Q22P_0000008000000.00000000000O2
  Add  --dlc /path/to/folder  to install your downloadable content packages too.
  (./ttt2_setup --help: the installer itself; it can also build the folder elsewhere.)
- Or use a game folder you already have, for example one the Windows installer built
  (C:\Program Files\Tekken Tag Tournament 2\game): ./ttt2.sh /path/to/game links it.

The installer checks the disc and the title update as the Windows one does, writes into
game.installing and renames it to game only when everything is there; an existing game folder
is never touched. At the end the game prepares its shaders once (a few minutes). Do not share
the game folder.

    ./ttt2.sh --desktop         adds a menu entry with the game's icon


PLAYING
-------
    ./ttt2.sh                   start (the game files are in ./game; offers to install them)
    ./ttt2.sh /path/to/game     first start: links ./game to that folder, then starts

Settings, saves and logs are in ~/.local/share/TTT2Recomp ($XDG_DATA_HOME/TTT2Recomp), the
same files as %LOCALAPPDATA%\TTT2Recomp on Windows. settings.ini and the save files can be
copied over from a Windows PC.

Controls, menus and settings are as in the Windows README. Differences on Linux:
- No in-game updater: download new versions from the releases page.
- No Discord, no Fighting Lounge 3D courtyard view (the lounge uses its menu list), and the
  game's own Xbox button icons are always shown.
- Online uses the same protocol as Windows 0.2.15, so Linux and Windows players should meet.

If the log (log.txt) says "write watch off", raise the memory-map limit and start again:
    sudo sysctl vm.max_map_count=1048576
