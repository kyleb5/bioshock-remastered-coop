# How it works

BioShock has no multiplayer to build on. So each player's game runs its own full copy of the level, and the mod keeps the
two in step by sending what happens. The host's game is the reference.

The mod is a `dinput8.dll` that the game loads by itself. It finds the game's objects and script functions in memory
by name, and draws its own signs with Direct3D 11. The players are connected through Steam's peer-to-peer network.

| Part | What it does |
|---|---|
| `session`, `steamlink`, `locallink` | the connection, the password check and the version check |
| `world` | gives the joining player a copy of the host's world, and protects their own saves |
| `ghost`, `rig`, `motion` | the friend's body and its movements |
| `foes` | pairs up the enemies of the two games; places, health, deaths, alarms and hacked robots |
| `story` | starts story scripts in both games once, and keeps ways open until both players are through |
| `things` | doors, breakable things and things that can be moved |
| `travel` | takes both players to another level |
| `carry` | what a player holds and throws with Telekinesis |
| `finds` | diaries, plasmids, hacked machines and safes |
| `downed` | going down, being helped up, watching the friend |
| `bag`, `loot` | what the joining player carries, and their own loot |
| `overlay`, `gameart`, `rooms` | names, arrows, notices, the lobby and the friend list |
| `menu` | the CO-OP entries in the game's own menu |

## Ways that shut

Many level scripts shut a door behind the player who sets them off. With two players that can lock the second one out.
When the friend set the script off, the mod holds back the part that shuts the way until this player has set off
the same script too.

## The menu

The entries are added to the game's own `pausePC.swf`. The installer holds only the steps to change the file on the
player's PC, never the file itself, checks that it is the version it knows, and keeps the original next to it.
