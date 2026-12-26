# BioShock Remastered Co-op

An unofficial two-player online co-op mod for **BioShock Remastered** (PC, Steam).
You host from the main menu, your friend joins with a password or a Steam invite, and you play the story together.

> **Work in progress.** So far it has been tested with two copies of the game on one PC, including over a simulated
> bad connection. It has not been played between two PCs or two Steam accounts yet. Expect bugs, and keep a copy of your saves.

## What it does

- **Start Co-op / Join Co-op in the game's own menu.** No hotkeys, no server to rent: it connects through Steam.
- **One shared world.** Enemies, fights, doors, alarms, hacked robots, story steps and cutscenes happen for both players.
- **Your own character.** Each player has their own weapons, plasmids, ADAM, money and loot, and gets them back when they rejoin.
- **Little Sisters are each player's own choice.**
- **Down, not dead.** A friend can pick you up; if nobody comes you watch them for a while and then return.
- **Your friend, visible.** A body with their weapon in hand, and their name, health and EVE above it.
- **Pausing** only stops the world when both of you pause.
- **Your friend's own saves are never written to.**

## What it needs

- BioShock Remastered from Steam, on both PCs. The mod contains none of the game's files.
- Windows, and the same version of the mod for both players.

## Building

Needs the Visual Studio 2022 Build Tools (C++, x86).

```
build.bat            everything, tests included
build.bat dinput8    the mod itself: out\dinput8.dll
build.bat setup      the installer
```

The installer changes the game's pause menu file on your own PC and keeps the original next to it, so it can be undone.

## How it works

The mod is a `dinput8.dll` the game loads by itself. Each player's game runs its own copy of the level; the mods tell each
other what happens and keep the two in step, with the host's game as the reference.

| Folder | What is in it |
|---|---|
| `src` | the mod |
| `install` | the installer |
| `test` | tests that run without the game |
| `tools` | helpers for looking into the game's files |

## Legal

A fan project, not connected to or approved by 2K, Irrational Games or Take-Two. BioShock is their trademark.
You need to own the game.
