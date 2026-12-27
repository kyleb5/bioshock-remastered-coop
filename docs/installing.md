# Installing, updating and removing

## What you need

- BioShock Remastered from Steam, on both PCs. The original 2007 BioShock does not work.
- The **same version** of the mod on both PCs. It is shown at the bottom right of the main menu.
- Two Steam accounts that each own the game.

## Install

There is no download on this page yet. [Build the installer](building.md) once and use the same file on both PCs.

1. Close BioShock.
2. Run `BioShock Co-op.exe`. It finds the game through Steam by itself.
3. Start BioShock from Steam. The main menu now has a **CO-OP** entry.

The installer is not signed, so Windows may warn about it. If it says that Windows did not allow the change, close the
game and Steam, then right-click the file and choose *Run as administrator*.

## Update

Run the newer installer on both PCs and choose **Yes**.

## Remove

Run the installer again and choose **No**. It takes the mod out, puts the original menu file back and leaves your saves alone.
The folders and the log in the table below stay; delete them if you do not want them. `bscoop-saves` holds copies
of your own saves, so look there before you delete it.

## What is on your PC

Everything is inside the BioShock Remastered folder.

| File or folder | What it is |
|---|---|
| `Build\Final\dinput8.dll` | the mod |
| `Build\Final\bscoop.ini` | settings, with your co-op **password in plain text**. Do not share this file. |
| `Build\Final\bscoop.log` | what the mod did, for finding problems. It contains your friend's Steam name. |
| `Build\Final\bscoop-saves\` | copies of your own saves, made before you join a friend |
| `Build\Final\bscoop-friends\` | what your character carries in each friend's game |
| `ContentBaked\pc\FlashMovies\pausePC.swf` | the game's menu file, with the co-op entries added |
| `ContentBaked\pc\FlashMovies\pausePC.swf.bscoop-original` | your untouched menu file |

If another mod already uses `dinput8.dll`, the installer sets it aside as `dinput8.dll.before-bscoop` and puts it back
when you remove this one. The two cannot run together.

If Steam verifies or updates the game, the CO-OP entry can disappear. Run the installer again.
