#pragma once
// The friend's body: a plain mesh actor, with no AI and no collision, put into
// the level with the game's own script functions.
#include "dumper.h"

#include <cstdint>
#include <vector>

// The engine functions used, inside the game image at `base`. False if the
// image is not the build they were read from.
struct GhostEngine {
    using Exec = void(__thiscall*)(void* actor, void* frame, void* result);
    Exec spawn, destroy, setLocation, setRotation, setDrawType, linkMesh, setCollision, setPhysics;
    Exec play, playEased, hasAnimation, remakeAnimator;
    Exec attach, setStaticMesh, boneCoords;
    bool Load(uint8_t* base);
};

// Direct calls; the caller must be on the game's own thread.
uint32_t GhostSpawn(const GhostEngine& e, uint32_t context, uint32_t cls, const float at[3], const int rot[3]);
void GhostDress(const GhostEngine& e, uint32_t body, uint32_t mesh);
void GhostMove(const GhostEngine& e, uint32_t body, const float at[3], const int rot[3]);
bool GhostHasAnimation(const GhostEngine& e, uint32_t body, int name);
// Plays an animation (looping unless other flags are given), blending into it over `ease` seconds. False if refused.
bool GhostPlay(const GhostEngine& e, uint32_t body, int name, float ease, int channel = 0, int flags = 8);
void GhostDestroy(const GhostEngine& e, uint32_t body);

struct GhostModel { uint32_t object; bool still; };  // a StaticMesh, or else a SkeletalMesh
bool GhostArm(const GhostEngine& e, uint32_t body, uint32_t weapon, const GhostModel& m, int bone);  // false if there is no such bone
bool GhostBone(const GhostEngine& e, uint32_t body, int bone, float at[3]);  // where it is in the level

bool GhostShown();  // our body is in the level right now; game thread
int GhostShots(struct Streak* out, int most);  // bullets in the air right now. Any thread
bool GhostMiddle(float out[3]);  // of the body as it is shown, which lies clear of walls
bool GhostHead(float out[3]);  // just above the body's head; false with no body shown. Any thread

// Where the body should be. Call from any thread; `want` false removes it. `inside`:
// the player is walking right through it. It is then not drawn, rather than removed,
// as making it anew takes a moment.
void GhostRequest(bool want, const PlayerState* at, bool inside = false);
// Has the last request carried out after each of the game's own frame steps, by
// swapping one entry of the engine's function table. False if the image at
// `base` is not the build expected. Safe to call again.
bool GhostHookTick(uint8_t* base);
void GhostAfterFrame(void (*fn)(void* engine));  // also run this then; set before hooking
// The game is about to save: take the body out of the level at once, so that it is
// not saved with it. It is put back after the next frame. On the game's thread.
void GhostStepOut();

// Solo test: a pretend friend. Appears where the player was a moment ago and
// walks back and forth along the way they came, which always has a floor.
struct Trail {
    struct Point { float at[3]; float along; };
    std::vector<Point> way;
    PlayerState shown = {};
    float along = 0;
    bool returning = false;
    bool ready = false;  // the player has walked far enough for it to appear
    uint64_t last = 0, restUntil = 0;
    float level = 0;          // the height the player has kept since levelSince
    uint64_t levelSince = 0;
    const PlayerState& Step(const PlayerState& me, uint64_t now, bool onGround);
};
