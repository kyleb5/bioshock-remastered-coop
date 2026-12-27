# Troubleshooting

## First checks

1. The version at the bottom right of the main menu is the same on both PCs.
2. Steam is running and online on both PCs, and you started BioShock from Steam.
3. Restart BioShock on both PCs and try once more.

## Error codes when joining

The joining screen shows a code such as `BC-02`. A number after it, as in `BC-06-5`, is Steam's own.

| Code | Meaning | What to do |
|---|---|---|
| BC-01 | No game found | Check the password, and that your friend is hosting. |
| BC-02 | Wrong password | Type it again. |
| BC-03 | Different mod versions | Install the same version on both PCs. |
| BC-04 | The game is full | Only two can play. |
| BC-05 | That game has closed | Ask the host to host again and send a new invite. |
| BC-06 | Steam did not let you in | Ask for a new invite, or use the password. |
| BC-07 | Steam is not available | Check that Steam is running and online. |
| BC-08 | Steam did not answer | Try again in a moment. |
| BC-09 | Failed to connect | The host's game did not answer. Both check the internet. |
| BC-10 | The host left | They stopped hosting before you got in. |
| BC-11 | Connection lost | Try again. |
| BC-12 | The level arrived damaged | Try again. |
| BC-13 | The host's game could not share its level | The host walks somewhere quiet; then try again. |
| BC-14 | Your saves could not be backed up | Nothing was changed. Check your free disk space. |
| BC-15 | The level did not load | Go to the main menu and join again. |
| BC-16 | This game version is not supported | The mod was made for a different update of the game. |
| BC-17 | Your co-op mod is out of date | Install the newest version, then join again. |
| BC-18 | Your friend's co-op mod is out of date | Your friend installs the newest version. |

## Other problems

| Problem | What to do |
|---|---|
| No CO-OP entry on the main menu | Check that `dinput8.dll` is in `Build\Final`, next to `BioshockHD.exe`. |
| "BioShock did not start properly the last two times" | The game runs without the mod this once. The next start has co-op again. If it keeps happening, report it. |
| Steam's invite window does not open | Switch on the Steam overlay and start the game from Steam. |
| A door or wall keeps you from your friend | **GO TO FRIEND** in the pause menu. |
| An enemy, or your friend, looks wrong on one screen | Note the time and what you saw, then report it as below. |

## Antivirus warnings

Some scanners flag `dinput8.dll` or the zip with a general name such as `Gen:Variant.Draftor`. That means it looks similar to
something bad, not that it is a known virus. The mod loads into the game, changes how the game's functions run and connects to
your friend, and programs like that are often flagged.

- Only download it from [Releases](https://github.com/kyleb5/bioshock-remastered-coop/releases) or the mod's own Nexus Mods page.
- The release notes give the SHA-256 of the zip. In PowerShell, `Get-FileHash` followed by the file's name shows yours; it has
  to be the same.
- You can read the source here and [build it yourself](building.md).
- If CO-OP is missing from the menu, your antivirus may have removed `dinput8.dll`.

Please do not switch off your antivirus for this. If you are not sure, do not install it.

## Reporting a bug

Open an [issue](https://github.com/kyleb5/bioshock-remastered-coop/issues) with:

- the mod version, and who hosted
- the level, and what each of you saw
- the time it happened, as exactly as you can
- if the game crashed: the newest `BioshockHD.exe` file in `%LOCALAPPDATA%\CrashDumps`, if there is one. Say that you have
  it, but do not post it: it can contain private data.
- `bscoop.log` from **both** PCs, from the game's `Build\Final` folder. If you have started BioShock again since, send
  `bscoop-last.log`; after a second start it is gone.

Read the log before you post it. Logs from 0.32 and older contain your friend's Steam name. Never post `bscoop.ini`, which
contains your password.

Look at [Known problems](known-problems.md) first.
