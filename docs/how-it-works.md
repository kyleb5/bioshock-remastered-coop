# How it works

BioShock has no multiplayer to build on. So each player's game runs its own full copy of the level, and the mod keeps the
two in step by sending what happens.

```mermaid
flowchart LR
    A["Host's game<br/>full copy of the level"] <--> B["Mod<br/>dinput8.dll"]
    B <-->|"Steam peer-to-peer<br/>what happens, not the picture"| C["Mod<br/>dinput8.dll"]
    C <--> D["Friend's game<br/>full copy of the level"]
```

The game loads a file named `dinput8.dll` from its own folder by itself. The mod uses that name, passes the real
DirectInput calls on to Windows, and starts next to the game. It finds the game's objects and script functions in memory by name,
and draws its own signs with Direct3D 11.

## Joining

1. The joining player finds the host's Steam lobby by the password, or enters it through an invite.
2. The two games compare versions, and the host checks the password. The password itself is never sent, only a value
   worked out from it. An invited friend does not need it.
3. The host's game makes a save of the level and sends it over in pieces.
4. The joining player's own saves are copied to a safe place, and the received level is loaded.
5. They are placed next to the host and given back what they carried the last time.

## Who decides

Sending everything is not enough: when the two games disagree, one has to be right.

| What | Which game counts |
|---|---|
| An enemy's health | the host's |
| Where an enemy stands | the game of the player it is fighting |
| A player's place, health and actions | their own |
| A Little Sister | whoever chooses first |
| A story step | the first game to reach it; the other starts the same script |
| Where a loose thing came to rest | the game it was moved in; the host's if both moved it |
| A shot, grenade or bolt | the game of the player who fired it; the other shows a likeness that does no harm |
| Something held with Telekinesis | the game of the player holding it. The copy in the other game does no harm. |
| Loot, money, ammo | each player's own; not sent |

## Ways that shut

Many level scripts shut a door behind the player who sets them off. With two players that can lock the second one out.
When the friend set the script off, the mod holds back the part that shuts the way until this player has set off
the same script too.

## Keeping the joining player's things

The loaded level contains the host's belongings, not the friend's. The mod keeps a list of what the friend carries on
their own PC, one for each host, and swaps it in after loading.

## The menu

The mod carries only the steps that turn the game's own menu file, `pausePC.swf`, into one with the co-op entries, never the
file itself. The first time, it checks that the player's file is the version it knows and makes the changed copy next to
the mod. When the game opens its menu file, the mod gives it that copy. The game's own file stays as it is.

## When something fails

The mod compares the parts of the game it depends on with what it expects, and switches a feature off if they differ. Errors
inside a feature are caught where possible, so that the feature stops and not the game. Both are written to `bscoop.log`.

The mod draws nothing until the game's own menu system is running, however long that takes. It also counts starts that never
reach the main menu. After two in a row, the next start runs without the mod, so that the game can always be played.

## The source

| Files in `src` | What they do |
|---|---|
| `dinput8_proxy`, `logtext` | loading, settings, the log, and keeping names out of it |
| `coop` | ties the parts together on every frame |
| `session` | messages, version and password check, sending the level |
| `lobby`, `steamlink`, `locallink` | Steam, and a stand-in for tests on one PC |
| `joinflow` | the steps and errors of joining |
| `world` | makes and loads the shared level, and protects saves |
| `dumper`, `script` | find the game's objects and call its functions |
| `ghost`, `rig`, `motion`, `friendface` | the friend's body, movements and face |
| `foes` | enemies, hacked robots, alarms, thrown bombs |
| `story` | story scripts, and keeping ways open |
| `things` | doors, breakable and movable things |
| `carry` | what is held and thrown with Telekinesis |
| `flight` | rockets, grenades, mines and bolts of the friend |
| `props` | decoys, cyclone traps, insect swarms and electrified water |
| `gait` | which of an enemy's own animations is its walk |
| `finds` | diaries, plasmids, hacked machines and safes |
| `travel` | going to another level together |
| `downed` | going down, being helped up, watching |
| `boss` | the fight against Fontaine |
| `bag`, `loot` | what the joining player carries, and their own loot |
| `overlay`, `rooms`, `gameart`, `friendtag` | names, arrows, notices, the lobby and the friend list |
| `menu` | the co-op entries in the game's menu |
| `ownmenu`, `menupatch` | make the menu copy and give it to the game |
| `testbot` | test build only |

The rules in `foes.h`, `downed.h`, `story.h`, `things.h`, `carry.h`, `bag.h` and `joinflow.h` do not touch the game, so the tests
can run them on their own.
