# Installing, updating and removing

## What you need

- BioShock Remastered from Steam, on both PCs. The original 2007 BioShock does not work.
- The **same version** of the mod on both PCs. It is shown at the bottom right of the main menu.
- Two Steam accounts that each own the game.

## Install

1. Close BioShock.
2. Download the zip from [Releases](https://github.com/kyleb5/bioshock-remastered-coop/releases/latest) and unzip it. You get a folder called `Build`.
3. In your Steam library, right-click BioShock Remastered, then **Manage > Browse local files**. A folder opens.
4. Drag the `Build` folder from the download into that folder. If Windows asks about replacing files, say yes.
5. Start BioShock from Steam. **CO-OP** is on the main menu, under LOAD GAME.

You can also [build it yourself](building.md).

## Update

Do the same with the new download, on both PCs.

## Remove

Delete `dinput8.dll` from `Build\Final` in the game folder. The game's own files are not changed.
The files in the table below stay; delete them if you do not want them. `bscoop-saves` holds copies of your own saves, so
look there before you delete it.

If you installed 0.33 or older with the installer, your menu file was changed. To put it back, use Steam: BioShock Remastered >
Properties > Installed Files > Verify.

## What is on your PC

Everything is inside the BioShock Remastered folder.

| File or folder | What it is |
|---|---|
| `Build\Final\dinput8.dll` | the mod |
| `Build\Final\bscoop.ini` | settings, with your co-op **password in plain text**. Do not share this file. |
| `Build\Final\bscoop.log` | what the mod did, for finding problems. `bscoop-last.log` is from the time before. |
| `Build\Final\bscoop-menu.swf` | the mod's copy of the game's menu, with the co-op entries added |
| `Build\Final\bscoop-saves\` | copies of your own saves, made before you join a friend: the first and the 10 newest |
| `Build\Final\bscoop-friends\` | what your character carries in each friend's game |

## Using other mods

We recommend not using other mods with it. They can break co-op or crash the game, and none has been tested with this one.

| Kind of mod | With co-op |
|---|---|
| Textures, ReShade, sound | Probably fine, and you do not both need the same ones. New textures for splicers can make your friend's face look wrong. |
| Menu mods that change `pausePC.swf` | The other mod's menu is left alone, and co-op gets a button of its own on the screen instead. Not tested. |
| Mods that load through `dinput8.dll` | Do not work. There can be only one `dinput8.dll`. |
| Gameplay: enemies, weapons, plasmids, difficulty, levels, randomizers | Avoid them. |

Each player's game runs its own full copy of the level. If the two copies differ, enemies can be missing, doors can lock one
of you out, and the game can crash. The same gameplay mod on both PCs might work, but do not count on it.

The mod checks that you both have the same co-op version. It does **not** check for other mods, so it gives no warning.
