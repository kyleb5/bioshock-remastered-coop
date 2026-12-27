# Building

You need Windows, the Visual Studio 2022 Build Tools (C++ for desktop, x86), Python 3, and BioShock Remastered installed.
`build.bat` expects the Build Tools in their standard folder.

## The mod and the installer

1. Build the mod, which becomes `out\dinput8.dll`:

   ```
   build.bat dinput8
   ```

2. Make the menu change from a **copy** of your own game's menu file. No game file is part of this repository.
   Copy `ContentBaked\pc\FlashMovies\pausePC.swf` from the game folder to `out\flash\`. If you already have the mod, copy
   `pausePC.swf.bscoop-original` instead and name it `pausePC.swf`. Then:

   ```
   python tools\add_menu.py out\flash
   python tools\make_patch.py out\flash\pausePC.swf.bscoop-original out\flash\pausePC.swf out\menu.patch
   ```

3. Build the installer, which becomes `out\BioShock Co-op.exe`:

   ```
   build.bat setup
   ```

The version is in `src/version.h`. Raise it whenever the messages between the two games change: players with different
versions cannot connect.

## What to rebuild

| After changing | Run |
|---|---|
| anything in `src` | `build.bat dinput8`, then `build.bat setup` |
| `tools\add_menu.py` or `tools\coop_page.py` | step 2 above, then `build.bat setup` |
| `install\setup.cpp` | `build.bat setup` |

## Tests

`build.bat` without a name builds the mod and all tests. The tests are the `out\*_test.exe` programs and run without
the game running. Some read the installed game's files, and expect it in Steam's standard folder; change the path at the top of
the test if yours is elsewhere. `python tools\test_page.py` tests the menu pages.

`build.bat viewtest` builds a version for trying things in the game with two copies on one PC. It is not for playing.
