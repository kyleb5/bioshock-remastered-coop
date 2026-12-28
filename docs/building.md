# Building

You need Windows, the Visual Studio 2022 Build Tools (C++ for desktop, x86), Python 3, and BioShock Remastered installed.
`build.bat` expects the Build Tools in their standard folder.

## The mod

1. Make the menu change from a **copy** of your own game's menu file. No game file is part of this repository.
   Copy `ContentBaked\pc\FlashMovies\pausePC.swf` from the game folder to `out\flash\`. If you once used the old
   installer, copy `pausePC.swf.bscoop-original` instead and name it `pausePC.swf`. Then:

   ```
   python tools\add_menu.py out\flash
   python tools\make_patch.py out\flash\pausePC.swf.bscoop-original out\flash\pausePC.swf out\menu.patch
   ```

2. Build the mod, which becomes `out\dinput8.dll` with `menu.patch` inside it:

   ```
   build.bat dinput8
   ```

3. Make the zip for players, `out\BioShock-Co-op-<version>.zip`:

   ```
   python install\make_zip.py
   ```

The zip holds only `Build\Final\dinput8.dll` and `How to install.txt`. A build of your own will not be byte for byte the
same as the released one, because the compiler writes the build time into it.

The version players see is `BSCOOP_VERSION` in `src/version.h`. Raise `BSCOOP_PROTOCOL` there whenever the messages between the
two games change: only games with the same protocol number connect. 0.30 to 0.35 share one, and
0.37 to 0.39 share another. 0.40 and 0.41 share the next.

## What to rebuild

| After changing | Run |
|---|---|
| anything in `src` | `build.bat dinput8`, then `python install\make_zip.py` |
| `tools\add_menu.py` or `tools\coop_page.py` | all three steps above |

`build.bat setup` still builds the old installer, `install\setup.cpp`. Players do not need it.

## Tests

`build.bat` without a name builds the mod and all tests. The tests are the `out\*_test.exe` programs and run without
the game running. Some read the installed game's files, and expect it in Steam's standard folder; change the path at the top of
the test if yours is elsewhere. `python tools\test_page.py` tests the menu pages.

`build.bat viewtest` builds a version for trying things in the game with two copies on one PC. It is not for playing.
