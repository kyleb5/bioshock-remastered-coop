<p align="center">
  <img src="docs/images/banner.jpg" alt="BioShock Remastered Co-op" width="100%">
</p>

# BioShock Remastered Co-op

An unofficial two-player online co-op mod for **BioShock Remastered** (PC, Steam).
One player hosts from the main menu, the other joins with a password or a Steam invite, and you play the story together.

> **Work in progress, version 0.42.** Two players on two PCs have played with earlier versions, up to 0.28, from the
> opening levels to Olympus Heights. The newest ones have only been tried with two copies on one PC. Expect bugs, and keep a copy of
> your saves.

## What it does

- **Co-op in the game's own menu.** No hotkeys and no server to rent: it connects through Steam.
- **One shared world.** Enemies, fights, doors, alarms, hacked machines, story steps and scenes happen for both players.
- **Shared fights.** You see your friend's plasmids, rockets, grenades and bolts, and enemies freeze, burn and fall in both games.
- **Shared finds.** Audio diaries, and plasmids and tonics you find lying around, go to both. Playing a diary plays it for both.
- **Your own character.** Weapons, ammo, ADAM, money and loot are each player's own, and you get yours back when you rejoin.
- **Little Sisters:** whoever chooses first, rescue or harvest, chooses for both. Both get the ADAM.
- **Staying together.** Whoever pulls the lever to another level takes both players along. If a story scene starts while
  you are far apart, you are brought to your friend. **GO TO FRIEND** in the pause menu does the same at any time.
- **Down, not dead.** Your friend can pick you up; if nobody comes in time, they bring you back at a Vita-Chamber.
- **Your friend, visible.** A body with their weapon in hand, with their name, health and EVE above it. When they are out of
  view, an arrow points the way and shows the distance in metres.
- **Pausing** only stops the world when both of you pause.
- **The joining player's own saves are never written to.**

## Screenshots

![The co-op lobby, with the host and a friend who is ready](docs/images/lobby.jpg)

*The co-op lobby. The host picks how to start, and both players go in together.*

| | |
|---|---|
| ![The friend walking past frozen statues, with their name, health and EVE above them](docs/images/frozen-gallery.jpg) | ![Lying on the floor while the friend kneels down to help](docs/images/revive.jpg) |
| Your friend, with name, health, EVE and distance | Being picked up after going down |
| ![A frozen Big Daddy, with the friend behind it](docs/images/big-daddy.jpg) | ![The travelling screen, on the way to Smuggler's Hideout](docs/images/travelling.jpg) |
| Taking on a Big Daddy together | Travelling to the next level together |

[More screenshots](docs/screenshots.md)

## Quick start

1. Both players own BioShock Remastered on Steam and [install the same version](docs/installing.md) of the mod.
   Download it from [Releases](https://github.com/kyleb5/bioshock-remastered-coop/releases/latest), or [build it yourself](docs/building.md).
2. One player chooses **CO-OP > START CO-OP** on the main menu. The co-op lobby opens and shows the
   password, which can be changed there.
3. The other accepts the Steam invite, or chooses **CO-OP > JOIN CO-OP** and types the password.
4. The host starts a new game or loads a save, and you go in together.

## Questions

**Can more than two play?** No, only two.

**Does it work with the original BioShock or BioShock 2?** No, only BioShock Remastered.

**Do we need a server or open ports?** No, it connects through Steam.

**Whose save do we use?** The host's. The joining player keeps their own character for each host.

**Can we play different versions of the mod?** Use the same one. Versions that do not fit together refuse to connect.

**Can we use other mods too?** We recommend not to. They can break co-op or crash the game. See
[Using other mods](docs/installing.md#using-other-mods).

**My antivirus complains. Is it safe?** Some scanners flag the mod with a general guess, not as a known virus, because it
loads into the game and changes how it runs. See [Troubleshooting](docs/troubleshooting.md#antivirus-warnings).

**Does it go online by itself?** Only through Steam, to connect you and your friend. It does not download or update anything.

## Documentation

**For players**

- [Installing, updating and removing](docs/installing.md)
- [Playing](docs/playing.md): hosting, joining, what is shared, going down, saves
- [Screenshots](docs/screenshots.md)
- [Troubleshooting](docs/troubleshooting.md): error codes, and how to report a bug
- [Known problems](docs/known-problems.md)
- [Changes](CHANGELOG.md)

**For developers**

- [Building](docs/building.md): building the mod, running the tests
- [How it works](docs/how-it-works.md): how two separate games are kept in step

## Legal

The code is under the [MIT License](LICENSE). A fan project, not connected to or approved by 2K, Irrational Games or
Take-Two. BioShock is their trademark. This repository contains none of the game's files, and you need to own the game.
