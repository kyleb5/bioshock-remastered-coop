#pragma once
// The parts of the level both games keep in step.
#include <cstdint>
#include <functional>
#include <set>
#include <vector>

using NoteSender = std::function<bool(const std::vector<uint8_t>& note, bool reliable)>;

// Enemies. Prepare, Talk and Hear run on the mod's thread, Frame on the game's.
void FoesPrepare(bool together, bool host, const float friendAt[3], bool friendDown);
void FoesFrame(float seconds);
void FoesBeforeSave();
bool FoeFollows(uint32_t source);
inline float PlayerHitHealth(float before, float after, bool follower)
{
    return follower && before > 0 && after < before ? before : after;
}
void FoesBegins(uint32_t function, uint32_t self, uint32_t locals);  // game thread, as each script function starts
void FoesTalk(uint64_t now, const NoteSender& send);
bool FoesHear(uint64_t now, const std::vector<uint8_t>& note);  // false if it is not about them

// Fontaine, in the last level; the threads as with the enemies. See boss.h.
void BossPrepare(bool together);
void BossFrame();
bool BossOwn(uint32_t pawn);   // it is him, and right now each game has its own of him; game thread
bool BossOver();                                           // the last fight is won, the ending plays
bool BossNeedle();                                         // this player is draining him
bool BossIs(uint32_t pawn);
bool FoesSkip(uint32_t function, uint32_t self);  // the same; true: a following enemy's gun does not start
bool BossUse(uint32_t function, uint32_t self);  // game thread, as each script function starts; true: skip it
void BossTalk(uint64_t now, const NoteSender& send);
bool BossHear(uint64_t now, const std::vector<uint8_t>& note);

// Doors, breakable things and loose things; the threads as with the enemies.
void ThingsPrepare(bool together, bool host);
bool ThingsDoorBetween(const float a[3], const float b[3]);  // a shut one; game thread
void ThingsFrame();
void ThingsBeforeSave();
void ThingsTalk(const NoteSender& send);
bool ThingsHear(const std::vector<uint8_t>& note);

uint64_t ThingsIdOf(uint32_t object);                 // a loose thing's, the same in both games; 0 if it is not one; game thread
uint32_t ThingsObject(uint64_t id);
void ThingsCarried(uint64_t id, const float at[3]);   // the friend has it there: nothing to tell them about

// What a player holds with Telekinesis; the threads as with the enemies.
void CarryPrepare(bool together);
void CarryFrame(float seconds);
void CarryTalk(const NoteSender& send);
bool CarryHear(const std::vector<uint8_t>& note);
void CarryBomb(uint64_t tag, uint32_t object);        // a bomb both games have in the air; game thread
uint64_t CarryWants();                                // one the friend holds that is not here; 0 for none; game thread

// What a player fires that takes time to fly; the threads as with the enemies.
void PropsPrepare(bool together);                     // decoys, traps, swarms, water; props.cpp
void PropsBegins(uint32_t function, uint32_t self);
void PropsFrame();
void PropsBeforeSave();
void PropsTalk(uint64_t now, const NoteSender& send);
bool PropsHear(const std::vector<uint8_t>& note);
void FlightPrepare(bool together);
void FlightBegins(uint32_t projectile);               // game thread, as each one is made
void FlightFrame(float seconds);
void FlightBeforeSave();
void FlightTalk(const NoteSender& send);
bool FlightHear(const std::vector<uint8_t>& note);
int FlightTrails(struct Streak* out, int most);       // any thread

// A player out of health waits for the friend instead of dying; see downed.h.
void DownedPrepare(bool present, bool host, const float at[3], const int turn[3], uint8_t life, bool stopped);
void DownedFrame(float seconds, bool inSight);  // inSight: nothing between the player and the friend
bool DownedUse(uint32_t function);  // game thread, as each script function starts; true: skip it
bool DownedMayHelp();               // the friend is down and within reach
void DownedGetUp();                                        // game thread
bool DownedPlace(float at[3]);   // true if this player lies somewhere else than their body is
void DownedBeforeSave();         // game thread: nothing of being down gets into a save
void DownedHints(bool quiet);     // game thread: the game shows none of its hints, or does again
void DownedMove(uint32_t function, uint32_t controller);   // game thread, as each script function starts
void DownedOff();                 // game thread: switched off after faults
void DownedHolding(uint8_t weapon);
uint8_t DownedLife();                                      // for the friend to know
int DownedHelpDone();               // percent of helping them up; 0 while the use key is not held
bool DownedWatchClose();            // watching from so near that the friend's body would fill the view
bool DownedChamber(float at[3]);    // the friend is out; the nearest Vita-Chamber to bring them back at. False: none
bool DownedAtChamber();             // DownedMayHelp is about the chamber
bool DownedFetched();               // watching, and the friend is at a chamber with the key held

// What a friend carries in the host's game, kept for the next time; see bag.h.
void BagFolder(const wchar_t* folder);
void BagFound(const char* plasmid);  // found by either player, so it is for both; game thread
void BagSoon();  // write down what is carried right now rather than in a few seconds
void BagArrived(bool fresh = false, bool sameTrip = false);  // sameTrip: came here from another level together.  // fresh: a new game, so nothing from before comes back. Otherwise just loaded the host's world, with the host's things in it
const char* BagPrepare(uint64_t now, bool inside, uint64_t host, const char* level);  // something to tell the player, or null
void BagFrame();

// Bodies and boxes. `emptied`: those this player has emptied in this host's game.
void LootArrived(const std::set<uint64_t>& emptied);  // the mod's thread, just inside
void LootEmptied(std::set<uint64_t>& emptied);        // the mod's thread; adds to it
void LootFrame();                                     // the game's thread

// Diaries, plasmids lying about and hacked machines: what one player gets, both get.
void FindsPrepare(bool together, bool host);
void FindsFrame();
void FindsTalk(const NoteSender& send);
bool FindsHear(const std::vector<uint8_t>& note);
bool FindsCall(uint32_t function, uint32_t self, uint32_t locals);  // game thread, as each script function starts; true: skip it

uint32_t FindNumbered(const char* cls, const char* path, int suffix);  // the object of that class and name in this game, or 0; slow

// Every way to another level goes through one script function; game thread. True: skip it, the host takes both.
bool TravelBegins(uint32_t function, uint32_t level, uint32_t locals);

// The level's scripts: doors, quests, scenes, whatever a player sets off.
bool FloorBelow(const float at[3]);  // something to stand on there, in this game
void StoryPrepare(bool together, const float friendAt[3], int friendYaw);
bool ThingsSettled();  // both have been in this level for a while
// The friend's game has all that was found until now. For the one who arrives in it:
// what they found while the copy was made is in neither game yet.
void FindsMark(bool arriving = false);
void StoryMark();  // the world is about to be copied for a friend
void StoryFrame();
bool StoryBrought();  // once: this player was just taken to the friend for a scene
void StoryTalk(const NoteSender& send);
bool StoryHear(uint64_t now, const std::vector<uint8_t>& note);
